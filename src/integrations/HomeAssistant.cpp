#include "integrations/HomeAssistant.h"

#include <esp_random.h>

#include "core/Log.h"
#include "net/Http.h"
#include "pcd/HaProtocol.h"

namespace pcd {

namespace {
constexpr size_t kEntitiesPerSubscription = 40;
constexpr uint32_t kCallTimeoutMs = 8000;
constexpr uint32_t kPongTimeoutMs = 10000;
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

void HaClient::begin(StateStore* store, ResultFn onResult) {
  store_ = store;
  onResult_ = std::move(onResult);
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  ws_.onEvent([this](WStype_t t, uint8_t* p, size_t l) { onEvent(t, p, l); });
}

void HaClient::configure(const Settings& s) {
  Lock l(mu_);
  s_ = s;
  reconfigure_ = true;
}

HaClient::Settings HaClient::settings() const {
  Lock l(mu_);
  return s_;
}

bool HaClient::enabled() const {
  Lock l(mu_);
  return s_.cfg.enabled;
}

LinkState HaClient::link() const {
  switch (state_.load()) {
    case State::Disabled: return LinkState::Off;
    case State::Ready: return LinkState::Ok;
    case State::NoToken:
    case State::AuthFailed: return LinkState::Error;
    case State::Idle: return backoff_.attempts() > 0 ? LinkState::Error : LinkState::Connecting;
    default: return LinkState::Connecting;
  }
}

std::string HaClient::statusText() const {
  Lock l(mu_);
  switch (state_.load()) {
    case State::Disabled: return "disabled";
    case State::NoToken: return "no access token configured";
    case State::Idle:
      return (lastError_.empty() ? std::string("waiting") : "retrying: " + lastError_) +
             (diag_.empty() ? "" : " - " + diag_);
    case State::Connecting: return diag_.empty() ? "connecting" : "connecting - " + diag_;
    case State::Authenticating: return "authenticating";
    case State::Subscribing: return "subscribing";
    case State::Ready: return "connected (HA " + haVersion_ + ")";
    case State::AuthFailed: return "access token rejected - update it in the configurator";
  }
  return "?";
}

std::string HaClient::version() const {
  Lock l(mu_);
  return haVersion_;
}

bool HaClient::takeSyncRequest() { return syncRequested_.exchange(false); }

void HaClient::setDiagnosis(const std::string& d) {
  Lock l(mu_);
  diag_ = d;
}

bool HaClient::submit(uint32_t reqId, const std::string& json, std::string& error) {
  if (state_.load() != State::Ready) {
    error = "Home Assistant offline";
    return false;
  }
  if (!outbox_.push(Out{reqId, json})) {
    error = "Home Assistant busy";
    return false;
  }
  return true;
}

void HaClient::sendJson(const std::string& s) { ws_.sendTXT(s.c_str(), s.size()); }

void HaClient::failAllPending(const char* why) {
  for (auto& kv : pending_)
    if (onResult_) onResult_(kv.second.reqId, ResultKind::Failed, why);
  pending_.clear();
  Out o;
  while (outbox_.pop(o, 0))
    if (onResult_) onResult_(o.reqId, ResultKind::Expired, why);
}

void HaClient::disconnected(const char* why) {
  State prev = state_.load();
  if (prev == State::Disabled || prev == State::AuthFailed || prev == State::NoToken) return;
  uint32_t delayMs = backoff_.next(esp_random());
  if (prev == State::Ready) PCD_LOGW("ha", "disconnected: %s", why);
  else PCD_LOGW("ha", "could not connect (%s while %s); retry in %u s", why,
                prev == State::Connecting ? "opening the WebSocket" : prev == State::Authenticating ? "authenticating" : "subscribing",
                (unsigned)(delayMs / 1000));
  // The WebSocket library reports a failed TCP connect or upgrade only by
  // silence, so ask the app to find out what is wrong (once per streak).
  if (prev == State::Connecting && !probedThisStreak_) {
    probedThisStreak_ = true;
    probeRequested_ = true;
  }
  {
    Lock l(mu_);
    lastError_ = why;
  }
  store_->setSourceOnline(Source::HomeAssistant, false);
  failAllPending("Home Assistant connection lost");
  state_ = State::Idle;
  retryAt_ = millis() + delayMs;
  ws_.disconnect();
  started_ = false;
}

void HaClient::start(uint32_t now) {
  Settings s;
  {
    Lock l(mu_);
    s = s_;
  }
  std::string host, path;
  uint16_t port;
  bool secure;
  if (!ha::websocketUrl(s.cfg.url, host, port, secure, path)) {
    Lock l(mu_);
    lastError_ = "invalid Home Assistant URL";
    state_ = State::Idle;
    retryAt_ = now + 60000;
    return;
  }
  if (secure) {
    if (!s.cfg.caFile.empty()) {
      if (!loadCaPem(s.cfg.caFile, caPem_)) {
        Lock l(mu_);
        lastError_ = "CA file not found";
        retryAt_ = now + 60000;
        return;
      }
      ws_.beginSslWithCA(host.c_str(), port, path.c_str(), caPem_.c_str(), "");
    } else if (s.cfg.insecureTls) {
      ws_.beginSSL(host.c_str(), port, path.c_str(), "", "");  // explicit opt-in: no validation
    } else {
      Lock l(mu_);
      lastError_ = "https needs ca_file (or insecure_tls)";
      state_ = State::Idle;
      retryAt_ = now + 60000;
      return;
    }
  } else {
    ws_.begin(host.c_str(), port, path.c_str(), "");
  }
  // arduinoWebSockets connects only when millis() - lastFail >= interval, and
  // begin() sets lastFail to 0: a huge interval therefore blocked even the
  // first connection (found on hardware: HA never connected while REST worked).
  // 5 s lets the first attempt start at once and limits retries inside one of
  // our attempts; our own timeout and backoff still decide when to start over.
  ws_.setReconnectInterval(5000);
  ws_.enableHeartbeat(15000, 5000, 2);   // transport keep-alive in addition to HA ping
  state_ = State::Connecting;
  started_ = true;
  connectedAt_ = now;
  nextId_ = 1;
  subIds_.clear();
  subsOk_ = 0;
  PCD_LOGI("ha", "connecting to %s:%u%s", host.c_str(), port, secure ? " (TLS)" : "");
}

void HaClient::loop(uint32_t now, bool wifiUp) {
  if (reconfigure_) {
    Settings s;
    {
      Lock l(mu_);
      reconfigure_ = false;
      s = s_;
    }
    if (started_) {
      ws_.disconnect();
      started_ = false;
    }
    failAllPending("Home Assistant reconfigured");
    store_->setSourceOnline(Source::HomeAssistant, false);
    backoff_.reset();
    probedThisStreak_ = false;
    setDiagnosis("");
    retryAt_ = now;
    if (!s.cfg.enabled) state_ = State::Disabled;
    else if (s.token.empty()) state_ = State::NoToken;
    else state_ = State::Idle;
  }
  State st = state_.load();
  if (st == State::Disabled || st == State::NoToken || st == State::AuthFailed) return;
  if (!wifiUp) {
    if (started_) disconnected("Wi-Fi down");
    return;
  }
  if (st == State::Idle) {
    if ((int32_t)(now - retryAt_) >= 0) start(now);
    return;
  }
  ws_.loop();
  st = state_.load();
  if ((st == State::Connecting || st == State::Authenticating || st == State::Subscribing) && now - connectedAt_ > 20000) {
    disconnected(st == State::Connecting ? "no WebSocket connection within 20 s" : "no answer within 20 s");
    return;
  }
  if (st != State::Ready) return;

  // Outgoing commands (never queued while offline: submit() rejects them).
  Out o;
  while (outbox_.pop(o, 0)) {
    uint32_t id = nextId_++;
    std::string msg, err;
    if (!ha::callServiceMessage(id, o.json, msg, &err)) {
      if (onResult_) onResult_(o.reqId, ResultKind::Failed, err);
      continue;
    }
    pending_[id] = Pending{o.reqId, now};
    sendJson(msg);
  }
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (now - it->second.sentAt > kCallTimeoutMs) {
      if (onResult_) onResult_(it->second.reqId, ResultKind::Failed, "no response from Home Assistant");
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
  uint16_t pingS;
  {
    Lock l(mu_);
    pingS = s_.cfg.pingIntervalS;
  }
  if (pingSent_ && now - pingSent_ > kPongTimeoutMs) {
    disconnected("ping timeout");
    return;
  }
  if (!pingSent_ && now - lastPing_ > pingS * 1000UL) {
    lastPing_ = now;
    pingId_ = nextId_++;
    pingSent_ = now;
    sendJson(ha::pingMessage(pingId_));
  }
}

void HaClient::onEvent(WStype_t type, uint8_t* payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      state_ = State::Authenticating;
      PCD_LOGI("ha", "WebSocket open, authenticating");
      break;
    case WStype_DISCONNECTED:
      if (state_.load() != State::AuthFailed) disconnected("connection closed");
      break;
    case WStype_TEXT:
      handleText((const char*)payload, len);
      break;
    case WStype_ERROR:
      disconnected("websocket error");
      break;
    default:
      break;
  }
}

void HaClient::handleText(const char* data, size_t len) {
  ha::Incoming in;
  if (!ha::parseIncoming(data, len, in)) {
    PCD_LOGW("ha", "unparseable message (%u bytes)", (unsigned)len);
    return;
  }
  uint32_t now = millis();
  switch (in.type) {
    case ha::MsgType::AuthRequired: {
      std::string token;
      {
        Lock l(mu_);
        token = s_.token;
      }
      sendJson(ha::authMessage(token));
      break;
    }
    case ha::MsgType::AuthInvalid: {
      PCD_LOGE("ha", "authentication failed: %s", in.errorMessage.c_str());
      {
        Lock l(mu_);
        lastError_ = "access token rejected";
      }
      state_ = State::AuthFailed;  // no automatic retry: HA may ban the IP after failed logins
      ws_.disconnect();
      started_ = false;
      store_->setSourceOnline(Source::HomeAssistant, false);
      break;
    }
    case ha::MsgType::AuthOk: {
      {
        Lock l(mu_);
        haVersion_ = in.haVersion;
        diag_.clear();
      }
      probedThisStreak_ = false;
      PCD_LOGI("ha", "authenticated (Home Assistant %s)", in.haVersion.c_str());
      state_ = State::Subscribing;
      std::vector<std::string> ents;
      {
        Lock l(mu_);
        ents = s_.entities;
      }
      if (ents.empty()) {
        state_ = State::Ready;
        backoff_.reset();
        store_->setSourceOnline(Source::HomeAssistant, true);
        break;
      }
      for (size_t i = 0; i < ents.size(); i += kEntitiesPerSubscription) {
        std::vector<std::string> chunk(ents.begin() + i, ents.begin() + std::min(ents.size(), i + kEntitiesPerSubscription));
        uint32_t id = nextId_++;
        subIds_.push_back(id);
        sendJson(ha::subscribeTriggerMessage(id, chunk));
      }
      break;
    }
    case ha::MsgType::Result: {
      auto p = pending_.find(in.id);
      if (p != pending_.end()) {
        if (onResult_)
          onResult_(p->second.reqId, in.success ? ResultKind::Acked : ResultKind::Failed,
                    in.success ? "" : (in.errorMessage.empty() ? in.errorCode : in.errorMessage));
        pending_.erase(p);
        break;
      }
      for (uint32_t sid : subIds_) {
        if (sid != in.id) continue;
        if (!in.success) {
          PCD_LOGE("ha", "subscription failed: %s", in.errorMessage.c_str());
          disconnected("subscription failed");
          return;
        }
        if (++subsOk_ == subIds_.size()) {
          state_ = State::Ready;
          backoff_.reset();
          {
            Lock l(mu_);
            lastError_.clear();
          }
          store_->setSourceOnline(Source::HomeAssistant, true);
          syncRequested_ = true;  // fetch task performs the REST resync
          pingSent_ = 0;
          lastPing_ = now;
          PCD_LOGI("ha", "ready, %u subscription(s)", (unsigned)subIds_.size());
        }
      }
      break;
    }
    case ha::MsgType::Pong:
      if (in.id == pingId_) pingSent_ = 0;
      break;
    case ha::MsgType::Event:
      if (in.hasState) {
        if (in.state.removed) store_->markMissing(in.state.entityId, now);
        else store_->update(in.state.entityId, in.state.state, in.state.attrs, in.state.lastUpdated,
                            ha::parseIsoTime(in.state.lastUpdated), now);
      }
      break;
    default:
      break;
  }
}

}  // namespace pcd
