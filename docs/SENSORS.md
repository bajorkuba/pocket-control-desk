# Sensors: hand height (Unit ToF4M) and NFC tags (Unit NFC)

Two optional M5Stack units on **Port A** (the red Grove port of the Core2):

| Unit | Chip | What the deck does with it |
|---|---|---|
| Unit ToF4M (U172) | VL53L1X time-of-flight, up to 4 m | Hand height above the sensor → value 0..1, streamed to Resolume / TouchDesigner (OSC) and to web visuals (WebSocket) |
| Unit NFC (U216) | ST25R3916, 13.56 MHz | Tag on the reader → its action (any deck action), and a `tag_scanned` event in Home Assistant |

Status: **compiled and host-tested; not yet run with the units attached.** Check the serial log
(`[sensors]` lines) and the configurator's *Sensors* tab on first use.

## 1. Wiring

* One unit: plug it into Port A.
* Both units: Port A has one socket, so use a Grove hub (e.g. M5Stack Unit HUB). The units use different
  I2C addresses, so they share the bus.
* Port A is I2C on GPIO 32 (SDA) / 33 (SCL). The deck only touches it, and only switches on its 5 V supply,
  when a unit is enabled.
* Units can be plugged in while the deck runs: a missing unit is re-checked every 5 s.
* The NFC reader's field draws noticeable current while it polls (4× per second). For events, run the deck
  on USB power.

**ToF placement for hand control:** lay the sensor flat on the table facing up and hold your hand above it.
0 cm is the sensor itself, 120 cm is roughly head height when seated. The sensor sees a cone of about 27°,
so at 1.2 m it covers a circle of about 55 cm: keep heads and lamps out of it. The ceiling is ignored (only
readings between `min_cm` and `max_cm` count). Direct sunlight shortens the range.

## 2. Configure

Configurator → **Sensors** tab (or the `sensors` section of the configuration; see
CONFIGURATION_SCHEMA.md and `examples/configs/sensors-example.json`).

### Hand height

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | false | Use the ToF unit |
| `min_cm` / `max_cm` | 0 / 120 | Hand height that maps to 0 and to 1. Up to 125 cm the sensor runs in short-distance mode (best in ambient light) |
| `rate_hz` | 30 | Updates per second (5-50) |
| `smoothing` | 0.35 | 0 = raw, 0.9 = very smooth (adds lag). A median filter removes single spikes in all cases |
| `timeout_ms` | 400 | How long without a reading in range before the hand counts as gone |
| `invert` | false | Top = 0, bottom = 1 |
| `websocket` | true | Stream for web visuals on `ws://<deck>:81/` |
| `outputs` | – | Up to 4 OSC streams (below) |

Each **output** sends the value as an OSC float to a target from *Backends → OSC targets*:
`address` gets a float between `min` and `max`; `when_absent` decides what happens without a hand
(`zero` = send `min`, `hold` = keep the last value, `max` = send `max`); `presence_address` (optional) gets
`1` / `0` when a hand appears / leaves.

The stream is not an action: it is sent continuously and never queued or retried, so a stale value is never
replayed.

On the deck, the entity **`local:hand`** holds the height in cm (`unknown` without a hand, `unavailable`
without the unit), with attributes `value` (0..1) and `present`. Use it in a gauge or sensor widget (the
example config has a *Hand* page).

### NFC tags

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | false | Use the NFC unit |
| `tags` | – | `uid` (hex, e.g. `04:A2:B3:C4:D5:E6:80`), `label`, `action` (any deck action) |
| `unknown_action` | – | Action for tags not in the list (optional) |
| `ha_tag_event` | true | Also send Home Assistant's `tag_scanned` event for every tag |
| `repeat_ms` | 2000 | A tag that stays on the reader fires once; it fires again after it has been away this long |

To add a tag: hold it to the reader (the deck shows `NFC: <UID>`), then *Sensors → Add the last scanned
tag*. The entity **`local:nfc`** holds the last UID with attributes `label`, `known`, `type`.

The deck reads ISO 14443-A tags (NTAG, MIFARE Classic/Ultralight/DESFire, most wristbands and cards); it
uses the UID only and does not read or write the tag's contents.

**Home Assistant:** with `ha_tag_event` on, a tag fires `tag_scanned` with `tag_id` = UID. HA's tag trigger
listens for exactly that event, so automations work:

```yaml
triggers:
  - trigger: tag
    tag_id: 04A2B3C4D5E680
actions:
  - action: light.toggle
    target: { entity_id: light.living_room }
```

More in `examples/home-assistant/nfc_tags.yaml`. Firing events over the WebSocket API needs a token of an
**administrator** user; with a non-admin token use per-tag actions (`ha`, `ha_script`) instead. Because the
deck fires the event directly, the tag may not appear under *Settings → Tags*; the trigger works regardless.

### Tag UID inside the action

Tag actions (per-tag `action` and `unknown_action`) can use these placeholders in any string value; they are
filled in when the tag is read:

| Placeholder | Value |
|---|---|
| `${uid}` | tag UID, upper-case hex without separators (e.g. `04A2B3C4D5E680`) |
| `${nfc_type}` | tag type reported by the reader (e.g. `NTAG213`) |
| `${scan_id}` | unique id of this read (`pcd-<random boot id>-<counter>`), for servers that de-duplicate requests |

### TOP-OUT NFC registration station (case study)

The deck can act as the registration station of a [TOP-OUT NFC](https://github.com/bajorkuba/top-out-nfc)
event: every wristband held to the Unit NFC is sent to the TOP-OUT server, whose registration page
(`/register`) fills in the UID. Ready configuration: `examples/configs/topout-registration.json`.

1. TOP-OUT panel → **Czytniki** → add a reader `REG-M5` with the role **Stacja rejestracyjna**; copy its token.
2. Deck configurator: import the example (or copy its `backends.http` and `sensors.nfc` parts), set the server
   address in *Backends → HTTP* (`topout`, e.g. `http://192.168.50.10:8081`) and store the token as the secret
   **`topout_token`** (*Secrets*). Join the event Wi-Fi; Home Assistant is not needed (`ha_tag_event: false`).
3. The `unknown_action` posts the TOP-OUT device-API scan request:
   ```json
   { "type": "http", "target": "topout", "method": "POST", "url": "/api/v1/scans", "content_type": "application/json",
     "body": { "device_id": "REG-M5", "event_id": null, "round_id": null, "scan_id": "${scan_id}", "uid": "${uid}",
               "firmware_version": "pcd-0.1.0" } }
   ```
   `device_id` must match the reader added in step 1.
4. On the registration page choose the source **Stacja REG-M5**, type the child's nickname, pick the group and
   hold the wristband to the deck.

Notes: the deck shows `NFC: <UID>`; the child's name and "already assigned" messages appear on the registration
page. Actions are never retried — if the Wi-Fi drops, hold the wristband again. Before the event, check that a
wristband gives the same UID on the deck and on a boulder reader (TOP-OUT panel → Diagnostyka → Test odczytu
NFC). Run the deck on USB power (the NFC field draws current while polling).

## 3. Hand-controlled particles in Resolume (case study)

The deck offers two routes; use either or both.

### A. Drive Resolume's own content (simplest)

Resolume listens to OSC. The hand value then moves any parameter: opacity, effect amount, scale, speed, or a
dashboard knob that is linked to several parameters.

1. Resolume: *Preferences → OSC*: enable **OSC input** (default port **7000**). Note the computer's IP.
2. Deck configurator: *Backends → OSC targets*: add `resolume` with that IP and port 7000.
3. Find the parameter's OSC address in Resolume: *Shortcuts → Edit OSC*, then click the parameter; the
   address is shown in the shortcut panel. Examples: `/composition/layers/1/video/opacity`,
   `/composition/dashboard/link1`. Most parameters expect 0..1.
4. *Sensors → Hand value outputs*: target `resolume`, that address, min 0, max 1.

For a particle look inside Resolume, put a particle clip or generator on a layer and map the hand value to its
spread/scale/speed parameters (or to a dashboard link driving several of them).

### B. The deck's particle visual → Resolume

The deck serves a GPU particle visual: a glowing sphere of coloured particles that swirls and, the higher the
hand, the further it disperses. Open **`http://pocketdeck.local/particles.html`** on any computer on the
same network. It connects to the hand stream by itself.

| URL option | Effect |
|---|---|
| `?bg=transparent` | Transparent background (for keying over other content) |
| `?hud=0` | Hide the status line (or press H) |
| `?n=20000` | Number of particles (default 14 000) |
| `?speed=0.5` | Animation speed |
| `?demo=1` | Automatic rise and fall: no sensor needed |
| `?value=0.6` | Fixed value (previews) |
| `?ws=ws://192.168.1.40:81/` | Stream address, when the page is opened from elsewhere |

Without a stream, the mouse height controls it. Keys: H (status line), F (full screen), ↑/↓.

**Getting it into Resolume:** Resolume cannot open web pages, so send the page as a video source over
**NDI**, which Resolume Arena and Avenue accept as a source (*Sources → NDI*):

* **OBS Studio** (free, macOS/Windows) with the **DistroAV** plugin (NDI output): add a *Browser* source with
  the URL above (e.g. 1920 × 1080; with `?bg=transparent` OBS passes the alpha channel), enable the NDI main
  output (*Tools → DistroAV NDI Settings*), then pick the OBS NDI source in Resolume.
* Or NDI Tools' screen capture of a full-screen browser window.

NDI adds a few frames of latency; for the lowest latency run OBS and Resolume on the same computer.

### C. TouchDesigner (heavier visuals)

Add an *OSC In CHOP* on the port of a deck OSC target named e.g. `touchdesigner`; the channel is the output's
address (e.g. `/pcd/hand`). Drive a *Particles GPU* or your own network with it and send the result to Resolume
with *Syphon Spout Out TOP* (same computer) or *NDI Out TOP*.

## 4. Troubleshooting

| Symptom | Check |
|---|---|
| Sensors tab shows `missing` | Cable in Port A (red), not B/C; with a hub, both units on the hub; serial log `[sensors]` lines |
| Hand value jumps | Raise `smoothing` (0.5-0.7); keep other objects out of the sensor's cone; lower `max_cm` |
| Value lags | Lower `smoothing`; raise `rate_hz` |
| Resolume does not react | OSC input enabled and port matches; firewall allows UDP 7000; address copied from *Edit OSC* |
| Particle page says `stream: reconnecting` | Page opened from the deck (or `?ws=` set); `websocket` on; ToF enabled |
| Tag does nothing | Tag listed with the right UID (*Add the last scanned tag*); action valid (*Test* button) |
| No `tag_scanned` in HA | Token is from an administrator; HA connected (status bar); not in demo mode |
