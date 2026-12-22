# Configuration schema (version 1)

The whole deck is described by one JSON document (`/config/config.json` on the device). The web
configurator edits it without exposing JSON; this reference is for power users, version control and CI.

* Machine-readable schema: [`schema/pcd-config.schema.json`](../schema/pcd-config.schema.json) (JSON Schema 2020-12).
* Authoritative validation: the firmware (`lib/pcd_core/src/pcd/ConfigParser.cpp`), mirrored in
  `web/js/schema.js`. Invalid documents are rejected with JSON paths, e.g.
  `profiles[0].pages[2].widgets[1].action.service: must look like 'domain.service'`.
* Secrets are **never** part of the document; reference them as `${secret:name}`.
* Unknown top-level keys produce warnings (forward compatibility); a document from newer firmware
  (`schema` > 1) is refused. Older/unversioned documents are migrated by `migrateConfig()`.
* Limits: 8 profiles, 16 pages per profile, 24 widgets per page, grids up to 6×6, 16 sequence steps,
  sequences nested at most twice, labels 48 bytes, action JSON 2 KB.

## Top level

```jsonc
{
  "schema": 1,
  "meta": { "name": "…", "description": "…" },              // free form, ignored by the device
  "device":     { "name": "Pocket Control Deck", "hostname": "pocketdeck", "timezone": "CET-1CEST,M3.5.0,M10.5.0/3", "ntp": ["pool.ntp.org"] },
  "display":    { "brightness": 70, "dim_brightness": 12, "accent": "#3D8BFF", "show_page_dots": true, "transitions": true },
  "power":      { "mode": "home", "home": {…}, "event": {…}, "low_battery_pct": 15, "critical_battery_pct": 5, "stay_awake_on_usb": false, "battery_mah": 500 },
  "feedback":   { "haptics": true, "haptic_strength": 160, "sound": false, "volume": 35, "connection_alerts": true },
  "navigation": { "swipe": true, "remember_last_page": true, "favourite": { "profile": "home", "page": "lights" },
                  "long_press_ms": 550, "press_delay_ms": 70, "nav_lockout_ms": 250, "lock_on_sleep": false },
  "network":    { "http_timeout_ms": 3000, "connect_timeout_ms": 2500, "mdns": true },
  "web":        { "access": "always" },                     // or "on_demand" (unlock on the device)
  "ota":        { "arduino_ota": false },
  "demo":       { "enabled": true, "simulate_failures": true, "simulate_battery": false },
  "backends":   { … },
  "active_profile": "home",
  "profiles":   [ … ]
}
```

`timezone` is a POSIX TZ string (the configurator offers common zones). Power profile
(`power.home` / `power.event`): `dim_after_s`, `off_after_s` (0 = never), `sleep_after_min` (0 = never,
HOME only, never on USB), `lift_to_wake`, `wifi_power_save`. Defaults: HOME 20 s / 45 s, EVENT 120 s / never.

## Backends

```jsonc
"backends": {
  "home_assistant": { "enabled": true, "url": "http://homeassistant.local:8123", "ca_file": "", "insecure_tls": false, "ping_interval_s": 20 },
  "companion": [ { "id": "main", "host": "192.168.1.50", "port": 8000,
                   "satellite": { "enabled": false, "port": 16622, "columns": 4, "rows": 2, "bitmaps": "off", "bitmap_size": 72 } } ],
  "osc":     [ { "id": "resolume", "host": "192.168.1.60", "port": 7000 } ],
  "http":    [ { "id": "bridge", "base_url": "http://192.168.1.70:8080", "headers": { "Authorization": "Bearer ${secret:bridge_token}" } } ],
  "mqtt":    { "enabled": false, "host": "192.168.1.10", "port": 1883, "tls": false, "client_id": "", "base_topic": "pocketdeck" },
  "obs":     [ { "id": "obs", "host": "192.168.1.80", "port": 4455, "enabled": false } ],
  "gateway": [ { "id": "ops", "url": "https://10.0.10.2:8443", "ca_file": "/certs/gateway.pem" } ]
}
```
Credentials (stored separately via the configurator / `PUT /api/secrets`): `ha_token`, `mqtt_user`,
`mqtt_password`, `obs_password:<id>`, `gateway_token:<id>`, `admin_password`, `ota_password` and any custom
name used as `${secret:name}`.

## Sensors

Optional Port A units; full description in [SENSORS.md](SENSORS.md).

```json
"sensors": {
  "tof": { "enabled": true, "min_cm": 5, "max_cm": 120, "rate_hz": 30, "smoothing": 0.35, "timeout_ms": 400,
           "invert": false, "websocket": true,
           "outputs": [ { "osc": "resolume", "address": "/composition/layers/1/video/opacity",
                          "min": 0, "max": 1, "when_absent": "zero", "presence_address": "/pcd/hand/present" } ] },
  "nfc": { "enabled": true, "ha_tag_event": true, "repeat_ms": 2000,
           "tags": [ { "uid": "04A2B3C4D5E680", "label": "Intro card", "action": { "type": "osc", "…": "…" } } ],
           "unknown_action": { "type": "ha_event", "event": "pcd_unknown_tag" } }
}
```

Limits: `min_cm` ≥ 0, `max_cm` ≤ 400, at least 5 cm apart; `rate_hz` 5–50; `smoothing` 0–0.95; `timeout_ms`
50–5000; up to 4 outputs, each referencing an OSC target id; `when_absent` `zero` | `hold` | `max`; up to 64 tags
with unique UIDs of 4, 7 or 10 bytes in hex (separators `:`, `-` and spaces are ignored); `repeat_ms` 300–60000.

## Profiles and pages

```jsonc
{ "id": "home", "name": "HOME", "accent": "#3D8BFF",
  "pages": [
    { "id": "air", "title": "Air Quality", "icon": "air", "layout": "sensor", "hidden": false, "widgets": [ … ] },
    { "id": "deck", "title": "Stream Deck", "kind": "satellite", "connection": "main" },
    { "id": "settings", "title": "Settings", "kind": "settings" } ] }
```

| Page field | Meaning |
|---|---|
| `kind` | `grid` (default), `settings` (built-in device settings page), `satellite` (Companion surface; grid from the connection) |
| `layout` | preset: `1x1`, `2x2`, `3x2` (3 columns × 2 rows), `2x3`, `4+1` (2×3: four small + one wide), `sensor` (4×3), `mixed` (4×3), `sliders` (4×1), `4x3`, `3x3`, `4x2`, `2x1` |
| `columns`, `rows` | explicit grid (1–6) overriding the preset |
| `hidden` | skipped by swipes and A/C, still reachable via the selector or `nav` actions |

## Widgets

Common fields: `id`, `type`, `x`, `y`, `w`, `h` (grid cells), `label`, `sublabel`, `icon` (built-in name or
`u:<uploaded>`), `color` (active colour), `entity`, `attribute`, `unit`, `decimals`, `min`, `max`, `step`,
`value`, `thresholds`, `states`, `visible_if`, `hide_when_unsupported`, `action`, `long_action`,
`release_action`, `guard` (`none` | `confirm` | `hold`), `confirm_text`, `stale_after_s`,
`confirm_timeout_ms`, `expect_state_change`.

| `type` | Purpose | Notes |
|---|---|---|
| `button` | action button | `value` + entity ⇒ active when the state (or `attribute`) equals it |
| `toggle` | on/off entity | implicit `<domain>.toggle`; long press on lights/fans opens a detail sheet |
| `momentary` | press/hold/release | `action` on press, `release_action` on release; Companion `press_release` ⇒ down/up |
| `status`, `text` | state display | `states[].text`/`color` map states to wording and colours |
| `sensor` | numeric value | `thresholds` colour bands with labels; stale/offline/unavailable tags |
| `gauge`, `progress` | numeric with `min`/`max` | `thresholds` colour the arc/bar |
| `slider` | value setter | horizontal or vertical (taller than wide); sends `${value}` on release |
| `graph` | history | `period`: `1h` (60 points) or `24h` (96 points) |
| `select` | option picker | `options` (label/value/action) or entity options (`options`, `preset_modes`, `<attribute>_list`) |
| `nav` | navigation | usually with a `nav` action |
| `clock`, `battery` | device widgets | battery reads `local:battery` |
| `stepper` | − / + | `step`, clamped to `min`/`max` |
| `chip` | multi-select chip | `group`, `value`, optional `segments`; used as `${group:<name>}` |
| `spacer` | empty cell | |

### Entities
`light.office` (Home Assistant), `mqtt:<topic>`, `obs:scene|record|stream`, and device entities
`local:battery`, `local:wifi`, `local:brightness`, `local:power_mode`, `local:haptics`, `local:sound`,
`local:demo`, `local:system`, and with Port A units `local:hand` (height in cm; attributes `value` 0..1,
`present`) and `local:nfc` (last tag UID; attributes `label`, `known`, `type`).

### Thresholds and dynamic rules
```jsonc
"thresholds": [ { "max": 9, "color": "#2ECC71", "label": "Good" }, { "max": 35.4, "color": "#F5C451", "label": "Moderate" },
                { "color": "#FF4D4F", "label": "Unhealthy" } ],          // last band without max = everything above
"states": [ { "state": "playing", "icon": "pause", "label": "{attr:media_title}" },
            { "state": "paused|idle", "icon": "play" },
            { "above": 1000, "color": "#FF4D4F", "text": "Ventilate" } ]
```
Label templates: `{state}`, `{value}`, `{unit}`, `{name}` (friendly name), `{attr:<key>}`.

### Capability rules (`visible_if`)
All conditions must pass, otherwise the widget is hidden (`hide_when_unsupported: false` ⇒ greyed out):
```jsonc
[ { "exists": "select.roborock_s8_mop_mode" },                                   // HA returned 404 ⇒ hidden
  { "feature": { "entity": "vacuum.roborock_s8", "bit": 8192 } },                // supported_features bit
  { "attr_contains": { "entity": "fan.air_purifier", "attr": "preset_modes", "value": "Auto" } },
  { "state_is": { "entity": "media_player.tv", "state": "on" } },
  { "state_not": { "entity": "vacuum.x", "state": "unavailable" } } ]
```
Entities not yet synchronised count as visible so the layout does not jump while connecting.

## Actions

| `type` | Fields |
|---|---|
| `ha` | `service` (`domain.service`), `target` (`entity_id`, `area_id`, …), `data` |
| `ha_script` | `script` (`script.x`), `variables` (passed to `script.turn_on`) |
| `ha_scene` | `scene` (`scene.x`) |
| `ha_event` | `event` (event type, e.g. `tag_scanned`), `data` (object). Needs an administrator token |
| `companion` | `connection`, `page` (≥1), `row`, `column` (≥0), `mode`: `press` \| `press_release` \| `latch` |
| `http` | `method`, `url` (absolute, or relative to `target`'s `base_url`), `target`, `headers`, `body` (string or JSON), `content_type` |
| `osc` | `target`, `address` (`/…`), `args`: numbers (int/float), strings, booleans or `{"t":"i|f|s|T|F|N","v":…}` |
| `mqtt` | `topic` (no wildcards), `payload`, `retain`, `qos` (0/1) |
| `tcp`, `udp` | `host`, `port`, `payload`, `encoding`: `text` \| `hex` |
| `obs` | `connection`, `request` (obs-websocket request type), `data` |
| `gateway` | `target`, `command` |
| `nav` | `to`: `next`, `prev`, `home`, `settings`, `favourite`, `back`, `page:<id>`, `profile:<id>` |
| `local` | `command`: `lock`, `unlock`, `brightness_up`, `brightness_down`, `set_brightness` (`value`), `screen_off`, `toggle_power_mode`, `set_power_mode` (`mode`), `toggle_haptics`, `toggle_sound`, `toggle_demo`, `start_setup_ap`, `reboot`, `web_unlock`, `clear_group` (`group`), `identify` |
| `sequence` | `steps` (1–16 actions; may contain `delay` `{ "type": "delay", "ms": 1–10000 }`), `stop_on_error` (default true) |

Placeholders inside string values (resolved when the action runs):
`"${value}"` slider/stepper value (stays a number), `"${option}"` chosen option, `"${group:rooms}"` selected
chip values (array), `"${group:rooms.segments}"` concatenated chip segment ids, `${secret:name}` (resolved
only by the network worker on the device). In NFC tag actions also `${uid}`, `${nfc_type}` and `${scan_id}`
(see SENSORS.md).

## Example: a complete widget
```json
{ "id": "clean", "type": "button", "x": 0, "y": 2, "w": 3, "label": "Clean selected rooms", "icon": "broom",
  "color": "#2ECC71", "entity": "vacuum.roborock_s8", "value": "cleaning", "confirm_timeout_ms": 20000,
  "action": { "type": "ha", "service": "vacuum.clean_area", "target": { "entity_id": "vacuum.roborock_s8" },
              "data": { "cleaning_area_id": "${group:rooms}" } } }
```

## Profile export format
`{ "pcd_profile": 1, "profile": { …profile… } }` (Pages tab → Export / Import).
