#include "pcd/ActionTracker.h"

#include "pcd/Util.h"

namespace pcd {

const char* feedbackName(Feedback f) {
  switch (f) {
    case Feedback::Idle: return "idle";
    case Feedback::Pending: return "pending";
    case Feedback::Sent: return "sent";
    case Feedback::Acked: return "acknowledged";
    case Feedback::Confirmed: return "confirmed";
    case Feedback::Unconfirmed: return "unconfirmed";
    case Feedback::Failed: return "failed";
  }
  return "?";
}

ActionTracker::Entry* ActionTracker::find(const std::string& key) {
  for (auto& e : entries_)
    if (e.key == key) return &e;
  return nullptr;
}

const ActionTracker::Entry* ActionTracker::find(const std::string& key) const {
  for (const auto& e : entries_)
    if (e.key == key) return &e;
  return nullptr;
}

void ActionTracker::begin(const std::string& key, uint32_t reqId, const std::string& entity, uint32_t rev0,
                          bool expectChange, uint32_t confirmTimeoutMs, uint32_t now) {
  Entry* e = find(key);
  if (!e) {
    entries_.push_back(Entry());
    e = &entries_.back();
  }
  e->key = key;
  e->entity = entity;
  e->reqId = reqId;
  e->rev0 = rev0;
  e->expectChange = expectChange && !entity.empty();
  e->confirmTimeoutMs = confirmTimeoutMs ? confirmTimeoutMs : 5000;
  e->sinceMs = now;
  e->fb = Feedback::Pending;
  e->message.clear();
}

bool ActionTracker::onResult(uint32_t reqId, ResultKind kind, const std::string& msg, uint32_t now, TrackerEvent* ev) {
  for (auto& e : entries_) {
    if (e.reqId != reqId || e.fb != Feedback::Pending) continue;
    switch (kind) {
      case ResultKind::Sent: e.fb = Feedback::Sent; break;
      case ResultKind::Acked: e.fb = Feedback::Acked; break;
      default: e.fb = Feedback::Failed; break;
    }
    e.message = msg;
    e.sinceMs = now;
    if (ev) {
      ev->widgetKey = e.key;
      ev->feedback = e.fb;
      ev->message = msg;
    }
    return true;
  }
  return false;
}

bool ActionTracker::onEntityRevision(const std::string& entity, uint32_t rev, uint32_t now,
                                     std::vector<TrackerEvent>* evs) {
  bool any = false;
  for (auto& e : entries_) {
    if (!e.expectChange || e.entity != entity) continue;
    // A state report that arrives after the command was sent confirms it,
    // even if it arrives before the HA "result" message.
    if ((e.fb == Feedback::Acked || e.fb == Feedback::Pending) && rev != e.rev0) {
      e.fb = Feedback::Confirmed;
      e.sinceMs = now;
      e.message.clear();
      any = true;
      if (evs) evs->push_back(TrackerEvent{e.key, e.fb, ""});
    }
  }
  return any;
}

void ActionTracker::tick(uint32_t now, std::vector<TrackerEvent>* evs) {
  for (auto it = entries_.begin(); it != entries_.end();) {
    Entry& e = *it;
    uint32_t age = elapsedMs(now, e.sinceMs);
    bool erase = false;
    switch (e.fb) {
      case Feedback::Pending:
        if (age > timing_.ackTimeoutMs) {
          e.fb = Feedback::Failed;
          e.message = "no response";
          e.sinceMs = now;
          if (evs) evs->push_back(TrackerEvent{e.key, e.fb, e.message});
        }
        break;
      case Feedback::Acked:
        if (!e.expectChange) {
          erase = age > timing_.ackedDisplayMs;
        } else if (age > e.confirmTimeoutMs) {
          e.fb = Feedback::Unconfirmed;
          e.message = "no state change";
          e.sinceMs = now;
          if (evs) evs->push_back(TrackerEvent{e.key, e.fb, e.message});
        }
        break;
      case Feedback::Sent: erase = age > timing_.sentDisplayMs; break;
      case Feedback::Confirmed: erase = age > timing_.confirmedDisplayMs; break;
      case Feedback::Unconfirmed: erase = age > timing_.unconfirmedDisplayMs; break;
      case Feedback::Failed: erase = age > timing_.failedDisplayMs; break;
      case Feedback::Idle: erase = true; break;
    }
    if (erase) {
      if (evs) evs->push_back(TrackerEvent{e.key, Feedback::Idle, ""});
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
}

Feedback ActionTracker::get(const std::string& key) const {
  const Entry* e = find(key);
  return e ? e->fb : Feedback::Idle;
}

std::string ActionTracker::message(const std::string& key) const {
  const Entry* e = find(key);
  return e ? e->message : std::string();
}

bool ActionTracker::busy(const std::string& key) const {
  const Entry* e = find(key);
  return e && (e->fb == Feedback::Pending || (e->fb == Feedback::Acked && e->expectChange));
}

std::vector<std::string> ActionTracker::trackedEntities() const {
  std::vector<std::string> out;
  for (const auto& e : entries_)
    if (e.expectChange && (e.fb == Feedback::Pending || e.fb == Feedback::Acked)) out.push_back(e.entity);
  return out;
}

}  // namespace pcd
