# Testing

## Automated suites (no hardware)

Run everything: `tools/run_tests.sh` (macOS/Linux) or `tools\run_tests.ps1` (Windows PowerShell).

| Suite | Command | Covers |
|---|---|---|
| Native C++ (60 cases, ~480 checks, ASan + UBSan) | `make -C test/native` · or `cmake -S test/native -B build/tests && cmake --build build/tests && ctest --test-dir build/tests` | config validation & migration (incl. all `examples/configs`), layout geometry + golden parity file, gestures (tap, long press, swipe cancels press, drag capture), state store (tracking, ordering, offline, missing, attribute trimming), action queue (capacity, TTL, de-dup, flush, blocking pop), action tracker (ack vs confirmed, unconfirmed, failures, timeouts), rules (thresholds, state rules, capability visibility, templates, implicit actions, placeholders, secrets, sliders), Base64/hex/OSC byte layout, **Companion Satellite official conformance corpus** (parse, format, format errors, round trip), key-state parsing, HA messages from the official docs (auth, result, trigger event, call_service, subscribe_trigger), ISO time, history paths, streaming JSON scanner, history buckets, battery curve, power policy (HOME/EVENT, deep sleep rules, critical battery), navigator, demo model |
| Web (15 tests) | `node --test "test/web/*.test.mjs"` | layout parity with C++ golden values, rules parity cases, schema validation of all example configs and invalid documents, embedded default == example file, demo backend never uses the network |
| Gateway (9 tests) | `cd tools/gateway && python -m unittest` | auth, allow-list, replay & stale rejection, rate limit, HTTP/Companion/OSC execution, config validation |
| Generated assets | `python tools/build_web.py --check` | icons, default config and web bundle are up to date |
| Firmware build | `pio run -e core2` | full firmware incl. embedded configurator; `-t buildfs` builds the LittleFS image |
| JSON Schema | `python -c "…jsonschema…"` (see below) | `schema/pcd-config.schema.json` accepts all examples |

```bash
pip install jsonschema
python - <<'EOF'
import json, glob, jsonschema
s = json.load(open("schema/pcd-config.schema.json"))
for f in glob.glob("examples/configs/*.json"):
    jsonschema.validate(json.load(open(f)), s); print("ok", f)
EOF
```

Regenerate the layout golden file after an intentional layout change: `make -C test/native golden`.

### Browser smoke test
`python tools/serve_simulator.py` and click through Pages, Simulator, Device, Backends, Backup. During
development this was automated with Playwright/Chromium (no console errors; all 14 default pages rendered).

## Hardware bring-up checklist (to be performed — not done yet)

Record results in `PROJECT_STATUS.md`.

1. **Boot & display:** splash, then demo pages; orientation landscape with BtnA/B/C below; colours correct
   (no inversion) on both ILI9342C and ILI9342E units; no tearing on page wipes.
2. **Touch:** tiles hit exactly; swipes never trigger the tile they start on; momentary buttons do not fire
   on swipes; touch after page change ignored for 250 ms; first touch on a dark screen only wakes it.
3. **Buttons:** A/C prev/next, B selector, hold B settings, hold A favourite, hold C lock/hold B unlock.
4. **Haptics/sound:** patterns distinguishable; strength 160 comfortable; sound off by default.
5. **Power:** battery %, charging bolt, USB detection; dim/off timers in HOME/EVENT; lift-to-wake threshold
   (0.35 g sum of axis deltas — tune in `App::applyPower`); deep sleep + touch wake; low/critical warnings;
   measure currents (docs/HARDWARE.md table).
6. **Wi-Fi:** setup AP + QR, wizard, two networks with priorities, static IP, reconnection after AP reboot,
   mDNS `pocketdeck.local`.
7. **Home Assistant:** token auth, resync after HA restart, live updates when lights change in the HA app,
   confirmed vs unconfirmed behaviour, entity browser on a large installation, history graph, HTTPS with CA.
8. **Roborock:** start/pause/dock, suction & mop mode selects, room selection with `vacuum.clean_area`,
   hidden unsupported controls.
9. **Companion:** HTTP press/down/up, Satellite registration, KEY-STATE colours/text/PNG, reconnection after
   Companion restart, presses during outage are discarded.
10. **OSC/MQTT/TCP/UDP/OBS:** packets on the wire (Wireshark / `oscdump`), OBS scene feedback.
11. **Web configurator:** digest auth, CSRF header enforcement, save/validate errors, icon upload, OTA upload
    + rollback (flash a build that panics in `setup()` and verify the previous slot boots), screenshot.
12. **Robustness:** unplug Wi-Fi AP during an event page — offline tags, no queued replay; corrupt
    `/config/config.json` → previous config used; 3 crashes → safe mode; 24 h soak with heap monitoring
    (`/api/status` memory figures should stay flat).
