#include "storage/Assets.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>

#include <cctype>
#include <cstring>
#include <ctime>

#include "core/Log.h"

namespace pcd {

namespace {
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
constexpr size_t kCacheEntries = 24;
}  // namespace

// --------------------------------------------------------------------------- icons
void IconStore::begin() {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
}

bool IconStore::validName(const std::string& n) {
  if (n.empty() || n.size() > 32) return false;
  for (char c : n)
    if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
  return true;
}

bool IconStore::validate(const uint8_t* d, size_t len, std::string* error) {
  auto fail = [error](const char* m) {
    if (error) *error = m;
    return false;
  };
  if (len < 10 || std::memcmp(d, "PCI1", 4) != 0) return fail("not a .pci icon");
  uint16_t w = d[4] | (d[5] << 8), h = d[6] | (d[7] << 8);
  uint8_t fmt = d[8];
  if (w == 0 || h == 0 || w > 96 || h > 96) return fail("icon must be 1..96 px");
  size_t need = 10 + (size_t)w * h * (fmt == 0 ? 1 : 3);
  if (fmt > 1) return fail("unknown icon format");
  if (len != need) return fail("icon size mismatch");
  return true;
}

std::shared_ptr<const UserIcon> IconStore::get(const std::string& name) {
  if (!validName(name)) return nullptr;
  Lock l(mu_);
  for (auto it = cache_.begin(); it != cache_.end(); ++it) {
    if (it->name == name) {
      cache_.splice(cache_.begin(), cache_, it);
      return cache_.front().icon;
    }
  }
  std::string path = "/icons/" + name + ".pci";
  File f = LittleFS.open(path.c_str(), "r");
  if (!f) return nullptr;
  size_t n = f.size();
  if (n > kMaxIconBytes) {
    f.close();
    return nullptr;
  }
  std::vector<uint8_t> raw(n);
  f.read(raw.data(), n);
  f.close();
  if (!validate(raw.data(), n, nullptr)) return nullptr;
  auto icon = std::make_shared<UserIcon>();
  icon->w = raw[4] | (raw[5] << 8);
  icon->h = raw[6] | (raw[7] << 8);
  icon->format = raw[8];
  icon->data.assign(raw.begin() + 10, raw.end());
  cache_.push_front(Entry{name, icon});
  if (cache_.size() > kCacheEntries) cache_.pop_back();
  return icon;
}

bool IconStore::save(const std::string& name, const uint8_t* data, size_t len, std::string* error) {
  if (!validName(name)) {
    if (error) *error = "invalid icon name";
    return false;
  }
  if (!validate(data, len, error)) return false;
  Lock l(mu_);
  std::string path = "/icons/" + name + ".pci";
  File f = LittleFS.open(path.c_str(), "w");
  if (!f) {
    if (error) *error = "cannot write icon";
    return false;
  }
  bool ok = f.write(data, len) == len;
  f.close();
  for (auto it = cache_.begin(); it != cache_.end(); ++it)
    if (it->name == name) {
      cache_.erase(it);
      break;
    }
  return ok;
}

bool IconStore::remove(const std::string& name) {
  if (!validName(name)) return false;
  Lock l(mu_);
  cache_.remove_if([&](const Entry& e) { return e.name == name; });
  return LittleFS.remove(("/icons/" + name + ".pci").c_str());
}

std::vector<std::string> IconStore::list() const {
  std::vector<std::string> out;
  File dir = LittleFS.open("/icons");
  if (!dir) return out;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    std::string n = f.name();
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".pci") == 0) out.push_back(n.substr(0, n.size() - 4));
  }
  return out;
}

void IconStore::clearCache() {
  Lock l(mu_);
  cache_.clear();
}

// --------------------------------------------------------------------------- device state
void DeviceState::begin() {
  Preferences p;
  if (p.begin("pcd_state", true)) {
    profile_ = p.getString("profile", "").c_str();
    page_ = p.getString("page", "").c_str();
    p.end();
  }
}

void DeviceState::setLocation(const std::string& profile, const std::string& page, uint32_t now) {
  if (profile == profile_ && page == page_) return;
  profile_ = profile;
  page_ = page;
  dirty_ = true;
  dirtySince_ = now;
}

void DeviceState::tick(uint32_t now) {
  // Debounced: only persist a page that stayed active for 5 s (flash wear).
  if (!dirty_ || now - dirtySince_ < 5000) return;
  dirty_ = false;
  Preferences p;
  if (p.begin("pcd_state", false)) {
    p.putString("profile", profile_.c_str());
    p.putString("page", page_.c_str());
    p.end();
  }
}

bool DeviceState::otaPending() {
  Preferences p;
  bool v = false;
  if (p.begin("pcd_state", true)) {
    v = p.getBool("ota_pending", false);
    p.end();
  }
  return v;
}

void DeviceState::setOtaPending(bool pending) {
  Preferences p;
  if (p.begin("pcd_state", false)) {
    p.putBool("ota_pending", pending);
    p.end();
  }
}

// --------------------------------------------------------------------------- SD
bool SdBackup::mount() {
  if (mounted_) return true;
  // Core2: TF card CS = GPIO4 on the shared display SPI bus (SCK18, MOSI23, MISO38).
  mounted_ = SD.begin(GPIO_NUM_4, SPI, 20000000);
  if (!mounted_) PCD_LOGW("sd", "no microSD card");
  return mounted_;
}

bool SdBackup::available() { return mount(); }

bool SdBackup::backup(const std::string& json, std::string& fileOut, std::string* error) {
  if (!mount()) {
    if (error) *error = "no microSD card";
    return false;
  }
  if (!SD.exists("/pocketdeck")) SD.mkdir("/pocketdeck");
  char name[64];
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  if (t.tm_year >= 124) strftime(name, sizeof(name), "/pocketdeck/config-%Y%m%d-%H%M%S.json", &t);
  else snprintf(name, sizeof(name), "/pocketdeck/config-up%lu.json", (unsigned long)(millis() / 1000));
  File f = SD.open(name, FILE_WRITE);
  if (!f) {
    if (error) *error = "cannot create backup file";
    return false;
  }
  bool ok = f.write((const uint8_t*)json.data(), json.size()) == json.size();
  f.close();
  fileOut = name;
  return ok;
}

std::vector<std::string> SdBackup::list() {
  std::vector<std::string> out;
  if (!mount()) return out;
  File dir = SD.open("/pocketdeck");
  if (!dir) return out;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    std::string n = f.name();
    if (n.find(".json") != std::string::npos) out.push_back(n);
  }
  return out;
}

bool SdBackup::read(const std::string& file, std::string& out, std::string* error) {
  if (!mount()) {
    if (error) *error = "no microSD card";
    return false;
  }
  if (file.find("..") != std::string::npos || file.find('/') != std::string::npos) {
    if (error) *error = "invalid file name";
    return false;
  }
  File f = SD.open(("/pocketdeck/" + file).c_str(), FILE_READ);
  if (!f) {
    if (error) *error = "file not found";
    return false;
  }
  size_t n = f.size();
  if (n > 256 * 1024) {
    f.close();
    if (error) *error = "file too large";
    return false;
  }
  out.resize(n);
  f.read((uint8_t*)&out[0], n);
  f.close();
  return true;
}

}  // namespace pcd
