// Hardware abstraction for the M5Stack Core2 v1.3 on top of M5Unified/M5GFX.
//
// M5Unified detects the board at runtime: the ILI9342C/ILI9342E display
// variant, the AXP192 (v1.3) or AXP2101 (v1.1) PMIC, the FT6336U touch panel,
// the BMI270 IMU and the BM8563 RTC. The three capacitive "buttons" below the
// screen are the touch panel rows y >= 240 and are reported as BtnA/B/C.
#pragma once

#include <M5Unified.h>

#include <cstdint>
#include <ctime>

namespace pcd {

struct TouchSample {
  bool pressed = false;
  int16_t x = 0, y = 0;
};

enum class HwButton : uint8_t { A = 0, B = 1, C = 2 };

class Hal {
 public:
  void begin();
  void update();  // poll inputs (call every UI loop)

  M5GFX& display() { return M5.Display; }
  // First touch point inside the 320x240 screen area (button row excluded).
  TouchSample touch() const;
  bool clicked(HwButton b);
  bool held(HwButton b);        // long press threshold reached (fires once)
  bool pressedNow(HwButton b);
  void setHoldThreshold(uint16_t ms);

  // Power / battery (AXP192 or AXP2101 through M5Unified).
  int batteryMv();
  bool charging();
  bool usbPresent();
  int batteryCurrentMa();       // negative = discharging (if supported), 0 = unknown
  int pmicPercent();
  const char* pmicName() const;
  void setPowerLed(bool on);

  void setBrightness(uint8_t pct);  // 0..100
  void displaySleep(bool sleep);
  // 5 V on the Grove ports (Port A). Off by default to save battery; on while
  // a Port A unit is enabled. UI task only (shares the internal I2C bus).
  void setPortPower(bool on);
  bool displayAsleep() const { return asleep_; }

  void vibrate(bool on, uint8_t strength);
  void tone(uint16_t hz, uint16_t ms, uint8_t volumePct);

  // Accelerometer in g. Returns false if the IMU is not available.
  bool accel(float& ax, float& ay, float& az);
  bool imuAvailable() const { return imu_; }

  bool rtcGet(struct tm& out);
  void rtcSet(const struct tm& t);
  bool rtcAvailable() const { return rtc_; }

  // Deep sleep, woken by a touch on the panel (FT6336U INT line).
  [[noreturn]] void deepSleepUntilTouch();
  void restart();

 private:
  bool portPower_ = false;
  m5::Button_Class& btn(HwButton b);
  bool asleep_ = false, imu_ = false, rtc_ = false;
  uint8_t lastBrightness_ = 0xFF;
};

// Non-blocking haptic/audio patterns.
enum class Pattern : uint8_t { Tap, Confirm, Error, Warning, Wake };

class FeedbackPlayer {
 public:
  void attach(Hal* hal) { hal_ = hal; }
  void configure(bool haptics, uint8_t strength, bool sound, uint8_t volume) {
    haptics_ = haptics;
    strength_ = strength;
    sound_ = sound;
    volume_ = volume;
  }
  void play(Pattern p, uint32_t nowMs);
  void tick(uint32_t nowMs);

 private:
  Hal* hal_ = nullptr;
  bool haptics_ = true, sound_ = false;
  uint8_t strength_ = 160, volume_ = 40;
  uint16_t steps_[8] = {};
  uint8_t nSteps_ = 0, step_ = 0;
  uint32_t stepStart_ = 0;
  bool active_ = false;
};

}  // namespace pcd
