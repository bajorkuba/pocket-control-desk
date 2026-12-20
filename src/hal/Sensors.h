// Port A units: Unit ToF4M (VL53L1X, hand height) and Unit NFC (ST25R3916).
// Runs its own task (pcd_sensors, core 0) once a unit is enabled in the
// configuration; nothing touches Port A otherwise. Missing units are reported
// as such and their entities read "unavailable" (no simulated values).
//
// Outputs of the hand value:
//  - OSC stream to configured targets (Resolume, TouchDesigner, ...), at rate_hz,
//    fire-and-forget: a stream, not an action, so nothing is queued or retried;
//  - WebSocket stream on port 81 (JSON) for web visuals such as /particles.html.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "pcd/Config.h"
#include "pcd/Sensors.h"

namespace pcd {

class SensorHub {
 public:
  using HandFn = std::function<void(const HandState& s, bool sensorOk)>;          // sensor task, <= 10 Hz
  using TagFn = std::function<void(const std::string& uid, const std::string& type)>;  // sensor task
  using WifiUpFn = std::function<bool()>;

  SensorHub();
  ~SensorHub();  // out of line: Impl is only complete in Sensors.cpp
  void begin(int sda, int scl, HandFn onHand, TagFn onTag, WifiUpFn wifiUp);
  // Any task. Copies what the sensor task needs; starts the task on first use.
  void configure(const Config& cfg);

  // Thread-safe status for /api/status and the System tile.
  const char* tofStatus() const;  // "off", "missing", "ok"
  const char* nfcStatus() const;
  int wsClients() const { return wsClients_.load(); }
  bool handPresent() const { return handPresent_.load(); }

 private:
  struct Target {
    HandOutput out;
    std::string host;
    uint16_t port = 0;
    uint32_t ip = 0;  // resolved; 0 = not yet
    uint32_t nextResolve = 0;
  };
  struct Impl;  // driver objects (VL53L1X, NFC unit, UDP, WebSocket server)

  static void taskEntry(void* arg);
  void run();
  void applyPending(uint32_t now);
  void pollTof(uint32_t now);
  void pollNfc(uint32_t now);
  void stream(uint32_t now);
  bool probe(uint8_t addr);

  int sda_ = -1, scl_ = -1;
  HandFn onHand_;
  TagFn onTag_;
  WifiUpFn wifiUp_;
  std::unique_ptr<Impl> impl_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();
  bool started_ = false, busUp_ = false;

  // Pending configuration (written under mu_, taken by the sensor task).
  bool pendingNew_ = false;
  TofConfig pendingTof_;
  NfcConfig pendingNfc_;
  std::vector<Target> pendingTargets_;

  // Sensor-task state.
  TofConfig tof_;
  NfcConfig nfc_;
  std::vector<Target> targets_;
  HandFilter filter_;
  TagDebouncer debounce_;
  enum class Unit : uint8_t { Off, Missing, Ok };
  std::atomic<Unit> tofState_{Unit::Off}, nfcState_{Unit::Off};
  std::atomic<int> wsClients_{0};
  std::atomic<bool> handPresent_{false};
  uint32_t nextTofProbe_ = 0, nextNfcProbe_ = 0, nextNfcPoll_ = 0, nextStream_ = 0, nextReport_ = 0;
  uint32_t lastKeepalive_ = 0, tofErrors_ = 0;
  float lastSent_ = -1;
  bool lastPresentSent_ = false, wsStarted_ = false;
};

}  // namespace pcd
