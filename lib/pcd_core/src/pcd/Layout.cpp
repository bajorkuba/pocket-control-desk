#include "pcd/Layout.h"

namespace pcd {
namespace layout {

Rect cellRect(uint8_t cols, uint8_t rows, uint8_t x, uint8_t y, uint8_t w, uint8_t h) {
  if (cols == 0 || rows == 0) return Rect();
  Rect c = content();
  const int innerX = c.x + kPad, innerY = c.y + kPad;
  const int innerW = c.w - 2 * kPad, innerH = c.h - 2 * kPad;
  // Integer distribution keeps every tile on whole pixels and the total exact.
  auto edge = [](int start, int total, int n, int i) { return start + (i * (total + kGap)) / n; };
  int x0 = edge(innerX, innerW, cols, x);
  int x1 = edge(innerX, innerW, cols, x + w) - kGap;
  int y0 = edge(innerY, innerH, rows, y);
  int y1 = edge(innerY, innerH, rows, y + h) - kGap;
  return Rect((int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0));
}

int hitTest(const Page& p, int px, int py) {
  for (size_t i = 0; i < p.widgets.size(); ++i) {
    if (widgetRect(p, p.widgets[i]).contains(px, py)) return (int)i;
  }
  return -1;
}

int16_t cornerRadius(const Rect& r) {
  int16_t m = r.w < r.h ? r.w : r.h;
  if (m >= 80) return 12;
  if (m >= 50) return 10;
  return 8;
}

SizeClass sizeClass(const Rect& r) {
  int16_t m = r.w < r.h ? r.w : r.h;
  if (m < 50) return SizeClass::Tiny;
  if (m < 70) return SizeClass::Small;
  if (m < 110) return SizeClass::Medium;
  return SizeClass::Large;
}

int16_t iconSize(const Rect& r) {
  switch (sizeClass(r)) {
    case SizeClass::Tiny: return 18;
    case SizeClass::Small: return 22;
    case SizeClass::Medium: return 28;
    default: return 40;
  }
}

}  // namespace layout
}  // namespace pcd
