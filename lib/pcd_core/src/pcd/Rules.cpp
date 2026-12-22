#include "pcd/Rules.h"

#include <ArduinoJson.h>

#include <cmath>

#include "pcd/Util.h"

namespace pcd {

namespace {
bool loadAttrs(const std::string& json, JsonDocument& doc) {
  if (json.empty()) return false;
  return !deserializeJson(doc, json) && doc.is<JsonObject>();
}
}  // namespace

bool attrString(const std::string& attrsJson, const std::string& key, std::string& out) {
  JsonDocument doc;
  if (!loadAttrs(attrsJson, doc)) return false;
  JsonVariantConst v = doc[key];
  if (v.isNull()) return false;
  if (v.is<const char*>()) out = v.as<const char*>();
  else if (v.is<bool>()) out = v.as<bool>() ? "true" : "false";
  else if (v.is<long>()) out = std::to_string(v.as<long>());
  else if (v.is<double>()) out = formatNumber(v.as<float>(), -1);
  else {
    out.clear();
    serializeJson(v, out);
  }
  return true;
}

bool attrNumber(const std::string& attrsJson, const std::string& key, float& out) {
  JsonDocument doc;
  if (!loadAttrs(attrsJson, doc)) return false;
  JsonVariantConst v = doc[key];
  if (v.is<double>() || v.is<long>()) {
    out = v.as<float>();
    return true;
  }
  if (v.is<const char*>()) return parseFloatStrict(v.as<const char*>(), out);
  return false;
}

bool attrContains(const std::string& attrsJson, const std::string& key, const std::string& value) {
  for (const auto& s : attrList(attrsJson, key))
    if (iequals(s, value)) return true;
  return false;
}

std::vector<std::string> attrList(const std::string& attrsJson, const std::string& key) {
  std::vector<std::string> out;
  JsonDocument doc;
  if (!loadAttrs(attrsJson, doc)) return out;
  JsonArrayConst arr = doc[key].as<JsonArrayConst>();
  for (JsonVariantConst v : arr) {
    if (v.is<const char*>()) out.push_back(v.as<const char*>());
    else if (v.is<long>()) out.push_back(std::to_string(v.as<long>()));
  }
  return out;
}

bool isActiveState(const std::string& entityId, const std::string& state) {
  std::string s = toLower(state);
  std::string d = entityDomain(entityId);
  if (startsWith(entityId, "mqtt:") || startsWith(entityId, "obs:") || startsWith(entityId, "local:"))
    return s == "on" || s == "true" || s == "1" || s == "active" || s == "connected";
  if (d == "cover" || d == "valve") return s == "open" || s == "opening";
  if (d == "media_player") return s == "playing" || s == "on" || s == "buffering";
  if (d == "vacuum" || d == "lawn_mower") return s == "cleaning" || s == "returning" || s == "mowing";
  if (d == "climate") return s != "off" && !s.empty() && s != "unavailable" && s != "unknown";
  if (d == "lock") return s == "unlocked";
  if (d == "alarm_control_panel") return startsWith(s, "armed");
  if (d == "person" || d == "device_tracker") return s == "home";
  return s == "on" || s == "true" || s == "home" || s == "open" || s == "playing" || s == "active";
}

bool widgetNumber(const Widget& w, const EntityState& st, float& out) {
  if (!st.known) return false;
  if (!w.attribute.empty()) return attrNumber(st.attrs, w.attribute, out);
  return parseFloatStrict(st.state, out);
}

std::string widgetUnit(const Widget& w, const EntityState& st) {
  if (w.hasUnit) return w.unit;
  if (!w.attribute.empty()) return "";
  std::string u;
  attrString(st.attrs, "unit_of_measurement", u);
  return u;
}

std::string widgetValueText(const Widget& w, const EntityState& st) {
  if (!st.known) return "\xE2\x80\x94";  // em dash
  if (w.attribute.empty() && st.unavailable()) return "\xE2\x80\x94";
  float v;
  if (widgetNumber(w, st, v)) return formatNumber(v, w.decimals);
  if (!w.attribute.empty()) {
    std::string s;
    if (attrString(st.attrs, w.attribute, s)) return s;
    return "\xE2\x80\x94";
  }
  return st.state;
}

bool widgetActive(const Widget& w, const EntityState& st) {
  if (!st.known || st.unavailable()) return false;
  if (!w.value.empty() && w.type != WidgetType::Chip) {
    std::string v = st.state;
    if (!w.attribute.empty() && !attrString(st.attrs, w.attribute, v)) return false;
    return iequals(v, w.value);
  }
  return isActiveState(w.entity, st.state);
}

const Threshold* thresholdFor(const std::vector<Threshold>& t, float v) {
  for (const auto& th : t)
    if (v <= th.max) return &th;
  return t.empty() ? nullptr : &t.back();
}

const StateRule* matchRule(const std::vector<StateRule>& rules, const std::string& state, bool hasNumber, float number) {
  for (const auto& r : rules) {
    bool ok = true;
    if (!r.state.empty() && r.state != "*") {
      ok = false;
      for (const auto& alt : split(r.state, '|'))
        if (iequals(alt, state)) ok = true;
    }
    if (ok && (r.hasAbove || r.hasBelow)) {
      if (!hasNumber) ok = false;
      if (r.hasAbove && !(number > r.above)) ok = false;
      if (r.hasBelow && !(number < r.below)) ok = false;
    }
    if (ok) return &r;
  }
  return nullptr;
}

Visibility evaluateVisibility(const Widget& w, const StateStore& store) {
  for (const auto& v : w.visibleIf) {
    EntityState st;
    bool have = store.get(v.entity, st) && st.known;
    bool pass = true;
    switch (v.kind) {
      case VisibilityRule::Kind::Exists:
        pass = !store.missing(v.entity);
        if (have && st.state == "unavailable") pass = true;  // exists, just offline
        break;
      case VisibilityRule::Kind::Feature: {
        if (!have) {
          pass = !store.missing(v.entity);
          break;
        }
        float f = 0;
        pass = attrNumber(st.attrs, "supported_features", f) && ((uint32_t)f & v.bit) == v.bit;
        break;
      }
      case VisibilityRule::Kind::AttrContains:
        if (!have) {
          pass = !store.missing(v.entity);
          break;
        }
        if (v.value.empty()) {
          std::string tmp;  // presence check only
          pass = !attrList(st.attrs, v.attr).empty() || attrString(st.attrs, v.attr, tmp);
        } else {
          pass = attrContains(st.attrs, v.attr, v.value);
        }
        break;
      case VisibilityRule::Kind::StateIs:
        pass = have && iequals(st.state, v.value);
        break;
      case VisibilityRule::Kind::StateNot:
        pass = !have || !iequals(st.state, v.value);
        break;
    }
    if (!pass) return w.hideWhenUnsupported ? Visibility::Hidden : Visibility::Disabled;
  }
  return Visibility::Visible;
}

std::string expandTemplate(const std::string& tpl, const Widget& w, const EntityState* st) {
  if (tpl.find('{') == std::string::npos) return tpl;
  std::string out;
  size_t i = 0;
  while (i < tpl.size()) {
    size_t open = tpl.find('{', i);
    if (open == std::string::npos) {
      out += tpl.substr(i);
      break;
    }
    size_t close = tpl.find('}', open);
    if (close == std::string::npos) {
      out += tpl.substr(i);
      break;
    }
    out += tpl.substr(i, open - i);
    std::string key = tpl.substr(open + 1, close - open - 1);
    std::string rep;
    bool known = true;
    if (key == "state") rep = st && st->known ? st->state : "\xE2\x80\x94";
    else if (key == "value") rep = st ? widgetValueText(w, *st) : "\xE2\x80\x94";
    else if (key == "unit") rep = st ? widgetUnit(w, *st) : w.unit;
    else if (key == "name") {
      if (!(st && attrString(st->attrs, "friendly_name", rep))) rep = w.label;
    } else if (startsWith(key, "attr:")) {
      if (!(st && attrString(st->attrs, key.substr(5), rep))) rep = "\xE2\x80\x94";
    } else known = false;
    if (known) out += rep;
    else out += tpl.substr(open, close - open + 1);
    i = close + 1;
  }
  return out;
}

std::string defaultActionFor(const Widget& w) {
  if (w.entity.empty() || sourceOf(w.entity) != Source::HomeAssistant) return "";
  const std::string d = entityDomain(w.entity);
  const std::string target = "\"target\":{\"entity_id\":\"" + w.entity + "\"}";
  auto ha = [&](const std::string& service, const std::string& data = "") {
    std::string s = "{\"type\":\"ha\",\"service\":\"" + service + "\"," + target;
    if (!data.empty()) s += ",\"data\":" + data;
    return s + "}";
  };
  switch (w.type) {
    case WidgetType::Toggle:
    case WidgetType::Button:
      if (d == "light" || d == "switch" || d == "fan" || d == "input_boolean" || d == "automation" || d == "siren" ||
          d == "humidifier" || d == "cover" || d == "media_player" || d == "climate")
        return ha(d + ".toggle");
      if (d == "scene" || d == "script") return ha(d + ".turn_on");
      if (d == "button" || d == "input_button") return ha(d + ".press");
      if (d == "lock") return "";  // never toggle locks implicitly
      if (d == "vacuum") return ha("vacuum.start");
      return "";
    case WidgetType::Slider:
      if (d == "light") return ha("light.turn_on", "{\"brightness\":\"${value}\"}");
      if (d == "fan") return ha("fan.set_percentage", "{\"percentage\":\"${value}\"}");
      if (d == "number" || d == "input_number") return ha(d + ".set_value", "{\"value\":\"${value}\"}");
      if (d == "media_player") return ha("media_player.volume_set", "{\"volume_level\":\"${value}\"}");
      if (d == "cover") return ha("cover.set_cover_position", "{\"position\":\"${value}\"}");
      return "";
    case WidgetType::Stepper:
      if (d == "number" || d == "input_number") return ha(d + ".set_value", "{\"value\":\"${value}\"}");
      if (d == "climate") return ha("climate.set_temperature", "{\"temperature\":\"${value}\"}");
      return "";
    case WidgetType::Select:
      if (d == "select" || d == "input_select") return ha(d + ".select_option", "{\"option\":\"${option}\"}");
      if (d == "fan" && w.attribute == "preset_mode") return ha("fan.set_preset_mode", "{\"preset_mode\":\"${option}\"}");
      if (d == "vacuum" && w.attribute == "fan_speed") return ha("vacuum.set_fan_speed", "{\"fan_speed\":\"${option}\"}");
      return "";
    default:
      return "";
  }
}

namespace {
bool expandVariant(JsonVariant v, const PlaceholderContext& ctx, std::string* error) {
  if (v.is<JsonObject>()) {
    for (JsonPair kv : v.as<JsonObject>())
      if (!expandVariant(kv.value(), ctx, error)) return false;
    return true;
  }
  if (v.is<JsonArray>()) {
    for (JsonVariant e : v.as<JsonArray>())
      if (!expandVariant(e, ctx, error)) return false;
    return true;
  }
  if (!v.is<const char*>()) return true;
  std::string s = v.as<const char*>();
  if (s.find("${") == std::string::npos) return true;
  // Whole-value placeholders keep their JSON type.
  if (s == "${value}") {
    if (!ctx.hasValue) {
      if (error) *error = "no value for ${value}";
      return false;
    }
    float rounded = std::round(ctx.value);
    if (std::fabs(ctx.value - rounded) < 0.0001f) v.set((long)rounded);
    else v.set(ctx.value);
    return true;
  }
  if (startsWith(s, "${group:") && endsWith(s, "}")) {
    std::string name = s.substr(8, s.size() - 9);
    bool segments = false;
    if (endsWith(name, ".segments")) {
      segments = true;
      name = name.substr(0, name.size() - 9);
    }
    std::string arr;
    if (!ctx.group || !ctx.group(name, segments, arr)) {
      if (error) *error = "nothing selected in group '" + name + "'";
      return false;
    }
    JsonDocument tmp;
    if (deserializeJson(tmp, arr) || !tmp.is<JsonArray>() || tmp.as<JsonArray>().size() == 0) {
      if (error) *error = "nothing selected in group '" + name + "'";
      return false;
    }
    v.set(tmp.as<JsonArray>());
    return true;
  }
  // Inline substitution inside longer strings.
  std::string out;
  size_t i = 0;
  while (i < s.size()) {
    size_t open = s.find("${", i);
    if (open == std::string::npos) {
      out += s.substr(i);
      break;
    }
    size_t close = s.find('}', open);
    if (close == std::string::npos) {
      out += s.substr(i);
      break;
    }
    out += s.substr(i, open - i);
    std::string key = s.substr(open + 2, close - open - 2);
    if (key == "value" && ctx.hasValue) out += formatNumber(ctx.value, -1);
    else if (key == "option") out += ctx.option;
    else if (auto var = ctx.vars.find(key); var != ctx.vars.end()) out += var->second;
    else out += s.substr(open, close - open + 1);  // e.g. ${secret:x} stays for the worker
    i = close + 1;
  }
  if (s == "${option}" && ctx.option.empty()) {
    if (error) *error = "no option selected";
    return false;
  }
  v.set(out);
  return true;
}
}  // namespace

bool expandActionPlaceholders(std::string& actionJson, const PlaceholderContext& ctx, std::string* error) {
  if (actionJson.find("${") == std::string::npos) return true;
  JsonDocument doc;
  if (deserializeJson(doc, actionJson)) {
    if (error) *error = "invalid action JSON";
    return false;
  }
  if (!expandVariant(doc.as<JsonVariant>(), ctx, error)) return false;
  actionJson.clear();
  serializeJson(doc, actionJson);
  return true;
}

bool expandSecrets(std::string& s, const std::function<bool(const std::string&, std::string&)>& lookup,
                   std::string* missing) {
  size_t pos = 0;
  while ((pos = s.find("${secret:", pos)) != std::string::npos) {
    size_t close = s.find('}', pos);
    if (close == std::string::npos) return true;
    std::string name = s.substr(pos + 9, close - pos - 9);
    std::string value;
    if (!lookup || !lookup(name, value)) {
      if (missing) *missing = name;
      return false;
    }
    s.replace(pos, close - pos + 1, value);
    pos += value.size();
  }
  return true;
}

float sliderValue(const Widget& w, float f) {
  if (f < 0) f = 0;
  if (f > 1) f = 1;
  float v = w.min + f * (w.max - w.min);
  if (w.step > 0) v = w.min + std::round((v - w.min) / w.step) * w.step;
  if (v > w.max) v = w.max;
  if (v < w.min) v = w.min;
  return v;
}

float sliderFraction(const Widget& w, float value) {
  if (w.max <= w.min) return 0;
  float f = (value - w.min) / (w.max - w.min);
  return f < 0 ? 0 : (f > 1 ? 1 : f);
}

}  // namespace pcd
