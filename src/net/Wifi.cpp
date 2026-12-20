#include "net/Wifi.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_wifi.h>

#include <algorithm>

#include "core/Log.h"

namespace pcd {

namespace {
constexpr uint32_t kConnectTimeoutMs = 15000;
constexpr uint32_t kAutoApLingerMs = 120000;    // auto setup AP: stays this long after joining a network
constexpr uint32_t kManualApMaxMs = 600000;     // manual setup AP: closes after this while online
constexpr uint32_t kReloadDelayMs = 1500;       // lets the web reply leave before the radio starts scanning
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
std::string randomPassword() {
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no ambiguous characters
  std::string p;
  for (int i = 0; i < 10; ++i) p += alphabet[esp_random() % (sizeof(alphabet) - 1)];
  return p;
}
}  // namespace

const char* WifiManager::stateName() const {
  switch (state_.load()) {
    case State::Idle: return "idle";
    case State::NoNetworks: return "no networks";
    case State::Scanning: return "scanning";
    case State::Connecting: return "connecting";
    case State::Connected: return "connected";
    case State::Backoff: return "waiting to retry";
    case State::SetupAp: return "setup access point";
  }
  return "?";
}

void WifiManager::begin(SecretStore* secrets, const std::string& hostname, bool mdns) {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  secrets_ = secrets;
  hostname_ = hostname;
  mdns_ = mdns;
  WiFi.persistent(false);  // credentials live in our own NVS namespace
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(hostname_.c_str());
  // Factory MAC from eFuse: WiFi.macAddress() returns nothing until the
  // driver has created its interface, which gave every deck "PocketDeck-0000".
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char ssid[32];
  snprintf(ssid, sizeof(ssid), "PocketDeck-%02X%02X", mac[4], mac[5]);
  {
    Lock l(mu_);
    apSsid_ = ssid;
  }
  // Remember why the station link failed, for the setup screen. Runs on the
  // Arduino event task, hence atomics only.
  WiFi.onEvent(
      [this](arduino_event_id_t, arduino_event_info_t info) {
        int reason = info.wifi_sta_disconnected.reason;
        if (reason == WIFI_REASON_ASSOC_LEAVE) return;  // our own disconnect()
        lastDiscReason_ = reason;
        ++discSeq_;
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  nets_ = secrets_->wifi();
  netCount_ = nets_.size();
  state_ = nets_.empty() ? State::NoNetworks : State::Idle;
  PCD_LOGI("wifi", "%u saved network(s)", (unsigned)nets_.size());
}

void WifiManager::setPowerSave(bool on) {
  if (on == powerSave_) return;
  powerSave_ = on;
  if (WiFi.getMode() != WIFI_OFF) WiFi.setSleep(on ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
}

void WifiManager::reload() { reload_ = true; }

std::string WifiManager::ssid() const {
  Lock l(mu_);
  return curSsid_;
}

std::string WifiManager::ip() const {
  Lock l(mu_);
  return curIp_;
}

std::string WifiManager::apSsid() const {
  Lock l(mu_);
  return apSsid_;
}

std::string WifiManager::apPassword() const {
  Lock l(mu_);
  return apPass_;
}

std::string WifiManager::failSsid() const {
  Lock l(mu_);
  return failSsid_;
}

const char* WifiManager::reasonText(int reason) {
  switch (reason) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
      return "wrong password?";
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
      return "network not found (the deck needs 2.4 GHz Wi-Fi)";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
      return "the network's security mode is not supported";
    case kNoAnswer:
      return "no answer from the network";
    default:
      return "connection failed";
  }
}

void WifiManager::startSetupAp(bool manual) {
  if (setupAp_) {
    if (manual) apManual_ = true;  // re-requested by the user: keep it open
    apSince_ = millis();
    return;
  }
  std::string ssid, pass = randomPassword();
  {
    Lock l(mu_);
    apPass_ = pass;
    ssid = apSsid_;
  }
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  bool ok = WiFi.softAP(ssid.c_str(), pass.c_str(), 6, 0, 2);
  apManual_ = manual;
  apSince_ = millis();
  setupAp_ = ok;
  PCD_LOGW("wifi", "setup access point %s (%s): %s", ssid.c_str(), manual ? "manual" : "auto", ok ? "started" : "FAILED");
  if (nets_.empty()) state_ = State::SetupAp;
}

void WifiManager::stopSetupAp() {
  if (!setupAp_) return;
  WiFi.softAPdisconnect(true);  // switches the AP off; the station link stays up
  WiFi.mode(WIFI_STA);
  setupAp_ = false;
  apManual_ = false;
  {
    Lock l(mu_);
    apPass_.clear();
  }
  PCD_LOGI("wifi", "setup access point stopped");
  if (state_ == State::SetupAp) state_ = State::Idle;
}

std::vector<size_t> WifiManager::rankCandidates() {
  std::vector<size_t> order;
  int n = WiFi.scanComplete();
  std::vector<std::pair<int, size_t>> visible;
  if (n > 0) {
    for (size_t i = 0; i < nets_.size(); ++i) {
      int best = -1000;
      for (int k = 0; k < n; ++k)
        if (WiFi.SSID(k) == nets_[i].ssid.c_str() && WiFi.RSSI(k) > best) best = WiFi.RSSI(k);
      if (best > -1000) visible.push_back({nets_[i].priority * 1000 + best, i});
    }
    std::sort(visible.begin(), visible.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& v : visible) order.push_back(v.second);
  }
  WiFi.scanDelete();
  // Also try networks that were not seen (hidden SSIDs), by priority.
  std::vector<size_t> rest;
  for (size_t i = 0; i < nets_.size(); ++i)
    if (std::find(order.begin(), order.end(), i) == order.end()) rest.push_back(i);
  std::stable_sort(rest.begin(), rest.end(), [this](size_t a, size_t b) { return nets_[a].priority > nets_[b].priority; });
  order.insert(order.end(), rest.begin(), rest.end());
  return order;
}

void WifiManager::connectTo(size_t idx, uint32_t now) {
  const WifiNetwork& n = nets_[idx];
  if (n.staticIp) {
    IPAddress ip, gw, mask, dns;
    if (ip.fromString(n.ip.c_str()) && gw.fromString(n.gateway.c_str()) && mask.fromString(n.mask.c_str())) {
      if (!dns.fromString(n.dns.c_str())) dns = gw;
      WiFi.config(ip, gw, mask, dns);
    }
  } else {
    WiFi.config(IPAddress((uint32_t)0), IPAddress((uint32_t)0), IPAddress((uint32_t)0));
  }
  PCD_LOGI("wifi", "connecting to '%s'", n.ssid.c_str());
  attemptSeq_ = discSeq_.load();
  WiFi.begin(n.ssid.c_str(), n.pass.empty() ? nullptr : n.pass.c_str());
  state_ = State::Connecting;
  stateSince_ = now;
  Lock l(mu_);
  curSsid_ = n.ssid;
}

void WifiManager::onConnected(uint32_t now) {
  state_ = State::Connected;
  staUp_ = true;
  stateSince_ = now;
  joinedSsid_ = WiFi.SSID().c_str();
  backoff_.reset();
  failReason_ = 0;
  WiFi.setSleep(powerSave_ ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
  {
    Lock l(mu_);
    curIp_ = WiFi.localIP().toString().c_str();
    curSsid_ = WiFi.SSID().c_str();
  }
  rssi_ = WiFi.RSSI();
  PCD_LOGI("wifi", "connected to '%s' ip=%s rssi=%d", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
           (int)rssi_);
  if (mdns_ && !mdnsStarted_) {
    if (MDNS.begin(hostname_.c_str())) {
      MDNS.addService("http", "tcp", 80);
      mdnsStarted_ = true;
      PCD_LOGI("wifi", "mDNS: http://%s.local", hostname_.c_str());
    }
  }
}

void WifiManager::loop(uint32_t now) {
  if (reload_) {
    reload_ = false;
    nets_ = secrets_->wifi();
    netCount_ = nets_.size();
    WiFi.disconnect(false, false);
    staUp_ = false;
    failReason_ = 0;
    {
      Lock l(mu_);
      failSsid_.clear();
      curIp_.clear();
    }
    state_ = nets_.empty() ? State::NoNetworks : State::Idle;
    backoff_.reset();
    nextAttempt_ = now + (setupAp_ ? kReloadDelayMs : 0);
  }
  switch (state_.load()) {
    case State::NoNetworks:
      if (!setupAp_) startSetupAp();
      state_ = State::SetupAp;
      break;
    case State::SetupAp:
      if (!nets_.empty()) state_ = State::Idle;
      break;
    case State::Idle:
      if (nets_.empty()) {
        state_ = State::NoNetworks;
        break;
      }
      if ((int32_t)(now - nextAttempt_) < 0) break;
      WiFi.scanNetworks(true, true);
      state_ = State::Scanning;
      stateSince_ = now;
      break;
    case State::Scanning: {
      int n = WiFi.scanComplete();
      if (n == WIFI_SCAN_RUNNING && now - stateSince_ < 8000) break;
      order_ = rankCandidates();
      orderPos_ = 0;
      if (order_.empty()) {
        state_ = State::Backoff;
        nextAttempt_ = now + backoff_.next(esp_random());
        break;
      }
      connectTo(order_[orderPos_++], now);
      break;
    }
    case State::Connecting:
      if (WiFi.status() == WL_CONNECTED) {
        onConnected(now);
      } else if (now - stateSince_ > kConnectTimeoutMs) {
        int reason = discSeq_.load() != attemptSeq_ ? lastDiscReason_.load() : kNoAnswer;
        const std::string& tried = nets_[order_[orderPos_ - 1]].ssid;
        // An authentication failure on a network joined earlier is the router
        // refusing for now (band steering, client limit), not a wrong password.
        if (reason == WIFI_REASON_AUTH_FAIL && tried == joinedSsid_) reason = WIFI_REASON_CONNECTION_FAIL;
        PCD_LOGW("wifi", "could not join '%s': %s (reason %d)", tried.c_str(), reasonText(reason), reason);
        {
          Lock l(mu_);
          failSsid_ = nets_[order_[orderPos_ - 1]].ssid;
        }
        failReason_ = reason;
        WiFi.disconnect(false, false);
        if (orderPos_ < order_.size()) {
          connectTo(order_[orderPos_++], now);
        } else {
          uint32_t d = backoff_.next(esp_random());
          PCD_LOGW("wifi", "all networks failed, retry in %u ms", (unsigned)d);
          state_ = State::Backoff;
          nextAttempt_ = now + d;
          // Offer the setup AP when nothing has worked for a while.
          if (backoff_.attempts() >= 6 && !setupAp_) startSetupAp();
        }
      }
      break;
    case State::Connected:
      if (WiFi.status() != WL_CONNECTED) {
        ++disconnects_;
        staUp_ = false;
        {
          int r = lastDiscReason_.load();
          PCD_LOGW("wifi", "connection lost (reason %d: %s, rssi was %d)", r,
                   WiFi.disconnectReasonName((wifi_err_reason_t)r), (int)rssi_.load());
        }
        {
          Lock l(mu_);
          curIp_.clear();
        }
        state_ = State::Backoff;
        nextAttempt_ = now + backoff_.next(esp_random());
      } else if (now - lastRssi_ > 5000) {
        lastRssi_ = now;
        rssi_ = WiFi.RSSI();
      }
      break;
    case State::Backoff:
      if ((int32_t)(now - nextAttempt_) >= 0) state_ = State::Idle;
      break;
  }
  if (setupAp_ && state_ != State::Connected) staUp_ = WiFi.status() == WL_CONNECTED;

  // Close the setup access point once it is no longer needed. An automatic one
  // lingers after the deck has joined a network so the phone can still read the
  // result; one the user opened stays for recovery, but not indefinitely.
  if (setupAp_ && state_ == State::Connected) {
    uint32_t onlineFor = now - stateSince_;
    if (!apManual_ ? onlineFor > kAutoApLingerMs : (now - apSince_ > kManualApMaxMs && onlineFor > kAutoApLingerMs))
      stopSetupAp();
  }
}

}  // namespace pcd
