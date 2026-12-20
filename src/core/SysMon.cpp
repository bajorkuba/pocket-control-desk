#include "core/SysMon.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include "core/Log.h"

namespace pcd {

// Survives software resets and panics, cleared on power-on.
RTC_NOINIT_ATTR static uint32_t s_bootMagic;
RTC_NOINIT_ATTR static uint8_t s_crashes;

static constexpr uint32_t kMagic = 0x50434442;  // "PCDB"
static constexpr uint8_t kSafeModeAfter = 3;

void SysMon::begin() {
  esp_reset_reason_t r = esp_reset_reason();
  switch (r) {
    case ESP_RST_POWERON: resetReason_ = "power-on"; break;
    case ESP_RST_SW: resetReason_ = "software"; break;
    case ESP_RST_PANIC: resetReason_ = "panic"; break;
    case ESP_RST_INT_WDT: resetReason_ = "interrupt watchdog"; break;
    case ESP_RST_TASK_WDT: resetReason_ = "task watchdog"; break;
    case ESP_RST_WDT: resetReason_ = "watchdog"; break;
    case ESP_RST_DEEPSLEEP: resetReason_ = "deep sleep"; break;
    case ESP_RST_BROWNOUT: resetReason_ = "brownout"; break;
    default: resetReason_ = "other"; break;
  }
  if (s_bootMagic != kMagic || r == ESP_RST_POWERON || r == ESP_RST_DEEPSLEEP) {
    s_bootMagic = kMagic;
    s_crashes = 0;
  }
  bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
  if (crash && s_crashes < 250) ++s_crashes;
  crashes_ = s_crashes;
  safeMode_ = crashes_ >= kSafeModeAfter;
}

void SysMon::markStable() {
  s_crashes = 0;
  crashes_ = 0;
}

MemStats SysMon::mem() const {
  MemStats m;
  m.heapFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  m.heapMinFree = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  m.heapLargest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  m.psramFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  m.psramTotal = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
  return m;
}

void SysMon::tick(uint32_t now) {
  if (now - lastTick_ < 10000) return;
  lastTick_ = now;
  MemStats m = mem();
  static bool reported = false;
  if (!reported) {
    reported = true;
    PCD_LOGI("sys", "memory: internal free=%u largest=%u, PSRAM free=%u of %u", (unsigned)m.heapFree,
             (unsigned)m.heapLargest, (unsigned)m.psramFree, (unsigned)m.psramTotal);
  }
  if (m.heapFree < lowest_) lowest_ = m.heapFree;
  if (m.heapFree < 24 * 1024 || m.heapLargest < 8 * 1024)
    PCD_LOGW("sys", "low internal heap: free=%u largest=%u", (unsigned)m.heapFree, (unsigned)m.heapLargest);
}

}  // namespace pcd
