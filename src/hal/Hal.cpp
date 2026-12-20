#include "hal/Hal.h"

#include <esp_sleep.h>

#include "core/Log.h"

namespace pcd {

void Hal::begin() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  cfg.clear_display = true;
  cfg.internal_imu = true;
  cfg.internal_rtc = true;
  cfg.internal_spk = true;
  cfg.internal_mic = false;   // the deck does not use the microphone
  cfg.output_power = false;   // Grove 5 V off unless a Port A unit is enabled (setPortPower)
  cfg.led_brightness = 0;
  M5.begin(cfg);
  // The ILI9342 panel is natively landscape (320x240, touch buttons below the
  // screen); M5GFX configures that orientation. Only correct an unexpected portrait.
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(1);
  M5.Display.setBrightness(0);
  imu_ = M5.Imu.isEnabled();
  rtc_ = M5.Rtc.isEnabled();
  M5.Speaker.setVolume(80);
  setHoldThreshold(700);
  PCD_LOGI("hal", "board=%d pmic=%s display=%dx%d imu=%d rtc=%d", (int)M5.getBoard(), pmicName(),
           (int)M5.Display.width(), (int)M5.Display.height(), imu_, rtc_);
}

void Hal::update() { M5.update(); }

TouchSample Hal::touch() const {
  TouchSample t;
  size_t n = M5.Touch.getCount();
  for (size_t i = 0; i < n; ++i) {
    const auto& d = M5.Touch.getDetail(i);
    if (d.y >= 0 && d.y < 240 && d.x >= 0 && d.x < 320 && d.isPressed()) {
      t.pressed = true;
      t.x = (int16_t)d.x;
      t.y = (int16_t)d.y;
      break;
    }
  }
  return t;
}

m5::Button_Class& Hal::btn(HwButton b) {
  switch (b) {
    case HwButton::A: return M5.BtnA;
    case HwButton::B: return M5.BtnB;
    default: return M5.BtnC;
  }
}

bool Hal::clicked(HwButton b) { return btn(b).wasClicked(); }
bool Hal::held(HwButton b) { return btn(b).wasHold(); }
bool Hal::pressedNow(HwButton b) { return btn(b).isPressed(); }

void Hal::setHoldThreshold(uint16_t ms) {
  M5.BtnA.setHoldThresh(ms);
  M5.BtnB.setHoldThresh(ms);
  M5.BtnC.setHoldThresh(ms);
}

int Hal::batteryMv() { return M5.Power.getBatteryVoltage(); }
bool Hal::charging() { return M5.Power.isCharging(); }
bool Hal::usbPresent() { return M5.Power.getVBUSVoltage() > 4000; }
int Hal::batteryCurrentMa() { return M5.Power.getBatteryCurrent(); }
int Hal::pmicPercent() { return M5.Power.getBatteryLevel(); }

const char* Hal::pmicName() const {
  switch (M5.Power.getType()) {
    case m5::Power_Class::pmic_axp192: return "AXP192";
    case m5::Power_Class::pmic_axp2101: return "AXP2101";
    default: return "unknown";
  }
}

void Hal::setPowerLed(bool on) { M5.Power.setLed(on ? 64 : 0); }

void Hal::setBrightness(uint8_t pct) {
  if (pct > 100) pct = 100;
  uint8_t v = (uint8_t)((uint16_t)pct * 255 / 100);
  if (v == lastBrightness_) return;
  lastBrightness_ = v;
  M5.Display.setBrightness(v);
}

void Hal::setPortPower(bool on) {
  if (on == portPower_) return;
  portPower_ = on;
  M5.Power.setExtOutput(on);
  PCD_LOGI("hal", "Port A 5 V %s", on ? "on" : "off");
}

void Hal::displaySleep(bool sleep) {
  if (sleep == asleep_) return;
  asleep_ = sleep;
  if (sleep) {
    M5.Display.setBrightness(0);
    M5.Display.sleep();
  } else {
    M5.Display.wakeup();
    lastBrightness_ = 0xFF;
  }
}

void Hal::vibrate(bool on, uint8_t strength) { M5.Power.setVibration(on ? strength : 0); }

void Hal::tone(uint16_t hz, uint16_t ms, uint8_t volumePct) {
  M5.Speaker.setVolume((uint8_t)((uint16_t)volumePct * 255 / 100));
  M5.Speaker.tone(hz, ms);
}

bool Hal::accel(float& ax, float& ay, float& az) {
  if (!imu_) return false;
  M5.Imu.update();
  return M5.Imu.getAccel(&ax, &ay, &az);
}

bool Hal::rtcGet(struct tm& out) {
  if (!rtc_) return false;
  m5::rtc_datetime_t dt;
  if (!M5.Rtc.getDateTime(&dt)) return false;
  out = dt.get_tm();
  return out.tm_year >= 124;  // ignore an unset RTC (year < 2024)
}

void Hal::rtcSet(const struct tm& t) {
  if (rtc_) M5.Rtc.setDateTime(&t);
}

void Hal::deepSleepUntilTouch() {
  PCD_LOGI("hal", "entering deep sleep (touch to wake)");
  M5.Display.setBrightness(0);
  M5.Display.sleep();
  M5.Power.setVibration(0);
  M5.Power.deepSleep(0, true);
  for (;;) {
  }
}

void Hal::restart() { ESP.restart(); }

// --------------------------------------------------------------------------
void FeedbackPlayer::play(Pattern p, uint32_t now) {
  if (!hal_) return;
  // steps alternate on/off durations in ms
  static const uint16_t tap[] = {28};
  static const uint16_t confirm[] = {35, 70, 35};
  static const uint16_t error[] = {320};
  static const uint16_t warning[] = {70, 90, 70, 90, 70};
  static const uint16_t wake[] = {18};
  const uint16_t* seq = tap;
  uint8_t n = 1;
  uint16_t hz = 2400;
  switch (p) {
    case Pattern::Tap: seq = tap; n = 1; hz = 2600; break;
    case Pattern::Confirm: seq = confirm; n = 3; hz = 3200; break;
    case Pattern::Error: seq = error; n = 1; hz = 600; break;
    case Pattern::Warning: seq = warning; n = 5; hz = 1200; break;
    case Pattern::Wake: seq = wake; n = 1; hz = 0; break;
  }
  if (sound_ && hz && volume_) hal_->tone(hz, p == Pattern::Error ? 180 : 40, volume_);
  if (!haptics_ || !strength_) return;
  for (uint8_t i = 0; i < n && i < 8; ++i) steps_[i] = seq[i];
  nSteps_ = n;
  step_ = 0;
  stepStart_ = now;
  active_ = true;
  hal_->vibrate(true, strength_);
}

void FeedbackPlayer::tick(uint32_t now) {
  if (!active_ || !hal_) return;
  if (now - stepStart_ < steps_[step_]) return;
  ++step_;
  stepStart_ = now;
  if (step_ >= nSteps_) {
    active_ = false;
    hal_->vibrate(false, 0);
    return;
  }
  hal_->vibrate(step_ % 2 == 0, strength_);  // even steps vibrate, odd steps pause
}

}  // namespace pcd
