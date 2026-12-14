// Configuration persistence on LittleFS with validation and rollback.
//
//   /config/config.json       active configuration (validated before writing)
//   /config/config.prev.json  previous working configuration ("restore previous")
//   embedded default          compiled into the firmware (factory default)
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <functional>
#include <string>
#include <vector>

#include <ArduinoJson.h>

#include "pcd/ConfigParser.h"

namespace pcd {

class ConfigStore {
 public:
  bool begin();  // mounts LittleFS (formats on first use)
  bool mounted() const { return mounted_; }

  // Loads and parses the active configuration. Falls back to the previous one
  // and finally to the embedded default. `source` reports what was used.
  bool load(Config& out, std::string& json, std::string& source, Report& report, bool safeMode);
  // Validates and saves (current becomes previous). Never writes an invalid config.
  bool save(const std::string& json, Config& parsed, Report& report);
  bool restorePrevious(Report& report);
  bool hasPrevious() const;
  // Read-modify-write of the stored JSON (used by on-device setting changes).
  bool patch(const std::function<void(JsonDocument&)>& fn, Report& report);
  void factoryReset();
  static std::string defaultJson();

  bool readFile(const char* path, std::string& out, size_t maxBytes = 256 * 1024) const;
  bool writeFileAtomic(const char* path, const std::string& data);
  size_t totalBytes() const;
  size_t usedBytes() const;

 private:
  bool mounted_ = false;
  SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
};

}  // namespace pcd
