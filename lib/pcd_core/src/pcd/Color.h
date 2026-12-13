// Colour helpers shared by the renderer, config parser and tests.
#pragma once

#include <cstdint>
#include <string>

namespace pcd {

struct Rgb {
  uint8_t r = 0, g = 0, b = 0;
  constexpr Rgb() = default;
  constexpr Rgb(uint8_t r_, uint8_t g_, uint8_t b_) : r(r_), g(g_), b(b_) {}
  constexpr explicit Rgb(uint32_t hex) : r((hex >> 16) & 0xFF), g((hex >> 8) & 0xFF), b(hex & 0xFF) {}
  constexpr uint32_t hex() const { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }
  constexpr uint16_t rgb565() const {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  }
  bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
  bool operator!=(const Rgb& o) const { return !(*this == o); }
};

// Accepts "#RRGGBB", "#RGB", "RRGGBB" and "rgb(r,g,b)".
bool parseColor(const std::string& s, Rgb& out);
std::string colorToHex(const Rgb& c);

// Linear blend: t = 0 -> a, t = 255 -> b.
Rgb blend(const Rgb& a, const Rgb& b, uint8_t t);
// Relative luminance 0..1 (sRGB approximation).
float luminance(const Rgb& c);
// Black or white, whichever has better contrast on bg.
Rgb readableOn(const Rgb& bg);

// The fixed dark palette (see docs/ARCHITECTURE.md "Visual language").
namespace palette {
constexpr Rgb kBackground{0x0A0C10};
constexpr Rgb kSurface{0x161A22};
constexpr Rgb kSurfaceRaised{0x1E2330};
constexpr Rgb kOutline{0x2A3040};
constexpr Rgb kText{0xF2F4F8};
constexpr Rgb kTextDim{0x9AA3B5};
constexpr Rgb kTextFaint{0x5C6577};
constexpr Rgb kAccent{0x3D8BFF};
constexpr Rgb kGood{0x2ECC71};
constexpr Rgb kWarn{0xF5A623};
constexpr Rgb kError{0xFF4D4F};
constexpr Rgb kPending{0xF5C451};
constexpr Rgb kUnavailable{0x3A4150};
constexpr Rgb kDemo{0xB07CFF};
}  // namespace palette

}  // namespace pcd
