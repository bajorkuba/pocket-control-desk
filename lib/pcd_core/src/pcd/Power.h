// Power policy (screen dimming/off, sleep, warnings) and battery estimation.
// Pure logic; the firmware applies decisions through the HAL.
#pragma once

#include <cstdint>

#include "pcd/Config.h"

namespace pcd {

class BatteryEstimator {
 public:
  // Feed raw readings (millivolts, charging flag). Returns the smoothed percentage.
  int addSample(int millivolts, bool charging, bool usbPresent, uint32_t nowMs);
  int percent() const { return pct_; }
  int millivolts() const { return (int)(mv_ + 0.5f); }
  bool charging() const { return charging_; }
  bool usb() const { return usb_; }
  bool valid() const { return valid_; }
  // Rough remaining runtime from a discharge current (mA) and capacity (mAh); -1 if unknown.
  int runtimeMinutes(int dischargeMa, int capacityMah) const;
  // Open-circuit LiPo curve (resting voltage -> %).
  static int percentFromMv(int mv);

 private:
  float mv_ = 0;
  int pct_ = -1;
  bool charging_ = false, usb_ = false, valid_ = false;
  uint32_t lastMs_ = 0;
};

enum class ScreenState : uint8_t { On, Dimmed, Off };

struct PowerDecision {
  ScreenState screen = ScreenState::On;
  uint8_t brightness = 70;
  bool deepSleep = false;      // enter deep sleep now (wake by touch)
  bool pollImu = false;        // lift-to-wake polling while the screen is off
  bool wifiPowerSave = false;
  bool lowBattery = false;     // show warning
  bool criticalBattery = false;
};

class PowerPolicy {
 public:
  void configure(const Settings& s);
  void setMode(PowerMode m) { mode_ = m; }
  PowerMode mode() const { return mode_; }
  void activity(uint32_t nowMs);          // touch, button, IMU lift
  void forceScreenOff(uint32_t nowMs);    // explicit "screen off" command
  void setBrightness(uint8_t pct) { brightness_ = pct; }
  uint8_t brightness() const { return brightness_; }
  PowerDecision evaluate(uint32_t nowMs, int batteryPct, bool charging, bool usb);
  ScreenState screen() const { return last_.screen; }
  // A touch arriving while the screen is dimmed or off only wakes it.
  bool shouldSwallowTouch() const { return last_.screen != ScreenState::On; }
  uint32_t idleMs(uint32_t nowMs) const { return nowMs - lastActivity_; }

 private:
  Settings s_;
  PowerMode mode_ = PowerMode::Home;
  uint8_t brightness_ = 70;
  uint32_t lastActivity_ = 0;
  bool forcedOff_ = false;
  PowerDecision last_;
};

}  // namespace pcd
