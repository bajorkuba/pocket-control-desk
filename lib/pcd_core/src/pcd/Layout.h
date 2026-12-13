// Screen geometry shared by the firmware renderer and (mirrored) by the web
// simulator in web/js/render.js. Parity is enforced by test/web/layout.test.mjs
// against golden values produced by the native C++ tests.
#pragma once

#include "pcd/Config.h"
#include "pcd/Util.h"

namespace pcd {
namespace layout {

constexpr int16_t kScreenW = 320;
constexpr int16_t kScreenH = 240;
constexpr int16_t kStatusH = 22;     // persistent status bar
constexpr int16_t kPad = 5;          // outer padding of the content area
constexpr int16_t kGap = 6;          // gap between tiles

inline Rect screen() { return Rect(0, 0, kScreenW, kScreenH); }
inline Rect statusBar() { return Rect(0, 0, kScreenW, kStatusH); }
inline Rect content() { return Rect(0, kStatusH, kScreenW, kScreenH - kStatusH); }

// Rect of a grid cell span inside the content area.
Rect cellRect(uint8_t cols, uint8_t rows, uint8_t x, uint8_t y, uint8_t w, uint8_t h);
inline Rect widgetRect(const Page& p, const Widget& w) { return cellRect(p.cols, p.rows, w.x, w.y, w.w, w.h); }

// Index of the widget under (px, py) or -1. Touches in the gap belong to no widget.
int hitTest(const Page& p, int px, int py);

// Corner radius that scales down for small tiles.
int16_t cornerRadius(const Rect& r);

// Size class used to choose fonts and icon sizes.
enum class SizeClass : uint8_t { Tiny, Small, Medium, Large };
SizeClass sizeClass(const Rect& r);
int16_t iconSize(const Rect& r);

}  // namespace layout
}  // namespace pcd
