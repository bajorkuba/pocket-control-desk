# Roadmap

## Next (requires hardware)
1. Hardware bring-up following docs/TESTING.md; fix orientation/touch/haptic/IMU thresholds found there.
2. Power measurements; tune default dim/off timers and the LiPo curve; publish results in HARDWARE.md.
3. Companion Satellite against real Companion 4.x/5.x (colours, text, PNG bitmaps, reconnection).
4. 24 h soak test with heap/PSRAM monitoring; long-running HA/MQTT reconnect tests.

## Planned
* Companion Satellite `LAYOUT_MANIFEST` (API ≥ 1.9) for non-square/mixed controls and native page changes.
* Optional ESP32 flash encryption + NVS encryption build profile with documented recovery procedure.
* HTTPS for the configurator (self-signed certificate generated on the device).
* Climate widget (target temperature + HVAC mode in one tile) and media-player widget with artwork.
* HA `subscribe_entities` support behind a feature flag if it becomes part of the documented API.
* Multiple OBS connections with per-connection entities (`obs:<id>:scene`).
* MQTT QoS 1 publishing (requires replacing PubSubClient) for acknowledged MQTT commands.
* Per-widget icons drawn from HA `icon` attributes (MDI subset).
* On-device profile editing (rename/duplicate) for quick changes without a computer.
* CI workflow (GitHub Actions) running `tools/run_tests.sh` and publishing `firmware.factory.bin`.
* Web flasher page (ESP Web Tools) for one-click installs.

## Ideas
* BLE provisioning as an alternative to the setup AP.
* Encoder/slider hardware via Grove port.
* Localisation of on-device strings (Inter subset already covers Latin Extended-A, e.g. Polish).
