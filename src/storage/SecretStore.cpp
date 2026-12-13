#include "storage/SecretStore.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#include "core/Log.h"

namespace pcd {

namespace {
constexpr const char* kNs = "pcd_sec";
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

bool SecretStore::begin() {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  Preferences p;
  bool ok = p.begin(kNs, false);
  p.end();
  return ok;
}

bool SecretStore::loadMap(std::string& json) const {
  Preferences p;
  if (!p.begin(kNs, true)) {
    json = "{}";
    return false;
  }
  String s = p.isKey("map") ? p.getString("map", "{}") : String("{}");
  p.end();
  json = s.c_str();
  return true;
}

bool SecretStore::saveMap(const std::string& json) {
  if (json.size() > 3900) {
    PCD_LOGE("secret", "secret storage full");
    return false;
  }
  Preferences p;
  if (!p.begin(kNs, false)) return false;
  bool ok = p.putString("map", json.c_str()) == json.size();
  p.end();
  return ok;
}

bool SecretStore::get(const std::string& name, std::string& out) const {
  Lock l(mu_);
  std::string json;
  loadMap(json);
  JsonDocument d;
  if (deserializeJson(d, json)) return false;
  const char* v = d[name.c_str()] | (const char*)nullptr;
  if (!v || !*v) return false;
  out = v;
  return true;
}

bool SecretStore::has(const std::string& name) const {
  std::string tmp;
  return get(name, tmp);
}

bool SecretStore::set(const std::string& name, const std::string& value) {
  if (name.empty() || name.size() > 48) return false;
  Lock l(mu_);
  std::string json;
  loadMap(json);
  JsonDocument d;
  if (deserializeJson(d, json) || !d.is<JsonObject>()) d.to<JsonObject>();
  if (value.empty()) d.remove(name.c_str());
  else d[name] = value;
  std::string out;
  serializeJson(d, out);
  bool ok = saveMap(out);
  PCD_LOGI("secret", "%s '%s' %s", value.empty() ? "cleared" : "updated", name.c_str(), ok ? "ok" : "FAILED");
  return ok;
}

std::vector<std::string> SecretStore::names() const {
  Lock l(mu_);
  std::vector<std::string> out;
  std::string json;
  loadMap(json);
  JsonDocument d;
  if (deserializeJson(d, json)) return out;
  for (JsonPair kv : d.as<JsonObject>()) out.push_back(kv.key().c_str());
  return out;
}

std::vector<WifiNetwork> SecretStore::wifi() const {
  Lock l(mu_);
  std::vector<WifiNetwork> out;
  Preferences p;
  if (!p.begin(kNs, true)) return out;
  String s = p.isKey("wifi") ? p.getString("wifi", "[]") : String("[]");
  p.end();
  JsonDocument d;
  if (deserializeJson(d, s.c_str())) return out;
  for (JsonObjectConst o : d.as<JsonArrayConst>()) {
    WifiNetwork n;
    n.ssid = o["ssid"] | "";
    n.pass = o["pass"] | "";
    n.staticIp = o["static"] | false;
    n.ip = o["ip"] | "";
    n.gateway = o["gw"] | "";
    n.mask = o["mask"] | "";
    n.dns = o["dns"] | "";
    n.priority = o["prio"] | 0;
    if (!n.ssid.empty()) out.push_back(n);
  }
  return out;
}

bool SecretStore::setWifi(const std::vector<WifiNetwork>& nets) {
  Lock l(mu_);
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (const auto& n : nets) {
    if (n.ssid.empty()) continue;
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = n.ssid;
    o["pass"] = n.pass;
    if (n.staticIp) {
      o["static"] = true;
      o["ip"] = n.ip;
      o["gw"] = n.gateway;
      o["mask"] = n.mask;
      o["dns"] = n.dns;
    }
    o["prio"] = n.priority;
    if (arr.size() >= 8) break;
  }
  std::string out;
  serializeJson(d, out);
  Preferences p;
  if (!p.begin(kNs, false)) return false;
  bool ok = p.putString("wifi", out.c_str()) == out.size();
  p.end();
  PCD_LOGI("secret", "saved %u Wi-Fi network(s)", (unsigned)arr.size());
  return ok;
}

void SecretStore::factoryReset() {
  Lock l(mu_);
  Preferences p;
  if (p.begin(kNs, false)) {
    p.clear();
    p.end();
  }
}

}  // namespace pcd
