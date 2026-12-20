#include "hal/Sensors.h"

#include <M5UnitUnified.h>
#include <M5UnitUnifiedNFC.h>
#include <VL53L1X.h>
#include <WebSocketsServer.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include <esp_task_wdt.h>

#include "core/Log.h"
#include "pcd/Codec.h"

namespace pcd {

namespace {
constexpr uint8_t kTofAddr = 0x29;
constexpr uint16_t kWsPort = 81;
constexpr uint32_t kProbeEveryMs = 5000;   // re-check a missing unit (hot-plug)
constexpr uint32_t kNfcPollMs = 250;
constexpr uint32_t kReportMs = 100;        // entity updates to the UI: 10 Hz
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

struct SensorHub::Impl {
  VL53L1X tof;
  m5::unit::UnitUnified units;
  m5::unit::UnitNFC nfcUnit;
  m5::nfc::NFCLayerA nfcA{nfcUnit};
  bool unitsBegun = false;
  WiFiUDP udp;
  bool udpOpen = false;
  WebSocketsServer ws{kWsPort};
};

SensorHub::SensorHub() = default;
SensorHub::~SensorHub() = default;

void SensorHub::begin(int sda, int scl, HandFn onHand, TagFn onTag, WifiUpFn wifiUp) {
  sda_ = sda;
  scl_ = scl;
  onHand_ = std::move(onHand);
  onTag_ = std::move(onTag);
  wifiUp_ = std::move(wifiUp);
}

const char* SensorHub::tofStatus() const {
  switch (tofState_.load()) {
    case Unit::Ok: return "ok";
    case Unit::Missing: return "missing";
    default: return "off";
  }
}

const char* SensorHub::nfcStatus() const {
  switch (nfcState_.load()) {
    case Unit::Ok: return "ok";
    case Unit::Missing: return "missing";
    default: return "off";
  }
}

void SensorHub::configure(const Config& cfg) {
  std::vector<Target> targets;
  for (const auto& o : cfg.sensors.tof.outputs) {
    const HostTarget* h = cfg.findOsc(o.osc);
    if (!h || !h->enabled) continue;
    Target t;
    t.out = o;
    t.host = h->host;
    t.port = h->port;
    targets.push_back(t);
  }
  bool want = cfg.sensors.tof.enabled || cfg.sensors.nfc.enabled;
  {
    Lock l(mu_);
    pendingTof_ = cfg.sensors.tof;
    pendingNfc_ = cfg.sensors.nfc;
    pendingTargets_ = std::move(targets);
    pendingNew_ = true;
  }
  if (want && !started_ && sda_ >= 0) {
    started_ = true;
    if (!impl_) impl_.reset(new Impl());
    xTaskCreatePinnedToCore(taskEntry, "pcd_sensors", 8192, this, 2, nullptr, 0);
  }
}

void SensorHub::taskEntry(void* arg) { static_cast<SensorHub*>(arg)->run(); }

bool SensorHub::probe(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void SensorHub::applyPending(uint32_t now) {
  Lock l(mu_);
  if (!pendingNew_) return;
  pendingNew_ = false;
  bool tofChanged = pendingTof_.enabled != tof_.enabled || pendingTof_.maxCm != tof_.maxCm ||
                    pendingTof_.rateHz != tof_.rateHz;
  tof_ = pendingTof_;
  nfc_ = pendingNfc_;
  targets_ = pendingTargets_;
  filter_.configure(tof_);
  debounce_.setRepeatMs(nfc_.repeatMs);
  lastSent_ = -1;
  if (tofChanged) {
    tofState_ = tof_.enabled ? Unit::Missing : Unit::Off;  // (re)initialised by pollTof
    nextTofProbe_ = now;
  }
  if (!nfc_.enabled) nfcState_ = Unit::Off;
  else if (nfcState_ == Unit::Off) {
    nfcState_ = Unit::Missing;
    nextNfcProbe_ = now;
  }
}

void SensorHub::run() {
  esp_task_wdt_add(nullptr);
  vTaskDelay(pdMS_TO_TICKS(100));  // the units boot after Port A power comes on
  if (!busUp_) {
    busUp_ = Wire.begin(sda_, scl_, 400000);
    PCD_LOGI("sensors", "Port A I2C on SDA %d / SCL %d: %s", sda_, scl_, busUp_ ? "ok" : "FAILED");
  }
  for (;;) {
    esp_task_wdt_reset();
    uint32_t now = millis();
    applyPending(now);
    if (busUp_) {
      if (tof_.enabled) pollTof(now);
      if (nfc_.enabled) pollNfc(now);
    }
    stream(now);
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void SensorHub::pollTof(uint32_t now) {
  VL53L1X& s = impl_->tof;
  if (tofState_ != Unit::Ok) {
    if ((int32_t)(now - nextTofProbe_) < 0) return;
    nextTofProbe_ = now + kProbeEveryMs;
    if (!probe(kTofAddr)) {
      if (tofState_ != Unit::Missing) PCD_LOGW("sensors", "ToF unit not found at 0x29 on Port A");
      tofState_ = Unit::Missing;
      return;
    }
    s.setBus(&Wire);
    s.setTimeout(100);
    if (!s.init()) {
      PCD_LOGW("sensors", "ToF unit found but did not initialise");
      tofState_ = Unit::Missing;
      return;
    }
    // Short mode reaches ~1.3 m and copes best with ambient light; Long reaches 4 m.
    s.setDistanceMode(tof_.maxCm <= 125 ? VL53L1X::Short : VL53L1X::Long);
    uint32_t periodMs = 1000 / (tof_.rateHz ? tof_.rateHz : 30);
    uint32_t budgetUs = periodMs * 1000 - 4000;
    budgetUs = budgetUs < 20000 ? 20000 : (budgetUs > 100000 ? 100000 : budgetUs);
    s.setMeasurementTimingBudget(budgetUs);
    s.startContinuous(periodMs < budgetUs / 1000 + 4 ? budgetUs / 1000 + 4 : periodMs);
    tofState_ = Unit::Ok;
    tofErrors_ = 0;
    filter_.reset();
    PCD_LOGI("sensors", "ToF ready: %s mode, %u ms budget", tof_.maxCm <= 125 ? "short" : "long",
             (unsigned)(budgetUs / 1000));
  }
  if (!s.dataReady()) {
    filter_.update(false, 0, now);  // lets the hand time out when readings stop
  } else {
    uint16_t mm = s.read(false);
    bool valid = !s.timeoutOccurred() && s.ranging_data.range_status == VL53L1X::RangeValid;
    if (s.timeoutOccurred()) {
      if (++tofErrors_ > 20) {
        PCD_LOGW("sensors", "ToF unit stopped answering");
        tofState_ = Unit::Missing;
        nextTofProbe_ = now + kProbeEveryMs;
      }
    } else {
      tofErrors_ = 0;
    }
    filter_.update(valid, mm / 10.0f, now);
  }
  handPresent_ = filter_.state().present;
}

void SensorHub::pollNfc(uint32_t now) {
  if (nfcState_ != Unit::Ok) {
    if ((int32_t)(now - nextNfcProbe_) < 0) return;
    nextNfcProbe_ = now + kProbeEveryMs;
    if (!impl_->unitsBegun) {
      impl_->unitsBegun = impl_->units.add(impl_->nfcUnit, Wire) && impl_->units.begin();
      if (!impl_->unitsBegun) {
        if (nfcState_ != Unit::Missing) PCD_LOGW("sensors", "NFC unit not found on Port A");
        nfcState_ = Unit::Missing;
        return;
      }
    }
    nfcState_ = Unit::Ok;
    PCD_LOGI("sensors", "NFC ready");
  }
  if ((int32_t)(now - nextNfcPoll_) < 0) return;
  nextNfcPoll_ = now + kNfcPollMs;
  impl_->units.update();
  std::string uid, type;
  m5::nfc::a::PICC picc;
  if (impl_->nfcA.detect(picc, 30)) {
    uid = normalizeUid(picc.uidAsString());
    type = picc.typeAsString();
    impl_->nfcA.deactivate();
  }
  if (debounce_.poll(uid, now)) {
    PCD_LOGI("sensors", "NFC tag %s (%s)", uid.c_str(), type.c_str());
    if (onTag_) onTag_(uid, type);
  }
}

void SensorHub::stream(uint32_t now) {
  bool online = wifiUp_ && wifiUp_();
  bool tofOk = tof_.enabled && tofState_ == Unit::Ok;
  const HandState& st = filter_.state();

  if ((int32_t)(now - nextReport_) >= 0) {
    nextReport_ = now + kReportMs;
    if (onHand_ && tof_.enabled) onHand_(st, tofOk);
  }

  // WebSocket server: started once online; clients get every streamed value.
  if (tof_.enabled && tof_.websocket && online && !wsStarted_) {
    impl_->ws.begin();
    impl_->ws.onEvent([this](uint8_t, WStype_t type, uint8_t*, size_t) {
      if (type == WStype_CONNECTED) ++wsClients_;
      if (type == WStype_DISCONNECTED && wsClients_ > 0) --wsClients_;
    });
    wsStarted_ = true;
    PCD_LOGI("sensors", "hand stream on ws://<deck>:%u/", (unsigned)kWsPort);
  }
  if (wsStarted_) impl_->ws.loop();

  if (!tofOk || !online) return;
  uint32_t period = 1000 / (tof_.rateHz ? tof_.rateHz : 30);
  if ((int32_t)(now - nextStream_) < 0) return;
  nextStream_ = now + period;
  bool changed = st.present != lastPresentSent_ || lastSent_ < 0 || fabsf(st.value - lastSent_) > 0.0005f;
  bool keepalive = now - lastKeepalive_ > 1000;
  if (!changed && !keepalive) return;
  lastKeepalive_ = now;
  bool presenceEdge = st.present != lastPresentSent_ || lastSent_ < 0;
  lastSent_ = st.value;
  lastPresentSent_ = st.present;

  if (!impl_->udpOpen) impl_->udpOpen = impl_->udp.begin(0);
  for (auto& t : targets_) {
    if (!t.ip && (int32_t)(now - t.nextResolve) >= 0) {
      IPAddress a;
      if (a.fromString(t.host.c_str()) || WiFi.hostByName(t.host.c_str(), a) == 1) t.ip = (uint32_t)a;
      else t.nextResolve = now + 10000;
    }
    if (!t.ip || !t.port) continue;
    float v;
    if (handOutputValue(t.out, st, v)) {
      auto pkt = oscEncode(t.out.address, {OscArg::Float(v)});
      impl_->udp.beginPacket(IPAddress(t.ip), t.port);
      impl_->udp.write(pkt.data(), pkt.size());
      impl_->udp.endPacket();
    }
    if (!t.out.presenceAddress.empty() && (presenceEdge || keepalive)) {
      auto pkt = oscEncode(t.out.presenceAddress, {OscArg::Int(st.present ? 1 : 0)});
      impl_->udp.beginPacket(IPAddress(t.ip), t.port);
      impl_->udp.write(pkt.data(), pkt.size());
      impl_->udp.endPacket();
    }
  }
  if (wsStarted_ && wsClients_ > 0) {
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "{\"v\":%.4f,\"cm\":%.1f,\"p\":%d,\"t\":%lu}", st.value, st.cm,
                     st.present ? 1 : 0, (unsigned long)now);
    impl_->ws.broadcastTXT(buf, n);
  }
}

}  // namespace pcd
