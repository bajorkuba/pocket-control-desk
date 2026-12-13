// Pocket Control Deck - small portable helpers (no Arduino dependencies).
#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace pcd {

struct Rect {
  int16_t x = 0, y = 0, w = 0, h = 0;
  constexpr Rect() = default;
  constexpr Rect(int16_t x_, int16_t y_, int16_t w_, int16_t h_) : x(x_), y(y_), w(w_), h(h_) {}
  bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  bool empty() const { return w <= 0 || h <= 0; }
  int16_t right() const { return x + w; }
  int16_t bottom() const { return y + h; }
  bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
  bool operator!=(const Rect& o) const { return !(*this == o); }
  Rect inset(int d) const { return Rect(x + d, y + d, w - 2 * d, h - 2 * d); }
  Rect unite(const Rect& o) const;
  bool intersects(const Rect& o) const {
    return !(o.x >= x + w || o.x + o.w <= x || o.y >= y + h || o.y + o.h <= y);
  }
};

// Wrap-safe millisecond arithmetic (millis() wraps after ~49 days).
inline uint32_t elapsedMs(uint32_t now, uint32_t since) { return now - since; }
inline bool timeReached(uint32_t now, uint32_t deadline) { return (int32_t)(now - deadline) >= 0; }

bool startsWith(const std::string& s, const char* prefix);
bool endsWith(const std::string& s, const char* suffix);
bool iequals(const std::string& a, const std::string& b);
std::string toLower(std::string s);
std::string trim(const std::string& s);
std::vector<std::string> split(const std::string& s, char sep);

// Strict float parse: whole string must be a number (leading/trailing spaces allowed).
bool parseFloatStrict(const std::string& s, float& out);
bool parseIntStrict(const std::string& s, long& out);

// Format a number with a fixed number of decimals ("-" for NaN). decimals < 0 = auto.
std::string formatNumber(float v, int decimals);

// Truncate a UTF-8 string to at most maxBytes without splitting a code point.
std::string utf8Truncate(const std::string& s, size_t maxBytes);

// Very small helpers for "domain.object_id" entity ids.
std::string entityDomain(const std::string& entityId);
bool isValidEntityId(const std::string& id);

// Escape a string for inclusion inside a JSON string literal (without the quotes).
std::string jsonEscape(const std::string& s);

// URL percent-encoding of a path segment / query value.
std::string urlEncode(const std::string& s);

struct UrlParts {
  std::string scheme;  // http, https, ws, wss, mqtt, mqtts
  std::string host;
  uint16_t port = 0;
  std::string path;    // starts with '/'
  bool secure = false;
};
bool parseUrl(const std::string& url, UrlParts& out);

// Exponential backoff with jitter for reconnect loops.
class Backoff {
 public:
  Backoff(uint32_t minMs = 1000, uint32_t maxMs = 60000) : min_(minMs), max_(maxMs), cur_(minMs) {}
  // Returns the delay to wait before the next attempt and grows the window.
  uint32_t next(uint32_t randomValue);
  void reset() { cur_ = min_; attempts_ = 0; }
  uint32_t attempts() const { return attempts_; }

 private:
  uint32_t min_, max_, cur_;
  uint32_t attempts_ = 0;
};

}  // namespace pcd
