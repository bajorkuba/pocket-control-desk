// Parsing, validation and migration of the JSON configuration.
#pragma once

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "pcd/Config.h"

namespace pcd {

struct Issue {
  bool error = true;
  std::string path;     // JSON path, e.g. profiles[0].pages[2].widgets[1].action
  std::string message;
};

class Report {
 public:
  void error(const std::string& path, const std::string& msg) { add(true, path, msg); }
  void warn(const std::string& path, const std::string& msg) { add(false, path, msg); }
  bool ok() const { return errors_ == 0; }
  size_t errorCount() const { return errors_; }
  size_t warningCount() const { return issues_.size() - errors_; }
  const std::vector<Issue>& issues() const { return issues_; }
  std::string summary(size_t maxItems = 5) const;
  void clear() { issues_.clear(); errors_ = 0; }

 private:
  void add(bool err, const std::string& path, const std::string& msg);
  std::vector<Issue> issues_;
  size_t errors_ = 0;
  static constexpr size_t kMaxIssues = 64;
};

// Upgrades older documents in place to kSchemaVersion. Returns the version the
// document had before migration (0 when it carried no version).
int migrateConfig(JsonDocument& doc, Report& report);

// Parse + validate. On error `out` is left in an unspecified state; callers keep
// their previous configuration (the firmware never applies an invalid config).
bool parseConfig(JsonDocument& doc, Config& out, Report& report);
bool parseConfigJson(const char* json, size_t len, Config& out, Report& report);

// Validates a single action object (also used for web "test button" requests).
bool validateAction(JsonVariantConst action, const Config& cfg, const std::string& path, Report& report,
                    int depth = 0);

// Nesting limit used for configuration documents (ArduinoJson default is 10).
constexpr uint8_t kConfigNestingLimit = 24;

// Built-in device settings page (rendered for pages with kind "settings").
const Page& builtinSettingsPage();

// Applies a layout preset name ("1x1", "2x2", "3x2", "2x3", "4+1", "sensor", "mixed", "sliders").
bool layoutPreset(const std::string& name, uint8_t& cols, uint8_t& rows);

}  // namespace pcd
