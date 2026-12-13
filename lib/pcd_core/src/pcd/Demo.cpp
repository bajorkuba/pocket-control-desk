#include "pcd/Demo.h"

#include <ArduinoJson.h>

#include <cmath>
#include <cstring>

#include "pcd/Util.h"

namespace pcd {

namespace {
struct SensorHint {
  const char* key;
  const char* unit;
  const char* deviceClass;
  float lo, hi;
  int decimals;
};
// Order matters: more specific keys first (pm10 before pm1).
const SensorHint kHints[] = {
    {"pm2_5", "\xC2\xB5g/m\xC2\xB3", "pm25", 4, 38, 0},
    {"pm25", "\xC2\xB5g/m\xC2\xB3", "pm25", 4, 38, 0},
    {"pm10", "\xC2\xB5g/m\xC2\xB3", "pm10", 8, 55, 0},
    {"pm1", "\xC2\xB5g/m\xC2\xB3", "pm1", 2, 18, 0},
    {"co2", "ppm", "carbon_dioxide", 480, 1300, 0},
    {"carbon_dioxide", "ppm", "carbon_dioxide", 480, 1300, 0},
    {"voc", "ppb", "volatile_organic_compounds_parts", 60, 450, 0},
    {"temp", "\xC2\xB0" "C", "temperature", 20.5f, 23.5f, 1},
    {"humid", "%", "humidity", 38, 55, 0},
    {"aqi", "", "aqi", 15, 90, 0},
    {"battery", "%", "battery", 60, 100, 0},
    {"filter", "%", "", 60, 90, 0},
    {"power", "W", "power", 40, 300, 0},
    {"illuminance", "lx", "illuminance", 80, 600, 0},
};

std::string lower(const std::string& s) { return toLower(s); }
bool has(const std::string& s, const char* k) { return s.find(k) != std::string::npos; }

std::string friendly(const std::string& id) {
  std::string n = id.substr(id.find('.') == std::string::npos ? 0 : id.find('.') + 1);
  if (startsWith(id, "mqtt:") || startsWith(id, "obs:")) n = id.substr(id.find(':') + 1);
  for (auto& c : n)
    if (c == '_' || c == '/') c = ' ';
  if (!n.empty()) n[0] = (char)std::toupper((unsigned char)n[0]);
  return n;
}

std::vector<std::string> targetsOf(JsonVariantConst a) {
  std::vector<std::string> out;
  auto collect = [&out](JsonVariantConst v) {
    if (v.is<const char*>()) out.push_back(v.as<const char*>());
    else if (v.is<JsonArrayConst>())
      for (JsonVariantConst e : v.as<JsonArrayConst>())
        if (e.is<const char*>()) out.push_back(e.as<const char*>());
  };
  collect(a["target"]["entity_id"]);
  collect(a["data"]["entity_id"]);
  return out;
}
}  // namespace

uint32_t DemoModel::rand() {
  // xorshift32: deterministic for tests
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return rng_;
}

float DemoModel::frand(float a, float b) { return a + (b - a) * (float)(rand() % 10000) / 10000.0f; }

DemoModel::Ent* DemoModel::find(const std::string& id) {
  for (auto& e : ents_)
    if (e.id == id) return &e;
  return nullptr;
}

std::string DemoModel::mergeAttrs(const std::string& attrs, const std::string& patch) {
  if (patch.empty()) return attrs;
  JsonDocument a, p;
  if (deserializeJson(a, attrs) || !a.is<JsonObject>()) a.to<JsonObject>();
  if (deserializeJson(p, patch) || !p.is<JsonObject>()) return attrs;
  for (JsonPair kv : p.as<JsonObject>()) a[kv.key()] = kv.value();
  std::string out;
  serializeJson(a, out);
  return out;
}

void DemoModel::synth(Ent& e) {
  JsonDocument a;
  const std::string d = startsWith(e.id, "mqtt:") ? "mqtt" : (startsWith(e.id, "obs:") ? "obs" : entityDomain(e.id));
  const std::string n = lower(e.id);
  a["friendly_name"] = friendly(e.id);
  if (d == "light") {
    e.state = (rand() & 1) ? "on" : "off";
    a["brightness"] = 180;
    JsonArray modes = a["supported_color_modes"].to<JsonArray>();
    modes.add("color_temp");
    modes.add("hs");
    a["color_mode"] = "color_temp";
    a["color_temp_kelvin"] = 3200;
    a["min_color_temp_kelvin"] = 2200;
    a["max_color_temp_kelvin"] = 6500;
    a["supported_features"] = 40;
  } else if (d == "switch" || d == "input_boolean" || d == "automation" || d == "siren") {
    e.state = (rand() & 1) ? "on" : "off";
  } else if (d == "fan") {
    e.state = "on";
    a["percentage"] = 40;
    a["percentage_step"] = 20;
    JsonArray pm = a["preset_modes"].to<JsonArray>();
    pm.add("Auto");
    pm.add("Sleep");
    pm.add("Manual");
    a["preset_mode"] = "Auto";
    a["supported_features"] = 1 | 8 | 16 | 32;
  } else if (d == "vacuum") {
    e.state = "docked";
    vacuumId_ = e.id;
    a["battery_level"] = 100;
    a["fan_speed"] = "balanced";
    JsonArray fs = a["fan_speed_list"].to<JsonArray>();
    for (auto s : {"off", "quiet", "balanced", "turbo", "max"}) fs.add(s);
    // START | PAUSE | STOP | RETURN_HOME | FAN_SPEED | SEND_COMMAND | LOCATE | CLEAN_SPOT | STATE
    a["supported_features"] = 8192 | 4 | 8 | 16 | 32 | 256 | 512 | 1024 | 4096;
  } else if (d == "select" || d == "input_select") {
    JsonArray o = a["options"].to<JsonArray>();
    if (has(n, "mop_mode") || has(n, "mop_route")) {
      for (auto s : {"standard", "deep", "deep_plus", "fast"}) o.add(s);
      e.state = "standard";
    } else if (has(n, "mop_intensity") || has(n, "water")) {
      for (auto s : {"off", "low", "medium", "high"}) o.add(s);
      e.state = "medium";
    } else if (has(n, "scene") || has(n, "mode")) {
      for (auto s : {"Day", "Evening", "Movie", "Night"}) o.add(s);
      e.state = "Day";
    } else {
      for (auto s : {"Option A", "Option B", "Option C"}) o.add(s);
      e.state = "Option A";
    }
  } else if (d == "number" || d == "input_number") {
    e.state = "50";
    a["min"] = 0;
    a["max"] = 100;
    a["step"] = 1;
  } else if (d == "climate") {
    e.state = "heat";
    a["temperature"] = 21;
    a["current_temperature"] = 20.5;
    a["min_temp"] = 7;
    a["max_temp"] = 30;
    a["target_temp_step"] = 0.5;
    a["hvac_action"] = "heating";
  } else if (d == "media_player") {
    e.state = "paused";
    a["media_title"] = "Demo Track";
    a["media_artist"] = "Pocket Deck";
    a["volume_level"] = 0.35;
  } else if (d == "cover") {
    e.state = "closed";
  } else if (d == "scene" || d == "script" || d == "button" || d == "input_button") {
    e.state = d == "script" ? "off" : "2024-01-01T00:00:00+00:00";
  } else if (d == "binary_sensor") {
    e.state = has(n, "charging") ? "on" : "off";
    if (has(n, "charging")) a["device_class"] = "battery_charging";
  } else if (d == "obs") {
    if (has(n, "scene")) e.state = "Intro";
    else e.state = "off";
  } else if (d == "sensor" || d == "mqtt" || d == "input_text") {
    e.state = "0";
    bool found = false;
    if (has(n, "status") || has(n, "state")) {
      e.state = "charging";
      found = true;
    } else if (has(n, "error")) {
      e.state = "none";
      found = true;
    } else if (has(n, "last_clean") || has(n, "last_run")) {
      e.state = "2024-01-01T08:30:00+00:00";
      a["device_class"] = "timestamp";
      found = true;
    } else if (has(n, "progress")) {
      e.state = "0";
      a["unit_of_measurement"] = "%";
      found = true;
    } else if (has(n, "area")) {
      e.state = "42";
      a["unit_of_measurement"] = "m\xC2\xB2";
      found = true;
    }
    for (const auto& h : kHints) {
      if (found) break;
      if (has(n, h.key)) {
        float v = frand(h.lo, h.hi);
        e.state = formatNumber(v, h.decimals);
        if (*h.unit) a["unit_of_measurement"] = h.unit;
        if (*h.deviceClass) a["device_class"] = h.deviceClass;
        a["state_class"] = "measurement";
        found = true;
      }
    }
    if (!found && d == "mqtt") e.state = "off";
    if (!found && d == "sensor") e.state = formatNumber(frand(10, 90), 0);
  } else {
    e.state = "on";
  }
  e.attrs.clear();
  serializeJson(a, e.attrs);
}

void DemoModel::setEntities(const std::vector<std::string>& ids, uint32_t now, std::vector<Update>& out) {
  ents_.clear();
  pending_.clear();
  vacuumId_.clear();
  start_ = now;
  lastWalk_ = now;
  for (const auto& id : ids) {
    if (startsWith(id, "local:")) continue;  // provided by the device itself
    Ent e;
    e.id = id;
    synth(e);
    ents_.push_back(e);
    out.push_back(Update{e.id, e.state, e.attrs});
  }
}

void DemoModel::schedule(uint32_t at, const std::string& id, const std::string& state, const std::string& patch) {
  if (pending_.size() > 64) pending_.erase(pending_.begin());
  pending_.push_back(Pending{at, id, state, patch});
}

void DemoModel::tick(uint32_t now, std::vector<Update>& out) {
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (timeReached(now, it->at)) {
      if (Ent* e = find(it->id)) {
        if (!it->state.empty()) e->state = it->state;
        e->attrs = mergeAttrs(e->attrs, it->attrsPatch);
        out.push_back(Update{e->id, e->state, e->attrs});
      }
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
  if (elapsedMs(now, lastWalk_) < 5000) return;
  lastWalk_ = now;
  for (auto& e : ents_) {
    const std::string n = lower(e.id);
    bool isSensor = startsWith(e.id, "sensor.") || startsWith(e.id, "mqtt:");
    if (!isSensor) continue;
    for (const auto& h : kHints) {
      if (!has(n, h.key)) continue;
      float v;
      if (!parseFloatStrict(e.state, v)) break;
      float span = (h.hi - h.lo);
      v += frand(-span * 0.04f, span * 0.04f);
      if (v < h.lo) v = h.lo + span * 0.05f;
      if (v > h.hi) v = h.hi - span * 0.05f;
      std::string s = formatNumber(v, h.decimals);
      if (s != e.state) {
        e.state = s;
        out.push_back(Update{e.id, e.state, e.attrs});
      }
      break;
    }
  }
  // Vacuum cleaning cycle: progress, battery drain, then return to dock.
  if (Ent* v = find(vacuumId_)) {
    if (v->state == "cleaning") {
      uint32_t t = elapsedMs(now, vacuumStarted_) / 1000;
      int progress = (int)(t * 100 / 120);
      if (progress >= 100) {
        v->state = "returning";
        schedule(now + 8000, v->id, "docked");
        progress = 100;
      }
      int batt = 100 - (int)(t / 4);
      v->attrs = mergeAttrs(v->attrs, "{\"battery_level\":" + std::to_string(batt < 20 ? 20 : batt) + "}");
      out.push_back(Update{v->id, v->state, v->attrs});
      for (auto& e : ents_) {
        if (has(lower(e.id), "progress")) {
          e.state = std::to_string(progress);
          out.push_back(Update{e.id, e.state, e.attrs});
        }
        if (startsWith(e.id, "sensor.") && has(lower(e.id), "status")) {
          e.state = v->state == "cleaning" ? "cleaning" : "returning_home";
          out.push_back(Update{e.id, e.state, e.attrs});
        }
      }
    }
  }
}

ResultKind DemoModel::handleHa(const std::string& service, const std::string& json, uint32_t now, std::string& msg) {
  JsonDocument a;
  deserializeJson(a, json);
  size_t dot = service.find('.');
  std::string dom = service.substr(0, dot), svc = dot == std::string::npos ? "" : service.substr(dot + 1);
  std::vector<std::string> targets = targetsOf(a.as<JsonVariantConst>());
  if (a["type"] == "ha_scene") targets.push_back(a["scene"] | "");
  if (a["type"] == "ha_script") {
    std::string script = lower(a["script"] | "");
    if ((has(script, "vacuum") || has(script, "clean")) && !vacuumId_.empty()) {
      vacuumStarted_ = now;
      schedule(now + 600, vacuumId_, "cleaning");
    }
    msg = "script started (demo)";
    return ResultKind::Acked;
  }
  const uint32_t at = now + 350 + rand() % 500;
  bool any = false;
  for (const auto& id : targets) {
    Ent* e = find(id);
    if (!e) continue;
    any = true;
    const std::string ed = entityDomain(id);
    JsonVariantConst data = a["data"];
    auto onOff = [&](const std::string& onState, const std::string& offState) {
      if (svc == "toggle") schedule(at, id, e->state == onState ? offState : onState);
      else if (svc == "turn_on") schedule(at, id, onState);
      else if (svc == "turn_off") schedule(at, id, offState);
    };
    if (ed == "light") {
      onOff("on", "off");
      if (svc == "turn_on" && !data.isNull()) {
        JsonDocument patch;
        if (data["brightness"].is<int>()) patch["brightness"] = data["brightness"];
        if (data["brightness_pct"].is<int>()) patch["brightness"] = (int)(data["brightness_pct"].as<int>() * 255 / 100);
        if (data["color_temp_kelvin"].is<int>()) {
          patch["color_temp_kelvin"] = data["color_temp_kelvin"];
          patch["color_mode"] = "color_temp";
        }
        if (data["rgb_color"].is<JsonArrayConst>()) {
          patch["rgb_color"] = data["rgb_color"];
          patch["color_mode"] = "hs";
        }
        std::string p;
        serializeJson(patch, p);
        schedule(at, id, "on", p);
      }
    } else if (ed == "switch" || ed == "input_boolean" || ed == "automation" || ed == "siren") {
      onOff("on", "off");
    } else if (ed == "fan") {
      onOff("on", "off");
      if (svc == "set_percentage") schedule(at, id, "on", "{\"percentage\":" + std::to_string(data["percentage"] | 0) + "}");
      if (svc == "set_preset_mode")
        schedule(at, id, "on", std::string("{\"preset_mode\":\"") + (data["preset_mode"] | "") + "\"}");
    } else if (ed == "vacuum") {
      if (svc == "start" || svc == "clean_area" || svc == "send_command" || svc == "clean_spot") {
        vacuumStarted_ = now;
        schedule(at, id, "cleaning");
      } else if (svc == "pause") schedule(at, id, "paused");
      else if (svc == "stop") schedule(at, id, "idle");
      else if (svc == "return_to_base") {
        schedule(at, id, "returning");
        schedule(at + 10000, id, "docked");
      } else if (svc == "set_fan_speed") {
        schedule(at, id, "", std::string("{\"fan_speed\":\"") + (data["fan_speed"] | "") + "\"}");
      }
    } else if (ed == "select" || ed == "input_select") {
      if (svc == "select_option") schedule(at, id, data["option"] | e->state.c_str());
    } else if (ed == "number" || ed == "input_number") {
      if (svc == "set_value") schedule(at, id, formatNumber(data["value"] | 0.0f, -1));
    } else if (ed == "climate") {
      if (svc == "set_temperature") schedule(at, id, "", "{\"temperature\":" + formatNumber(data["temperature"] | 21.0f, 1) + "}");
      else onOff("heat", "off");
    } else if (ed == "media_player") {
      if (svc == "media_play_pause" || svc == "toggle") schedule(at, id, e->state == "playing" ? "paused" : "playing");
      else if (svc == "media_play") schedule(at, id, "playing");
      else if (svc == "media_pause") schedule(at, id, "paused");
      else if (svc == "volume_set")
        schedule(at, id, "", "{\"volume_level\":" + formatNumber(data["volume_level"] | 0.3f, 2) + "}");
    } else if (ed == "cover") {
      if (svc == "toggle") schedule(at, id, e->state == "open" ? "closed" : "open");
      else if (svc == "open_cover") schedule(at, id, "open");
      else if (svc == "close_cover") schedule(at, id, "closed");
    } else if (ed == "scene" || ed == "button" || ed == "input_button" || ed == "script") {
      schedule(at, id, "2024-01-01T12:00:00+00:00");
    }
  }
  (void)dom;
  msg = any ? "executed (demo)" : "accepted (demo, no simulated entity)";
  return ResultKind::Acked;
}

ResultKind DemoModel::handle(const std::string& json, ActionPhase phase, uint32_t now, std::string& msg,
                             uint32_t& latency) {
  JsonDocument a;
  if (deserializeJson(a, json)) {
    msg = "invalid action";
    latency = 0;
    return ResultKind::Failed;
  }
  std::string type = a["type"] | "";
  latency = 80 + rand() % 180;
  if (failures_ && rand() % 40 == 0) {
    msg = "simulated backend error";
    return ResultKind::Failed;
  }
  if (type == "ha" || type == "ha_script" || type == "ha_scene") {
    if (fault(now) != Fault::None) {
      msg = "Home Assistant offline (simulated)";
      return ResultKind::Rejected;
    }
    std::string service = type == "ha" ? (a["service"] | "") : (type == "ha_scene" ? "scene.turn_on" : "script.turn_on");
    latency = 120 + rand() % 250;
    return handleHa(service, json, now, msg);
  }
  if (type == "osc" || type == "udp") {
    latency = 5;
    msg = "sent (demo)";
    return ResultKind::Sent;
  }
  if (type == "mqtt") {
    std::string topic = std::string("mqtt:") + (a["topic"] | "");
    if (Ent* e = find(topic)) {
      std::string payload;
      if (a["payload"].is<const char*>()) payload = a["payload"].as<const char*>();
      else serializeJson(a["payload"], payload);
      schedule(now + 150, e->id, payload);
    }
    msg = "published (demo)";
    return ResultKind::Acked;
  }
  if (type == "obs") {
    std::string req = a["request"] | "";
    if (req == "SetCurrentProgramScene") {
      if (Ent* e = find("obs:scene")) schedule(now + 200, e->id, a["data"]["sceneName"] | "");
    } else if (req == "StartRecord" || req == "StopRecord" || req == "ToggleRecord") {
      if (Ent* e = find("obs:record"))
        schedule(now + 300, e->id, req == "StartRecord" ? "on" : (req == "StopRecord" ? "off" : (e->state == "on" ? "off" : "on")));
    } else if (req == "StartStream" || req == "StopStream" || req == "ToggleStream") {
      if (Ent* e = find("obs:stream"))
        schedule(now + 300, e->id, req == "StartStream" ? "on" : (req == "StopStream" ? "off" : (e->state == "on" ? "off" : "on")));
    }
    msg = "OBS request ok (demo)";
    return ResultKind::Acked;
  }
  if (type == "companion") {
    std::string mode = a["mode"] | "press";
    msg = std::string("Companion ") + (phase == ActionPhase::Down ? "down" : phase == ActionPhase::Up ? "up" : mode) + " (demo)";
    return ResultKind::Acked;
  }
  if (type == "http" || type == "tcp" || type == "gateway") {
    msg = "200 OK (demo)";
    return ResultKind::Acked;
  }
  msg = "ok (demo)";
  return ResultKind::Acked;
}

DemoModel::Fault DemoModel::fault(uint32_t now) const {
  if (!failures_) return Fault::None;
  uint32_t t = (elapsedMs(now, start_) / 1000) % 240;
  if (t >= 150 && t < 162) return Fault::BackendDown;
  if (t >= 200 && t < 208) return Fault::WifiDown;
  return Fault::None;
}

int DemoModel::battery(uint32_t now) const {
  uint32_t t = (elapsedMs(now, start_) / 1000) % 3600;
  return 100 - (int)(t * 85 / 3600);
}

void DemoModel::configureSatKeys(size_t n) {
  static const char* const labels[] = {"CAM 1", "CAM 2", "CAM 3", "REC", "STREAM", "GFX", "LOWER 3RD", "BLACK", "LOGO",
                                       "MUTE", "NEXT", "PREV"};
  keys_.assign(n, SatKey());
  for (size_t i = 0; i < n; ++i) {
    keys_[i].text = labels[i % 12];
    keys_[i].color = i < 3 ? 0x1F2A44 : 0x202530;
  }
  if (n > 0) keys_[0].color = 0xC81E1E;  // "CAM 1" on program
}

bool DemoModel::satPress(size_t key, bool pressed) {
  if (key >= keys_.size() || !pressed) return false;
  SatKey& k = keys_[key];
  if (k.text.rfind("CAM", 0) == 0) {
    for (auto& o : keys_)
      if (o.text.rfind("CAM", 0) == 0) o.color = 0x1F2A44;
    k.color = 0xC81E1E;
  } else {
    k.latched = !k.latched;
    k.color = k.latched ? (k.text == "REC" || k.text == "BLACK" ? 0xC81E1E : 0x1E9E4A) : 0x202530;
  }
  return true;
}

}  // namespace pcd
