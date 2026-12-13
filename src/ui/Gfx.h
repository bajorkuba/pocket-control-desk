// Rendering engine: full-frame canvas in PSRAM, dirty-rectangle flushing,
// anti-aliased Inter fonts and the vector icon set.
//
// Everything is drawn into one 320x240 RGB565 sprite (150 KB in PSRAM). Only
// rectangles that changed are pushed to the panel (via a clip rect), so a
// sensor update costs one small SPI transfer instead of a full-screen redraw.
#pragma once

#include <M5GFX.h>

#include <memory>
#include <string>
#include <vector>

#include "pcd/Color.h"
#include "pcd/Util.h"
#include "storage/Assets.h"

namespace pcd {

enum class Font : uint8_t { XS = 0, S, M, L, XL, XXL, Count };

// Text alignment (LovyanGFX textdatum values).
namespace align {
constexpr uint8_t kTL = 0, kTC = 1, kTR = 2, kML = 4, kMC = 5, kMR = 6, kBL = 8, kBC = 9, kBR = 10, kLL = 16, kLC = 17, kLR = 18;
}

inline uint32_t col(const Rgb& c) { return c.hex(); }

class Gfx {
 public:
  bool begin(M5GFX* display);
  LGFX_Sprite& canvas() { return canvas_; }
  M5GFX* display() { return d_; }

  void invalidate(const Rect& r);
  void invalidateAll() { full_ = true; }
  bool dirty() const { return full_ || !dirty_.empty(); }
  void flush();
  // Push the whole frame with a quick horizontal wipe (dir: -1 left, +1 right).
  void flushWipe(int dir);

  void setUserIcons(IconStore* store) { icons_ = store; }

  // Text
  int16_t textWidth(const std::string& s, Font f);
  int16_t fontHeight(Font f);
  void text(const std::string& s, int x, int y, Font f, const Rgb& color, uint8_t datum = align::kTL);
  // Single line clipped with an ellipsis. Returns the width drawn.
  int16_t textFit(const std::string& s, int x, int y, int maxW, Font f, const Rgb& color, uint8_t datum = align::kTL);
  // Word-wrap into at most `maxLines` lines inside `r`; vertical anchor top/middle/bottom (0/1/2),
  // horizontal 0 left, 1 centre. Returns the number of lines drawn.
  int wrap(const std::string& s, const Rect& r, Font f, const Rgb& color, int maxLines, int halign, int valign);

  // Shapes
  void fillRound(const Rect& r, int radius, const Rgb& c);
  void strokeRound(const Rect& r, int radius, int width, const Rgb& c, const Rgb& inner);
  void line(float x0, float y0, float x1, float y1, float width, const Rgb& c);
  void arc(float cx, float cy, float r, float a0, float a1, float width, const Rgb& c);
  void disc(float cx, float cy, float r, const Rgb& c);

  // Icons: built-in vector icons by name, or "u:<name>" for uploaded icons.
  // `bg` is the colour behind the icon (used for ring cut-outs).
  bool icon(const std::string& name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg);
  static bool iconExists(const std::string& name);

 private:
  bool builtinIcon(const char* name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg);
  bool userIcon(const std::string& name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg);
  void useFont(Font f);
  M5GFX* d_ = nullptr;
  LGFX_Sprite canvas_;
  std::vector<Rect> dirty_;
  bool full_ = true;
  IconStore* icons_ = nullptr;
  lgfx::PointerWrapper wraps_[(int)Font::Count];
  lgfx::VLWfont fonts_[(int)Font::Count];
  Font current_ = Font::Count;
};

}  // namespace pcd
