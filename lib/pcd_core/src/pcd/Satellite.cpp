#include "pcd/Satellite.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "pcd/Codec.h"
#include "pcd/Color.h"
#include "pcd/Util.h"

namespace pcd {
namespace sat {

const Param* Params::find(const std::string& key) const {
  for (const auto& p : items)
    if (p.key == key) return &p;
  return nullptr;
}

std::string Params::str(const std::string& key, const std::string& def) const {
  const Param* p = find(key);
  return (p && !p->flag) ? p->value : def;
}

long Params::num(const std::string& key, long def) const {
  const Param* p = find(key);
  long v;
  if (!p || p->flag || !parseIntStrict(p->value, v)) return def;
  return v;
}

bool isFalsey(const Param* p) {
  if (!p) return true;
  if (p->flag) return false;
  std::string v = toLower(p->value);
  return v == "false" || v == "0" || v.empty();
}

bool isTruthy(const Param* p) {
  if (!p || isFalsey(p)) return false;
  if (p->flag) return true;  // Boolean(true) and Number(true) >= 1
  std::string v = toLower(p->value);
  if (v == "true" || v == "yes") return true;
  float f;
  return parseFloatStrict(p->value, f) && f >= 1;
}

bool Params::truthy(const std::string& key, bool def) const {
  const Param* p = find(key);
  if (!p) return def;
  return isTruthy(p);
}

static bool bannedKey(const std::string& k) {
  return k == "__proto__" || k == "constructor" || k == "prototype" || k == "__defineGetter__" ||
         k == "__defineSetter__" || k == "__lookupGetter__" || k == "__lookupSetter__";
}

Params parseParams(const std::string& line) {
  // Direct port of Companion's parseLineParameters.
  std::vector<std::string> fragments(1);
  bool quotes = false;
  size_t i = 0;
  while (i < line.size()) {
    size_t o = line.find_first_of(" \\\"", i);
    if (o == std::string::npos) {
      fragments.back() += line.substr(i);
      break;
    }
    fragments.back() += line.substr(i, o - i);
    char c = line[o];
    if (c == '\\') {
      if (o + 1 < line.size()) fragments.back() += line[o + 1];
      i = o + 2;
    } else {
      i = o + 1;
      if (c == '"') quotes = !quotes;
      else if (!quotes && c == ' ') fragments.emplace_back();
      else fragments.back() += c;
    }
  }
  Params res;
  for (const auto& f : fragments) {
    size_t eq = f.find('=');
    Param p;
    if (eq == std::string::npos) {
      if (f.empty() || bannedKey(f)) continue;
      p.key = f;
      p.flag = true;
    } else {
      p.key = f.substr(0, eq);
      if (p.key.empty() || bannedKey(p.key)) continue;
      p.value = f.substr(eq + 1);
    }
    // Later duplicates overwrite earlier ones (object semantics).
    bool replaced = false;
    for (auto& existing : res.items) {
      if (existing.key == p.key) {
        existing = p;
        replaced = true;
      }
    }
    if (!replaced) res.items.push_back(p);
  }
  return res;
}

void splitCommand(const std::string& line, std::string& command, std::string& body) {
  size_t i = line.find(' ');
  if (i == std::string::npos) {
    command = line;
    body.clear();
  } else {
    command = line.substr(0, i);
    body = line.substr(i + 1);
  }
}

static bool validKey(const std::string& k) {
  if (k.empty()) return false;
  for (char c : k)
    if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
  return true;
}

static bool quote(const std::string& v, std::string& out) {
  if (v.find_first_of("\r\n") != std::string::npos) return false;
  out += '"';
  for (char c : v) {
    if (c == '\\' || c == '"') out += '\\';
    out += c;
  }
  out += '"';
  return true;
}

static std::string jsNumber(double n) {
  // JavaScript Number#toString for the integer and simple decimal values we send.
  if (std::fabs(n - std::round(n)) < 1e-9 && std::fabs(n) < 1e15) {
    char b[32];
    std::snprintf(b, sizeof(b), "%lld", (long long)std::llround(n));
    return b;
  }
  char b[32];
  std::snprintf(b, sizeof(b), "%.15g", n);
  return b;
}

bool format(const std::string& message, const char* status, const std::string& deviceId, const std::vector<Arg>& args,
            std::string& out) {
  out = message;
  if (status && *status) {
    out += ' ';
    out += status;
  }
  if (!deviceId.empty()) {
    out += " DEVICEID=";
    if (!quote(deviceId, out)) return false;
  }
  for (const auto& a : args) {
    if (!validKey(a.key)) return false;
    out += ' ';
    out += a.key;
    out += '=';
    switch (a.kind) {
      case Arg::Kind::Bool: out += a.b ? '1' : '0'; break;
      case Arg::Kind::Num:
        if (!std::isfinite(a.n)) return false;
        out += jsNumber(a.n);
        break;
      case Arg::Kind::Str:
        if (!quote(a.s, out)) return false;
        break;
    }
  }
  out += " \n";
  return true;
}

bool LineBuffer::push(const char* data, size_t len, std::vector<std::string>& lines) {
  buf_.append(data, len);
  size_t start = 0;
  for (;;) {
    size_t nl = buf_.find('\n', start);
    if (nl == std::string::npos) break;
    if (nl - start > max_) {
      buf_.clear();
      return false;
    }
    std::string line = buf_.substr(start, nl - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
    start = nl + 1;
  }
  buf_.erase(0, start);
  if (buf_.size() > max_) {
    buf_.clear();
    return false;
  }
  return true;
}

int parseKeyIndex(const std::string& key, uint8_t columns, uint8_t rows) {
  size_t slash = key.find('/');
  long a, b;
  if (slash != std::string::npos) {
    std::string r = key.substr(0, slash), c = key.substr(slash + 1);
    if (!r.empty() && r[0] == '+') r = r.substr(1);
    if (!c.empty() && c[0] == '+') c = c.substr(1);
    if (!parseIntStrict(r, a) || !parseIntStrict(c, b) || a < 0 || b < 0) return -1;
    if (a >= rows || b >= columns) return -1;
    return (int)(a * columns + b);
  }
  if (!parseIntStrict(key, a) || a < 0 || a >= (long)columns * rows) return -1;
  return (int)a;
}

bool parseSatColor(const std::string& s, uint32_t& rgb) {
  Rgb c;
  if (!parseColor(s, c)) return false;
  rgb = c.hex();
  return true;
}

bool parseKeyState(const Params& p, uint8_t columns, uint8_t rows, KeyState& out) {
  out = KeyState();
  out.key = parseKeyIndex(p.str("KEY"), columns, rows);
  if (out.key < 0) return false;
  if (p.has("BITMAP")) {
    out.hasBitmap = true;
    out.bitmap = p.str("BITMAP");
  }
  if (p.has("COLOR")) out.hasColor = parseSatColor(p.str("COLOR"), out.color);
  if (p.has("TEXTCOLOR")) out.hasTextColor = parseSatColor(p.str("TEXTCOLOR"), out.textColor);
  if (p.has("TEXT")) {
    std::vector<uint8_t> raw;
    if (base64Decode(p.str("TEXT"), raw)) {
      out.text.assign(raw.begin(), raw.end());
      out.hasText = true;
    }
  }
  out.fontSize = p.str("FONT_SIZE");
  out.pressed = p.truthy("PRESSED");
  out.type = p.str("TYPE", "BUTTON");
  return true;
}

bool apiAtLeast(const std::string& version, int major, int minor) {
  auto parts = split(version, '.');
  long ma = 0, mi = 0;
  if (parts.size() < 2 || !parseIntStrict(parts[0], ma) || !parseIntStrict(parts[1], mi)) return false;
  return ma > major || (ma == major && mi >= minor);
}

}  // namespace sat
}  // namespace pcd
