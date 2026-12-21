# Installation

## 1. Install the tools

### macOS
1. Install Python 3.10+ (`brew install python`) and Git (`xcode-select --install`).
2. Install PlatformIO Core: `python3 -m pip install --user platformio` (or the *PlatformIO IDE* extension for
   VS Code, which bundles it). Check: `pio --version`.
3. USB driver: the Core2 v1.3 uses a CH9102 USB-UART. Recent macOS versions include a driver; if the port
   does not appear (`ls /dev/cu.*`), install the WCH CH34x/CH910x driver from the M5Stack download page.

### Windows 10/11
1. Install Python 3.10+ from python.org (tick *Add to PATH*) and Git for Windows.
2. `py -m pip install platformio` (or VS Code + *PlatformIO IDE*). Check: `pio --version`.
3. Install the CH9102 (CH343) driver from M5Stack/WCH if no COM port appears in Device Manager.
4. Optional for native tests: Visual Studio Build Tools (C++) and CMake.

### Linux
`pip install platformio`; add yourself to the `dialout` group for serial access.

## 2. Get the code and build

```bash
git clone <your repository url> pocket-control-deck
cd pocket-control-deck
pio run -e core2            # first run downloads the pinned toolchain and libraries (~1 GB)
```

This project keeps its own PlatformIO folder, `~/.platformio-pcd` (set by `core_dir` in `platformio.ini`),
instead of the shared `~/.platformio`. Other ESP32 projects on the same computer (for example ones built from
VS Code's PlatformIO extension) can install a different Arduino-ESP32 there without breaking this build. The
first build downloads the toolchain into that folder once (a few minutes, ~1 GB). To use another folder, set
the environment variable `PLATFORMIO_CORE_DIR`.

All platform packages and libraries are pinned (see `platformio.ini` and docs/ARCHITECTURE.md). The build
also runs `tools/build_web.py`, which regenerates icons, the embedded default configuration and the
gzipped web configurator (Python standard library only).

Downloads: the platform, toolchain and most libraries come from GitHub release URLs or git tags. The sensor
libraries M5Utility, M5HAL and M5UnitUnified come from the PlatformIO registry at exact versions (M5Unit-NFC
declares them as registry dependencies), so the first build also needs `registry.platformio.org`.

## 3. Flash over USB

```bash
pio run -e core2 -t upload                 # firmware (configurator is embedded)
pio device monitor -e core2                # serial log at 115200 baud (Ctrl+C to exit)
```

* If auto-detection picks the wrong port: `pio run -e core2 -t upload --upload-port /dev/cu.wchusbserial*`
  (macOS) or `--upload-port COM5` (Windows).
* If uploads fail (`Unable to verify flash chip connection`), set `upload_speed = 115200` in the `[env:core2]`
  section of `platformio.ini` (default 460800; 921600 proved unreliable with the Core2's CH9102 on macOS).
* Optional: `pio run -e core2 -t uploadfs` writes `data/` (gzipped web UI) to LittleFS. Not required —
  the firmware falls back to its embedded copy — but useful when iterating on the web UI without
  reflashing. **Warning:** `uploadfs` replaces the whole filesystem including `/config` and uploaded icons;
  back up first (configurator → Backup).
* Single-file image for web flashers/esptool: `.pio/build/core2/firmware.factory.bin` at offset `0x0`
  (release downloads: `firmware-<version>-factory.bin`).

> **Warning: the factory image erases the deck's saved settings.** It covers flash from `0x0` to the end of
> the app, including the settings area (NVS, `0x9000`–`0xDFFF`), which it overwrites with blank bytes. Saved
> Wi-Fi networks, the admin password and all tokens/credentials are lost, and the deck starts the setup access
> point again. The configuration and icons on LittleFS are not touched. Use the factory image for a first
> install or recovery only. To update a deck that is already set up, use `pio run -e core2 -t upload` (writes
> each part at its own address and keeps the settings) or the configurator's firmware upload (section 6).

## 4. First start and Wi-Fi setup

1. The deck boots into **demo mode** (purple DEMO badge) with the default HOME / EVENT / CUSTOM profiles.
2. With no saved Wi-Fi it starts the setup access point **`PocketDeck-XXXX`**; the screen shows the random
   WPA2 password, the URL and a QR code (scan it with a phone to join).
3. Open `http://192.168.4.1`. The wizard asks for:
   * an **admin password** (8+ characters; user name `admin`) — protects the configurator,
   * your **Wi-Fi network** (use *Scan*: names are case-sensitive, and only 2.4 GHz networks work),
   * optionally your Home Assistant URL.
4. The deck joins your Wi-Fi. Both the wizard and the deck's screen follow it: *Connecting…*, then either
   **Wi-Fi connected** with the deck's new address and a QR code for it, or the reason it could not join
   (wrong password, network not found / 5 GHz only, unsupported security). On failure the wizard opens
   again so you can correct the name or password; the deck keeps retrying in the meantime.
5. Reconnect your phone or computer to your normal network and open the address shown (or
   **`http://pocketdeck.local`**). Tap the deck's screen to close the setup network, or it closes by itself
   2 minutes after the deck has joined your Wi-Fi.

Add more networks (home + event Wi-Fi, static IPs) later in *Wi-Fi*. The deck picks the strongest known
network and reconnects with exponential backoff. To re-open the setup AP: Settings page → hold *Wi-Fi setup*;
tap the setup screen to close it again (while the deck is online it also closes by itself after 10 minutes).

## 5. Connect your systems

* Home Assistant: docs/HOME_ASSISTANT_SETUP.md
* Companion / OSC / OBS / gateway: docs/COMPANION_SETUP.md
* Then switch off demo mode (Device tab → Demo mode, or the *Demo* toggle on the deck's Settings page).

## 6. Firmware updates (OTA)

* **Web:** configurator → *Firmware* → *Upload firmware* → choose `.pio/build/core2/firmware.bin`. The deck
  reboots into the new slot; if the new image crash-loops it rolls back to the previous one automatically.
  Updates are refused while another update runs; keep the deck on USB power for updates when possible.
* **ArduinoOTA (espota):** enable *ArduinoOTA* in Device settings, set an *OTA password* (Security tab),
  reboot, then
  ```bash
  export PCD_OTA_PASSWORD='your-ota-password'      # Windows PowerShell: $env:PCD_OTA_PASSWORD='...'
  pio run -e core2-ota -t upload
  ```

## 7. Backups

Configurator → *Backup*: export JSON (never contains secrets), import (validated before applying), restore
the previous configuration, microSD backups (`/pocketdeck/config-YYYYMMDD-HHMMSS.json`).

## 8. Factory reset and recovery

* **Factory reset:** configurator → Backup → *Factory reset* (type `RESET`). Erases configuration, icons,
  Wi-Fi networks and all credentials, then reboots into the setup AP.
* **Lost admin password:** hold *Wi-Fi setup* on the deck's Settings page; on the setup AP the
  configurator works without the password so you can set a new one (physical access is required).
* **Bad configuration:** invalid files are never applied; on boot the previous/embedded default is used.
  After three crash-reboots in a row the deck enters **safe mode** (SAFE badge, default config).
* **Firmware recovery:** reflash over USB at any time. If the deck does not enter the bootloader
  automatically, hold the power button 6 s to power off, then connect USB and start the upload; as a last
  resort erase the flash: `pio run -e core2 -t erase` followed by `-t upload` (this also erases NVS and
  LittleFS).
