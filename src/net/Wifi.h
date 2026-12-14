// Wi-Fi manager: multiple saved networks, scan-based selection, exponential
// reconnect backoff, optional static IP, mDNS and the first-time setup AP.
// Runs on the network task; state getters are safe from any task.
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "pcd/Util.h"
#include "storage/SecretStore.h"

namespace pcd {

class WifiManager {
 public:
  enum class State : uint8_t { Idle, NoNetworks, Scanning, Connecting, Connected, Backoff, SetupAp };

  void begin(SecretStore* secrets, const std::string& hostname, bool mdns);
  void loop(uint32_t nowMs);
  void setPowerSave(bool on);
  void reload();          // saved networks changed: reconnect with the new list
  void startSetupAp();
  void stopSetupAp();

  State state() const { return state_.load(); }
  bool connected() const { return state_.load() == State::Connected || (setupAp_.load() && staUp_.load()); }
  bool setupApActive() const { return setupAp_.load(); }
  int rssi() const { return rssi_.load(); }
  std::string ssid() const;
  std::string ip() const;
  std::string apSsid() const { return apSsid_; }
  std::string apPassword() const { return apPass_; }
  std::string apIp() const { return "192.168.4.1"; }
  uint32_t disconnectCount() const { return disconnects_.load(); }
  const char* stateName() const;

 private:
  void connectTo(size_t idx, uint32_t now);
  void onConnected(uint32_t now);
  std::vector<size_t> rankCandidates();

  SecretStore* secrets_ = nullptr;
  std::string hostname_;
  bool mdns_ = true, mdnsStarted_ = false, powerSave_ = false;
  std::vector<WifiNetwork> nets_;
  std::vector<size_t> order_;
  size_t orderPos_ = 0;
  std::atomic<State> state_{State::Idle};
  std::atomic<bool> setupAp_{false}, staUp_{false};
  std::atomic<int> rssi_{-100};
  std::atomic<uint32_t> disconnects_{0};
  uint32_t stateSince_ = 0, nextAttempt_ = 0, lastRssi_ = 0;
  Backoff backoff_{1000, 60000};
  std::string apSsid_, apPass_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
  std::string curSsid_, curIp_;
  bool reload_ = false;
};

}  // namespace pcd
