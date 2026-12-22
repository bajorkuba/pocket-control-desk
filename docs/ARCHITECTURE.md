# Architecture

## Goals that shaped the design

1. **Live-event reliability** – the UI never blocks; nothing stale or duplicated is ever executed.
2. **Honesty** – a command that was *sent* is never shown as *done*; missing data is never faked.
3. **Data-driven** – every page, widget and action comes from JSON; no C++ screen per preset.
4. **Testable** – all decision logic lives in a portable library with host unit tests.
5. **Battery life** – partial redraws, dimming, screen-off, modem sleep, optional deep sleep.

## Toolchain and dependency pinning

| Component | Version | Source |
|---|---|---|
| Platform | pioarduino `55.03.313` (Arduino-ESP32 **3.3.13**, ESP-IDF 5.5) | GitHub release zip |
| M5Unified / M5GFX | **0.3.1** / **0.3.1** | git tag |
| ArduinoJson | **7.4.3** | git tag |
| arduinoWebSockets | **2.7.2** | git tag |
| PubSubClient | **2.8** | git tag |
| Web server, HTTP, LittleFS, Preferences, mDNS, Update, ArduinoOTA, SD | Arduino-ESP32 3.3.13 built-ins | framework |

Decisions:
* **pioarduino instead of the PlatformIO registry platform.** The official `platformio/espressif32` v9 ships
  Arduino-ESP32 4.0 (ESP-IDF 6.x, very new); 3.3.x is the mature line that M5Unified, arduinoWebSockets and
  PubSubClient are known to support. pioarduino pins every package (toolchain, framework, esptool, SCons)
  to GitHub release URLs, which makes builds reproducible on macOS, Windows and Linux.
* **Libraries pinned to git tags**, M5GFX listed before M5Unified so M5Unified's dependency is satisfied
  locally. `lib_ldf_mode = deep` because arduinoWebSockets includes `WiFi.h` behind a platform macro.
* **Built-in `WebServer` instead of ESPAsyncWebServer.** ESPAsyncWebServer declares a registry dependency
  (`ESP32Async/AsyncTCP`) that PlatformIO cannot satisfy from a git URL, so it would pull a second,
  unpinned AsyncTCP. The built-in server runs in its own FreeRTOS task, needs no extra dependency, supports
  digest auth, gzip and uploads. Trade-off: one request at a time — fine for a single-admin configurator.
* **M5GFX rendering instead of LVGL.** A 150 KB PSRAM frame canvas + dirty rectangles gives the same visual
  quality (anti-aliased Inter fonts, smooth shapes) with deterministic memory, a much smaller binary and
  — crucially — a renderer simple enough to mirror 1:1 in JavaScript for the browser preview/simulator.
  LVGL would have made the simulator either inaccurate or a WASM build.
* **M5GFX ≥ 0.2.27** is required for ILI9342E panels; 0.3.1 detects ILI9342C vs ILI9342E and AXP192 vs
  AXP2101 at runtime (verified in its source: `Panel_M5StackCore2_T<Panel_ILI9342E>`).

## Partition table (16 MB) — `partitions/pcd_16MB.csv`

| Name | Type | Size | Use |
|---|---|---|---|
| nvs | data/nvs | 20 KB | credentials (`pcd_sec`), last page & OTA flags (`pcd_state`) |
| otadata | data/ota | 8 KB | active slot |
| app0 / app1 | ota_0 / ota_1 | 4 MB each | A/B firmware (current image ≈ 2.46 MB) |
| spiffs | data/spiffs (LittleFS) | 7.9 MB | `/config`, `/icons`, `/certs`, optional `/www` |
| coredump | data/coredump | 64 KB | post-mortem crash dumps |

## Module map

```
lib/pcd_core/src/pcd   (portable C++17, no Arduino; ArduinoJson only)
  Config / ConfigParser  schema v1 model, validation (JSON paths), migration, built-in settings page
  Layout                 grid geometry, hit testing, size classes (mirrored in web/js/rules.js)
  Gesture                tap / long press / press-release / swipe / drag recogniser
  StateStore             thread-safe entity states, revisions, online/missing flags, attribute trimming
  ActionQueue            bounded queue, TTL, de-duplication, flush on disconnect
  ActionTracker          pending/sent/acked/confirmed/unconfirmed/failed state machine
  Rules                  thresholds, state rules, capability visibility, templates, implicit actions, placeholders
  Codec / Satellite / HaProtocol   Base64, OSC, Companion Satellite codec, HA messages, ISO time, JSON streaming, history buckets
  Power / Navigator / Demo         power policy & battery estimate, page navigation, demo simulation
src/
  hal/        M5Unified wrapper (display, touch, BtnA/B/C, PMIC, haptics, speaker, IMU, RTC, sleep)
  ui/         Gfx (canvas, fonts, icons), Painter (widgets, status bar), Ui (input, overlays, redraw)
  app/        App: wiring, tasks, config apply, power, demo, local commands, status
  net/        Wifi (multi-network, backoff, AP), Http (TLS policy), ActionWorker (execution)
  integrations/ HomeAssistant (WS), Mqtt, Satellite (Companion), Obs (obs-websocket 5)
  storage/    ConfigStore (LittleFS + rollback), SecretStore (NVS), Assets (icons, device state, SD)
  web/        WebUi (REST API + static files)        ota/  Ota (upload, ArduinoOTA, rollback)
  core/       Log (ring buffer), SysMon (memory, crash counter / safe mode)
web/js        app, editor, render, rules, schema, sim, api, dom, iconconv (+ gen/icons.js, gen/default-config.js)
```

## Tasks

| Task | Core | Prio | Responsibility |
|---|---|---|---|
| `loopTask` (UI) | 1 | 1 | M5.update, gestures, rendering (≤30 fps, only when dirty), power policy, demo tick, applying config |
| `pcd_net` | 0 | 3 | Wi-Fi manager, Home Assistant WS, MQTT, Satellite TCP, OBS WS, ArduinoOTA |
| `pcd_actions` | 0 | 2 | executes queued actions (HTTP, Companion, OSC, TCP/UDP, gateway, sequences) |
| `pcd_fetch` | 0 | 1 | HA REST resync, history download, deferred flash writes |
| `pcd_web` | 0 | 1 | configurator web server |

All tasks yield; the task watchdog is set to 30 s with panic-on-timeout (network timeouts are capped at
10 s). Cross-task data: `StateStore` (mutex), `ActionQueue` / `BoundedQueue` (mutex + condition variable),
`shared_ptr<const Config>` swapped atomically on the UI task, per-client mutexes and outboxes.

## Data flow

```
 touch / BtnA-C ─► GestureRecognizer ─► Ui ─► UiHost::submit ─► ActionQueue (TTL, de-dup, bounded)
                                          │                         │
                                          │                  pcd_actions ──► HTTP / Companion / OSC / TCP / UDP / gateway
                                          │                         └──► HA / MQTT / OBS outboxes ─► pcd_net
                                          ▼                                                          │
                                   ActionTracker ◄─────────── ActionResult (sent / acked / failed) ◄─┘
                                          ▲
 HA subscribe_trigger / MQTT / OBS events ─► StateStore (revisions) ─► entity revision changed → Confirmed
```

* **Ack vs. confirmation:** HA's `result` (or HTTP 2xx) means *acknowledged*. Only a subsequent state report
  for the bound entity turns the tile *confirmed* (double vibration). No change within the timeout →
  *unconfirmed* (amber "?"). UDP/OSC/MQTT-QoS0 can only ever be *sent*.
* **No replay:** requests carry a TTL (1.5 s in EVENT mode, 4 s in HOME mode); the worker drops anything
  older; backends that drop fail their in-flight commands; the queue is flushed on config changes; clients
  reject submissions while offline instead of queueing them; nothing is retried automatically.
* **Resync:** after (re)authentication the HA client re-subscribes and the fetch task re-reads every tracked
  entity via `GET /api/states/<id>` (404 → *missing* → capability rules hide the control). Out-of-order
  updates are dropped by comparing `last_updated` / `last_reported`.

## Rendering & visual language

* 320×240 RGB565 canvas in PSRAM; widgets compute a *render key* (state revision, feedback state, pressed,
  drag value, …) and are repainted only when it changes; dirty rectangles are pushed through a clip rect.
  Page changes use a 4-strip wipe (≈25 ms). Status bar is repainted only when its content changes.
* Fonts: Inter (OFL) rendered to anti-aliased VLW at 10/12/15/20/28/44 px by `tools/gen_fonts.py`; the
  configurator uses the same Inter subsets as WOFF2 so previews match.
* Icons: 85 vector icons in a tiny DSL (`assets/icons/icons.json`) drawn with anti-aliased primitives on the
  device and on a canvas in the browser; uploaded PNGs are converted in the browser to `.pci`
  (A8 tintable mask or RGB565+A8).
* Palette: background `#0A0C10`, surface `#161A22`, text `#F2F4F8`; per-profile accent colours; state colours
  good `#2ECC71`, warning `#F5A623`, error `#FF4D4F`, pending `#F5C451`, demo `#B07CFF`.
* States: *active* = filled with the accent/widget colour; *pending* = amber outline + spinner;
  *acknowledged* = check; *confirmed* = green outline + green check; *unconfirmed* = amber "?";
  *failed* = red outline + "!" + message; *offline/stale/unavailable* = dimmed value with a tag;
  *unsupported* = hidden or greyed "not supported".

## Input

* Touch rows y ≥ 240 are M5Unified's BtnA/B/C: A = previous page, B = page selector, C = next page;
  hold B = settings, hold A = favourite page, hold C = lock (hold B to unlock).
* A swipe cancels the press before anything is sent; momentary (press/release) controls engage only after
  70 ms stationary; touches are ignored for 250 ms after a page change; the first touch on a dimmed/off
  screen only wakes it; sliders capture drags so they never page-swipe.
* Guards: `confirm` (dialog, confirm button ignores the opening finger for 350 ms) and `hold` (1.5 s hold
  with progress bar) for disruptive actions such as BLACKOUT.

## Power

`PowerPolicy` evaluates per frame: dim after N s, screen off after M s (display sleep + backlight off; the CPU
stays at 240 MHz because an ESP32 PLL change drops Wi-Fi), optional deep sleep after K min (HOME mode, not on USB), Wi-Fi modem sleep in HOME
mode, low/critical battery warnings (critical → deep sleep). **Lift-to-wake** polls the BMI270 every 200 ms
while the screen is off (standby with Wi-Fi kept alive) — true IMU wake from deep sleep is *not* used
because it is not verified that the BMI270 interrupt is routed to an RTC-capable wake pin on the Core2 v1.3;
deep sleep wakes by touch (FT6336U INT). The battery percentage comes from a smoothed LiPo voltage curve;
charging current/voltage are never changed.

## Configuration storage & recovery

* `/config/config.json` is only written after full validation; the previous file is kept as
  `config.prev.json` (restorable from the web UI). On boot an invalid file falls back to the previous one,
  then to the embedded default.
* Three consecutive early crashes (panic/watchdog) → **safe mode**: the embedded default configuration is
  used (credentials kept) and a SAFE badge is shown.
* Firmware: a new OTA image must run 60 s; if it crash-loops twice the previous slot is booted again
  (software rollback, works with the stock bootloader).

## Security model

* **Credentials** (Wi-Fi, HA token, MQTT/OBS passwords, gateway tokens, admin/OTA passwords, custom
  `${secret:name}` values) live in NVS (`pcd_sec`), never in the config JSON, exports, logs or API
  responses (the API reports only *which* secrets are set).
* **Without flash encryption** (not enabled by default because it complicates USB recovery), anyone with
  physical USB access can dump the flash including NVS. Treat the deck like a key; for high-security events
  enable ESP32 flash encryption + NVS encryption (see ROADMAP) or use the gateway so the deck holds only a
  revocable device token.
* **Web API:** HTTP digest authentication (user `admin`); before an admin password exists only clients of
  the setup access point may use it; every mutating request needs the `X-PCD-CSRF: 1` header (custom header
  ⇒ cross-site pages cannot forge it); optional `web.access = on_demand` locks the API until unlocked on the
  device. The setup AP uses WPA2 with a random password that is shown only on the deck's screen, so its
  clients are treated as having physical access (no admin password needed there — also the recovery path
  for a lost password). It is stopped once Wi-Fi works.
* **Known gap:** the Arduino `WebServer` reads a request body before the handler can authenticate it, so an
  unauthenticated LAN client can make the deck allocate memory for a large upload (bounded by PSRAM; the
  allocation simply fails). Keep the deck on a trusted network segment.
* **TLS:** https/wss/mqtts require a CA certificate (PEM uploaded to `/certs`); `insecure_tls` must be set
  explicitly to skip validation. The configurator itself is plain HTTP on the LAN (digest auth avoids
  sending the password in clear text).
* **OTA:** web upload requires admin auth; ArduinoOTA is off by default and requires an 8+ character
  password.
* **Never expose Home Assistant or Companion to the internet for the deck.** Hiding buttons is not a
  security boundary: for operators use the **gateway** (`tools/gateway`) — per-device hashed tokens,
  per-device allow-lists, timestamp + request-id replay protection, rate limiting, audit log, backend
  credentials kept on the gateway host.

## Multiple decks

Each deck has its own device id (`PCD-<MAC>`), Satellite device id, MQTT client id and gateway token. HA,
Companion and MQTT all accept several concurrent clients; actions are independent per deck.
