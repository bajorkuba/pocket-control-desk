// Memory monitoring, reset reasons and boot-loop detection (safe mode / rollback).
#pragma once

#include <cstdint>
#include <string>

namespace pcd {

struct MemStats {
  uint32_t heapFree = 0, heapMinFree = 0, heapLargest = 0;
  uint32_t psramFree = 0, psramTotal = 0;
};

class SysMon {
 public:
  // Call first thing in setup(). Counts consecutive early crashes.
  void begin();
  // Call once the device has run stably for a while (clears the crash counter).
  void markStable();
  bool safeMode() const { return safeMode_; }
  uint8_t crashCount() const { return crashes_; }
  const char* resetReason() const { return resetReason_; }
  MemStats mem() const;
  void tick(uint32_t nowMs);  // periodic low-memory warnings
  uint32_t lowestHeapSeen() const { return lowest_; }

 private:
  bool safeMode_ = false;
  uint8_t crashes_ = 0;
  const char* resetReason_ = "unknown";
  uint32_t lastTick_ = 0, lowest_ = 0xFFFFFFFF;
};

}  // namespace pcd
