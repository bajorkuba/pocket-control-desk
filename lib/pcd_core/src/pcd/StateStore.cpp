#include "pcd/StateStore.h"

#include <ArduinoJson.h>

#include "pcd/Util.h"

namespace pcd {

Source sourceOf(const std::string& id) {
  if (startsWith(id, "mqtt:")) return Source::Mqtt;
  if (startsWith(id, "obs:")) return Source::Obs;
  if (startsWith(id, "local:")) return Source::Local;
  return Source::HomeAssistant;
}

const char* sourceName(Source s) {
  switch (s) {
    case Source::HomeAssistant: return "home_assistant";
    case Source::Mqtt: return "mqtt";
    case Source::Obs: return "obs";
    case Source::Local: return "local";
    default: return "?";
  }
}

void StateStore::setTracked(const std::vector<std::string>& ids) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto& kv : map_) kv.second.tracked = false;
  for (const auto& id : ids) {
    auto& e = map_[id];
    if (!e.tracked) {
      e.tracked = true;
      e.online = online_[(int)sourceOf(id)];
    }
  }
  // Drop entities no longer referenced (bounded memory after config changes).
  for (auto it = map_.begin(); it != map_.end();) {
    if (!it->second.tracked) it = map_.erase(it);
    else ++it;
  }
  missing_.clear();
  ++rev_;
}

std::vector<std::string> StateStore::tracked(Source src) const {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<std::string> out;
  for (const auto& kv : map_)
    if (sourceOf(kv.first) == src) out.push_back(kv.first);
  return out;
}

bool StateStore::isTracked(const std::string& id) const {
  std::lock_guard<std::mutex> l(mu_);
  return map_.count(id) > 0;
}

bool StateStore::update(const std::string& id, const std::string& state, const std::string& attrsJson,
                        const std::string& lastUpdated, int64_t epochMs, uint32_t nowMs) {
  std::lock_guard<std::mutex> l(mu_);
  auto it = map_.find(id);
  if (it == map_.end()) return false;
  EntityState& e = it->second;
  // Ignore out-of-order updates (e.g. an initial REST sync racing a live event).
  if (!lastUpdated.empty() && !e.lastUpdated.empty() && lastUpdated < e.lastUpdated) return false;
  bool changed = !e.known || e.state != state || e.attrs != attrsJson || !e.online;
  e.state = state;
  e.attrs = attrsJson;
  e.lastUpdated = lastUpdated;
  if (epochMs) e.updatedEpochMs = epochMs;
  e.receivedMs = nowMs;
  e.known = true;
  e.online = true;
  missing_.erase(id);
  // Always bump the revision: a repeated identical report is still a
  // confirmation (used by the action tracker) and refreshes staleness.
  e.rev = ++rev_;
  return changed;
}

void StateStore::markMissing(const std::string& id, uint32_t nowMs) {
  std::lock_guard<std::mutex> l(mu_);
  auto it = map_.find(id);
  if (it == map_.end()) return;
  missing_[id] = true;
  it->second.receivedMs = nowMs;
  it->second.rev = ++rev_;
}

void StateStore::setSourceOnline(Source src, bool online) {
  std::lock_guard<std::mutex> l(mu_);
  if (online_[(int)src] == online) return;
  online_[(int)src] = online;
  for (auto& kv : map_) {
    if (sourceOf(kv.first) == src) {
      kv.second.online = online && kv.second.known;
      kv.second.rev = ++rev_;
    }
  }
  ++rev_;
}

bool StateStore::sourceOnline(Source src) const {
  std::lock_guard<std::mutex> l(mu_);
  return online_[(int)src];
}

bool StateStore::get(const std::string& id, EntityState& out) const {
  std::lock_guard<std::mutex> l(mu_);
  auto it = map_.find(id);
  if (it == map_.end()) return false;
  out = it->second;
  return true;
}

uint32_t StateStore::entityRev(const std::string& id) const {
  std::lock_guard<std::mutex> l(mu_);
  auto it = map_.find(id);
  return it == map_.end() ? 0 : it->second.rev;
}

uint32_t StateStore::revision() const {
  std::lock_guard<std::mutex> l(mu_);
  return rev_;
}

bool StateStore::missing(const std::string& id) const {
  std::lock_guard<std::mutex> l(mu_);
  return missing_.count(id) > 0;
}

size_t StateStore::size() const {
  std::lock_guard<std::mutex> l(mu_);
  return map_.size();
}

std::string trimAttributes(const std::string& attrsJson, size_t maxBytes) {
  if (attrsJson.empty()) return "{}";
  JsonDocument doc;
  if (deserializeJson(doc, attrsJson, DeserializationOption::NestingLimit(20)) || !doc.is<JsonObject>()) return "{}";
  JsonObject o = doc.as<JsonObject>();
  static const char* const drop[] = {"entity_picture", "entity_picture_local", "icon", "attribution", "media_image_url",
                                     "media_content_id", "access_token", "token", "sound_mode_list", "source_list",
                                     "effect_list", "supported_features_list", "editable", "id", "context"};
  for (auto k : drop) o.remove(k);
  // Remove long strings and long arrays; keep short option lists (selects, fan speeds).
  std::vector<std::string> remove;
  for (JsonPair kv : o) {
    JsonVariant v = kv.value();
    if (v.is<const char*>() && std::string(v.as<const char*>()).size() > 120) remove.push_back(kv.key().c_str());
    else if (v.is<JsonArray>() && v.as<JsonArray>().size() > 24) remove.push_back(kv.key().c_str());
    else if (v.is<JsonObject>() && measureJson(v) > 200) remove.push_back(kv.key().c_str());
  }
  for (const auto& k : remove) o.remove(k);
  std::string out;
  serializeJson(doc, out);
  if (out.size() > maxBytes) {
    // Last resort: keep only the attributes widgets commonly use.
    static const char* const keep[] = {"friendly_name", "unit_of_measurement", "device_class", "brightness",
                                       "color_temp_kelvin", "min_color_temp_kelvin", "max_color_temp_kelvin",
                                       "supported_color_modes", "color_mode", "supported_features", "fan_speed",
                                       "fan_speed_list", "battery_level", "status", "percentage", "preset_mode",
                                       "preset_modes", "options", "min", "max", "step", "temperature",
                                       "current_temperature", "hvac_action", "media_title", "volume_level"};
    JsonDocument slim;
    for (auto k : keep)
      if (!o[k].isNull()) slim[k] = o[k];
    out.clear();
    serializeJson(slim, out);
    if (out.size() > maxBytes) out = "{}";
  }
  return out;
}

}  // namespace pcd
