# PROJECT_STATUS — Pocket Control Deck

_Last updated: 2026-12-22 · firmware 0.1.1 · config schema 1_

## Summary

All six phases are implemented to "compiles + host-tested" level. Hardware testing has only just started
(see *Hardware results*); everything else marked ✅ is compile-tested and, where possible, covered by host
tests; hardware validation continues with the docs/TESTING.md checklist.

## Change 2026-12-22: firmware 0.1.1, no CPU speed change with the screen
* User log (Core2, 0.1.0): NFC scans read, then `read Timeout`, `connection refused`, `BEACON_TIMEOUT, rssi was 0`
  right after `screen on/off: CPU 240/80 MHz`. ESP-IDF v5.5 `pm_impl.c`: "We can't switch between 240 and 80/160
  without disabling PLL"; the PLL also clocks the radio. The CPU now stays at 240 MHz (HOME standby uses more power).
* Web upload reports a lost connection instead of a progress bar that stays put.
* Cause taken from the log and ESP-IDF source, **not yet confirmed on the deck**.

## Change 2026-12-22: NFC tag placeholders (TOP-OUT registration station)
* `${uid}`, `${nfc_type}`, `${scan_id}` in NFC tag actions (`PlaceholderContext::vars`, expanded in
  `App::onNfcTag` before the action is queued); `scan_id` = random boot id + counter (unique across reboots).
* Example `examples/configs/topout-registration.json` (Unit NFC → TOP-OUT device API, registration role) and
  docs/SENSORS.md section. Host tests: `make -C test/native` → 66 cases, 540 checks, 0 failed (new checks in
  `rules_placeholders`, new example in `config_examples_are_valid`). Not yet run with the Unit NFC attached.

## Hardware results (Core2 v1.3, from the user's photo, 2026-12-20)
* ✅ Flashed from macOS with `pio run -e core2 -t upload`; boots; display orientation, fonts, status bar
  (profile chip, page dots, DEMO badge) and the setup screen with QR code render correctly.
* ❌→🔧 Wi-Fi setup did not complete. Causes found in code: the setup screen blocked all input and the setup AP
  was never stopped, so the deck stayed on the setup screen even after joining; the screen never showed
  progress or failure reasons; the AP name was always `PocketDeck-0000` (`WiFi.macAddress()` before the driver
  was up); the wizard saved Wi-Fi before the other settings and let phones auto-capitalise the SSID. Fixed:
  live status (connecting / reason / connected + IP + QR), auto AP closes 2 min after joining, tap to close,
  `/api/wifi/status`, wizard saves Wi-Fi last and follows the result. **Fix compiled and browser-tested only;
  not yet re-tested on the device.**

| Phase | Scope | State |
|---|---|---|
| 0 | Docs verification, toolchain, skeleton, partitions | ✅ done |
| 1 | HAL, display/touch, fonts, icons, painter, UI manager, navigation, power, demo | ✅ compiled + host-tested logic · ⏳ hardware |
| 2 | Home Assistant WS/REST, resync, history, entity discovery, AQ/Roborock/Lights/Mixed pages | ✅ compiled + protocol tests · ⏳ real HA |
| 3 | Companion HTTP, HTTP, OSC, MQTT, TCP/UDP, OBS, sequences, event profile | ✅ compiled + codec tests · ⏳ real systems |
| 4 | Web configurator: page builder, entity browser, icons, settings, backup, OTA, logs | ✅ runs in Chromium (simulator mode), 15 web tests · ⏳ against a real deck API |
| 5 | Companion Satellite, OTA + rollback, browser simulator, operator gateway | ✅ compiled / gateway 9 tests · ⏳ Satellite against real Companion |
| 6 | Tests, documentation, security review, recovery | ✅ docs complete · ⏳ power measurements, soak test |

## Verification of external APIs (done from primary sources)
The documentation websites were not reachable from the build environment, so their **source repositories**
were read instead:
* Companion HTTP remote control: `bitfocus/companion@stable-5.1` `docs/user-guide/5_remote-control/http-remote-control.md`.
* Companion Satellite API 1.x: `companion/lib/Service/Satellite/SatelliteApi.ts`, `SatelliteTcp.ts` (5 s idle
  timeout), `Surface/IP/Satellite.ts`, `satellite-protocol/` codec + **conformance corpus** (in tests).
* Home Assistant: `home-assistant/developers.home-assistant` `docs/api/websocket.md`, `docs/api/rest.md`
  (`subscribe_entities` is not documented ⇒ not used; `subscribe_trigger` is).
* Roborock: `home-assistant/home-assistant.io` `source/_integrations/roborock.markdown` (`vacuum.clean_area`,
  `roborock.get_maps`, `app_segment_clean`).
* obs-websocket 5: `obsproject/obs-websocket` `docs/generated/protocol.md`.
* Core2 v1.3 hardware: M5Unified 0.3.1 / M5GFX 0.3.1 sources (ILI9342C/E, AXP192/AXP2101 detection, button
  zones). `docs.m5stack.com` itself could not be fetched — re-check pin details against it.

## Architecture (short)
Portable core `lib/pcd_core` (config, layout, gestures, state store, action queue/tracker, rules, codecs,
power, navigator, demo) + ESP32 firmware `src/` (HAL over M5Unified; M5GFX canvas renderer with dirty
rectangles; UI task on core 1; `pcd_net`, `pcd_actions`, `pcd_fetch`, `pcd_web` tasks on core 0) + vanilla
JS configurator/simulator in `web/` sharing the schema and mirroring the renderer. Details:
docs/ARCHITECTURE.md.

## Important decisions
* pioarduino 55.03.313 (Arduino-ESP32 3.3.13) with every package pinned to GitHub; libraries pinned to git tags.
* Built-in `WebServer` instead of ESPAsyncWebServer (registry-only dependency would break pinning).
* M5GFX renderer instead of LVGL (memory determinism, exact browser mirror).
* Inter font rendered to VLW (firmware) and WOFF2 (web) from the same source.
* Ack ≠ confirmation, TTL on every action, no retries, no replay, flush on disconnect/config change.
* Credentials only in NVS; setup-AP clients count as physical access (lost-password recovery).
* Lift-to-wake via IMU polling in screen-off standby (not deep-sleep wake) until the BMI270 interrupt routing
  is verified on hardware.
* Software OTA rollback (crash-loop detection) instead of relying on bootloader rollback support.

## Dependency versions
pioarduino platform 55.03.313 · Arduino-ESP32 3.3.13 · ESP-IDF 5.5 · toolchain xtensa-esp-elf 14.4.0 ·
M5Unified 0.3.1 · M5GFX 0.3.1 · ArduinoJson 7.4.3 · arduinoWebSockets 2.7.2 · PubSubClient 2.8 ·
Inter (variable, google/fonts main) · Node ≥ 20 for web tests · Python ≥ 3.9.

## Build & test results (this checkpoint)
* `pio run -e core2`: **SUCCESS**, flash 2.46 MB / 4 MB slot (58.6 %), static RAM 66 KB; no compiler warnings in project code.
* `pio run -e core2 -t buildfs`: **SUCCESS** (LittleFS image 7.9 MB).
* Native tests: **60 cases, 480+ checks, 0 failures** (ASan + UBSan); CMake/ctest path passes.
* Web tests: **15/15 pass** (node --test). Chromium smoke test: no console errors, 14 pages rendered.
* Gateway tests: **9/9 pass**.
* JSON Schema validates all example configs.

### Home Assistant on hardware (2026-12-20)
* ❌→🔧 Log showed `ha connecting to 192.168.1.62:8123` every ~25 s and `low internal heap: free≈51 KB
  largest=5620`. The framework keeps every allocation ≤ 4 KB in internal RAM with no Wi-Fi reserve, so app
  data fragmented the memory TCP needs; and the WebSocket library reports a failed connect/upgrade only by
  silence. Fixed: `heap_caps_malloc_extmem_enable(64)` (app data → PSRAM), memory summary at start-up,
  HA stage logs (WebSocket open / authenticated / ready), failure reason + retry delay, and a one-off REST
  probe that reports the cause (`ha diagnosis: …`).
* ✅ On the device after that fix: internal heap free 115 KB, largest block 110 KB (was 5.6 KB); Wi-Fi joins.
  The probe reported "HTTP and the token work, but the WebSocket did not open".
* ❌→🔧 Root cause: `setReconnectInterval(0x7FFFFFFF)` on the arduinoWebSockets client. The library connects
  only when `millis() - lastFail >= interval` and `begin()` sets `lastFail` to 0, so it never attempted the
  first connection. Same bug in the OBS client. Fixed with a 5 s interval. **Compiled; not yet re-tested.**

## Port A sensors (2026-12-20)
* ✅ compiled + host-tested: Unit ToF4M hand height (filter, OSC stream, WebSocket stream on :81,
  `local:hand`), Unit NFC tags (per-tag/unknown actions through the action queue, HA `tag_scanned` via the
  new `ha_event` action, `local:nfc`), `sensors` config + validation (firmware, browser, JSON schema),
  configurator *Sensors* tab, `web/particles.html` (WebGL2, checked in headless Chromium),
  docs/SENSORS.md, `examples/configs/sensors-example.json`, `examples/home-assistant/nfc_tags.yaml`.
* ✅ hardware (2026-12-20): Unit ToF4M on Port A works after switching on the Grove 5 V supply
  (`setPortPower`); `ToF ready: short mode`, hand stream on :81, `particles.html` reacts to the hand
  (served from the Mac with `?ws=ws://<deck>:81/`). The first page load on macOS did not work; fixed by
  ascending `smoothstep` edges in the shader (reversed edges are undefined in GLSL).
* ⏳ hardware: Unit NFC not connected yet; OSC outputs to Resolume not tried yet.
* Libraries: Pololu VL53L1X 1.3.1 (git), M5Unit-NFC 0.2.0 (git) + M5UnitUnified 0.6.5, M5Utility 0.3.2,
  M5HAL 0.1.4 (registry, exact versions). Port A uses Arduino `Wire` (I2C controller 0).

## Key files
`platformio.ini`, `partitions/pcd_16MB.csv`, `lib/pcd_core/src/pcd/*`, `src/app/App.cpp`, `src/ui/{Gfx,Painter,Ui}.cpp`,
`src/integrations/*.cpp`, `src/net/*.cpp`, `src/web/WebUi.cpp`, `src/ota/Ota.cpp`, `src/storage/*.cpp`,
`web/js/*.js`, `examples/configs/*.json`, `assets/icons/icons.json`, `tools/{build_web,gen_fonts,serve_simulator}.py`,
`tools/gateway/*`, `test/native/*`, `test/web/*`, `schema/pcd-config.schema.json`, `docs/*.md`.

## Known issues / limitations
1. Not run on hardware: orientation, touch accuracy, haptic strength, IMU threshold (0.35 g), LiPo curve,
   SD-card sharing with the display bus, current consumption — all unverified.
2. Companion Satellite uses the legacy key grid (`KEYS_TOTAL`/`KEYS_PER_ROW`), not `LAYOUT_MANIFEST`; PNG/RGB
   bitmap rendering untested against Companion.
3. HA initial sync issues one REST request per tracked entity (fine for dozens, slow for hundreds).
4. Web server handles one request at a time; entity discovery on very large HA installs takes seconds.
5. Only the first enabled OBS connection is used; `obs:*` entities are global.
6. MQTT publishes are QoS 0 ("sent" only).
7. HTTPS backends need an uploaded CA certificate; the configurator itself is HTTP with digest auth.
8. No flash/NVS encryption by default (documented); physical access exposes stored credentials.
9. The simulator's text metrics are close to but not identical with the device (layout geometry is identical and tested).
10. `vacuum.clean_area` requires a recent Home Assistant; older versions should use the script or
    segment methods (documented).

## Remaining tasks
* Hardware bring-up and tuning (TESTING.md checklist, power table in HARDWARE.md).
* Real-system tests: HA, Roborock, Companion HTTP + Satellite, OBS, Resolume/TouchDesigner, MQTT broker.
* 24 h soak test; heap figures.
* Choose a licence; add CI.

## Exact next implementation step
Re-flash the Wi-Fi setup fix and confirm the setup flow on the device (serial log `[wifi]` lines show the
join result and reason). Then walk through docs/TESTING.md "Hardware bring-up checklist" items 1–5
(display, touch, buttons, haptics, power). Then connect the Port A units (docs/SENSORS.md): ToF first
(*Sensors* tab must show `ok`, `local:hand` must follow the hand), then NFC (scan a tag, *Add the last
scanned tag*).
Fix any orientation/touch-mapping issue in `src/hal/Hal.cpp` first, then record measured currents in
docs/HARDWARE.md and update this file.
