#include "pcd/Color.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "pcd/Util.h"

namespace pcd {

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = (char)std::tolower((unsigned char)c);
  if (c >= 'a' && c <= 'f') return 10 + c - 'a';
  return -1;
}

bool parseColor(const std::string& in, Rgb& out) {
  std::string s = trim(in);
  if (s.empty()) return false;
  if (startsWith(toLower(s), "rgb(") && s.back() == ')') {
    auto parts = split(s.substr(4, s.size() - 5), ',');
    if (parts.size() != 3) return false;
    long v[3];
    for (int i = 0; i < 3; ++i) {
      if (!parseIntStrict(parts[i], v[i]) || v[i] < 0 || v[i] > 255) return false;
    }
    out = Rgb((uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2]);
    return true;
  }
  if (s[0] == '#') s = s.substr(1);
  if (s.size() == 3) {
    int d[3];
    for (int i = 0; i < 3; ++i) {
      d[i] = hexVal(s[i]);
      if (d[i] < 0) return false;
    }
    out = Rgb((uint8_t)(d[0] * 17), (uint8_t)(d[1] * 17), (uint8_t)(d[2] * 17));
    return true;
  }
  if (s.size() != 6) return false;
  uint32_t v = 0;
  for (char c : s) {
    int d = hexVal(c);
    if (d < 0) return false;
    v = (v << 4) | (uint32_t)d;
  }
  out = Rgb(v);
  return true;
}

std::string colorToHex(const Rgb& c) {
  char buf[8];
  std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", c.r, c.g, c.b);
  return buf;
}

Rgb blend(const Rgb& a, const Rgb& b, uint8_t t) {
  auto mix = [t](uint8_t x, uint8_t y) -> uint8_t { return (uint8_t)((x * (255 - t) + y * t + 127) / 255); };
  return Rgb(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b));
}

float luminance(const Rgb& c) {
  return (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / 255.0f;
}

Rgb readableOn(const Rgb& bg) {
  return luminance(bg) > 0.55f ? Rgb(0x0A0C10) : Rgb(0xF2F4F8);
}

}  // namespace pcd
