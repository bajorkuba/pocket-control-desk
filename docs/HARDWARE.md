# Hardware: M5Stack Core2 v1.3 (K010-V13)

> Source note: `docs.m5stack.com` could not be reached from the build environment used for this project.
> The facts below come from the project brief and were cross-checked against the M5Unified 0.3.1 / M5GFX
> 0.3.1 source code, which encodes the Core2 revisions (panel variants, PMIC variants, button zones). Verify
> pin-level details against the official page <https://docs.m5stack.com/en/core/Core2_v1.3> before
> modifying hardware-facing code.

| Item | Core2 v1.3 | How the firmware uses it |
|---|---|---|
| SoC | ESP32-D0WDQ6-V3, dual LX6 @ 240 MHz | UI on core 1, networking on core 0; always 240 MHz while Wi-Fi is in use (a change to 80/160 MHz stops the PLL and drops Wi-Fi) |
| Flash / PSRAM | 16 MB / 8 MB | dual 4 MB OTA slots + 7.9 MB LittleFS; frame canvas, logs, large buffers in PSRAM |
| Display | 2.0" 320×240 IPS, ILI9342C **or ILI9342E** | M5GFX 0.3.1 detects the variant at runtime (`Panel_ILI9342E` support needs ≥ 0.2.27) |
| Touch | FT6336U capacitive, incl. the 3 button marks below the screen | screen area y < 240; rows y ≥ 240 are M5Unified BtnA/B/C |
| PMIC | AXP192 (v1.3). The Core2 **v1.1** uses AXP2101 | M5Unified detects which one is fitted; battery voltage, charging, VBUS, backlight, vibration motor |
| IMU | BMI270 (v1.3; the original Core2 had MPU6886) | lift-to-wake polling while the screen is off |
| RTC | BM8563 | keeps UTC time while offline; written after every NTP sync |
| Audio | I2S speaker amplifier + speaker | optional click/confirm/error tones |
| Haptics | vibration motor on a PMIC output | tap / confirm / error / warning patterns |
| microSD | TF slot on the display SPI bus (CS GPIO4) | optional configuration backups (accessed from the UI task only) |
| Battery | internal 500 mAh LiPo | `power.battery_mah` adapts runtime estimates to a larger compatible cell |
| USB | USB-C, CH9102 USB-UART | flashing at 460800 baud, charging |

### Larger battery (optional)

- **M5Stack Battery Module 13.2 (1500 mAh)** fits under the Core2 and connects through the M-Bus header. According to
  retailer descriptions, on the Core2 it needs **4 longer M3 hex socket screws (not included)** and the Core2's original
  battery removed with its holder cut away. Take the screw lengths from M5Stack's
  [stack screw length guide/calculator](https://docs.m5stack.com/en/guide/basics/stack_screw_length) for the combination
  Core2 + Module13.2 + bottom. Check the product page before modifying anything.
- Switch the deck off first (hold the power button 6 s) and unplug USB. Never screw a bare LiPo cell to M-Bus pins
  and never puncture or bend a LiPo cell; a damaged cell can catch fire.
- Simplest alternative without any modification: run the deck from a **USB-C power bank**.
- After fitting a bigger battery, set *Device → Power → Battery capacity (mAh)* (`power.battery_mah`) in the configurator.
  This changes only the runtime estimate; charging is controlled by the Core2's power chip, not by the firmware.

**Do not confuse** with Core2 v1.0 (MPU6886, AXP192), Core2 v1.1 (AXP2101) or CoreS3 (ESP32-S3, different
camera/IMU/PMIC). The firmware uses only M5Unified's board-independent APIs, so it also runs on v1.0/v1.1,
but it is built and documented for v1.3.

## Charging

The firmware never changes PMIC charge voltage/current; M5Unified's defaults for the Core2 are used.

## Power measurements (to be done on hardware)

No measurements exist yet. Procedure:

1. Disconnect USB, fully charge, insert a USB power meter only for charging tests; for battery-drain tests
   use a known battery capacity and log `GET /api/status` (`battery.millivolts`, `battery.percent`) every
   minute, or read the AXP192 discharge current (shown as runtime estimate on the Settings page).
2. Measure each state for 10 min and record the average current:

| State | Expected (estimate) | Measured |
|---|---|---|
| EVENT mode, screen on 70 %, Wi-Fi no power save, idle | 150–200 mA | _tbd_ |
| HOME mode, screen on 70 %, modem sleep | 120–160 mA | _tbd_ |
| Screen dimmed 12 % | −40…60 mA vs. on | _tbd_ |
| Screen off, Wi-Fi modem sleep, 240 MHz, IMU polling | higher than the old 80 MHz estimate (35–60 mA) | _tbd_ |
| Deep sleep (touch wake) | < 5 mA (board-dependent) | _tbd_ |

With 500 mAh, the estimates suggest ~3 h always-on in EVENT mode. HOME standby is shorter than the former
"a day or more" since 0.1.1 (CPU no longer slowed down); not measured.
Update this table and `PROJECT_STATUS.md` after measuring.
