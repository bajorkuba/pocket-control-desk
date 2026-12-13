// Per-widget feedback state machine (UI task only, not thread-safe by design).
//
// It keeps "the command was sent / acknowledged" strictly separate from "the
// device state was observed to change":
//
//   Pending --Sent------> Sent ---------------------------------> Idle
//   Pending --Acked-----> Acked --(bound entity changed)--------> Confirmed
//                              \--(no change within timeout)----> Unconfirmed
//   Pending --Failed/Expired/Rejected---------------------------> Failed
//   Pending --(no result within ack timeout)--------------------> Failed
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pcd/ActionQueue.h"

namespace pcd {

enum class Feedback : uint8_t { Idle, Pending, Sent, Acked, Confirmed, Unconfirmed, Failed };
const char* feedbackName(Feedback f);

struct TrackerEvent {
  std::string widgetKey;
  Feedback feedback = Feedback::Idle;
  std::string message;
};

class ActionTracker {
 public:
  struct Timing {
    uint32_t ackTimeoutMs = 6000;      // no result at all -> failed
    uint32_t sentDisplayMs = 900;
    uint32_t ackedDisplayMs = 1200;    // stateless actions (scene, script, Companion)
    uint32_t confirmedDisplayMs = 1200;
    uint32_t unconfirmedDisplayMs = 3000;
    uint32_t failedDisplayMs = 3500;
  };
  void setTiming(const Timing& t) { timing_ = t; }

  // Start tracking. `entity` empty or expectChange == false -> ack is terminal.
  void begin(const std::string& widgetKey, uint32_t requestId, const std::string& entity, uint32_t entityRevAtSend,
             bool expectChange, uint32_t confirmTimeoutMs, uint32_t nowMs);
  // Result from the worker / network task. Emits a transition event if relevant.
  bool onResult(uint32_t requestId, ResultKind kind, const std::string& message, uint32_t nowMs, TrackerEvent* ev);
  // Called with the current revision of a bound entity.
  bool onEntityRevision(const std::string& entity, uint32_t rev, uint32_t nowMs, std::vector<TrackerEvent>* evs);
  // Timeouts and expiry of transient states.
  void tick(uint32_t nowMs, std::vector<TrackerEvent>* evs);

  Feedback get(const std::string& widgetKey) const;
  std::string message(const std::string& widgetKey) const;
  // True while a command for this widget is in flight (used to block double taps).
  bool busy(const std::string& widgetKey) const;
  bool anyActive() const { return !entries_.empty(); }
  std::vector<std::string> trackedEntities() const;
  void clear() { entries_.clear(); }

 private:
  struct Entry {
    std::string key, entity, message;
    uint32_t reqId = 0, sinceMs = 0, rev0 = 0, confirmTimeoutMs = 0;
    bool expectChange = false;
    Feedback fb = Feedback::Pending;
  };
  Entry* find(const std::string& key);
  const Entry* find(const std::string& key) const;
  std::vector<Entry> entries_;
  Timing timing_;
};

}  // namespace pcd
