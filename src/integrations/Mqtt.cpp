#include "integrations/Mqtt.h"

#include <ArduinoJson.h>
#include <esp_random.h>

#include "core/Log.h"
#include "net/Http.h"

namespace pcd {

namespace {
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

void MqttClient::begin(StateStore* store, ResultFn onResult) {
  store_ = store;
  onResult_ = std::move(onResult);
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  client_.setCallback([this](char* t, uint8_t* p, unsigned int l) { onMessage(t, p, l); });
  client_.setBufferSize(2048);
  client_.setKeepAlive(30);
  client_.setSocketTimeout(3);
}

void MqttClient::configure(const Settings& s) {
  Lock l(mu_);
  s_ = s;
  reconfigure_ = true;
}

LinkState MqttClient::link() const { return link_.load(); }

std::string MqttClient::statusText() const {
  Lock l(mu_);
  if (!enabled_) return "disabled";
  if (link_.load() == LinkState::Ok) return "connected";
  return lastError_.empty() ? "connecting" : lastError_;
}

bool MqttClient::submit(uint32_t reqId, const std::string& json, std::string& error) {
  if (link_.load() != LinkState::Ok) {
    error = "MQTT broker offline";
    return false;
  }
  if (!outbox_.push(Out{reqId, json})) {
    error = "MQTT busy";
    return false;
  }
  return true;
}

void MqttClient::connect(uint32_t now) {
  Settings s;
  {
    Lock l(mu_);
    s = s_;
  }
  if (s.cfg.tls) {
    secure_.reset(new NetworkClientSecure());
    if (!s.cfg.caFile.empty() && loadCaPem(s.cfg.caFile, ca_)) secure_->setCACert(ca_.c_str());
    else if (s.cfg.insecureTls) secure_->setInsecure();
    else {
      Lock l(mu_);
      lastError_ = "TLS needs ca_file";
      link_ = LinkState::Error;
      retryAt_ = now + 60000;
      return;
    }
    client_.setClient(*secure_);
  } else {
    plain_.reset(new WiFiClient());
    client_.setClient(*plain_);
  }
  client_.setServer(s.cfg.host.c_str(), s.cfg.port);
  std::string clientId = s.cfg.clientId.empty() ? "pocketdeck-" + s.hostname : s.cfg.clientId;
  statusTopic_ = s.cfg.baseTopic + "/" + s.hostname + "/status";
  link_ = LinkState::Connecting;
  bool ok = client_.connect(clientId.c_str(), s.user.empty() ? nullptr : s.user.c_str(),
                            s.password.empty() ? nullptr : s.password.c_str(), statusTopic_.c_str(), 0, true, "offline");
  if (!ok) {
    {
      Lock l(mu_);
      lastError_ = "connect failed (state " + std::to_string(client_.state()) + ")";
    }
    link_ = LinkState::Error;
    retryAt_ = now + backoff_.next(esp_random());
    return;
  }
  backoff_.reset();
  client_.publish(statusTopic_.c_str(), "online", true);
  for (const auto& t : s.topics) client_.subscribe(t.c_str(), 1);
  store_->setSourceOnline(Source::Mqtt, true);
  link_ = LinkState::Ok;
  {
    Lock l(mu_);
    lastError_.clear();
  }
  PCD_LOGI("mqtt", "connected to %s:%u, %u subscription(s)", s.cfg.host.c_str(), s.cfg.port, (unsigned)s.topics.size());
}

void MqttClient::loop(uint32_t now, bool wifiUp) {
  if (reconfigure_) {
    {
      Lock l(mu_);
      reconfigure_ = false;
      enabled_ = s_.cfg.enabled && !s_.cfg.host.empty();
    }
    if (client_.connected()) client_.disconnect();
    store_->setSourceOnline(Source::Mqtt, false);
    link_ = enabled_ ? LinkState::Connecting : LinkState::Off;
    backoff_.reset();
    retryAt_ = now;
  }
  if (!enabled_) return;
  if (!wifiUp) {
    if (link_.load() == LinkState::Ok) {
      store_->setSourceOnline(Source::Mqtt, false);
      link_ = LinkState::Error;
    }
    return;
  }
  if (!client_.connected()) {
    if (link_.load() == LinkState::Ok) {
      PCD_LOGW("mqtt", "connection lost");
      store_->setSourceOnline(Source::Mqtt, false);
      link_ = LinkState::Error;
      retryAt_ = now + backoff_.next(esp_random());
      Out o;
      while (outbox_.pop(o, 0))
        if (onResult_) onResult_(o.reqId, ResultKind::Expired, "MQTT connection lost");
    }
    if ((int32_t)(now - retryAt_) >= 0) connect(now);
    return;
  }
  client_.loop();
  Out o;
  while (outbox_.pop(o, 0)) {
    JsonDocument a;
    deserializeJson(a, o.json);
    std::string topic = a["topic"] | "";
    std::string payload;
    if (a["payload"].is<const char*>()) payload = a["payload"].as<const char*>();
    else if (!a["payload"].isNull()) serializeJson(a["payload"], payload);
    bool retain = a["retain"] | false;
    bool ok = client_.publish(topic.c_str(), (const uint8_t*)payload.data(), payload.size(), retain);
    if (onResult_) onResult_(o.reqId, ok ? ResultKind::Sent : ResultKind::Failed, ok ? "published (QoS 0)" : "publish failed");
  }
}

void MqttClient::onMessage(char* topic, uint8_t* payload, unsigned int len) {
  std::string value((const char*)payload, len > 512 ? 512 : len);
  std::string attrs = "{}";
  if (!value.empty() && value[0] == '{') {
    // JSON payloads: keep them as attributes so widgets can bind to fields.
    attrs = trimAttributes(value);
  }
  store_->update(std::string("mqtt:") + topic, value, attrs, "", 0, millis());
}

}  // namespace pcd
