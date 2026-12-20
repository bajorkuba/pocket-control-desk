// Home Assistant WebSocket client (network task) + REST helpers (fetch task).
//
// Live updates: one `subscribe_trigger` (platform: state) per chunk of tracked
// entities, which fires on state AND attribute changes, so widgets follow
// devices controlled from the HA app or the device itself.
// Initial state / resync: REST GET /api/states/<entity_id> per entity after
// every (re)connect, performed by the fetch task.
// Commands: `call_service`. The HA "result" message is an acknowledgement
// that the action ran; the actual device state is only trusted once the
// subscribed state change arrives (see ActionTracker).
#pragma once

#include <WebSocketsClient.h>

#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "pcd/ActionQueue.h"
#include "pcd/Config.h"
#include "pcd/StateStore.h"
#include "pcd/Util.h"
#include "ui/UiTypes.h"

namespace pcd {

using ResultFn = std::function<void(uint32_t id, ResultKind kind, const std::string& msg)>;

class HaClient {
 public:
  struct Settings {
    HaConfig cfg;
    std::string token;
    std::vector<std::string> entities;  // tracked HA entity ids
    uint32_t httpTimeoutMs = 3000;
  };

  void begin(StateStore* store, ResultFn onResult);
  void configure(const Settings& s);              // any task; applied on the net task
  void loop(uint32_t nowMs, bool wifiUp);          // network task
  bool submit(uint32_t reqId, const std::string& actionJson, std::string& error);  // any task

  LinkState link() const;
  std::string statusText() const;
  std::string version() const;
  bool ready() const { return state_.load() == State::Ready; }
  bool enabled() const;

  // Fetch task: returns true once per (re)connect when a full resync is due.
  bool takeSyncRequest();
  // Fetch task: true once per failure streak when the WebSocket never opened;
  // the app then probes the REST API and reports what it found (setDiagnosis).
  bool takeProbeRequest() { return probeRequested_.exchange(false); }
  void setDiagnosis(const std::string& d);
  Settings settings() const;  // copy (thread-safe)

 private:
  enum class State : uint8_t { Disabled, NoToken, Idle, Connecting, Authenticating, Subscribing, Ready, AuthFailed };
  void onEvent(WStype_t type, uint8_t* payload, size_t len);
  void handleText(const char* data, size_t len);
  void disconnected(const char* why);
  void failAllPending(const char* why);
  void start(uint32_t now);
  void sendJson(const std::string& s);

  WebSocketsClient ws_;
  StateStore* store_ = nullptr;
  ResultFn onResult_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
  Settings s_;
  bool reconfigure_ = false;
  std::atomic<State> state_{State::Disabled};
  std::string lastError_, haVersion_;
  bool started_ = false;
  uint32_t nextId_ = 1;
  std::vector<uint32_t> subIds_;
  size_t subsOk_ = 0;
  uint32_t lastPing_ = 0, pingId_ = 0, pingSent_ = 0, connectedAt_ = 0;
  struct Pending {
    uint32_t reqId, sentAt;
  };
  std::map<uint32_t, Pending> pending_;  // HA message id -> request
  struct Out {
    uint32_t reqId;
    std::string json;
  };
  BoundedQueue<Out> outbox_{16};
  std::atomic<bool> syncRequested_{false};
  std::atomic<bool> probeRequested_{false};
  bool probedThisStreak_ = false;
  std::string diag_;
  Backoff backoff_{2000, 120000};
  uint32_t retryAt_ = 0;
  std::string caPem_;
};

}  // namespace pcd
