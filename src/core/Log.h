// Thread-safe logging to Serial and an in-memory ring buffer (served at /api/logs).
// Never log secrets: tokens and passwords must not be passed to these macros.
#pragma once

#include <cstdarg>
#include <cstddef>
#include <string>

namespace pcd {
namespace log {

enum Level : int { kError = 1, kWarn = 2, kInfo = 3, kDebug = 4 };

void begin(size_t ringBytes = 8192);
void setLevel(int level);
void write(Level level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
// Most recent log text (oldest first), at most maxBytes.
std::string recent(size_t maxBytes = 8192);

}  // namespace log
}  // namespace pcd

#ifndef PCD_LOG_LEVEL
#define PCD_LOG_LEVEL 3
#endif

#define PCD_LOGE(tag, ...) ::pcd::log::write(::pcd::log::kError, tag, __VA_ARGS__)
#define PCD_LOGW(tag, ...) ::pcd::log::write(::pcd::log::kWarn, tag, __VA_ARGS__)
#define PCD_LOGI(tag, ...) ::pcd::log::write(::pcd::log::kInfo, tag, __VA_ARGS__)
#define PCD_LOGD(tag, ...) ::pcd::log::write(::pcd::log::kDebug, tag, __VA_ARGS__)
