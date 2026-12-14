# Companion, Stream Deck workflows and event control

## Elgato Stream Deck vs. Bitfocus Companion

* **Elgato Stream Deck** is hardware plus Elgato's desktop software; its plugins run inside that software.
  The Pocket Control Deck is **not** a Stream Deck and cannot run Elgato plugins.
* **Bitfocus Companion** is an open-source control server that drives Stream Decks *and* many other
  surfaces, with 600+ device modules (vision mixers, OBS, Resolume, lighting, …). The deck integrates with
  Companion in two independent ways:

| | HTTP remote control | Satellite surface |
|---|---|---|
| Direction | deck → Companion button by page/row/column | Companion renders keys onto the deck |
| Feedback | acknowledgement only (HTTP 200) | colours, text, optional images, pressed state |
| Configuration | per deck button (any page) | Companion assigns pages/buttons to the surface |
| Port | Companion web port (default 8000) | TCP 16622 |

Both were verified against Companion's own source (`stable-5.1` branch): HTTP endpoints from
`docs/user-guide/5_remote-control/http-remote-control.md`, Satellite protocol from
`companion/lib/Service/Satellite/SatelliteApi.ts` (API 1.x) and the official conformance corpus, which the
deck's unit tests run.

## 1. Companion HTTP remote control

Add a connection in configurator → **Backends → Bitfocus Companion** (`id`, host, port 8000). For a button,
choose action *Companion button* and set **page**, **row**, **column** (row/column start at 0, page at 1)
and the mode:

| Mode | Requests (documented API) |
|---|---|
| `press` | `POST /api/location/<page>/<row>/<column>/press` (down + up actions) |
| `press_release` | `…/down` when the finger lands (after the 70 ms swipe guard), `…/up` on release — use a *Momentary* widget |
| `latch` | alternate `…/down` and `…/up` on successive taps |

Companion has no HTTP "toggle"; build toggles with button steps in Companion and use `press`, or use the
Satellite surface to see the real state. If your Companion version has a setting to disable HTTP remote
control, make sure it is enabled (Settings). Requests have a short TTL and are never retried, so a cue fires
at most once.

## 2. Companion Satellite surface

1. Backends → Companion connection → tick **Register as Satellite surface**, set **Surface columns/rows**
   (e.g. 4 × 2), **Button images** (`off` = colours + text, `rgb` = raw images, `png` = compressed images
   when Companion advertises PNG support in `CAPS`) and save.
2. Add a page of kind **Companion Satellite surface** (EVENT profile → *Stream Deck* page in the default
   configuration).
3. In Companion → **Surfaces**, the deck appears as *Pocket Control Deck* (`PCD-<MAC>`); assign a page and
   configure buttons there like for a physical Stream Deck.

Protocol details implemented: `BEGIN` (API version), `CAPS`, `ADD-DEVICE DEVICEID=… PRODUCT_NAME=…
KEYS_TOTAL KEYS_PER_ROW COLORS=hex TEXT=1 TEXT_STYLE=0 BRIGHTNESS=0 [BITMAPS=<px>] [BITMAP_FORMAT=png]`,
`KEY-STATE` (KEY, COLOR, TEXTCOLOR, TEXT base64, BITMAP, PRESSED), `KEYS-CLEAR`, `KEY-PRESS PRESSED=1/0`,
`PING`/`PONG` every 2 s (Companion drops sockets idle for 5 s), reconnect with backoff, automatic resync
(Companion re-sends all keys after `ADD-DEVICE`). Presses made while disconnected are discarded, never
replayed. The deck manages its own brightness (`BRIGHTNESS=0`).

## 3. Sample event page

EVENT profile → **Show** (layout *4+1*): **INTRO**, **LOOP**, **START ACTIVATION**, **WINNER** and a wide
**BLACKOUT**. Each is a Companion `press` on page 1 (row 0 columns 0–3, BLACKOUT row 1 column 0). BLACKOUT
uses `guard: "hold"` (hold 1.5 s with a progress bar); use `guard: "confirm"` for a dialog instead. In
`examples/configs/event-minimal.json` START ACTIVATION is a *sequence* (Companion press, 250 ms delay, OSC to
Resolume) and BLACKOUT goes through the gateway.

## 4. Resolume Avenue / Arena (OSC)

Enable OSC input in Resolume (Preferences → OSC, default port 7000). Add an OSC target in Backends and use
actions such as:

| Purpose | Address | Args |
|---|---|---|
| Trigger clip | `/composition/layers/1/clips/1/connect` | `[1]` |
| Trigger column | `/composition/columns/1/connect` | `[1]` |
| Clear layer | `/composition/layers/1/clear` | `[1]` |
| Master fader (slider 0–1) | `/composition/master` | `[{"t":"f","v":"${value}"}]` |
| Tap tempo | `/composition/tempocontroller/tempotap` | `[1]` |

Check exact addresses in Resolume's OSC shortcut editor for your version. OSC is UDP: the deck reports
*sent* (no acknowledgement exists).

## 5. TouchDesigner (OSC)

Add an *OSC In CHOP/DAT* on a port (e.g. 10000) and an OSC target on the deck. Addresses are yours to
define (`/pcd/cue 1`, `/pcd/intensity <float>` …). For hold-to-flash use a *Momentary* widget with `action`
`/pcd/flash [1]` and `release_action` `/pcd/flash [0]`.

## 6. OBS (obs-websocket 5)

OBS 28+ includes obs-websocket 5 (Tools → WebSocket Server Settings, default port 4455, enable
authentication). Add the OBS connection in Backends and store its password (write-only). Actions:
`{"type":"obs","connection":"obs","request":"SetCurrentProgramScene","data":{"sceneName":"Intro"}}`,
`ToggleRecord`, `ToggleStream`, … (any obs-websocket request). Entities for feedback: `obs:scene` (current
program scene), `obs:record`, `obs:stream` (on/off). Buttons with `entity: "obs:scene"` and `value: "Intro"`
light up when that scene is live. Only the first enabled OBS connection is used. Alternatively control OBS
through Companion's OBS module.

## 7. Generic HTTP, TCP, UDP, MQTT

* **HTTP:** `{"type":"http","target":"bridge","method":"POST","url":"/cues/house","body":{"level":40}}`;
  2xx ⇒ acknowledged. Headers can reference secrets: `"Authorization":"Bearer ${secret:bridge_token}"`.
* **TCP/UDP:** `{"type":"tcp","host":"10.0.0.90","port":4352,"payload":"%1POWR 1\r"}` (`encoding: "hex"`
  for binary). Reported as *sent* (transport delivery only).
* **MQTT:** `{"type":"mqtt","topic":"stage/haze","payload":"on"}` (QoS 0).

## 8. Operator gateway (allow-list)

When operators should only be able to trigger selected cues, do **not** give their decks direct access to
Companion/HA. Run `tools/gateway/pcd_gateway.py` on a trusted machine:

```bash
python tools/gateway/pcd_gateway.py --new-token        # once per deck: prints token + sha256
cp tools/gateway/gateway.example.json gateway.json      # edit devices/commands, add TLS cert
HA_TOKEN=... python tools/gateway/pcd_gateway.py --config gateway.json
```

* Store the token on the deck: Backends → gateway → *Device token* (secret `gateway_token:<id>`); put only
  its **sha256** into `gateway.json` with the list of allowed commands for that deck.
* Deck action: `{"type":"gateway","target":"ops","command":"blackout"}` →
  `POST /v1/commands/blackout` with bearer token, device name, timestamp and unique request id.
* The gateway checks token, per-device allow-list, timestamp skew (30 s; set `max_skew_s: 0` if the venue
  has no NTP), duplicate request ids, rate limit, writes a JSON audit line, and executes the command with
  credentials only it knows (`ha` commands read the HA token from an environment variable).
* Serve it with TLS (`listen.tls_cert/tls_key`) and give the deck the CA (`ca_file`).
