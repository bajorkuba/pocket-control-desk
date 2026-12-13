#include "core/Log.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstdio>

namespace pcd {
namespace log {

namespace {
char* ring_ = nullptr;
size_t cap_ = 0, head_ = 0, used_ = 0;
int level_ = PCD_LOG_LEVEL;
SemaphoreHandle_t mu_ = nullptr;

void ringAppend(const char* s, size_t n) {
  if (!ring_ || !cap_) return;
  for (size_t i = 0; i < n; ++i) {
    ring_[head_] = s[i];
    head_ = (head_ + 1) % cap_;
    if (used_ < cap_) ++used_;
  }
}
}  // namespace

void begin(size_t ringBytes) {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  if (!ring_) {
    ring_ = (char*)heap_caps_malloc(ringBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ring_) ring_ = (char*)malloc(ringBytes / 4), ringBytes /= 4;
    cap_ = ring_ ? ringBytes : 0;
  }
}

void setLevel(int level) { level_ = level; }

void write(Level level, const char* tag, const char* fmt, ...) {
  if (level > level_) return;
  char msg[256];
  static const char kLetters[] = "?EWID";
  uint32_t ms = millis();
  int n = std::snprintf(msg, sizeof(msg), "[%6lu.%03lu] %c %-6s ", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000),
                        kLetters[level < 5 ? level : 0], tag);
  if (n < 0) return;
  va_list ap;
  va_start(ap, fmt);
  int m = std::vsnprintf(msg + n, sizeof(msg) - n - 1, fmt, ap);
  va_end(ap);
  size_t len = (size_t)n + (m < 0 ? 0 : (size_t)m);
  if (len > sizeof(msg) - 2) len = sizeof(msg) - 2;
  msg[len++] = '\n';
  msg[len] = 0;
  if (mu_ && xSemaphoreTake(mu_, pdMS_TO_TICKS(20)) == pdTRUE) {
    Serial.write((const uint8_t*)msg, len);
    ringAppend(msg, len);
    xSemaphoreGive(mu_);
  } else {
    Serial.write((const uint8_t*)msg, len);
  }
}

std::string recent(size_t maxBytes) {
  std::string out;
  if (!mu_ || xSemaphoreTake(mu_, pdMS_TO_TICKS(100)) != pdTRUE) return out;
  size_t n = used_ < maxBytes ? used_ : maxBytes;
  out.reserve(n);
  size_t start = (head_ + cap_ - n) % (cap_ ? cap_ : 1);
  for (size_t i = 0; i < n; ++i) out += ring_[(start + i) % cap_];
  xSemaphoreGive(mu_);
  // Drop a partial first line.
  size_t nl = out.find('\n');
  if (n == maxBytes && nl != std::string::npos) out.erase(0, nl + 1);
  return out;
}

}  // namespace log
}  // namespace pcd
