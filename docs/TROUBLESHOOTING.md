# Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `pio run` cannot download packages | Needs access to `github.com` and `objects.githubusercontent.com` (all packages are pinned GitHub releases/tags). Behind a TLS-inspecting proxy set `REQUESTS_CA_BUNDLE`/`SSL_CERT_FILE`; note that the pioarduino platform uses its own Python venv (`~/.platformio/penv`) with its own `certifi` bundle. |
| Build fails with `FRAMEWORK_DIR` missing or a wrong Arduino-ESP32 version | Another ESP32 project changed the shared `~/.platformio`. Since 2026-12-21 this project uses its own `~/.platformio-pcd` (`core_dir` in `platformio.ini`): `git pull`, then `pio run -e core2` (the first build downloads the toolchain again). If it still fails, delete `~/.platformio-pcd` and build again. |
| Upload fails / no serial port | Install the CH9102 driver (Windows/macOS), use a data-capable USB-C cable, lower `upload_speed` (in `[env:core2]`) to 115200, pass `--upload-port`. Close any serial monitor first. |
| Screen stays black after flashing | Check the serial log (`pio device monitor`). An unexpected panel revision needs M5GFX ≥ 0.2.27 (pinned 0.3.1). Hold power 6 s, reconnect USB, reflash. |
| DEMO badge always shown | Demo mode is on: Device tab → Demo mode off (or Settings page → Demo toggle). In demo mode nothing is sent to real systems. |
| SAFE badge | The deck crashed three times in a row and booted the embedded default configuration. Check `/api/logs`, fix the configuration (Backup → restore previous), reboot. |
| Log repeats `ha connecting to …` | The WebSocket did not open. Since the 2026-12-20 firmware the deck then probes `http://<HA>/api/` once and logs `ha diagnosis: …` (also shown in Backends → Home Assistant status): no HTTP connection (wrong IP/port, deck on a guest/other network), HTTP 403 (IP banned after failed logins: remove it from `ip_bans.yaml`, restart HA), HTTP 401 (new token), HTTP 404 (wrong URL). |
| Wi-Fi drops when the screen turns on or off (`BEACON_TIMEOUT`), actions fail with `read Timeout` / `connection refused`, web upload stalls | Firmware 0.1.0 changed the CPU speed with the screen, which stops the clock Wi-Fi uses. Install 0.1.1 or newer. Until then: Device → Power → *Start in mode* → EVENT. |
| Setup AP keeps appearing | No saved network reachable for ~6 attempts. Check SSID/password (2.4 GHz only — the ESP32 has no 5 GHz). |
| Setup screen says *Can't join …* | The reason follows: *wrong password?* (re-enter it; check capital letters), *network not found* (5 GHz-only network, out of range or misspelt name: use *Scan*), *security mode not supported* (WPA3-only or WEP network: enable WPA2/WPA3 mixed mode on the router). Rejoin the setup network and open `http://192.168.4.1` to correct it. |
| `pocketdeck.local` not found | Some Windows/Android setups lack mDNS; use the IP shown on the Settings page (Network tile) or your router. |
| Browser asks for a password repeatedly | The password is wrong: use the **admin password chosen during setup** (not the Wi-Fi password, not the PocketDeck setup network's password). User name: `admin` (any name is accepted since the 2026-12-20 firmware). The serial log shows `login failed … wrong password`. A browser that saved wrong credentials keeps sending them: remove them from its password manager or try a private window. Lost password: on the deck hold Settings → *Wi-Fi setup*, join the setup network, open `http://192.168.4.1` and set a new admin password under Security. |
| `423 locked` | `web.access` is `on_demand`: on the deck long-press the *System* tile on the Settings page (unlocks for 10 min). |
| HA dot red, "access token rejected" | Create a new long-lived token and set it; the deck does not retry a rejected token (avoids HA IP bans). |
| HA "https needs ca_file" | Upload the CA root (Backends → Upload CA certificate) and set `ca_file`, or use `http://` on the LAN. |
| Tile shows "waiting…" forever | Entity id wrong (HA returns 404 ⇒ capability-guarded widgets disappear, others show "waiting"). Use the Browse button. |
| Tile shows "unconfirmed" | HA accepted the action but the entity did not report a new state in time (device offline, wrong target, slow vacuum). Increase `confirm_timeout_ms` for slow devices. |
| "stale" tag on sensors | No report for `stale_after_s`. Sensor offline or battery empty; raise the limit for slow-reporting sensors. |
| Companion button does nothing | Check page/row/column (row/column start at 0), port (default 8000) and that HTTP remote control is enabled in Companion. The toast shows the HTTP status. |
| Satellite surface missing in Companion | TCP 16622 reachable? Satellite enabled for the connection? Status in Firmware tab (`/api/status` → `backends.satellite`). "Device exists elsewhere": two decks with the same id — they are MAC-based, so this indicates a duplicate config on another satellite. |
| OSC has no effect | UDP has no acknowledgement — verify with `oscdump <port>` or Wireshark, check the target port and firewall. |
| Gateway returns 400 "stale" | The deck has no valid time (no NTP at the venue). Provide NTP on the LAN or set `max_skew_s: 0` (request-id replay protection remains). |
| Gateway returns 403 | The command is not in that device's `allow` list. |
| Web UI changes not visible after `uploadfs` | The browser cached the old files: hard reload. Remove `/www` (uploadfs of an empty data dir) to return to the embedded copy. |
| Running out of heap (`/api/status`) | Reduce widgets with large attributes (media players), history graphs, or bitmap Satellite mode (`bitmaps: off`). Report with `/api/logs`. |
