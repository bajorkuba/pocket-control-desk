#include "pcd/HaProtocol.h"

#include <ArduinoJson.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "pcd/StateStore.h"
#include "pcd/Util.h"

namespace pcd {
namespace ha {

namespace {
void fillState(JsonObjectConst s, StateUpdate& out) {
  out.entityId = s["entity_id"] | "";
  if (s["state"].is<const char*>()) out.state = s["state"].as<const char*>();
  else if (!s["state"].isNull()) {
    out.state.clear();
    serializeJson(s["state"], out.state);
  }
  // Prefer last_reported (HA >= 2024.3): it advances even when the value is unchanged,
  // which is what staleness detection needs.
  const char* rep = s["last_reported"] | (const char*)nullptr;
  const char* upd = s["last_updated"] | (const char*)nullptr;
  if (rep && upd) out.lastUpdated = std::strcmp(rep, upd) > 0 ? rep : upd;
  else out.lastUpdated = rep ? rep : (upd ? upd : "");
  std::string attrs;
  if (s["attributes"].is<JsonObjectConst>()) serializeJson(s["attributes"], attrs);
  out.attrs = trimAttributes(attrs);
}
}  // namespace

bool parseIncoming(const char* data, size_t len, Incoming& out) {
  out = Incoming();
  JsonDocument filter;
  filter["id"] = true;
  filter["type"] = true;
  filter["success"] = true;
  filter["error"] = true;
  filter["ha_version"] = true;
  filter["message"] = true;
  filter["event"]["variables"]["trigger"]["entity_id"] = true;
  filter["event"]["variables"]["trigger"]["to_state"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, data, len, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(24)))
    return false;
  const char* type = doc["type"] | "";
  out.id = doc["id"] | 0UL;
  if (!std::strcmp(type, "auth_required")) out.type = MsgType::AuthRequired;
  else if (!std::strcmp(type, "auth_ok")) out.type = MsgType::AuthOk;
  else if (!std::strcmp(type, "auth_invalid")) {
    out.type = MsgType::AuthInvalid;
    out.errorMessage = doc["message"] | "";
  } else if (!std::strcmp(type, "result")) {
    out.type = MsgType::Result;
    out.success = doc["success"] | false;
    if (!out.success) {
      out.errorCode = doc["error"]["code"] | "";
      out.errorMessage = doc["error"]["message"] | "";
    }
  } else if (!std::strcmp(type, "pong")) {
    out.type = MsgType::Pong;
  } else if (!std::strcmp(type, "event")) {
    out.type = MsgType::Event;
    JsonObjectConst trig = doc["event"]["variables"]["trigger"];
    if (!trig.isNull()) {
      out.hasState = true;
      JsonVariantConst to = trig["to_state"];
      if (to.isNull()) {
        out.state.removed = true;
        out.state.entityId = trig["entity_id"] | "";
      } else {
        fillState(to.as<JsonObjectConst>(), out.state);
      }
    }
  } else {
    out.type = MsgType::Unknown;
  }
  out.haVersion = doc["ha_version"] | "";
  return true;
}

std::string authMessage(const std::string& token) {
  JsonDocument d;
  d["type"] = "auth";
  d["access_token"] = token;
  std::string s;
  serializeJson(d, s);
  return s;
}

std::string pingMessage(uint32_t id) {
  return "{\"id\":" + std::to_string(id) + ",\"type\":\"ping\"}";
}

std::string subscribeTriggerMessage(uint32_t id, const std::vector<std::string>& ids) {
  JsonDocument d;
  d["id"] = id;
  d["type"] = "subscribe_trigger";
  JsonObject t = d["trigger"].to<JsonObject>();
  t["platform"] = "state";
  JsonArray arr = t["entity_id"].to<JsonArray>();
  for (const auto& e : ids) arr.add(e);
  std::string s;
  serializeJson(d, s);
  return s;
}

std::string unsubscribeMessage(uint32_t id, uint32_t sub) {
  return "{\"id\":" + std::to_string(id) + ",\"type\":\"unsubscribe_events\",\"subscription\":" + std::to_string(sub) + "}";
}

bool callServiceMessage(uint32_t id, const std::string& actionJson, std::string& out, std::string* error) {
  JsonDocument a;
  if (deserializeJson(a, actionJson)) {
    if (error) *error = "invalid action";
    return false;
  }
  JsonDocument d;
  d["id"] = id;
  d["type"] = "call_service";
  std::string type = a["type"] | "";
  if (type == "ha") {
    std::string svc = a["service"] | "";
    size_t dot = svc.find('.');
    if (dot == std::string::npos) {
      if (error) *error = "service must be domain.service";
      return false;
    }
    d["domain"] = svc.substr(0, dot);
    d["service"] = svc.substr(dot + 1);
    if (a["data"].is<JsonObject>()) d["service_data"] = a["data"];
    if (a["target"].is<JsonObject>()) d["target"] = a["target"];
  } else if (type == "ha_script") {
    d["domain"] = "script";
    d["service"] = "turn_on";
    d["target"]["entity_id"] = a["script"];
    if (a["variables"].is<JsonObject>()) d["service_data"]["variables"] = a["variables"];
  } else if (type == "ha_event") {
    // fire_event (WebSocket API, admin token): e.g. tag_scanned for tag triggers.
    d["type"] = "fire_event";
    d["event_type"] = a["event"];
    if (a["data"].is<JsonObject>()) d["event_data"] = a["data"];
  } else if (type == "ha_scene") {
    d["domain"] = "scene";
    d["service"] = "turn_on";
    d["target"]["entity_id"] = a["scene"];
  } else {
    if (error) *error = "not a Home Assistant action";
    return false;
  }
  out.clear();
  serializeJson(d, out);
  return true;
}

bool parseStateJson(const char* data, size_t len, StateUpdate& out) {
  out = StateUpdate();
  JsonDocument doc;
  if (deserializeJson(doc, data, len, DeserializationOption::NestingLimit(24)) || !doc.is<JsonObject>()) return false;
  fillState(doc.as<JsonObjectConst>(), out);
  return !out.entityId.empty();
}

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
static int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

int64_t parseIsoTime(const std::string& s) {
  int Y, M, D, h, m, sec;
  if (s.size() < 19 || std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &m, &sec) != 6) return 0;
  size_t i = 19;
  int ms = 0;
  if (i < s.size() && s[i] == '.') {
    ++i;
    int digits = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) {
      if (digits < 3) ms = ms * 10 + (s[i] - '0');
      ++digits;
      ++i;
    }
    while (digits < 3) {
      ms *= 10;
      ++digits;
    }
  }
  int offset = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
    int oh = 0, om = 0;
    if (std::sscanf(s.c_str() + i + 1, "%2d:%2d", &oh, &om) >= 1) offset = (oh * 60 + om) * (s[i] == '+' ? 1 : -1);
  }
  int64_t days = daysFromCivil(Y, (unsigned)M, (unsigned)D);
  int64_t t = days * 86400 + h * 3600 + m * 60 + sec - offset * 60;
  return t * 1000 + ms;
}

std::string formatIsoUtc(int64_t t) {
  int64_t days = t >= 0 ? t / 86400 : (t - 86399) / 86400;
  int64_t rem = t - days * 86400;
  // civil from days
  days += 719468;
  const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const unsigned doe = (unsigned)(days - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned mo = mp < 10 ? mp + 3 : mp - 9;
  y += mo <= 2;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02uT%02d:%02d:%02d+00:00", (long long)y, mo, d, (int)(rem / 3600),
                (int)((rem % 3600) / 60), (int)(rem % 60));
  return buf;
}

std::string statePath(const std::string& entityId) { return "/api/states/" + entityId; }

std::string historyPath(const std::string& entityId, int64_t start, int64_t end) {
  return "/api/history/period/" + urlEncode(formatIsoUtc(start)) + "?filter_entity_id=" + urlEncode(entityId) +
         "&end_time=" + urlEncode(formatIsoUtc(end)) + "&minimal_response&no_attributes";
}

bool websocketUrl(const std::string& baseUrl, std::string& host, uint16_t& port, bool& secure, std::string& path) {
  UrlParts u;
  if (!parseUrl(baseUrl, u)) return false;
  if (u.scheme != "http" && u.scheme != "https" && u.scheme != "ws" && u.scheme != "wss") return false;
  host = u.host;
  port = u.port;
  secure = u.secure;
  path = "/api/websocket";
  return true;
}

}  // namespace ha

// ---------------------------------------------------------------------------
int JsonArrayScanner::peekNonSpace() {
  if (pending_ == -2) pending_ = src_.read();
  while (pending_ >= 0 && std::isspace(pending_)) pending_ = src_.read();
  return pending_;
}

bool JsonArrayScanner::enter() {
  int c = peekNonSpace();
  if (c != '[') return false;
  pending_ = -2;
  return true;
}

bool JsonArrayScanner::next(std::string& el) {
  for (;;) {
    el.clear();
    int c = peekNonSpace();
    if (c == ',') {
      pending_ = -2;
      c = peekNonSpace();
    }
    if (c < 0) return false;
    if (c == ']') {
      pending_ = -2;
      return false;
    }
    pending_ = -2;  // consume c
    bool tooBig = false;
    auto put = [&](int ch) {
      if (tooBig) return;
      if (el.size() >= max_) {
        tooBig = true;
        el.clear();
      } else {
        el += (char)ch;
      }
    };
    if (c == '{' || c == '[') {
      int depth = 0;
      bool inStr = false, esc = false;
      for (;;) {
        put(c);
        if (inStr) {
          if (esc) esc = false;
          else if (c == '\\') esc = true;
          else if (c == '"') inStr = false;
        } else if (c == '"') {
          inStr = true;
        } else if (c == '{' || c == '[') {
          ++depth;
        } else if (c == '}' || c == ']') {
          if (--depth == 0) break;
        }
        c = src_.read();
        if (c < 0) return false;
      }
    } else if (c == '"') {
      bool esc = false;
      put(c);
      for (;;) {
        c = src_.read();
        if (c < 0) return false;
        put(c);
        if (esc) esc = false;
        else if (c == '\\') esc = true;
        else if (c == '"') break;
      }
    } else {
      put(c);
      for (;;) {
        int n = src_.read();
        if (n < 0) break;
        if (n == ',' || n == ']' || std::isspace(n)) {
          pending_ = n;
          break;
        }
        put(n);
      }
    }
    if (tooBig) {
      ++skipped_;
      continue;
    }
    return true;
  }
}

// ---------------------------------------------------------------------------
void HistoryBuffer::configure(uint32_t periodS, uint16_t buckets) {
  if (buckets == 0) buckets = 1;
  period_ = periodS ? periodS : 3600;
  width_ = period_ / buckets;
  if (width_ == 0) width_ = 1;
  b_.assign(buckets, Bucket());
  samples_ = 0;
}

void HistoryBuffer::clear() {
  for (auto& b : b_) b = Bucket();
  samples_ = 0;
}

void HistoryBuffer::add(int64_t t, float v) {
  if (std::isnan(v) || t <= 0) return;
  int64_t slot = t / width_;
  Bucket& b = b_[(size_t)(slot % (int64_t)b_.size())];
  if (b.slot != slot) {
    if (b.slot > slot) return;  // older than what this ring position holds
    b = Bucket();
    b.slot = slot;
  }
  b.sum += v;
  if (b.n < 65535) ++b.n;
  ++samples_;
}

std::vector<float> HistoryBuffer::series(int64_t now) const {
  std::vector<float> out(b_.size(), NAN);
  int64_t nowSlot = now / width_;
  for (size_t i = 0; i < b_.size(); ++i) {
    int64_t slot = nowSlot - (int64_t)(b_.size() - 1 - i);
    const Bucket& b = b_[(size_t)(((slot % (int64_t)b_.size()) + (int64_t)b_.size()) % (int64_t)b_.size())];
    if (b.slot == slot && b.n) out[i] = b.sum / b.n;
  }
  return out;
}

bool HistoryBuffer::minMax(int64_t now, float& mn, float& mx) const {
  bool any = false;
  for (float v : series(now)) {
    if (std::isnan(v)) continue;
    if (!any) mn = mx = v;
    else {
      if (v < mn) mn = v;
      if (v > mx) mx = v;
    }
    any = true;
  }
  return any;
}

}  // namespace pcd
