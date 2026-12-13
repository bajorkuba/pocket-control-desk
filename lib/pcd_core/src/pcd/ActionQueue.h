// Bounded, thread-safe action pipeline between the UI task and the workers.
//
// Safety rules for live events (docs/ARCHITECTURE.md "Action pipeline"):
//  * the queue is bounded; when full, new actions are rejected (never block the UI);
//  * every request carries a TTL; anything older is dropped, never executed late;
//  * the queue is flushed when a backend disconnects, so nothing is replayed
//    after a reconnect;
//  * a repeated press of the same control within the de-duplication window is
//    rejected as a duplicate;
//  * nothing is ever retried automatically.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "pcd/Config.h"

namespace pcd {

template <typename T>
class BoundedQueue {
 public:
  explicit BoundedQueue(size_t capacity) : cap_(capacity) {}
  bool push(T&& v) {
    {
      std::lock_guard<std::mutex> l(mu_);
      if (q_.size() >= cap_) return false;
      q_.push_back(std::move(v));
    }
    cv_.notify_one();
    return true;
  }
  bool pop(T& out, uint32_t waitMs) {
    std::unique_lock<std::mutex> l(mu_);
    if (q_.empty() && waitMs) cv_.wait_for(l, std::chrono::milliseconds(waitMs), [this] { return !q_.empty(); });
    if (q_.empty()) return false;
    out = std::move(q_.front());
    q_.pop_front();
    return true;
  }
  size_t size() const {
    std::lock_guard<std::mutex> l(mu_);
    return q_.size();
  }
  void clear() {
    std::lock_guard<std::mutex> l(mu_);
    q_.clear();
  }

 private:
  size_t cap_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::deque<T> q_;
};

enum class ActionPhase : uint8_t { Trigger, Down, Up };

struct ActionRequest {
  uint32_t id = 0;
  uint32_t enqueuedMs = 0;
  uint32_t ttlMs = 2500;
  std::string widgetKey;      // "<profile>/<page>/<widget>" (feedback + de-dup)
  ActionType type = ActionType::None;
  ActionPhase phase = ActionPhase::Trigger;
  std::string json;           // action definition with UI placeholders expanded
  bool fromWeb = false;       // "test button" in the configurator
};

enum class ResultKind : uint8_t {
  Sent,      // handed to the network (no acknowledgement possible, e.g. UDP/OSC)
  Acked,     // the backend accepted/executed the command (HTTP 2xx, HA result ok)
  Failed,    // error (network, auth, HTTP status, backend error)
  Expired,   // dropped because it was too old or the backend went away
  Rejected   // never sent (queue full, duplicate, offline, demo isolation)
};
const char* resultKindName(ResultKind k);

struct ActionResult {
  uint32_t id = 0;
  ResultKind kind = ResultKind::Failed;
  std::string message;
  bool fromWeb = false;
};

class ActionQueue {
 public:
  enum class Push : uint8_t { Ok, Full, Duplicate };
  explicit ActionQueue(size_t capacity = 16) : cap_(capacity) {}

  Push push(ActionRequest req, uint32_t nowMs, uint32_t dedupeWindowMs = 300);
  // Pops the next non-expired request. Expired requests are appended to `expired`.
  bool pop(ActionRequest& out, uint32_t nowMs, uint32_t waitMs, std::vector<ActionRequest>* expired);
  // Drops everything still queued (backend disconnected / config reload).
  void flush(std::vector<ActionRequest>* dropped);
  // Drops queued requests of one action type (e.g. all HA calls when HA drops).
  void flushType(ActionType t, std::vector<ActionRequest>* dropped);
  size_t size() const;

  // Monotonic identifiers for requests.
  uint32_t nextId();

 private:
  size_t cap_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::deque<ActionRequest> q_;
  struct Recent {
    std::string key;
    ActionPhase phase;
    uint32_t at;
  };
  std::deque<Recent> recent_;
  uint32_t nextId_ = 1;
};

}  // namespace pcd
