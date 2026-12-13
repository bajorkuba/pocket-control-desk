#include "pcd/ActionQueue.h"

#include "pcd/Util.h"

namespace pcd {

const char* resultKindName(ResultKind k) {
  switch (k) {
    case ResultKind::Sent: return "sent";
    case ResultKind::Acked: return "acknowledged";
    case ResultKind::Failed: return "failed";
    case ResultKind::Expired: return "expired";
    case ResultKind::Rejected: return "rejected";
  }
  return "?";
}

uint32_t ActionQueue::nextId() {
  std::lock_guard<std::mutex> l(mu_);
  uint32_t id = nextId_++;
  if (nextId_ == 0) nextId_ = 1;
  return id;
}

ActionQueue::Push ActionQueue::push(ActionRequest req, uint32_t now, uint32_t dedupeWindowMs) {
  {
    std::lock_guard<std::mutex> l(mu_);
    while (!recent_.empty() && elapsedMs(now, recent_.front().at) > 5000) recent_.pop_front();
    if (!req.widgetKey.empty() && dedupeWindowMs) {
      for (const auto& r : recent_) {
        if (r.key == req.widgetKey && r.phase == req.phase && elapsedMs(now, r.at) < dedupeWindowMs) return Push::Duplicate;
      }
    }
    if (q_.size() >= cap_) return Push::Full;
    req.enqueuedMs = now;
    if (!req.widgetKey.empty()) {
      recent_.push_back(Recent{req.widgetKey, req.phase, now});
      if (recent_.size() > 32) recent_.pop_front();
    }
    q_.push_back(std::move(req));
  }
  cv_.notify_one();
  return Push::Ok;
}

bool ActionQueue::pop(ActionRequest& out, uint32_t now, uint32_t waitMs, std::vector<ActionRequest>* expired) {
  std::unique_lock<std::mutex> l(mu_);
  if (q_.empty() && waitMs) cv_.wait_for(l, std::chrono::milliseconds(waitMs), [this] { return !q_.empty(); });
  while (!q_.empty()) {
    ActionRequest r = std::move(q_.front());
    q_.pop_front();
    // `now` may be stale after waiting; callers pass a fresh value on the next pop.
    if (r.ttlMs && elapsedMs(now, r.enqueuedMs) > r.ttlMs && (int32_t)(now - r.enqueuedMs) > 0) {
      if (expired) expired->push_back(std::move(r));
      continue;
    }
    out = std::move(r);
    return true;
  }
  return false;
}

void ActionQueue::flush(std::vector<ActionRequest>* dropped) {
  std::lock_guard<std::mutex> l(mu_);
  if (dropped)
    for (auto& r : q_) dropped->push_back(std::move(r));
  q_.clear();
}

void ActionQueue::flushType(ActionType t, std::vector<ActionRequest>* dropped) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto it = q_.begin(); it != q_.end();) {
    if (it->type == t) {
      if (dropped) dropped->push_back(std::move(*it));
      it = q_.erase(it);
    } else {
      ++it;
    }
  }
}

size_t ActionQueue::size() const {
  std::lock_guard<std::mutex> l(mu_);
  return q_.size();
}

}  // namespace pcd
