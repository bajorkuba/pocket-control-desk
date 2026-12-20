#include "integrations/Obs.h"

#include <ArduinoJson.h>
#include <esp_random.h>
#include <mbedtls/sha256.h>

#include "core/Log.h"
#include "pcd/Codec.h"

namespace pcd {

namespace {
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
constexpr uint32_t kSubscriptions = (1 << 2) | (1 << 6);  // Scenes | Outputs

std::string sha256b64(const std::string& in) {
  uint8_t out[32];
  mbedtls_sha256((const unsigned char*)in.data(), in.size(), out, 0);
  return base64Encode(out, sizeof(out));
}
}  // namespace

std::string ObsClient::authString(const std::string& password, const std::string& salt, const std::string& challenge) {
  return sha256b64(sha256b64(password + salt) + challenge);
}

void ObsClient::begin(StateStore* store, ResultFn onResult) {
  store_ = store;
  onResult_ = std::move(onResult);
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  ws_.onEvent([this](WStype_t t, uint8_t* p, size_t l) { onEvent(t, p, l); });
}

void ObsClient::configure(const HostTarget& target, const std::string& password) {
  Lock l(mu_);
  target_ = target;
  password_ = password;
  reconfigure_ = true;
}

std::string ObsClient::connectionId() const {
  Lock l(mu_);
  return target_.id;
}

std::string ObsClient::statusText() const {
  Lock l(mu_);
  if (!target_.enabled || target_.host.empty()) return "disabled";
  if (link_.load() == LinkState::Ok) return "connected";
  return lastError_.empty() ? "connecting" : lastError_;
}

bool ObsClient::submit(uint32_t reqId, const std::string& json, std::string& error) {
  if (link_.load() != LinkState::Ok) {
    error = "OBS offline";
    return false;
  }
  if (!outbox_.push(Out{reqId, json})) {
    error = "OBS busy";
    return false;
  }
  return true;
}

void ObsClient::sendRequest(const std::string& type, const std::string& id, const std::string& dataJson) {
  JsonDocument d;
  d["op"] = 6;
  d["d"]["requestType"] = type;
  d["d"]["requestId"] = id;
  if (!dataJson.empty()) {
    JsonDocument data;
    if (!deserializeJson(data, dataJson)) d["d"]["requestData"] = data;
  }
  std::string s;
  serializeJson(d, s);
  ws_.sendTXT(s.c_str(), s.size());
}

void ObsClient::lost(const char* why) {
  if (link_.load() == LinkState::Ok) PCD_LOGW("obs", "disconnected: %s", why);
  link_ = LinkState::Error;
  {
    Lock l(mu_);
    lastError_ = why;
  }
  store_->setSourceOnline(Source::Obs, false);
  for (auto& kv : pending_)
    if (onResult_) onResult_(kv.second.first, ResultKind::Failed, "OBS connection lost");
  pending_.clear();
  Out o;
  while (outbox_.pop(o, 0))
    if (onResult_) onResult_(o.reqId, ResultKind::Expired, "OBS connection lost");
  ws_.disconnect();
  started_ = false;
  retryAt_ = millis() + backoff_.next(esp_random());
}

void ObsClient::loop(uint32_t now, bool wifiUp) {
  if (reconfigure_) {
    reconfigure_ = false;
    if (started_) ws_.disconnect();
    started_ = false;
    store_->setSourceOnline(Source::Obs, false);
    Lock l(mu_);
    link_ = (target_.enabled && !target_.host.empty()) ? LinkState::Connecting : LinkState::Off;
    retryAt_ = now;
    backoff_.reset();
  }
  if (link_.load() == LinkState::Off) return;
  if (!wifiUp) {
    if (started_) lost("Wi-Fi down");
    return;
  }
  if (!started_) {
    if ((int32_t)(now - retryAt_) < 0) return;
    HostTarget t;
    {
      Lock l(mu_);
      t = target_;
    }
    ws_.begin(t.host.c_str(), t.port, "/", "obswebsocket.json");
    // arduinoWebSockets connects only when millis() - lastFail >= interval, and
    // begin() sets lastFail to 0: a huge interval therefore blocked even the
    // first connection (found on hardware: HA never connected while REST worked).
    // 5 s lets the first attempt start at once and limits retries inside one of
    // our attempts; our own timeout and backoff still decide when to start over.
    ws_.setReconnectInterval(5000);
    started_ = true;
    startedAt_ = now;
    link_ = LinkState::Connecting;
  }
  ws_.loop();
  if (link_.load() == LinkState::Connecting && now - startedAt_ > 15000) {
    lost("handshake timeout");
    return;
  }
  if (link_.load() != LinkState::Ok) return;
  Out o;
  while (outbox_.pop(o, 0)) {
    JsonDocument a;
    deserializeJson(a, o.json);
    std::string data;
    if (a["data"].is<JsonObject>()) serializeJson(a["data"], data);
    std::string id = std::to_string(o.reqId);
    pending_[id] = {o.reqId, now};
    sendRequest(a["request"] | "", id, data);
  }
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (now - it->second.second > 8000) {
      if (onResult_) onResult_(it->second.first, ResultKind::Failed, "no response from OBS");
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
}

void ObsClient::onEvent(WStype_t type, uint8_t* payload, size_t len) {
  if (type == WStype_TEXT) handle((const char*)payload, len);
  else if (type == WStype_DISCONNECTED) {
    if (started_) lost("connection closed");
  }
}

void ObsClient::handle(const char* data, size_t len) {
  JsonDocument d;
  if (deserializeJson(d, data, len, DeserializationOption::NestingLimit(16))) return;
  int op = d["op"] | -1;
  JsonObjectConst m = d["d"];
  uint32_t now = millis();
  switch (op) {
    case 0: {  // Hello
      JsonDocument id;
      id["op"] = 1;
      id["d"]["rpcVersion"] = 1;
      id["d"]["eventSubscriptions"] = kSubscriptions;
      if (m["authentication"].is<JsonObjectConst>()) {
        std::string pw;
        {
          Lock l(mu_);
          pw = password_;
        }
        id["d"]["authentication"] =
            authString(pw, m["authentication"]["salt"] | "", m["authentication"]["challenge"] | "");
      }
      std::string s;
      serializeJson(id, s);
      ws_.sendTXT(s.c_str(), s.size());
      break;
    }
    case 2:  // Identified
      link_ = LinkState::Ok;
      backoff_.reset();
      {
        Lock l(mu_);
        lastError_.clear();
      }
      store_->setSourceOnline(Source::Obs, true);
      sendRequest("GetCurrentProgramScene", "sync-scene", "");
      sendRequest("GetRecordStatus", "sync-record", "");
      sendRequest("GetStreamStatus", "sync-stream", "");
      PCD_LOGI("obs", "identified (rpc %d)", m["negotiatedRpcVersion"] | 1);
      break;
    case 5: {  // Event
      std::string ev = m["eventType"] | "";
      JsonObjectConst e = m["eventData"];
      if (ev == "CurrentProgramSceneChanged")
        store_->update("obs:scene", e["sceneName"] | "", "{}", "", 0, now);
      else if (ev == "RecordStateChanged")
        store_->update("obs:record", (e["outputActive"] | false) ? "on" : "off", "{}", "", 0, now);
      else if (ev == "StreamStateChanged")
        store_->update("obs:stream", (e["outputActive"] | false) ? "on" : "off", "{}", "", 0, now);
      break;
    }
    case 7: {  // RequestResponse
      std::string id = m["requestId"] | "";
      bool ok = m["requestStatus"]["result"] | false;
      JsonObjectConst r = m["responseData"];
      if (id == "sync-scene" && ok) {
        const char* s = r["sceneName"] | (r["currentProgramSceneName"] | "");
        store_->update("obs:scene", s, "{}", "", 0, now);
      } else if (id == "sync-record" && ok) {
        store_->update("obs:record", (r["outputActive"] | false) ? "on" : "off", "{}", "", 0, now);
      } else if (id == "sync-stream" && ok) {
        store_->update("obs:stream", (r["outputActive"] | false) ? "on" : "off", "{}", "", 0, now);
      } else {
        auto it = pending_.find(id);
        if (it != pending_.end()) {
          std::string comment = m["requestStatus"]["comment"] | "";
          if (onResult_) onResult_(it->second.first, ok ? ResultKind::Acked : ResultKind::Failed, ok ? "" : comment);
          pending_.erase(it);
        }
      }
      break;
    }
    default:
      break;
  }
}

}  // namespace pcd
