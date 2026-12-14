// MQTT client (PubSubClient, network task only).
// * publish actions (QoS 0 -> reported as "sent", MQTT 3.1.1 QoS 0 has no ack)
// * "mqtt:<topic>" entities: subscribed topics feed the StateStore
// * last will: <base_topic>/<hostname>/status = offline (retained)
#pragma once

#include <NetworkClientSecure.h>
#include <PubSubClient.h>
#include <WiFi.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "integrations/HomeAssistant.h"

namespace pcd {

class MqttClient {
 public:
  struct Settings {
    MqttConfig cfg;
    std::string user, password, hostname;
    std::vector<std::string> topics;  // without the "mqtt:" prefix
  };
  void begin(StateStore* store, ResultFn onResult);
  void configure(const Settings& s);
  void loop(uint32_t nowMs, bool wifiUp);
  bool submit(uint32_t reqId, const std::string& actionJson, std::string& error);
  LinkState link() const;
  std::string statusText() const;

 private:
  void connect(uint32_t now);
  void onMessage(char* topic, uint8_t* payload, unsigned int len);
  StateStore* store_ = nullptr;
  ResultFn onResult_;
  std::unique_ptr<WiFiClient> plain_;
  std::unique_ptr<NetworkClientSecure> secure_;
  PubSubClient client_;
  Settings s_;
  std::string ca_, statusTopic_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
  bool reconfigure_ = false, enabled_ = false;
  std::atomic<LinkState> link_{LinkState::Off};
  std::string lastError_;
  Backoff backoff_{2000, 60000};
  uint32_t retryAt_ = 0;
  struct Out {
    uint32_t reqId;
    std::string json;
  };
  BoundedQueue<Out> outbox_{16};
};

}  // namespace pcd
