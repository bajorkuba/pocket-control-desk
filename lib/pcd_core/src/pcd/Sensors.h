// Portable logic for the Port A units: hand-height filtering for the ToF
// sensor and tag debouncing for the NFC reader. No Arduino dependencies.
#pragma once

#include <cstdint>
#include <string>

#include "pcd/Config.h"

namespace pcd {

// Upper-case hex without separators ("04:a2:b3" -> "04A2B3"). Returns "" when
// the input is not 4, 7 or 10 bytes of hex (the ISO 14443 UID lengths).
std::string normalizeUid(const std::string& raw);

struct HandState {
  bool present = false;  // a hand is within [min_cm, max_cm] (with a small margin)
  float cm = 0;          // filtered distance while present
  float value = 0;       // 0..1 across the configured range (inverted if asked)
};

// Median-of-3 then exponential smoothing. Readings outside the range (the
// ceiling, the floor, nothing) do not move the value; after `timeoutMs` of them
// the hand counts as gone and the filter starts fresh on the next reading.
class HandFilter {
 public:
  void configure(const TofConfig& c);
  // valid = the sensor produced a usable range for this sample.
  const HandState& update(bool valid, float cm, uint32_t nowMs);
  const HandState& state() const { return st_; }
  void reset();

 private:
  float minCm_ = 0, maxCm_ = 120, smoothing_ = 0.35f;
  bool invert_ = false;
  uint32_t timeoutMs_ = 400, lastSeen_ = 0;
  float hist_[3] = {0, 0, 0};
  int n_ = 0;
  float ema_ = 0;
  bool haveEma_ = false;
  HandState st_;
};

// The value an OSC output sends for the current state (min..max mapping and the
// output's when_absent rule). Returns false when nothing should be sent (hold).
bool handOutputValue(const HandOutput& o, const HandState& s, float& out);

// One trigger per tag presentation: a tag that stays on the reader fires once;
// it fires again only after it has been away for `repeatMs` (or another tag came).
class TagDebouncer {
 public:
  void setRepeatMs(uint32_t ms) { repeatMs_ = ms; }
  // Call on every poll with the tag in the field ("" = none). Returns true when
  // `uid` should trigger now.
  bool poll(const std::string& uid, uint32_t nowMs);

 private:
  uint32_t repeatMs_ = 2000, lastSeen_ = 0;
  std::string current_;
};

}  // namespace pcd
