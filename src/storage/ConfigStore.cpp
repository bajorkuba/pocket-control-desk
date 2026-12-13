#include "storage/ConfigStore.h"

#include <LittleFS.h>

#include "core/Log.h"
#include "generated/default_config.h"

namespace pcd {

namespace {
constexpr const char* kCurrent = "/config/config.json";
constexpr const char* kPrevious = "/config/config.prev.json";
constexpr const char* kTmp = "/config/config.tmp";
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

bool ConfigStore::begin() {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  mounted_ = LittleFS.begin(true, "/littlefs", 10, "spiffs");
  if (!mounted_) {
    PCD_LOGE("cfg", "LittleFS mount failed");
    return false;
  }
  if (!LittleFS.exists("/config")) LittleFS.mkdir("/config");
  if (!LittleFS.exists("/icons")) LittleFS.mkdir("/icons");
  if (!LittleFS.exists("/certs")) LittleFS.mkdir("/certs");
  PCD_LOGI("cfg", "LittleFS %u/%u bytes used", (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes());
  return true;
}

std::string ConfigStore::defaultJson() {
  return std::string((const char*)kDefaultConfigJson, kDefaultConfigJsonLen);
}

bool ConfigStore::readFile(const char* path, std::string& out, size_t maxBytes) const {
  out.clear();
  if (!mounted_) return false;
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  size_t n = f.size();
  if (n > maxBytes) {
    f.close();
    return false;
  }
  out.resize(n);
  size_t got = f.read((uint8_t*)&out[0], n);
  f.close();
  out.resize(got);
  return got == n;
}

bool ConfigStore::writeFileAtomic(const char* path, const std::string& data) {
  if (!mounted_) return false;
  std::string tmp = std::string(path) + ".new";
  File f = LittleFS.open(tmp.c_str(), "w");
  if (!f) return false;
  size_t w = f.write((const uint8_t*)data.data(), data.size());
  f.close();
  if (w != data.size()) {
    LittleFS.remove(tmp.c_str());
    return false;
  }
  LittleFS.remove(path);
  return LittleFS.rename(tmp.c_str(), path);
}

bool ConfigStore::load(Config& out, std::string& json, std::string& source, Report& report, bool safeMode) {
  Lock l(mu_);
  struct Candidate {
    const char* path;
    const char* name;
  };
  const Candidate candidates[] = {{kCurrent, "file"}, {kPrevious, "previous"}};
  if (!safeMode) {
    for (const auto& c : candidates) {
      std::string text;
      if (!readFile(c.path, text)) continue;
      Report r;
      Config parsed;
      if (parseConfigJson(text.data(), text.size(), parsed, r)) {
        out = std::move(parsed);
        json = std::move(text);
        source = c.name;
        report = r;
        if (source != "file") PCD_LOGW("cfg", "active configuration invalid, using previous");
        return true;
      }
      PCD_LOGE("cfg", "%s rejected: %s", c.path, r.summary(3).c_str());
      report = r;
    }
  }
  json = defaultJson();
  source = safeMode ? "safe-mode default" : "default";
  Report r;
  bool ok = parseConfigJson(json.data(), json.size(), out, r);
  if (!ok) PCD_LOGE("cfg", "embedded default is invalid: %s", r.summary().c_str());
  if (report.ok()) report = r;
  return ok;
}

bool ConfigStore::save(const std::string& json, Config& parsed, Report& report) {
  if (!parseConfigJson(json.data(), json.size(), parsed, report)) return false;
  Lock l(mu_);
  std::string current;
  if (readFile(kCurrent, current) && !current.empty() && current != json) {
    writeFileAtomic(kPrevious, current);
  }
  if (!writeFileAtomic(kCurrent, json)) {
    report.error("", "could not write configuration to flash");
    return false;
  }
  LittleFS.remove(kTmp);
  PCD_LOGI("cfg", "configuration saved (%u bytes)", (unsigned)json.size());
  return true;
}

bool ConfigStore::hasPrevious() const { return mounted_ && LittleFS.exists(kPrevious); }

bool ConfigStore::restorePrevious(Report& report) {
  std::string prev, cur;
  {
    Lock l(mu_);
    if (!readFile(kPrevious, prev)) {
      report.error("", "no previous configuration");
      return false;
    }
    readFile(kCurrent, cur);
  }
  Config parsed;
  if (!parseConfigJson(prev.data(), prev.size(), parsed, report)) return false;
  Lock l(mu_);
  if (!writeFileAtomic(kCurrent, prev)) return false;
  if (!cur.empty()) writeFileAtomic(kPrevious, cur);  // allow undoing the restore
  return true;
}

bool ConfigStore::patch(const std::function<void(JsonDocument&)>& fn, Report& report) {
  std::string text;
  {
    Lock l(mu_);
    if (!readFile(kCurrent, text)) text = defaultJson();
  }
  JsonDocument doc;
  if (deserializeJson(doc, text, DeserializationOption::NestingLimit(kConfigNestingLimit))) {
    report.error("", "stored configuration unreadable");
    return false;
  }
  fn(doc);
  std::string out;
  serializeJson(doc, out);
  Config parsed;
  if (!parseConfigJson(out.data(), out.size(), parsed, report)) return false;
  Lock l(mu_);
  return writeFileAtomic(kCurrent, out);  // small setting change: keep "previous" intact
}

void ConfigStore::factoryReset() {
  Lock l(mu_);
  if (!mounted_) return;
  LittleFS.remove(kCurrent);
  LittleFS.remove(kPrevious);
  File dir = LittleFS.open("/icons");
  if (dir) {
    std::vector<std::string> files;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) files.push_back(std::string("/icons/") + f.name());
    dir.close();
    for (const auto& p : files) LittleFS.remove(p.c_str());
  }
  PCD_LOGW("cfg", "factory reset: configuration and icons removed");
}

size_t ConfigStore::totalBytes() const { return mounted_ ? LittleFS.totalBytes() : 0; }
size_t ConfigStore::usedBytes() const { return mounted_ ? LittleFS.usedBytes() : 0; }

}  // namespace pcd
