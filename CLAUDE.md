# CLAUDE.md — Pocket Control Deck

Firmware + web configurator for the M5Stack Core2 v1.3 (K010-V13). Read `PROJECT_STATUS.md` first,
then `docs/ARCHITECTURE.md`. Do not restart or rewrite working modules.

## Layout
- `lib/pcd_core/` portable C++17 (no Arduino): config model/parser, layout, gestures, state store,
  action queue/tracker, rules, codecs (OSC, Satellite, HA), power, navigator, demo model. Host-tested.
- `src/` ESP32 firmware: `hal/` (M5Unified), `ui/` (Gfx, Painter, Ui), `app/` (App wiring, tasks),
  `net/` (Wi-Fi, HTTP, ActionWorker), `integrations/` (HA, MQTT, Satellite, OBS), `storage/`, `web/`, `ota/`.
- `web/` vanilla-JS configurator + browser simulator (no build step). `tools/build_web.py` gzips it.
- `assets/icons/icons.json` icon DSL -> generated C++/JS. `src/generated/*` are generated files.

## Commands
- Firmware: `pio run -e core2` (flash: `pio run -e core2 -t upload`)
- Native tests: `make -C test/native` (or CMake in `test/native/CMakeLists.txt`)
- Web tests: `node --test "test/web/*.test.mjs"`
- Gateway tests: `python -m unittest discover -s tools/gateway`
- Regenerate assets: `python tools/build_web.py` (runs automatically on every PIO build)
- Fonts (rarely): `python tools/gen_fonts.py` (needs freetype-py, fonttools, brotli)

## Rules
- Keep pure logic in `lib/pcd_core` and add host tests for it.
- Never block the UI task; network I/O belongs to `pcd_net` / `pcd_actions` / `pcd_fetch`.
- Never invent sensor values; never auto-retry actions; never replay queued actions after reconnect.
- Secrets live only in NVS (`SecretStore`); never in config JSON, exports, logs or the repo.
- Keep `web/js/render.js` layout/visuals in sync with `src/ui/Painter.cpp` (layout parity is tested).
- Update `PROJECT_STATUS.md` after each completed phase.
