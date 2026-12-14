# Home Assistant setup

The deck talks directly to Home Assistant on your LAN using the documented
[WebSocket API](https://developers.home-assistant.io/docs/api/websocket/) and
[REST API](https://developers.home-assistant.io/docs/api/rest/). No cloud, add-on or custom integration is
needed. Several decks can be connected at the same time.

| What | API used |
|---|---|
| Authentication | WS `auth` with a long-lived access token |
| Live updates (state **and** attribute changes) | WS `subscribe_trigger` with a `state` trigger for the entities on your pages |
| Initial state & resync after every reconnect | REST `GET /api/states/<entity_id>` (404 ⇒ entity missing ⇒ unsupported controls hidden) |
| Actions | WS `call_service` (shown as *acknowledged* when HA replies; *confirmed* when the entity state changes) |
| Heartbeat | WS `ping`/`pong` every 20 s (configurable), reconnect with exponential backoff |
| History graphs | REST `GET /api/history/period/<start>?filter_entity_id=…&end_time=…&minimal_response&no_attributes`, streamed and bucketed (60 points for 1 h, 96 for 24 h) |
| Entity browser in the configurator | REST `GET /api/states`, streamed and filtered on the deck |

`subscribe_entities` is intentionally **not** used: it is not part of the documented API.

## 1. Create a long-lived access token

1. In Home Assistant open your **profile** (bottom-left) → **Security** tab → *Long-lived access tokens* →
   **Create token**, name it e.g. `Pocket Control Deck – kitchen`.
2. Copy the token (shown once).
3. Configurator → **Backends** → Home Assistant: tick *Enabled*, URL e.g. `http://homeassistant.local:8123`
   (or `http://192.168.1.10:8123`), paste the token into *Long-lived access token* and press **Set**,
   then **Save to device**.
4. The status line shows `connected (HA 2026.x)`; the status bar shows a green **HA** dot.

Tips:
* Use a dedicated HA user (non-admin) for the deck if you want to limit what it can do.
* Repeated failed logins can get the deck's IP banned by HA's `ip_ban_enabled`; the deck therefore **stops
  retrying** after `auth_invalid` until you store a new token.
* HTTPS (e.g. Let's Encrypt/DuckDNS): upload the CA root as PEM (Backends → *Upload CA certificate*), put
  the returned path (e.g. `/certs/isrg-root-x1.pem`) into `ca_file`. Self-signed: upload that certificate.
  `insecure_tls` disables validation — avoid it.
* **Never expose Home Assistant to the internet for the deck.** Use the LAN (or a VPN).

## 2. Configure entities

Use the configurator's **Browse** button next to any *Entity* field: it lists your entities (searchable,
filterable by domain) with their current state. Supported domains include `light`, `switch`, `sensor`,
`binary_sensor`, `climate`, `fan`, `vacuum`, `media_player`, `scene`, `script`, `input_boolean`,
`input_select`, `select`, `button`, `number`, `input_number`, `cover`, `lock` and anything else with a state.

Implicit actions (when a widget has no action configured):

| Widget + domain | Action |
|---|---|
| toggle/button + light, switch, fan, input_boolean, automation, cover, media_player, climate, humidifier, siren | `<domain>.toggle` |
| button + scene / script | `scene.turn_on` / `script.turn_on` |
| button + button / input_button | `<domain>.press` |
| slider + light (attribute `brightness`, 0–255) | `light.turn_on` `brightness` |
| slider + fan / number / input_number / media_player / cover | `set_percentage` / `set_value` / `volume_set` / `set_cover_position` |
| select + select / input_select | `select_option` |
| select + fan (attribute `preset_mode`) / vacuum (attribute `fan_speed`) | `fan.set_preset_mode` / `vacuum.set_fan_speed` |
| stepper + number / input_number / climate | `set_value` / `climate.set_temperature` |

Locks are never toggled implicitly. Any widget can use an explicit *Home Assistant action* instead
(`service`, `target`, `data`), a script (with `variables`) or a scene.

## 3. Air Quality dashboard

The **Air Quality** page (HOME profile) has tiles for PM2.5, PM10, PM1.0, CO₂, VOC, temperature, humidity
and AQI plus a PM2.5 history graph. Replace the placeholder entities (`sensor.air_quality_pm25`, …) with
yours. Each tile shows the value, unit (`unit_of_measurement` unless overridden), a colour-coded quality
band with label, and *waiting / offline / unavailable / stale* tags.

* **Thresholds** (editable per tile): PM2.5 ≤ 9 / 35.4 / 55.4 µg/m³ (US EPA 2024 breakpoints), PM10 ≤ 54 /
  154 / 254, CO₂ ≤ 800 / 1000 / 1400 ppm, VOC ≤ 220 / 660 ppb, temperature and humidity comfort bands.
  Adjust them to your sensor and local guidance.
* **Stale data:** `stale_after_s: 900` flags values whose last report is older than 15 min (uses HA's
  `last_reported` when available, so unchanged-but-alive sensors are not flagged).
* **AQI:** shown only if your integration provides an AQI entity — the deck never computes one.
* **Air purifier** (page *Air Purifier*, all controls hidden if unsupported): power (`fan.toggle`), *Auto*
  and *Sleep* (`fan.set_preset_mode`, visible only if the fan's `preset_modes` contain them), fan speed
  slider (`fan.set_percentage`, needs feature bit 1), current mode, filter life (`sensor.*_filter_life`).
  Preset names are case-sensitive: use the exact names your purifier reports (see Developer tools →
  States).

## 4. Roborock

Uses the official [Roborock integration](https://www.home-assistant.io/integrations/roborock/). Entity ids
depend on your robot's name — replace `vacuum.roborock_s8` and the `*_roborock_s8_*` sensors/selects.

**Roborock page:** status with suction level, battery gauge (`battery_level` attribute), cleaning
progress, Start/Resume (label changes to *Resume* when paused), Pause, Stop, Dock (each visible only if the
vacuum advertises the feature: START 8192, PAUSE 4, STOP 8, RETURN_HOME 16, FAN_SPEED 32), suction picker
(options from `fan_speed_list`), mop mode (`select.*_mop_mode`), error sensor, link to *Rooms*.
*Empty bin* and *Wash mop* call `script.roborock_empty_dustbin` / `script.roborock_wash_mop` and stay
hidden until those scripts exist, because dock commands differ between models.

### Room cleaning (multi-select)

The **Rooms** page has chips (Kitchen, Living room, Office, Bedroom, Hallway, Bathroom); tap to select
several, then *Clean selected rooms*. Nothing about segments is hard-coded — choose one method:

**A. Areas (recommended).** In HA open the vacuum entity → gear icon → **Map vacuum segments to areas**,
map each Roborock room to an HA area and save. Set each chip's *Value* to the HA area id (e.g. `kitchen`,
`living_room` — see Settings → Areas). The default action is:
```json
{ "type": "ha", "service": "vacuum.clean_area", "target": { "entity_id": "vacuum.roborock_s8" },
  "data": { "cleaning_area_id": "${group:rooms}" } }
```
`${group:rooms}` becomes the list of selected area ids. (Roborock does not support a cleaning order.)

**B. Segment ids.** Developer tools → Actions → *Roborock: Get maps* (`roborock.get_maps`) returns the room
names and ids. Put each id into the chip's *Vendor segment ids* and use:
```json
{ "type": "ha", "service": "vacuum.send_command", "target": { "entity_id": "vacuum.roborock_s8" },
  "data": { "command": "app_segment_clean", "params": [ { "segments": "${group:rooms.segments}", "repeat": 1 } ] } }
```
This also allows `repeat` 1–3 passes, which area cleaning does not.

**C. Scripts.** Use `examples/home-assistant/roborock_scripts.yaml` (`script.vacuum_clean_rooms` with a
`rooms` variable) and the action `{ "type": "ha_script", "script": "script.vacuum_clean_rooms",
"variables": { "rooms": "${group:rooms}" } }`.

Vacuum commands can take a while to show up in HA, so Roborock buttons use a 15 s confirmation window.

## 5. Lights

**Lights** page: toggles (long-press a light toggle → detail sheet with brightness, white temperature and
colour presets, each shown only if `supported_color_modes` allows it), a brightness slider, a white
(colour-temperature) slider, colour presets, scene buttons (*Office*, *Living room*, *Evening*) and
*All off* (with confirmation). Groups: use an HA light group (`light.downstairs`). Example scenes:
`examples/home-assistant/scenes_and_helpers.yaml`. All tiles follow the real state, including changes made
in the HA app or at the wall switch.

## 6. Mixed dashboard

The **Dashboard** page mixes an HA light, an air-quality sensor, a Roborock kitchen clean, a TV toggle, a
scene, a music play/pause button (icon and label follow `media_title`), a Companion button and an MQTT
publish — any widget can use any action type.

## 7. MQTT entities (optional)

Entities named `mqtt:<topic>` are subscribed on the configured broker; the payload becomes the state (JSON
payloads also become attributes, so `attribute` can pick a field). MQTT publishes are QoS 0 and therefore
reported as *sent*, never as confirmed — bind the widget to a state topic to get real confirmation.
