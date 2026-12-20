# Pocket Control Deck

A portable, fully configurable touchscreen controller for the **M5Stack Core2 v1.3 (K010-V13)** that combines
a Stream Deck–style control surface, a Bitfocus Companion remote/Satellite surface, a Home Assistant
dashboard (air quality, Roborock, lights, mixed widgets) and a universal HTTP / OSC / MQTT / TCP / UDP /
OBS event remote — configured entirely from a browser, without recompiling.

> **Status:** firmware, web configurator, simulator and gateway are implemented, compile cleanly and pass
> all host tests. **Nothing has been run on physical hardware yet** — see [PROJECT_STATUS.md](PROJECT_STATUS.md)
> for exactly what is compile-tested vs. hardware-tested, and [docs/TESTING.md](docs/TESTING.md) for the
> bring-up checklist.

| | |
|---|---|
| ![Air quality](docs/img/air-quality.png) | ![Event show page](docs/img/event-show.png) |

## Highlights

- **Data-driven UI** — profiles → pages → widgets → actions, all from a versioned JSON schema
  ([docs/CONFIGURATION_SCHEMA.md](docs/CONFIGURATION_SCHEMA.md)). 17 widget types, 15 action types, dynamic
  labels/icons/colours from live state, capability rules that hide unsupported controls.
- **Honest feedback** — every command is tracked as *pending → sent / acknowledged → confirmed* (the device
  state actually changed) or *unconfirmed / failed*. Sensors never show invented values; offline data is
  marked stale.
- **Event safe** — bounded action queue with time-to-live, no automatic retries, nothing replayed after a
  reconnect, de-duplicated presses, hold-to-activate / confirmation guards, swipe-safe momentary buttons.
- **Home Assistant** over the documented WebSocket API (`auth`, `subscribe_trigger`, `call_service`, `ping`)
  plus REST resync and history; works with any entity domain; Roborock via `vacuum.clean_area` or scripts.
- **Bitfocus Companion** HTTP remote control *and* a native Satellite surface client (TCP 16622).
- **Web configurator** hosted on the deck: drag-and-drop page builder with a live 320×240 preview, entity
  browser, icon upload/conversion, backends, Wi-Fi, secrets, backup/restore, OTA, logs, screenshots.
- **Browser simulator + demo mode** — use the whole thing without any hardware or backend.
- **Battery aware** — HOME mode (aggressive dimming, screen off, lift-to-wake, optional deep sleep) and EVENT
  mode (always on, lowest latency).
- **Security** — credentials only in NVS (never in exports), digest-authenticated API, CSRF header, setup AP
  only until provisioned, TLS validation, optional authenticated allow-list **gateway** for operators.

## Quick start

1. **Try it without hardware:** `python tools/serve_simulator.py` → opens the configurator in simulator mode.
2. **Build & flash:** install PlatformIO, connect the Core2 over USB-C, then
   `pio run -e core2 -t upload` ([docs/INSTALLATION.md](docs/INSTALLATION.md) for macOS/Windows details).
3. **First boot:** the deck starts in demo mode and opens a setup access point `PocketDeck-XXXX` (password
   and QR code on screen). Join it, open `http://192.168.4.1`, set an admin password and your Wi-Fi.
4. **Configure:** open `http://pocketdeck.local`, add your Home Assistant URL + token and Companion host in
   *Backends*, switch demo mode off in *Device*, then edit pages in *Pages*.

## Documentation

| Document | Contents |
|---|---|
| [docs/INSTALLATION.md](docs/INSTALLATION.md) | PlatformIO on macOS/Windows, building, USB flashing, first-time Wi-Fi, OTA, recovery |
| [docs/HARDWARE.md](docs/HARDWARE.md) | Core2 v1.3 specifics, peripherals used, power measurements procedure |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Modules, tasks, data flow, design decisions, security model |
| [docs/CONFIGURATION_SCHEMA.md](docs/CONFIGURATION_SCHEMA.md) | JSON schema v1 reference with examples |
| [docs/HOME_ASSISTANT_SETUP.md](docs/HOME_ASSISTANT_SETUP.md) | Tokens, entities, air quality, Roborock room mapping, lights |
| [docs/COMPANION_SETUP.md](docs/COMPANION_SETUP.md) | Companion HTTP & Satellite, Stream Deck vs Companion, Resolume/TouchDesigner/OBS, gateway |
| [docs/SENSORS.md](docs/SENSORS.md) | Port A units: hand height (Unit ToF4M) → OSC/particle visual for Resolume, NFC tags (Unit NFC) → actions and HA tag triggers |
| [docs/TESTING.md](docs/TESTING.md) | Test suites, hardware bring-up checklist |
| [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) | Common problems and fixes |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Planned work |
| [PROJECT_STATUS.md](PROJECT_STATUS.md) | Current state, test results, known issues, next step |

## Repository layout

```
lib/pcd_core/      portable C++17 core (config, layout, gestures, state, actions, protocols) - host tested
src/               ESP32 firmware (hal, ui, app, net, integrations, storage, web, ota)
web/               configurator + simulator (vanilla JS, served gzipped by the deck)
assets/            icon set (vector DSL) and font source (Inter, OFL)
examples/          configurations and Home Assistant YAML
schema/            JSON Schema of the configuration
test/              native C++ tests and web tests
tools/             asset generators, simulator server, test runners, gateway
partitions/        16 MB partition table (dual OTA + LittleFS + core dump)
```

## Elgato Stream Deck vs. Bitfocus Companion

The deck is **not** compatible with native Elgato Stream Deck plugins (those run inside the Elgato desktop
software). It integrates with **Bitfocus Companion**, which also drives physical Stream Decks: the deck can
trigger Companion buttons over HTTP and/or appear in Companion as an additional control surface.
See [docs/COMPANION_SETUP.md](docs/COMPANION_SETUP.md).

## Licences

Project code: no licence has been chosen yet — add a `LICENSE` file before publishing. Inter font: SIL Open Font License 1.1 (`assets/fonts/Inter-OFL.txt`).
`test/native/satellite-protocol-corpus.json` is from Bitfocus Companion (MIT). Library licences: M5Unified,
M5GFX (MIT), ArduinoJson (MIT), arduinoWebSockets (LGPL-2.1), PubSubClient (MIT).
