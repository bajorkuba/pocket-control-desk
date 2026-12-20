#include "pcd/ConfigParser.h"

#include "pcd/Sensors.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

#include "pcd/Util.h"

namespace pcd {

// ---------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------
void Report::add(bool err, const std::string& path, const std::string& msg) {
  if (err) ++errors_;
  if (issues_.size() >= kMaxIssues) return;
  issues_.push_back(Issue{err, path, msg});
}

std::string Report::summary(size_t maxItems) const {
  std::string out;
  size_t n = 0;
  for (const auto& i : issues_) {
    if (!i.error) continue;
    if (n++ >= maxItems) break;
    if (!out.empty()) out += "; ";
    out += i.path + ": " + i.message;
  }
  if (errors_ > maxItems) out += " (+" + std::to_string(errors_ - maxItems) + " more)";
  return out;
}

// ---------------------------------------------------------------------------
// Enum names
// ---------------------------------------------------------------------------
namespace {
struct NamedWidget {
  const char* name;
  WidgetType type;
};
const NamedWidget kWidgetNames[] = {
    {"button", WidgetType::Button},   {"toggle", WidgetType::Toggle},     {"momentary", WidgetType::Momentary},
    {"status", WidgetType::Status},   {"sensor", WidgetType::Sensor},     {"text", WidgetType::Text},
    {"gauge", WidgetType::Gauge},     {"progress", WidgetType::Progress}, {"slider", WidgetType::Slider},
    {"graph", WidgetType::Graph},     {"select", WidgetType::Select},     {"nav", WidgetType::Nav},
    {"clock", WidgetType::Clock},     {"battery", WidgetType::Battery},   {"stepper", WidgetType::Stepper},
    {"chip", WidgetType::Chip},       {"sat_key", WidgetType::SatKey},    {"spacer", WidgetType::Spacer},
};
struct NamedAction {
  const char* name;
  ActionType type;
};
const NamedAction kActionNames[] = {
    {"ha", ActionType::Ha},           {"ha_script", ActionType::HaScript}, {"ha_scene", ActionType::HaScene}, {"ha_event", ActionType::HaEvent},
    {"companion", ActionType::Companion}, {"http", ActionType::Http},     {"osc", ActionType::Osc},
    {"mqtt", ActionType::Mqtt},       {"tcp", ActionType::Tcp},           {"udp", ActionType::Udp},
    {"obs", ActionType::Obs},         {"gateway", ActionType::Gateway},   {"nav", ActionType::Nav},
    {"local", ActionType::Local},     {"sequence", ActionType::Sequence}, {"delay", ActionType::Delay},
};
const char* const kLocalCommands[] = {
    "lock",          "unlock",          "brightness_up",   "brightness_down", "set_brightness", "screen_off",
    "toggle_power_mode", "set_power_mode", "toggle_haptics", "toggle_sound", "toggle_demo",   "start_setup_ap",
    "reboot",        "web_unlock",      "clear_group",     "identify",
};
}  // namespace

const char* widgetTypeName(WidgetType t) {
  for (const auto& n : kWidgetNames)
    if (n.type == t) return n.name;
  return "unknown";
}

WidgetType widgetTypeFromString(const std::string& s) {
  for (const auto& n : kWidgetNames)
    if (s == n.name) return n.type;
  return WidgetType::Unknown;
}

const char* actionTypeName(ActionType t) {
  for (const auto& n : kActionNames)
    if (n.type == t) return n.name;
  return "none";
}

ActionType actionTypeFromString(const std::string& s) {
  for (const auto& n : kActionNames)
    if (s == n.name) return n.type;
  return ActionType::None;
}

bool isLocalAction(ActionType t) { return t == ActionType::Nav || t == ActionType::Local || t == ActionType::Delay; }

// ---------------------------------------------------------------------------
// Config lookups
// ---------------------------------------------------------------------------
template <typename T>
static const T* findById(const std::vector<T>& v, const std::string& id) {
  for (const auto& x : v)
    if (x.id == id) return &x;
  return nullptr;
}

const Profile* Config::findProfile(const std::string& id) const { return findById(profiles, id); }
int Config::profileIndex(const std::string& id) const {
  for (size_t i = 0; i < profiles.size(); ++i)
    if (profiles[i].id == id) return (int)i;
  return -1;
}
const CompanionConn* Config::findCompanion(const std::string& id) const { return findById(companion, id); }
const HostTarget* Config::findOsc(const std::string& id) const { return findById(osc, id); }
const HostTarget* Config::findObs(const std::string& id) const { return findById(obs, id); }
const HttpTarget* Config::findHttp(const std::string& id) const { return findById(http, id); }
const GatewayTarget* Config::findGateway(const std::string& id) const { return findById(gateways, id); }

std::vector<std::string> Config::referencedEntities() const {
  std::set<std::string> ids;
  auto add = [&ids](const std::string& e) {
    if (!e.empty()) ids.insert(e);
  };
  auto addPage = [&](const Page& p) {
    for (const auto& w : p.widgets) {
      add(w.entity);
      for (const auto& v : w.visibleIf) add(v.entity);
    }
  };
  for (const auto& p : profiles)
    for (const auto& pg : p.pages) addPage(pg);
  addPage(builtinSettingsPage());
  return std::vector<std::string>(ids.begin(), ids.end());
}

const PowerProfileCfg& activePowerProfile(const Settings& s) {
  return s.powerMode == PowerMode::Event ? s.event : s.home;
}

bool layoutPreset(const std::string& name, uint8_t& cols, uint8_t& rows) {
  struct P {
    const char* n;
    uint8_t c, r;
  };
  static const P presets[] = {{"1x1", 1, 1},    {"2x2", 2, 2},   {"3x2", 3, 2},   {"2x3", 2, 3},
                              {"4+1", 2, 3},    {"sensor", 4, 3}, {"mixed", 4, 3}, {"sliders", 4, 1},
                              {"4x3", 4, 3},    {"3x3", 3, 3},    {"4x2", 4, 2},   {"2x1", 2, 1}};
  for (const auto& p : presets) {
    if (name == p.n) {
      cols = p.c;
      rows = p.r;
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
namespace {

std::string idx(const std::string& base, const char* key, size_t i) {
  return base + "." + key + "[" + std::to_string(i) + "]";
}
std::string sub(const std::string& base, const char* key) { return base.empty() ? key : base + "." + key; }

std::string getStr(JsonObjectConst o, const char* key, const std::string& def = "") {
  JsonVariantConst v = o[key];
  if (v.is<const char*>()) return v.as<const char*>();
  return def;
}

bool readStr(JsonObjectConst o, const char* key, std::string& out, Report& r, const std::string& path,
             size_t maxLen = kMaxStringBytes) {
  JsonVariantConst v = o[key];
  if (v.isNull()) return false;
  if (!v.is<const char*>()) {
    r.error(sub(path, key), "must be a string");
    return false;
  }
  std::string s = v.as<const char*>();
  if (s.size() > maxLen) {
    r.warn(sub(path, key), "too long, truncated to " + std::to_string(maxLen) + " bytes");
    s = utf8Truncate(s, maxLen);
  }
  out = s;
  return true;
}

template <typename T>
void readNum(JsonObjectConst o, const char* key, T& out, long lo, long hi, Report& r, const std::string& path) {
  JsonVariantConst v = o[key];
  if (v.isNull()) return;
  if (!v.is<long>() && !v.is<double>()) {
    r.error(sub(path, key), "must be a number");
    return;
  }
  long n = v.as<long>();
  if (n < lo || n > hi) {
    r.error(sub(path, key), "must be between " + std::to_string(lo) + " and " + std::to_string(hi));
    return;
  }
  out = (T)n;
}

void readFloat(JsonObjectConst o, const char* key, float& out, Report& r, const std::string& path) {
  JsonVariantConst v = o[key];
  if (v.isNull()) return;
  if (!v.is<double>() && !v.is<long>()) {
    r.error(sub(path, key), "must be a number");
    return;
  }
  out = v.as<float>();
}

void readBool(JsonObjectConst o, const char* key, bool& out, Report& r, const std::string& path) {
  JsonVariantConst v = o[key];
  if (v.isNull()) return;
  if (!v.is<bool>()) {
    r.error(sub(path, key), "must be true or false");
    return;
  }
  out = v.as<bool>();
}

bool readColor(JsonObjectConst o, const char* key, Rgb& out, Report& r, const std::string& path) {
  JsonVariantConst v = o[key];
  if (v.isNull()) return false;
  if (!v.is<const char*>() || !parseColor(v.as<const char*>(), out)) {
    r.error(sub(path, key), "invalid colour (use #RRGGBB)");
    return false;
  }
  return true;
}

bool isIdent(const std::string& s, size_t maxLen = 48) {
  if (s.empty() || s.size() > maxLen) return false;
  for (char c : s) {
    if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.')) return false;
  }
  return true;
}

bool validEntityRef(const std::string& e) {
  if (e.empty()) return true;
  if (startsWith(e, "mqtt:")) return e.size() > 5 && e.find_first_of("+#") == std::string::npos;
  if (startsWith(e, "obs:")) return e.size() > 4;
  if (startsWith(e, "local:")) return e.size() > 6;
  return isValidEntityId(e);
}

bool validHost(const std::string& h) {
  if (h.empty() || h.size() > 253) return false;
  for (char c : h) {
    if (!(std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == ':' || c == '_')) return false;
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------
bool validateAction(JsonVariantConst av, const Config& cfg, const std::string& path, Report& r, int depth) {
  size_t before = r.errorCount();
  if (!av.is<JsonObjectConst>()) {
    r.error(path, "action must be an object");
    return false;
  }
  JsonObjectConst a = av.as<JsonObjectConst>();
  std::string typeStr = getStr(a, "type");
  ActionType t = actionTypeFromString(typeStr);
  if (t == ActionType::None) {
    r.error(sub(path, "type"), "unknown action type '" + typeStr + "'");
    return false;
  }
  auto requireStr = [&](const char* key) -> std::string {
    std::string v = getStr(a, key);
    if (v.empty()) r.error(sub(path, key), "is required");
    return v;
  };
  auto requireObjOpt = [&](const char* key) {
    if (!a[key].isNull() && !a[key].is<JsonObjectConst>()) r.error(sub(path, key), "must be an object");
  };
  switch (t) {
    case ActionType::Ha: {
      std::string svc = requireStr("service");
      if (!svc.empty()) {
        auto parts = split(svc, '.');
        if (parts.size() != 2 || parts[0].empty() || parts[1].empty() || !isIdent(parts[0]) || !isIdent(parts[1]))
          r.error(sub(path, "service"), "must look like 'domain.service'");
      }
      requireObjOpt("target");
      requireObjOpt("data");
      break;
    }
    case ActionType::HaScript: {
      std::string s = requireStr("script");
      if (!s.empty() && !(startsWith(s, "script.") && isValidEntityId(s)))
        r.error(sub(path, "script"), "must be a script entity id, e.g. script.clean_kitchen");
      requireObjOpt("variables");
      break;
    }
    case ActionType::HaEvent: {
      std::string ev = requireStr("event");
      if (!ev.empty() && (ev.size() > 64 || !isIdent(ev)))
        r.error(sub(path, "event"), "must be an event type such as tag_scanned");
      requireObjOpt("data");
      break;
    }
    case ActionType::HaScene: {
      std::string s = requireStr("scene");
      if (!s.empty() && !(startsWith(s, "scene.") && isValidEntityId(s)))
        r.error(sub(path, "scene"), "must be a scene entity id, e.g. scene.movie");
      break;
    }
    case ActionType::Companion: {
      std::string c = requireStr("connection");
      if (!c.empty() && !cfg.findCompanion(c)) r.error(sub(path, "connection"), "unknown Companion connection '" + c + "'");
      long page = a["page"] | -1L, row = a["row"] | -1L, col = a["column"] | -1L;
      if (page < 1 || page > 999) r.error(sub(path, "page"), "must be 1..999");
      if (row < 0 || row > 99) r.error(sub(path, "row"), "must be 0..99");
      if (col < 0 || col > 99) r.error(sub(path, "column"), "must be 0..99");
      std::string mode = getStr(a, "mode", "press");
      if (mode != "press" && mode != "press_release" && mode != "latch")
        r.error(sub(path, "mode"), "must be press, press_release or latch");
      break;
    }
    case ActionType::Http: {
      std::string method = toLower(getStr(a, "method", "get"));
      if (method != "get" && method != "post" && method != "put" && method != "patch" && method != "delete")
        r.error(sub(path, "method"), "must be GET, POST, PUT, PATCH or DELETE");
      std::string url = requireStr("url");
      std::string target = getStr(a, "target");
      bool absolute = startsWith(url, "http://") || startsWith(url, "https://");
      if (!url.empty() && !absolute) {
        if (target.empty()) r.error(sub(path, "url"), "relative URL requires a 'target'");
        else if (!cfg.findHttp(target)) r.error(sub(path, "target"), "unknown HTTP target '" + target + "'");
      }
      if (!target.empty() && !cfg.findHttp(target)) r.error(sub(path, "target"), "unknown HTTP target '" + target + "'");
      requireObjOpt("headers");
      break;
    }
    case ActionType::Osc: {
      std::string tgt = requireStr("target");
      if (!tgt.empty() && !cfg.findOsc(tgt)) r.error(sub(path, "target"), "unknown OSC target '" + tgt + "'");
      std::string addr = requireStr("address");
      if (!addr.empty() && addr[0] != '/') r.error(sub(path, "address"), "must start with '/'");
      if (!a["args"].isNull() && !a["args"].is<JsonArrayConst>()) r.error(sub(path, "args"), "must be an array");
      if (a["args"].is<JsonArrayConst>() && a["args"].as<JsonArrayConst>().size() > 8)
        r.error(sub(path, "args"), "at most 8 arguments");
      break;
    }
    case ActionType::Mqtt: {
      std::string topic = requireStr("topic");
      if (topic.find_first_of("+#") != std::string::npos) r.error(sub(path, "topic"), "wildcards are not allowed when publishing");
      long qos = a["qos"] | 0L;
      if (qos < 0 || qos > 1) r.error(sub(path, "qos"), "must be 0 or 1");
      if (!cfg.mqtt.enabled) r.warn(path, "MQTT backend is disabled");
      break;
    }
    case ActionType::Tcp:
    case ActionType::Udp: {
      std::string host = requireStr("host");
      if (!host.empty() && !validHost(host)) r.error(sub(path, "host"), "invalid host name");
      long port = a["port"] | 0L;
      if (port < 1 || port > 65535) r.error(sub(path, "port"), "must be 1..65535");
      std::string enc = getStr(a, "encoding", "text");
      if (enc != "text" && enc != "hex") r.error(sub(path, "encoding"), "must be text or hex");
      if (enc == "hex") {
        std::string p = getStr(a, "payload");
        std::string compact;
        for (char c : p)
          if (!std::isspace((unsigned char)c)) compact += c;
        bool okHex = compact.size() % 2 == 0;
        for (char c : compact)
          if (!std::isxdigit((unsigned char)c)) okHex = false;
        if (!okHex) r.error(sub(path, "payload"), "invalid hex payload");
      }
      break;
    }
    case ActionType::Obs: {
      std::string c = requireStr("connection");
      if (!c.empty() && !cfg.findObs(c)) r.error(sub(path, "connection"), "unknown OBS connection '" + c + "'");
      requireStr("request");
      requireObjOpt("data");
      break;
    }
    case ActionType::Gateway: {
      std::string tgt = requireStr("target");
      if (!tgt.empty() && !cfg.findGateway(tgt)) r.error(sub(path, "target"), "unknown gateway '" + tgt + "'");
      std::string cmd = requireStr("command");
      if (!cmd.empty() && !isIdent(cmd, 64)) r.error(sub(path, "command"), "only letters, digits, '-', '_' and '.'");
      break;
    }
    case ActionType::Nav: {
      std::string to = requireStr("to");
      static const char* const fixed[] = {"next", "prev", "home", "settings", "favourite", "back"};
      bool ok = false;
      for (auto f : fixed)
        if (to == f) ok = true;
      if (startsWith(to, "page:") && to.size() > 5) ok = true;
      if (startsWith(to, "profile:") && to.size() > 8) ok = true;
      if (!to.empty() && !ok) r.error(sub(path, "to"), "must be next, prev, home, settings, favourite, back, page:<id> or profile:<id>");
      break;
    }
    case ActionType::Local: {
      std::string cmd = requireStr("command");
      bool ok = false;
      for (auto c : kLocalCommands)
        if (cmd == c) ok = true;
      if (!cmd.empty() && !ok) r.error(sub(path, "command"), "unknown local command '" + cmd + "'");
      if (cmd == "clear_group" && getStr(a, "group").empty()) r.error(sub(path, "group"), "is required");
      if (cmd == "set_power_mode") {
        std::string m = getStr(a, "mode");
        if (m != "home" && m != "event") r.error(sub(path, "mode"), "must be home or event");
      }
      if (cmd == "set_brightness" && a["value"].isNull()) r.error(sub(path, "value"), "is required");
      break;
    }
    case ActionType::Sequence: {
      if (depth >= 2) {
        r.error(path, "sequences can be nested at most two levels deep");
        break;
      }
      JsonArrayConst steps = a["steps"].as<JsonArrayConst>();
      if (steps.isNull() || steps.size() == 0) {
        r.error(sub(path, "steps"), "must be a non-empty array");
        break;
      }
      if (steps.size() > kMaxSequenceSteps) r.error(sub(path, "steps"), "at most 16 steps");
      size_t i = 0;
      for (JsonVariantConst s : steps) {
        validateAction(s, cfg, idx(path, "steps", i), r, depth + 1);
        ++i;
      }
      break;
    }
    case ActionType::Delay: {
      if (depth == 0) r.error(path, "'delay' is only allowed inside a sequence");
      long ms = a["ms"] | -1L;
      if (ms < 1 || ms > 10000) r.error(sub(path, "ms"), "must be 1..10000");
      break;
    }
    case ActionType::None:
      break;
  }
  if (depth == 0) {
    size_t len = measureJson(a);
    if (len > kMaxActionJsonBytes) r.error(path, "action is too large (max 2048 bytes of JSON)");
  }
  return r.errorCount() == before;
}

// ---------------------------------------------------------------------------
// Widgets / pages / profiles
// ---------------------------------------------------------------------------
namespace {

bool parseAction(JsonObjectConst w, const char* key, std::string& outJson, ActionType& outType, const Config& cfg,
                 const std::string& path, Report& r) {
  JsonVariantConst av = w[key];
  if (av.isNull()) return true;
  if (!validateAction(av, cfg, sub(path, key), r, 0)) return false;
  outType = actionTypeFromString(getStr(av.as<JsonObjectConst>(), "type"));
  outJson.clear();
  serializeJson(av, outJson);
  return true;
}

void parseWidget(JsonObjectConst o, Widget& w, const Page& page, const Config& cfg, const std::string& path, Report& r,
                 size_t index) {
  if (!readStr(o, "id", w.id, r, path, 48) || w.id.empty()) w.id = "w" + std::to_string(index);
  std::string type = getStr(o, "type", "button");
  w.type = widgetTypeFromString(type);
  if (w.type == WidgetType::Unknown) r.error(sub(path, "type"), "unknown widget type '" + type + "'");
  readNum(o, "x", w.x, 0, kMaxGridCells - 1, r, path);
  readNum(o, "y", w.y, 0, kMaxGridCells - 1, r, path);
  readNum(o, "w", w.w, 1, kMaxGridCells, r, path);
  readNum(o, "h", w.h, 1, kMaxGridCells, r, path);
  if (w.x + w.w > page.cols || w.y + w.h > page.rows)
    r.error(path, "widget does not fit in the " + std::to_string(page.cols) + "x" + std::to_string(page.rows) + " grid");
  readStr(o, "label", w.label, r, path, kMaxLabelBytes);
  readStr(o, "sublabel", w.sublabel, r, path, kMaxLabelBytes * 2);
  readStr(o, "icon", w.icon, r, path, 40);
  w.hasColor = readColor(o, "color", w.color, r, path);
  readStr(o, "entity", w.entity, r, path, 128);
  if (!validEntityRef(w.entity)) r.error(sub(path, "entity"), "invalid entity id '" + w.entity + "'");
  readStr(o, "attribute", w.attribute, r, path, 64);
  w.hasUnit = readStr(o, "unit", w.unit, r, path, 16);
  readNum(o, "decimals", w.decimals, -1, 4, r, path);
  readFloat(o, "min", w.min, r, path);
  readFloat(o, "max", w.max, r, path);
  readFloat(o, "step", w.step, r, path);
  if (w.max <= w.min) r.error(path, "'max' must be greater than 'min'");
  if (w.step <= 0) r.error(sub(path, "step"), "must be > 0");
  readBool(o, "hide_when_unsupported", w.hideWhenUnsupported, r, path);
  readBool(o, "show_label", w.showLabel, r, path);
  readBool(o, "expect_state_change", w.expectStateChange, r, path);
  readNum(o, "stale_after_s", w.staleAfterS, 0, 7 * 24 * 3600, r, path);
  readNum(o, "confirm_timeout_ms", w.confirmTimeoutMs, 0, 600000, r, path);
  readStr(o, "confirm_text", w.confirmText, r, path, 96);
  readStr(o, "value", w.value, r, path, 96);

  std::string guard = getStr(o, "guard", "none");
  if (guard == "confirm") w.guard = Guard::Confirm;
  else if (guard == "hold") w.guard = Guard::Hold;
  else if (guard != "none") r.error(sub(path, "guard"), "must be none, confirm or hold");

  // thresholds
  if (o["thresholds"].is<JsonArrayConst>()) {
    size_t i = 0;
    float last = -1e30f;
    for (JsonVariantConst tv : o["thresholds"].as<JsonArrayConst>()) {
      std::string tp = idx(path, "thresholds", i++);
      if (!tv.is<JsonObjectConst>()) {
        r.error(tp, "must be an object");
        continue;
      }
      JsonObjectConst to = tv.as<JsonObjectConst>();
      Threshold t;
      if (to["max"].isNull()) t.max = 1e30f;  // open-ended top band
      else readFloat(to, "max", t.max, r, tp);
      if (!readColor(to, "color", t.color, r, tp)) r.error(sub(tp, "color"), "is required");
      readStr(to, "label", t.label, r, tp, 24);
      if (t.max < last) r.error(tp, "thresholds must be sorted by ascending 'max'");
      last = t.max;
      w.thresholds.push_back(t);
    }
  } else if (!o["thresholds"].isNull()) {
    r.error(sub(path, "thresholds"), "must be an array");
  }

  // dynamic state rules
  if (o["states"].is<JsonArrayConst>()) {
    size_t i = 0;
    for (JsonVariantConst sv : o["states"].as<JsonArrayConst>()) {
      std::string sp = idx(path, "states", i++);
      if (!sv.is<JsonObjectConst>()) {
        r.error(sp, "must be an object");
        continue;
      }
      JsonObjectConst so = sv.as<JsonObjectConst>();
      StateRule rule;
      readStr(so, "state", rule.state, r, sp, 96);
      if (!so["above"].isNull()) {
        rule.hasAbove = true;
        readFloat(so, "above", rule.above, r, sp);
      }
      if (!so["below"].isNull()) {
        rule.hasBelow = true;
        readFloat(so, "below", rule.below, r, sp);
      }
      rule.hasColor = readColor(so, "color", rule.color, r, sp);
      readStr(so, "label", rule.label, r, sp, kMaxLabelBytes);
      readStr(so, "icon", rule.icon, r, sp, 40);
      readStr(so, "text", rule.text, r, sp, kMaxLabelBytes);
      if (rule.state.empty() && !rule.hasAbove && !rule.hasBelow) r.error(sp, "needs 'state', 'above' or 'below'");
      w.rules.push_back(rule);
    }
  }

  // visibility / capability conditions
  if (o["visible_if"].is<JsonArrayConst>()) {
    size_t i = 0;
    for (JsonVariantConst vv : o["visible_if"].as<JsonArrayConst>()) {
      std::string vp = idx(path, "visible_if", i++);
      JsonObjectConst vo = vv.as<JsonObjectConst>();
      VisibilityRule v;
      if (vo["exists"].is<const char*>()) {
        v.kind = VisibilityRule::Kind::Exists;
        v.entity = vo["exists"].as<const char*>();
      } else if (vo["feature"].is<JsonObjectConst>()) {
        v.kind = VisibilityRule::Kind::Feature;
        v.entity = getStr(vo["feature"], "entity");
        v.bit = vo["feature"]["bit"] | 0UL;
        if (v.bit == 0) r.error(vp, "feature.bit must be a non-zero bit mask");
      } else if (vo["attr_contains"].is<JsonObjectConst>()) {
        v.kind = VisibilityRule::Kind::AttrContains;
        v.entity = getStr(vo["attr_contains"], "entity");
        v.attr = getStr(vo["attr_contains"], "attr");
        v.value = getStr(vo["attr_contains"], "value");
        if (v.attr.empty()) r.error(vp, "attr_contains.attr is required");
      } else if (vo["state_is"].is<JsonObjectConst>() || vo["state_not"].is<JsonObjectConst>()) {
        bool is = vo["state_is"].is<JsonObjectConst>();
        JsonObjectConst so = is ? vo["state_is"] : vo["state_not"];
        v.kind = is ? VisibilityRule::Kind::StateIs : VisibilityRule::Kind::StateNot;
        v.entity = getStr(so, "entity");
        v.value = getStr(so, "state");
      } else {
        r.error(vp, "expected one of exists, feature, attr_contains, state_is, state_not");
        continue;
      }
      if (v.entity.empty() || !validEntityRef(v.entity)) r.error(vp, "invalid or missing entity");
      w.visibleIf.push_back(v);
    }
  }

  parseAction(o, "action", w.action, w.actionType, cfg, path, r);
  parseAction(o, "long_action", w.longAction, w.longActionType, cfg, path, r);

  switch (w.type) {
    case WidgetType::Chip: {
      readStr(o, "group", w.group, r, path, 32);
      if (w.group.empty() || !isIdent(w.group)) r.error(sub(path, "group"), "chip needs a group name");
      if (w.value.empty()) r.error(sub(path, "value"), "chip needs a value");
      if (o["segments"].is<JsonArrayConst>()) serializeJson(o["segments"], w.segmentsJson);
      break;
    }
    case WidgetType::Select: {
      if (o["options"].is<JsonArrayConst>()) {
        size_t i = 0;
        for (JsonVariantConst ov : o["options"].as<JsonArrayConst>()) {
          std::string op = idx(path, "options", i++);
          SelectOption opt;
          if (ov.is<const char*>()) {
            opt.label = opt.value = ov.as<const char*>();
          } else if (ov.is<JsonObjectConst>()) {
            JsonObjectConst oo = ov.as<JsonObjectConst>();
            readStr(oo, "label", opt.label, r, op, kMaxLabelBytes);
            readStr(oo, "value", opt.value, r, op, 96);
            readStr(oo, "icon", opt.icon, r, op, 40);
            if (opt.label.empty()) opt.label = opt.value;
            if (!oo["action"].isNull()) {
              if (validateAction(oo["action"], cfg, sub(op, "action"), r, 0)) serializeJson(oo["action"], opt.action);
            }
          } else {
            r.error(op, "must be a string or object");
            continue;
          }
          if (opt.value.empty() && opt.action.empty()) r.error(op, "option needs a value or an action");
          w.options.push_back(opt);
        }
        if (w.options.size() > 16) r.error(sub(path, "options"), "at most 16 options");
      }
      std::string dom = entityDomain(w.entity);
      bool entityProvidesOptions = dom == "select" || dom == "input_select";
      if (w.options.empty() && !entityProvidesOptions && w.attribute.empty())
        r.error(path, "select needs 'options' or a select/input_select entity");
      break;
    }
    case WidgetType::SatKey: {
      readStr(o, "connection", w.connection, r, path, 48);
      readNum(o, "key", w.key, 0, 255, r, path);
      if (!cfg.findCompanion(w.connection)) r.error(sub(path, "connection"), "unknown Companion connection");
      break;
    }
    case WidgetType::Graph: {
      std::string period = getStr(o, "period", "1h");
      if (period == "1h") w.periodS = 3600;
      else if (period == "24h") w.periodS = 86400;
      else r.error(sub(path, "period"), "must be 1h or 24h");
      if (w.entity.empty()) r.error(sub(path, "entity"), "graph needs an entity");
      break;
    }
    case WidgetType::Slider:
    case WidgetType::Stepper:
      if (w.entity.empty() && w.actionType == ActionType::None)
        r.error(path, std::string(widgetTypeName(w.type)) + " needs an entity or an action");
      break;
    case WidgetType::Sensor:
    case WidgetType::Gauge:
    case WidgetType::Progress:
    case WidgetType::Toggle:
    case WidgetType::Status:
    case WidgetType::Text:
      if (w.entity.empty()) r.error(sub(path, "entity"), std::string(widgetTypeName(w.type)) + " needs an entity");
      break;
    case WidgetType::Momentary:
      if (w.actionType == ActionType::None) r.error(sub(path, "action"), "momentary needs an action");
      break;
    default:
      break;
  }
  // Momentary widgets may define an explicit release action (e.g. OSC 1 on press, 0 on release).
  parseAction(o, "release_action", w.releaseAction, w.releaseActionType, cfg, path, r);
  if (!w.releaseAction.empty() && w.type != WidgetType::Momentary)
    r.warn(sub(path, "release_action"), "only used by momentary widgets");
}

void parsePage(JsonObjectConst o, Page& p, const Config& cfg, const std::string& path, Report& r) {
  if (!readStr(o, "id", p.id, r, path, 48) || !isIdent(p.id)) r.error(sub(path, "id"), "page id is required (letters, digits, - _ .)");
  readStr(o, "title", p.title, r, path, kMaxLabelBytes);
  if (p.title.empty()) p.title = p.id;
  readStr(o, "icon", p.icon, r, path, 40);
  readBool(o, "hidden", p.hidden, r, path);
  std::string kind = getStr(o, "kind", "grid");
  if (kind == "grid") p.kind = PageKind::Grid;
  else if (kind == "settings") p.kind = PageKind::Settings;
  else if (kind == "satellite") p.kind = PageKind::Satellite;
  else r.error(sub(path, "kind"), "must be grid, settings or satellite");

  std::string layout = getStr(o, "layout");
  if (!layout.empty() && !layoutPreset(layout, p.cols, p.rows)) r.error(sub(path, "layout"), "unknown layout preset '" + layout + "'");
  readNum(o, "columns", p.cols, 1, kMaxGridCells, r, path);
  readNum(o, "rows", p.rows, 1, kMaxGridCells, r, path);

  if (p.kind == PageKind::Satellite) {
    readStr(o, "connection", p.connection, r, path, 48);
    const CompanionConn* c = cfg.findCompanion(p.connection);
    if (!c) {
      r.error(sub(path, "connection"), "satellite page needs a valid Companion connection");
      return;
    }
    if (!c->satellite.enabled) r.warn(path, "Companion Satellite is disabled for connection '" + p.connection + "'");
    p.cols = c->satellite.cols;
    p.rows = c->satellite.rows;
    // Keys are generated from the surface size; explicit widgets are ignored.
    p.widgets.clear();
    for (uint8_t row = 0; row < p.rows; ++row) {
      for (uint8_t col = 0; col < p.cols; ++col) {
        Widget w;
        w.type = WidgetType::SatKey;
        w.id = "k" + std::to_string(row * p.cols + col);
        w.x = col;
        w.y = row;
        w.connection = p.connection;
        w.key = (uint16_t)(row * p.cols + col);
        p.widgets.push_back(w);
      }
    }
    return;
  }
  if (p.kind == PageKind::Settings) return;

  JsonArrayConst arr = o["widgets"].as<JsonArrayConst>();
  if (arr.isNull()) {
    if (!o["widgets"].isNull()) r.error(sub(path, "widgets"), "must be an array");
    return;
  }
  if (arr.size() > kMaxWidgetsPerPage) r.error(sub(path, "widgets"), "at most 24 widgets per page");
  bool occupied[kMaxGridCells][kMaxGridCells] = {};
  std::set<std::string> ids;
  size_t i = 0;
  for (JsonVariantConst wv : arr) {
    std::string wp = idx(path, "widgets", i);
    if (!wv.is<JsonObjectConst>()) {
      r.error(wp, "must be an object");
      ++i;
      continue;
    }
    Widget w;
    parseWidget(wv.as<JsonObjectConst>(), w, p, cfg, wp, r, i);
    if (!ids.insert(w.id).second) r.error(sub(wp, "id"), "duplicate widget id '" + w.id + "'");
    bool overlap = false;
    for (int y = w.y; y < w.y + w.h && y < kMaxGridCells; ++y)
      for (int x = w.x; x < w.x + w.w && x < kMaxGridCells; ++x) {
        if (occupied[y][x]) overlap = true;
        occupied[y][x] = true;
      }
    if (overlap) r.error(wp, "widget overlaps another widget");
    p.widgets.push_back(std::move(w));
    ++i;
  }
}

void parsePowerProfile(JsonObjectConst o, PowerProfileCfg& p, Report& r, const std::string& path) {
  if (o.isNull()) return;
  readNum(o, "dim_after_s", p.dimAfterS, 0, 86400, r, path);
  readNum(o, "off_after_s", p.offAfterS, 0, 86400, r, path);
  readNum(o, "sleep_after_min", p.sleepAfterMin, 0, 1440, r, path);
  readBool(o, "lift_to_wake", p.liftToWake, r, path);
  readBool(o, "wifi_power_save", p.wifiPowerSave, r, path);
  if (p.offAfterS && p.dimAfterS && p.offAfterS < p.dimAfterS) r.warn(path, "off_after_s is shorter than dim_after_s");
}

void parseSettings(JsonObjectConst root, Settings& s, Report& r) {
  JsonObjectConst d = root["device"];
  if (!d.isNull()) {
    readStr(d, "name", s.deviceName, r, "device", 48);
    readStr(d, "hostname", s.hostname, r, "device", 32);
    readStr(d, "timezone", s.timezone, r, "device", 64);
    if (!isIdent(s.hostname, 32) || s.hostname.find('.') != std::string::npos || s.hostname.find('_') != std::string::npos)
      r.error("device.hostname", "use letters, digits and '-' only");
    if (d["ntp"].is<JsonArrayConst>())
      for (JsonVariantConst n : d["ntp"].as<JsonArrayConst>())
        if (n.is<const char*>() && s.ntpServers.size() < 3) s.ntpServers.push_back(n.as<const char*>());
  }
  if (s.ntpServers.empty()) s.ntpServers = {"pool.ntp.org", "time.google.com"};

  JsonObjectConst disp = root["display"];
  if (!disp.isNull()) {
    readNum(disp, "brightness", s.brightness, 5, 100, r, "display");
    readNum(disp, "dim_brightness", s.dimBrightness, 1, 100, r, "display");
    readColor(disp, "accent", s.accent, r, "display");
    readBool(disp, "show_page_dots", s.showPageDots, r, "display");
    readBool(disp, "transitions", s.transitions, r, "display");
  }
  JsonObjectConst pw = root["power"];
  if (!pw.isNull()) {
    std::string mode = getStr(pw, "mode", "home");
    if (mode == "event") s.powerMode = PowerMode::Event;
    else if (mode == "home") s.powerMode = PowerMode::Home;
    else r.error("power.mode", "must be home or event");
    s.event.dimAfterS = 120;
    s.event.offAfterS = 0;
    s.event.liftToWake = false;
    s.event.wifiPowerSave = false;
    parsePowerProfile(pw["home"], s.home, r, "power.home");
    parsePowerProfile(pw["event"], s.event, r, "power.event");
    readNum(pw, "low_battery_pct", s.lowBatteryPct, 0, 50, r, "power");
    readNum(pw, "critical_battery_pct", s.criticalBatteryPct, 0, 30, r, "power");
    readBool(pw, "stay_awake_on_usb", s.stayAwakeOnUsb, r, "power");
    readNum(pw, "battery_mah", s.batteryMah, 100, 10000, r, "power");
  } else {
    s.event.dimAfterS = 120;
    s.event.offAfterS = 0;
    s.event.liftToWake = false;
    s.event.wifiPowerSave = false;
  }
  JsonObjectConst fb = root["feedback"];
  if (!fb.isNull()) {
    readBool(fb, "haptics", s.haptics, r, "feedback");
    readNum(fb, "haptic_strength", s.hapticStrength, 0, 255, r, "feedback");
    readBool(fb, "sound", s.sound, r, "feedback");
    readNum(fb, "volume", s.volume, 0, 100, r, "feedback");
    readBool(fb, "connection_alerts", s.connectionAlerts, r, "feedback");
  }
  JsonObjectConst nav = root["navigation"];
  if (!nav.isNull()) {
    readBool(nav, "swipe", s.swipe, r, "navigation");
    readBool(nav, "remember_last_page", s.rememberLastPage, r, "navigation");
    readBool(nav, "lock_on_sleep", s.lockOnSleep, r, "navigation");
    readNum(nav, "long_press_ms", s.longPressMs, 250, 3000, r, "navigation");
    readNum(nav, "press_delay_ms", s.pressDelayMs, 0, 500, r, "navigation");
    readNum(nav, "nav_lockout_ms", s.navLockoutMs, 0, 2000, r, "navigation");
    JsonObjectConst fav = nav["favourite"];
    if (!fav.isNull()) {
      readStr(fav, "profile", s.favouriteProfile, r, "navigation.favourite", 48);
      readStr(fav, "page", s.favouritePage, r, "navigation.favourite", 48);
    }
  }
  JsonObjectConst net = root["network"];
  if (!net.isNull()) {
    readNum(net, "http_timeout_ms", s.httpTimeoutMs, 300, 10000, r, "network");
    readNum(net, "connect_timeout_ms", s.connectTimeoutMs, 300, 10000, r, "network");
    readBool(net, "mdns", s.mdns, r, "network");
  }
  JsonObjectConst web = root["web"];
  if (!web.isNull()) {
    std::string access = getStr(web, "access", "always");
    if (access == "on_demand") s.webOnDemand = true;
    else if (access != "always") r.error("web.access", "must be always or on_demand");
  }
  JsonObjectConst ota = root["ota"];
  if (!ota.isNull()) readBool(ota, "arduino_ota", s.arduinoOta, r, "ota");
  JsonObjectConst demo = root["demo"];
  if (!demo.isNull()) {
    readBool(demo, "enabled", s.demo, r, "demo");
    readBool(demo, "simulate_failures", s.demoFailures, r, "demo");
    readBool(demo, "simulate_battery", s.demoBattery, r, "demo");
  }
}

void parseBackends(JsonObjectConst root, Config& c, Report& r) {
  JsonObjectConst b = root["backends"];
  if (b.isNull()) return;
  JsonObjectConst ha = b["home_assistant"];
  if (!ha.isNull()) {
    const std::string p = "backends.home_assistant";
    readBool(ha, "enabled", c.ha.enabled, r, p);
    readStr(ha, "url", c.ha.url, r, p, 128);
    readStr(ha, "ca_file", c.ha.caFile, r, p, 64);
    readBool(ha, "insecure_tls", c.ha.insecureTls, r, p);
    readNum(ha, "ping_interval_s", c.ha.pingIntervalS, 5, 300, r, p);
    UrlParts u;
    if (c.ha.enabled && (!parseUrl(c.ha.url, u) || (u.scheme != "http" && u.scheme != "https")))
      r.error(sub(p, "url"), "must be http(s)://host:port");
    if (c.ha.insecureTls) r.warn(sub(p, "insecure_tls"), "TLS certificate validation is disabled");
  }
  auto parseHostList = [&](const char* key, std::vector<HostTarget>& out, uint16_t defPort) {
    JsonArrayConst arr = b[key].as<JsonArrayConst>();
    std::set<std::string> ids;
    size_t i = 0;
    for (JsonVariantConst v : arr) {
      std::string p = idx("backends", key, i++);
      JsonObjectConst o = v.as<JsonObjectConst>();
      HostTarget t;
      t.port = defPort;
      readStr(o, "id", t.id, r, p, 48);
      readStr(o, "host", t.host, r, p, 128);
      readNum(o, "port", t.port, 1, 65535, r, p);
      readBool(o, "enabled", t.enabled, r, p);
      if (!isIdent(t.id)) r.error(sub(p, "id"), "id is required");
      if (!validHost(t.host)) r.error(sub(p, "host"), "invalid host");
      if (!ids.insert(t.id).second) r.error(sub(p, "id"), "duplicate id");
      out.push_back(t);
    }
  };
  {
    JsonArrayConst arr = b["companion"].as<JsonArrayConst>();
    size_t i = 0;
    std::set<std::string> ids;
    for (JsonVariantConst v : arr) {
      std::string p = idx("backends", "companion", i++);
      JsonObjectConst o = v.as<JsonObjectConst>();
      CompanionConn cc;
      readStr(o, "id", cc.id, r, p, 48);
      readStr(o, "host", cc.host, r, p, 128);
      readNum(o, "port", cc.port, 1, 65535, r, p);
      if (!isIdent(cc.id)) r.error(sub(p, "id"), "id is required");
      if (!validHost(cc.host)) r.error(sub(p, "host"), "invalid host");
      if (!ids.insert(cc.id).second) r.error(sub(p, "id"), "duplicate id");
      JsonObjectConst sat = o["satellite"];
      if (!sat.isNull()) {
        std::string sp = sub(p, "satellite");
        readBool(sat, "enabled", cc.satellite.enabled, r, sp);
        readNum(sat, "port", cc.satellite.port, 1, 65535, r, sp);
        readNum(sat, "columns", cc.satellite.cols, 1, kMaxGridCells, r, sp);
        readNum(sat, "rows", cc.satellite.rows, 1, kMaxGridCells, r, sp);
        readStr(sat, "bitmaps", cc.satellite.bitmaps, r, sp, 8);
        readNum(sat, "bitmap_size", cc.satellite.bitmapSize, 16, 160, r, sp);
        if (cc.satellite.bitmaps != "off" && cc.satellite.bitmaps != "rgb" && cc.satellite.bitmaps != "png")
          r.error(sub(sp, "bitmaps"), "must be off, rgb or png");
      }
      c.companion.push_back(cc);
    }
  }
  parseHostList("osc", c.osc, 7000);
  parseHostList("obs", c.obs, 4455);
  {
    JsonArrayConst arr = b["http"].as<JsonArrayConst>();
    size_t i = 0;
    for (JsonVariantConst v : arr) {
      std::string p = idx("backends", "http", i++);
      JsonObjectConst o = v.as<JsonObjectConst>();
      HttpTarget t;
      readStr(o, "id", t.id, r, p, 48);
      readStr(o, "base_url", t.baseUrl, r, p, 128);
      readStr(o, "ca_file", t.caFile, r, p, 64);
      readBool(o, "insecure_tls", t.insecureTls, r, p);
      if (o["headers"].is<JsonObjectConst>()) serializeJson(o["headers"], t.headersJson);
      UrlParts u;
      if (!isIdent(t.id)) r.error(sub(p, "id"), "id is required");
      if (!parseUrl(t.baseUrl, u) || (u.scheme != "http" && u.scheme != "https")) r.error(sub(p, "base_url"), "must be http(s)://...");
      c.http.push_back(t);
    }
  }
  {
    JsonArrayConst arr = b["gateway"].as<JsonArrayConst>();
    size_t i = 0;
    for (JsonVariantConst v : arr) {
      std::string p = idx("backends", "gateway", i++);
      JsonObjectConst o = v.as<JsonObjectConst>();
      GatewayTarget t;
      readStr(o, "id", t.id, r, p, 48);
      readStr(o, "url", t.url, r, p, 128);
      readStr(o, "ca_file", t.caFile, r, p, 64);
      readBool(o, "insecure_tls", t.insecureTls, r, p);
      UrlParts u;
      if (!isIdent(t.id)) r.error(sub(p, "id"), "id is required");
      if (!parseUrl(t.url, u) || (u.scheme != "http" && u.scheme != "https")) r.error(sub(p, "url"), "must be http(s)://...");
      if (u.scheme == "http") r.warn(sub(p, "url"), "gateway traffic is not encrypted; use https");
      c.gateways.push_back(t);
    }
  }
  JsonObjectConst mq = b["mqtt"];
  if (!mq.isNull()) {
    const std::string p = "backends.mqtt";
    readBool(mq, "enabled", c.mqtt.enabled, r, p);
    readStr(mq, "host", c.mqtt.host, r, p, 128);
    readNum(mq, "port", c.mqtt.port, 1, 65535, r, p);
    readBool(mq, "tls", c.mqtt.tls, r, p);
    readStr(mq, "client_id", c.mqtt.clientId, r, p, 64);
    readStr(mq, "base_topic", c.mqtt.baseTopic, r, p, 64);
    readStr(mq, "ca_file", c.mqtt.caFile, r, p, 64);
    readBool(mq, "insecure_tls", c.mqtt.insecureTls, r, p);
    if (c.mqtt.enabled && !validHost(c.mqtt.host)) r.error(sub(p, "host"), "invalid host");
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Migration
// ---------------------------------------------------------------------------
int migrateConfig(JsonDocument& doc, Report& r) {
  if (!doc.is<JsonObject>()) return -1;
  int version = doc["schema"] | 0;
  if (version > kSchemaVersion) {
    r.error("schema", "configuration was created by newer firmware (schema " + std::to_string(version) + ")");
    return version;
  }
  if (version == 0) {
    // Pre-release documents had no version marker; they are structurally v1.
    if (!doc["profiles"].isNull()) r.warn("schema", "missing schema version, assuming 1");
    doc["schema"] = kSchemaVersion;
  }
  // Future migrations go here: if (version < 2) { ...; doc["schema"] = 2; }
  return version;
}

// ---------------------------------------------------------------------------
// Top level
// ---------------------------------------------------------------------------
// "sensors": optional Port A units (see docs/SENSORS.md).
void parseSensors(JsonObjectConst root, Config& c, Report& r) {
  JsonObjectConst so = root["sensors"].as<JsonObjectConst>();
  if (so.isNull()) return;
  JsonObjectConst to = so["tof"].as<JsonObjectConst>();
  if (!to.isNull()) {
    TofConfig& t = c.sensors.tof;
    const std::string p = "sensors.tof";
    readBool(to, "enabled", t.enabled, r, p);
    readFloat(to, "min_cm", t.minCm, r, p);
    readFloat(to, "max_cm", t.maxCm, r, p);
    if (t.minCm < 0 || t.maxCm > 400 || t.maxCm - t.minCm < 5)
      r.error(sub(p, "max_cm"), "need 0 <= min_cm < max_cm <= 400 with at least 5 cm between them");
    readNum(to, "rate_hz", t.rateHz, 5, 50, r, p);
    readFloat(to, "smoothing", t.smoothing, r, p);
    if (t.smoothing < 0 || t.smoothing > 0.95f) r.error(sub(p, "smoothing"), "must be between 0 and 0.95");
    readBool(to, "invert", t.invert, r, p);
    readNum(to, "timeout_ms", t.timeoutMs, 50, 5000, r, p);
    readBool(to, "websocket", t.websocket, r, p);
    size_t i = 0;
    for (JsonVariantConst ov : to["outputs"].as<JsonArrayConst>()) {
      std::string op = idx(p, "outputs", i++);
      if (i > 4) {
        r.error(op, "at most 4 outputs");
        break;
      }
      JsonObjectConst oo = ov.as<JsonObjectConst>();
      HandOutput o;
      readStr(oo, "osc", o.osc, r, op, 48);
      if (!c.findOsc(o.osc)) r.error(sub(op, "osc"), "unknown OSC target '" + o.osc + "' (add it under backends.osc)");
      readStr(oo, "address", o.address, r, op, 120);
      readStr(oo, "presence_address", o.presenceAddress, r, op, 120);
      if (o.address.empty() || o.address[0] != '/') r.error(sub(op, "address"), "must start with /");
      if (!o.presenceAddress.empty() && o.presenceAddress[0] != '/')
        r.error(sub(op, "presence_address"), "must start with /");
      readFloat(oo, "min", o.min, r, op);
      readFloat(oo, "max", o.max, r, op);
      std::string wa = getStr(oo, "when_absent", "zero");
      if (wa == "zero") o.whenAbsent = HandOutput::Absent::Zero;
      else if (wa == "hold") o.whenAbsent = HandOutput::Absent::Hold;
      else if (wa == "max") o.whenAbsent = HandOutput::Absent::Max;
      else r.error(sub(op, "when_absent"), "must be zero, hold or max");
      t.outputs.push_back(o);
    }
  }
  JsonObjectConst no = so["nfc"].as<JsonObjectConst>();
  if (!no.isNull()) {
    NfcConfig& n = c.sensors.nfc;
    const std::string p = "sensors.nfc";
    readBool(no, "enabled", n.enabled, r, p);
    readBool(no, "ha_tag_event", n.haTagEvent, r, p);
    readNum(no, "repeat_ms", n.repeatMs, 300, 60000, r, p);
    if (!no["unknown_action"].isNull()) parseAction(no, "unknown_action", n.unknownAction, n.unknownActionType, c, p, r);
    std::set<std::string> seen;
    size_t i = 0;
    for (JsonVariantConst tv : no["tags"].as<JsonArrayConst>()) {
      std::string tp = idx(p, "tags", i++);
      if (i > 64) {
        r.error(tp, "at most 64 tags");
        break;
      }
      JsonObjectConst tobj = tv.as<JsonObjectConst>();
      NfcTag tag;
      std::string raw;
      readStr(tobj, "uid", raw, r, tp, 40);
      tag.uid = normalizeUid(raw);
      if (tag.uid.empty()) r.error(sub(tp, "uid"), "must be the tag's UID in hex, e.g. 04:A2:B3:C4:D5:E6:80");
      else if (!seen.insert(tag.uid).second) r.error(sub(tp, "uid"), "duplicate tag " + tag.uid);
      readStr(tobj, "label", tag.label, r, tp, 32);
      if (!tobj["action"].isNull()) parseAction(tobj, "action", tag.action, tag.actionType, c, tp, r);
      n.tags.push_back(std::move(tag));
    }
  }
}

bool parseConfig(JsonDocument& doc, Config& c, Report& r) {
  c = Config();
  if (!doc.is<JsonObject>()) {
    r.error("", "configuration must be a JSON object");
    return false;
  }
  migrateConfig(doc, r);
  if (!r.ok()) return false;
  JsonObjectConst root = doc.as<JsonObjectConst>();
  c.schema = kSchemaVersion;
  parseSettings(root, c.settings, r);
  parseBackends(root, c, r);
  parseSensors(root, c, r);

  JsonArrayConst profiles = root["profiles"].as<JsonArrayConst>();
  if (profiles.isNull() || profiles.size() == 0) {
    r.error("profiles", "at least one profile is required");
    return false;
  }
  if (profiles.size() > kMaxProfiles) r.error("profiles", "at most 8 profiles");
  std::set<std::string> profileIds;
  size_t pi = 0;
  for (JsonVariantConst pv : profiles) {
    std::string pp = idx("", "profiles", pi++).substr(1);
    JsonObjectConst po = pv.as<JsonObjectConst>();
    Profile prof;
    if (!readStr(po, "id", prof.id, r, pp, 48) || !isIdent(prof.id)) r.error(sub(pp, "id"), "profile id is required");
    readStr(po, "name", prof.name, r, pp, 24);
    if (prof.name.empty()) prof.name = prof.id;
    prof.hasAccent = readColor(po, "accent", prof.accent, r, pp);
    if (!profileIds.insert(prof.id).second) r.error(sub(pp, "id"), "duplicate profile id '" + prof.id + "'");
    JsonArrayConst pages = po["pages"].as<JsonArrayConst>();
    if (pages.isNull() || pages.size() == 0) r.error(sub(pp, "pages"), "a profile needs at least one page");
    if (pages.size() > kMaxPagesPerProfile) r.error(sub(pp, "pages"), "at most 16 pages per profile");
    std::set<std::string> pageIds;
    size_t gi = 0;
    for (JsonVariantConst pgv : pages) {
      std::string pgp = idx(pp, "pages", gi++);
      Page page;
      parsePage(pgv.as<JsonObjectConst>(), page, c, pgp, r);
      if (!pageIds.insert(page.id).second) r.error(sub(pgp, "id"), "duplicate page id '" + page.id + "'");
      prof.pages.push_back(std::move(page));
    }
    bool anyVisible = false;
    for (const auto& pg : prof.pages)
      if (!pg.hidden) anyVisible = true;
    if (!prof.pages.empty() && !anyVisible) r.error(sub(pp, "pages"), "at least one page must be visible");
    c.profiles.push_back(std::move(prof));
  }
  c.activeProfile = getStr(root, "active_profile", c.profiles.empty() ? "" : c.profiles[0].id);
  if (!c.findProfile(c.activeProfile)) {
    r.warn("active_profile", "unknown profile, using the first one");
    c.activeProfile = c.profiles.empty() ? "" : c.profiles[0].id;
  }
  if (!c.settings.favouriteProfile.empty()) {
    const Profile* fp = c.findProfile(c.settings.favouriteProfile);
    bool ok = fp != nullptr;
    if (fp && !c.settings.favouritePage.empty()) {
      ok = false;
      for (const auto& pg : fp->pages)
        if (pg.id == c.settings.favouritePage) ok = true;
    }
    if (!ok) r.warn("navigation.favourite", "favourite page not found");
  }
  // Unknown top-level keys are tolerated (forward compatibility) but reported.
  static const char* const known[] = {"schema", "device", "display", "power", "feedback", "navigation", "network",
                                      "web", "ota", "demo", "backends", "profiles", "active_profile", "meta",
                                      "sensors"};
  for (JsonPairConst kv : root) {
    bool k = false;
    for (auto n : known)
      if (std::string(kv.key().c_str()) == n) k = true;
    if (!k) r.warn(kv.key().c_str(), "unknown key ignored");
  }
  return r.ok();
}

bool parseConfigJson(const char* json, size_t len, Config& out, Report& r) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json, len, DeserializationOption::NestingLimit(kConfigNestingLimit));
  if (err) {
    r.error("", std::string("JSON syntax error: ") + err.c_str());
    return false;
  }
  return parseConfig(doc, out, r);
}

// ---------------------------------------------------------------------------
// Built-in settings page
// ---------------------------------------------------------------------------
const Page& builtinSettingsPage() {
  static Page page;
  static bool built = false;
  if (built) return page;
  built = true;
  page.id = "settings";
  page.title = "Settings";
  page.icon = "gear";
  page.kind = PageKind::Settings;
  page.cols = 4;
  page.rows = 3;
  auto mk = [](const char* id, WidgetType t, uint8_t x, uint8_t y, uint8_t w, const char* label, const char* icon,
               const char* entity, const char* action) {
    Widget wd;
    wd.id = id;
    wd.type = t;
    wd.x = x;
    wd.y = y;
    wd.w = w;
    wd.label = label;
    wd.icon = icon;
    wd.entity = entity;
    if (action && *action) {
      wd.action = action;
      wd.actionType = ActionType::Local;
    }
    wd.expectStateChange = true;
    wd.confirmTimeoutMs = 1500;
    return wd;
  };
  page.widgets.push_back(mk("mode", WidgetType::Toggle, 0, 0, 1, "Event mode", "bolt", "local:power_mode",
                            R"({"type":"local","command":"toggle_power_mode"})"));
  page.widgets.push_back(mk("haptics", WidgetType::Toggle, 1, 0, 1, "Haptics", "vibrate", "local:haptics",
                            R"({"type":"local","command":"toggle_haptics"})"));
  page.widgets.push_back(mk("sound", WidgetType::Toggle, 2, 0, 1, "Sound", "volume", "local:sound",
                            R"({"type":"local","command":"toggle_sound"})"));
  page.widgets.push_back(mk("demo", WidgetType::Toggle, 3, 0, 1, "Demo", "flask", "local:demo",
                            R"({"type":"local","command":"toggle_demo"})"));
  Widget bri = mk("brightness", WidgetType::Slider, 0, 1, 2, "Brightness", "sun", "local:brightness",
                  R"({"type":"local","command":"set_brightness","value":"${value}"})");
  bri.min = 5;
  bri.max = 100;
  bri.step = 5;
  bri.unit = "%";
  bri.hasUnit = true;
  page.widgets.push_back(bri);
  Widget net = mk("network", WidgetType::Text, 2, 1, 1, "Network", "wifi", "local:wifi", "");
  net.sublabel = "{attr:ip}";
  page.widgets.push_back(net);
  page.widgets.push_back(mk("battery", WidgetType::Battery, 3, 1, 1, "Battery", "battery", "local:battery", ""));
  Widget lock = mk("lock", WidgetType::Button, 0, 2, 1, "Lock", "lock", "", R"({"type":"local","command":"lock"})");
  page.widgets.push_back(lock);
  Widget ap = mk("setup", WidgetType::Button, 1, 2, 1, "Wi-Fi setup", "wifi", "", R"({"type":"local","command":"start_setup_ap"})");
  ap.guard = Guard::Hold;
  ap.confirmText = "Start the setup access point?";
  page.widgets.push_back(ap);
  Widget sys = mk("system", WidgetType::Text, 2, 2, 1, "System", "info", "local:system", "");
  sys.sublabel = "{attr:backends}";
  // Long press: unlock the web configurator for 10 min (web.access = on_demand).
  sys.longAction = R"({"type":"local","command":"web_unlock"})";
  sys.longActionType = ActionType::Local;
  page.widgets.push_back(sys);
  Widget reboot = mk("reboot", WidgetType::Button, 3, 2, 1, "Reboot", "refresh", "", R"({"type":"local","command":"reboot"})");
  reboot.guard = Guard::Hold;
  reboot.confirmText = "Reboot the deck?";
  page.widgets.push_back(reboot);
  for (auto& w : page.widgets)
    if (w.type == WidgetType::Button) w.expectStateChange = false;
  return page;
}

}  // namespace pcd
