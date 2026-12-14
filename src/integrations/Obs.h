// obs-websocket v5 client (verified against obs-websocket docs/generated/protocol.md):
// Hello(op 0) -> Identify(op 1, rpcVersion 1, SHA256 challenge auth) ->
// Identified(op 2); Request(op 6) / RequestResponse(op 7); Event(op 5).
// Feeds obs:scene (current program scene), obs:record and obs:stream.
#pragma once

#include <WebSocketsClient.h>

#include <atomic>
#include <map>
#include <string>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "integrations/HomeAssistant.h"

namespace pcd {

class ObsClient {
 public:
  void begin(StateStore* store, ResultFn onResult);
  void configure(const HostTarget& target, const std::string& password);
  void loop(uint32_t nowMs, bool wifiUp);
  bool submit(uint32_t reqId, const std::string& actionJson, std::string& error);
  LinkState link() const { return link_.load(); }
  std::string statusText() const;
  std::string connectionId() const;
  // SHA256 auth string per the protocol (exposed for unit tests on target).
  static std::string authString(const std::string& password, const std::string& salt, const std::string& challenge);

 private:
  void onEvent(WStype_t type, uint8_t* payload, size_t len);
  void handle(const char* data, size_t len);
  void sendRequest(const std::string& type, const std::string& id, const std::string& dataJson);
  void lost(const char* why);
  WebSocketsClient ws_;
  StateStore* store_ = nullptr;
  ResultFn onResult_;
  HostTarget target_;
  std::string password_;
  bool reconfigure_ = false, started_ = false;
  std::atomic<LinkState> link_{LinkState::Off};
  std::string lastError_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
  std::map<std::string, std::pair<uint32_t, uint32_t>> pending_;  // requestId -> (reqId, sentAt)
  struct Out {
    uint32_t reqId;
    std::string json;
  };
  BoundedQueue<Out> outbox_{16};
  Backoff backoff_{2000, 60000};
  uint32_t retryAt_ = 0, startedAt_ = 0;
};

}  // namespace pcd
