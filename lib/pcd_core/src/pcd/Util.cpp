#include "pcd/Util.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pcd {

Rect Rect::unite(const Rect& o) const {
  if (empty()) return o;
  if (o.empty()) return *this;
  int16_t nx = x < o.x ? x : o.x;
  int16_t ny = y < o.y ? y : o.y;
  int16_t r = right() > o.right() ? right() : o.right();
  int16_t b = bottom() > o.bottom() ? bottom() : o.bottom();
  return Rect(nx, ny, r - nx, b - ny);
}

bool startsWith(const std::string& s, const char* prefix) {
  size_t n = std::strlen(prefix);
  return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool endsWith(const std::string& s, const char* suffix) {
  size_t n = std::strlen(suffix);
  return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool iequals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
  }
  return true;
}

std::string toLower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return s.substr(a, b - a);
}

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == sep) {
      out.push_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  return out;
}

bool parseFloatStrict(const std::string& in, float& out) {
  std::string s = trim(in);
  if (s.empty()) return false;
  char* end = nullptr;
  double v = std::strtod(s.c_str(), &end);
  if (end == s.c_str() || *end != '\0') return false;
  if (std::isnan(v) || std::isinf(v)) return false;
  out = (float)v;
  return true;
}

bool parseIntStrict(const std::string& in, long& out) {
  std::string s = trim(in);
  if (s.empty()) return false;
  char* end = nullptr;
  long v = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0') return false;
  out = v;
  return true;
}

std::string formatNumber(float v, int decimals) {
  if (std::isnan(v)) return "-";
  if (decimals < 0) {
    float a = std::fabs(v);
    decimals = a >= 100.f ? 0 : (a >= 10.f ? 1 : (a >= 1.f ? 1 : 2));
    if (std::fabs(v - std::round(v)) < 0.0001f) decimals = 0;
  }
  if (decimals > 4) decimals = 4;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, (double)v);
  // Avoid "-0"
  if (std::strcmp(buf, "-0") == 0) return "0";
  if (std::strncmp(buf, "-0.", 3) == 0) {
    bool allZero = true;
    for (const char* p = buf + 3; *p; ++p) {
      if (*p != '0') allZero = false;
    }
    if (allZero) return std::string(buf + 1);
  }
  return buf;
}

std::string utf8Truncate(const std::string& s, size_t maxBytes) {
  if (s.size() <= maxBytes) return s;
  size_t n = maxBytes;
  while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
  return s.substr(0, n);
}

std::string entityDomain(const std::string& entityId) {
  size_t dot = entityId.find('.');
  if (dot == std::string::npos) return "";
  return entityId.substr(0, dot);
}

bool isValidEntityId(const std::string& id) {
  size_t dot = id.find('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= id.size()) return false;
  if (id.size() > 128) return false;
  for (size_t i = 0; i < id.size(); ++i) {
    char c = id[i];
    if (i == dot) continue;
    if (!(std::islower((unsigned char)c) || std::isdigit((unsigned char)c) || c == '_')) return false;
  }
  return id.find('.', dot + 1) == std::string::npos;
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += (char)c;
        }
    }
  }
  return out;
}

std::string urlEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

bool parseUrl(const std::string& url, UrlParts& out) {
  out = UrlParts();
  size_t p = url.find("://");
  if (p == std::string::npos) return false;
  out.scheme = toLower(url.substr(0, p));
  std::string rest = url.substr(p + 3);
  size_t slash = rest.find('/');
  std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
  out.path = slash == std::string::npos ? "/" : rest.substr(slash);
  if (hostport.empty()) return false;
  // Strip credentials if someone pasted user:pass@host (never stored).
  size_t at = hostport.rfind('@');
  if (at != std::string::npos) hostport = hostport.substr(at + 1);
  size_t colon = hostport.rfind(':');
  bool ipv6 = !hostport.empty() && hostport[0] == '[';
  if (colon != std::string::npos && (!ipv6 || hostport.find(']') < colon)) {
    long port = 0;
    if (!parseIntStrict(hostport.substr(colon + 1), port) || port <= 0 || port > 65535) return false;
    out.port = (uint16_t)port;
    out.host = hostport.substr(0, colon);
  } else {
    out.host = hostport;
  }
  if (ipv6 && out.host.size() > 2) out.host = out.host.substr(1, out.host.size() - 2);
  if (out.scheme == "https" || out.scheme == "wss" || out.scheme == "mqtts") out.secure = true;
  if (out.port == 0) {
    if (out.scheme == "http" || out.scheme == "ws") out.port = 80;
    else if (out.scheme == "https" || out.scheme == "wss") out.port = 443;
    else if (out.scheme == "mqtt") out.port = 1883;
    else if (out.scheme == "mqtts") out.port = 8883;
    else return false;
  }
  return !out.host.empty();
}

uint32_t Backoff::next(uint32_t randomValue) {
  uint32_t base = cur_;
  // +/- 20 % jitter so several decks do not reconnect in lock-step.
  uint32_t span = base / 5;
  uint32_t jitter = span ? (randomValue % (2 * span + 1)) : 0;
  uint32_t delay = base - span + jitter;
  cur_ = cur_ >= max_ / 2 ? max_ : cur_ * 2;
  ++attempts_;
  return delay;
}

}  // namespace pcd
