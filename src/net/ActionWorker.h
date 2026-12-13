// Action worker task: executes queued actions off the UI task.
//
// * demo mode: every action goes to the demo model, nothing touches the network
// * expired requests are reported as "expired" and never executed
// * no automatic retries (non-idempotent event triggers must not fire twice)
// * async backends (Home Assistant, MQTT, OBS) report their result later with
//   the same request id; sequences wait for each step's result
#pragma once

#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "integrations/HomeAssistant.h"
#include "integrations/Mqtt.h"
#include "integrations/Obs.h"
#include "pcd/ActionQueue.h"
#include "pcd/Config.h"
#include "storage/SecretStore.h"

namespace pcd {

// Lets a caller wait for the result of one request id (used by sequences).
class ResultWaiter {
 public:
  void expect(uint32_t id);
  bool deliver(uint32_t id, ResultKind kind, const std::string& msg);  // false if nobody waits
  bool wait(uint32_t id, uint32_t timeoutMs, ResultKind& kind, std::string& msg);

 private:
  struct Slot {
    bool done = false;
    ResultKind kind = ResultKind::Failed;
    std::string msg;
  };
  std::mutex mu_;
  std::condition_variable cv_;
  std::map<uint32_t, Slot> slots_;
};

class ActionWorker {
 public:
  struct Env {
    ActionQueue* queue = nullptr;
    ResultWaiter* waiter = nullptr;
    ResultFn report;  // final results (routes to waiter or UI)
    std::function<std::shared_ptr<const Config>()> config;
    SecretStore* secrets = nullptr;
    HaClient* ha = nullptr;
    MqttClient* mqtt = nullptr;
    ObsClient* obs = nullptr;
    std::function<bool()> demo;
    std::function<ResultKind(const std::string& json, ActionPhase phase, std::string& msg, uint32_t& latencyMs)> demoExec;
    std::function<bool()> wifiUp;
    std::function<void(const std::string& json)> uiCommand;  // nav/local steps of sequences
    std::string hostname;
  };
  void start(const Env& env);

  // Synchronous building blocks (also used by unit tests on target).
  static std::string companionPath(const std::string& json, ActionPhase phase, std::string* error);

 private:
  static void taskFn(void* arg);
  void run();
  // Returns true if the result is already known (sync), false if it will be reported asynchronously.
  bool exec(uint32_t id, const std::string& json, ActionType type, ActionPhase phase, int depth, ResultKind& kind,
            std::string& msg);
  ResultKind execSequence(const std::string& json, int depth, std::string& msg);
  ResultKind execHttp(const std::string& json, const Config& cfg, std::string& msg);
  ResultKind execCompanion(const std::string& json, ActionPhase phase, const Config& cfg, std::string& msg);
  ResultKind execOsc(const std::string& json, const Config& cfg, std::string& msg);
  ResultKind execSocket(const std::string& json, bool tcp, const Config& cfg, std::string& msg);
  ResultKind execGateway(const std::string& json, const Config& cfg, std::string& msg);
  bool secretLookup(const std::string& name, std::string& out);
  Env env_;
};

}  // namespace pcd
