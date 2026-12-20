#include "pcd/Sensors.h"

#include <algorithm>
#include <cctype>

namespace pcd {

std::string normalizeUid(const std::string& raw) {
  std::string out;
  for (char ch : raw) {
    if (ch == ':' || ch == '-' || ch == ' ') continue;
    if (!std::isxdigit(static_cast<unsigned char>(ch))) return "";
    out += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  }
  size_t bytes = out.size() / 2;
  if (out.size() % 2 || !(bytes == 4 || bytes == 7 || bytes == 10)) return "";
  return out;
}

void HandFilter::configure(const TofConfig& c) {
  minCm_ = c.minCm;
  maxCm_ = c.maxCm;
  smoothing_ = std::min(std::max(c.smoothing, 0.0f), 0.95f);
  invert_ = c.invert;
  timeoutMs_ = c.timeoutMs;
  reset();
}

void HandFilter::reset() {
  n_ = 0;
  haveEma_ = false;
  st_ = HandState();
}

const HandState& HandFilter::update(bool valid, float cm, uint32_t now) {
  // Margins: a hand resting on the sensor reads a few cm short of 0, and a hand
  // just above the top of the range should still count (clamped to 1).
  bool inRange = valid && cm >= minCm_ - 3.0f && cm <= maxCm_ + 8.0f;
  if (!inRange) {
    if (st_.present && now - lastSeen_ > timeoutMs_) {
      st_.present = false;
      n_ = 0;
      haveEma_ = false;
    }
    return st_;
  }
  lastSeen_ = now;
  hist_[n_ % 3] = cm;
  ++n_;
  float med = cm;
  if (n_ >= 3) {
    float a = hist_[0], b = hist_[1], c = hist_[2];
    med = std::max(std::min(a, b), std::min(std::max(a, b), c));
  }
  ema_ = haveEma_ ? ema_ + (1.0f - smoothing_) * (med - ema_) : med;
  haveEma_ = true;
  float v = (ema_ - minCm_) / (maxCm_ - minCm_);
  v = std::min(std::max(v, 0.0f), 1.0f);
  st_.present = true;
  st_.cm = ema_;
  st_.value = invert_ ? 1.0f - v : v;
  return st_;
}

bool handOutputValue(const HandOutput& o, const HandState& s, float& out) {
  float v;
  if (s.present) {
    v = s.value;
  } else {
    switch (o.whenAbsent) {
      case HandOutput::Absent::Hold: return false;
      case HandOutput::Absent::Max: v = 1.0f; break;
      default: v = 0.0f; break;
    }
  }
  out = o.min + (o.max - o.min) * v;
  return true;
}

bool TagDebouncer::poll(const std::string& uid, uint32_t now) {
  if (uid.empty()) {
    // Keep `current_` so a quick lift-and-replace of the same tag stays silent.
    if (!current_.empty() && now - lastSeen_ > repeatMs_) current_.clear();
    return false;
  }
  bool fire = uid != current_ || now - lastSeen_ > repeatMs_;
  current_ = uid;
  lastSeen_ = now;
  return fire;
}

}  // namespace pcd
