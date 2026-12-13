#include "pcd/Power.h"

#include "pcd/Util.h"

namespace pcd {

int BatteryEstimator::percentFromMv(int mv) {
  // Typical single-cell LiPo resting curve (mV, %). Conservative at the low end.
  static const int curve[][2] = {{4180, 100}, {4100, 93}, {4000, 82}, {3920, 72}, {3850, 61}, {3790, 50},
                                 {3750, 41},  {3710, 32}, {3670, 22}, {3630, 14}, {3580, 8},  {3500, 3},
                                 {3400, 1},   {3300, 0}};
  const int n = sizeof(curve) / sizeof(curve[0]);
  if (mv >= curve[0][0]) return 100;
  if (mv <= curve[n - 1][0]) return 0;
  for (int i = 1; i < n; ++i) {
    if (mv >= curve[i][0]) {
      int v0 = curve[i][0], p0 = curve[i][1], v1 = curve[i - 1][0], p1 = curve[i - 1][1];
      return p0 + (mv - v0) * (p1 - p0) / (v1 - v0);
    }
  }
  return 0;
}

int BatteryEstimator::addSample(int millivolts, bool charging, bool usbPresent, uint32_t nowMs) {
  usb_ = usbPresent;
  charging_ = charging;
  if (millivolts < 2500 || millivolts > 4500) {
    // No battery or implausible reading: never invent a percentage.
    valid_ = false;
    pct_ = -1;
    return pct_;
  }
  if (!valid_) {
    mv_ = (float)millivolts;
    valid_ = true;
  } else {
    // Slow EMA (~30 s time constant at 1 Hz) hides load spikes from Wi-Fi bursts.
    float alpha = 0.05f;
    if (elapsedMs(nowMs, lastMs_) > 10000) alpha = 0.5f;
    mv_ += alpha * ((float)millivolts - mv_);
  }
  lastMs_ = nowMs;
  // While charging the terminal voltage reads high; compensate roughly.
  int mv = (int)mv_ - (charging ? 120 : 0);
  int p = percentFromMv(mv);
  // Hysteresis: do not let the displayed value wobble by 1 % back and forth.
  if (pct_ < 0 || p > pct_ + 1 || p < pct_ - 1 || (charging && p > pct_) || (!charging && p < pct_)) pct_ = p;
  if (charging && pct_ >= 100) pct_ = 99;  // full only when charging stops
  return pct_;
}

int BatteryEstimator::runtimeMinutes(int dischargeMa, int capacityMah) const {
  if (!valid_ || charging_ || dischargeMa <= 5 || pct_ < 0) return -1;
  return (int)((long)capacityMah * pct_ / 100 * 60 / dischargeMa);
}

void PowerPolicy::configure(const Settings& s) {
  s_ = s;
  mode_ = s.powerMode;
  brightness_ = s.brightness;
}

void PowerPolicy::activity(uint32_t now) {
  lastActivity_ = now;
  forcedOff_ = false;
}

void PowerPolicy::forceScreenOff(uint32_t now) {
  forcedOff_ = true;
  lastActivity_ = now;
}

PowerDecision PowerPolicy::evaluate(uint32_t now, int batteryPct, bool charging, bool usb) {
  const PowerProfileCfg& p = mode_ == PowerMode::Event ? s_.event : s_.home;
  PowerDecision d;
  uint32_t idle = now - lastActivity_;
  bool keepAwake = s_.stayAwakeOnUsb && usb;
  d.brightness = brightness_;
  d.wifiPowerSave = p.wifiPowerSave && !keepAwake;
  if (forcedOff_) {
    d.screen = ScreenState::Off;
  } else if (!keepAwake && p.offAfterS && idle >= p.offAfterS * 1000UL) {
    d.screen = ScreenState::Off;
  } else if (!keepAwake && p.dimAfterS && idle >= p.dimAfterS * 1000UL) {
    d.screen = ScreenState::Dimmed;
    d.brightness = s_.dimBrightness < brightness_ ? s_.dimBrightness : brightness_;
  }
  if (d.screen == ScreenState::Off) d.brightness = 0;
  d.pollImu = d.screen == ScreenState::Off && p.liftToWake;
  // Deep sleep never happens in event mode or on USB power.
  if (mode_ == PowerMode::Home && !usb && p.sleepAfterMin && idle >= p.sleepAfterMin * 60000UL) d.deepSleep = true;
  if (batteryPct >= 0 && !charging) {
    d.lowBattery = batteryPct <= s_.lowBatteryPct;
    d.criticalBattery = batteryPct <= s_.criticalBatteryPct;
    if (d.criticalBattery && !usb) d.deepSleep = true;  // protect the cell
  }
  last_ = d;
  return d;
}

}  // namespace pcd
