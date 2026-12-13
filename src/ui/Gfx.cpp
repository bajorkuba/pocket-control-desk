#include "ui/Gfx.h"

#include <cmath>
#include <cstring>

#include "core/Log.h"
#include "generated/pcd_fonts.h"
#include "generated/pcd_icons.h"

namespace pcd {

bool Gfx::begin(M5GFX* display) {
  d_ = display;
  canvas_.setColorDepth(16);
  canvas_.setPsram(true);
  if (!canvas_.createSprite(320, 240)) {
    PCD_LOGE("gfx", "cannot allocate frame canvas");
    return false;
  }
  const uint8_t* data[] = {pcd_font_xs, pcd_font_s, pcd_font_m, pcd_font_l, pcd_font_xl, pcd_font_xxl};
  const size_t sizes[] = {sizeof(pcd_font_xs), sizeof(pcd_font_s), sizeof(pcd_font_m),
                          sizeof(pcd_font_l),  sizeof(pcd_font_xl), sizeof(pcd_font_xxl)};
  for (int i = 0; i < (int)Font::Count; ++i) {
    wraps_[i].set(data[i], sizes[i]);
    if (!fonts_[i].loadFont(&wraps_[i])) PCD_LOGE("gfx", "font %d failed to load", i);
  }
  canvas_.setTextWrap(false);
  canvas_.fillScreen(col(palette::kBackground));
  full_ = true;
  return true;
}

void Gfx::useFont(Font f) {
  if (f == current_) return;
  current_ = f;
  canvas_.setFont(&fonts_[(int)f]);
}

void Gfx::invalidate(const Rect& r) {
  if (full_ || r.empty()) return;
  Rect c(r.x < 0 ? 0 : r.x, r.y < 0 ? 0 : r.y, 0, 0);
  int16_t right = r.right() > 320 ? 320 : r.right();
  int16_t bottom = r.bottom() > 240 ? 240 : r.bottom();
  c.w = right - c.x;
  c.h = bottom - c.y;
  if (c.empty()) return;
  for (auto& d : dirty_) {
    if (d.intersects(c)) {
      d = d.unite(c);
      return;
    }
  }
  dirty_.push_back(c);
  if (dirty_.size() > 10) full_ = true;
}

void Gfx::flush() {
  if (!d_) return;
  if (full_) {
    canvas_.pushSprite(d_, 0, 0);
    full_ = false;
    dirty_.clear();
    return;
  }
  if (dirty_.empty()) return;
  d_->startWrite();
  for (const auto& r : dirty_) {
    d_->setClipRect(r.x, r.y, r.w, r.h);
    canvas_.pushSprite(d_, 0, 0);
  }
  d_->clearClipRect();
  d_->endWrite();
  dirty_.clear();
}

void Gfx::flushWipe(int dir) {
  if (!d_) return;
  // Four strips pushed in the swipe direction: ~25 ms in total, no extra RAM.
  d_->startWrite();
  for (int i = 0; i < 4; ++i) {
    int strip = dir < 0 ? 3 - i : i;
    d_->setClipRect(strip * 80, 0, 80, 240);
    canvas_.pushSprite(d_, 0, 0);
  }
  d_->clearClipRect();
  d_->endWrite();
  full_ = false;
  dirty_.clear();
}

int16_t Gfx::textWidth(const std::string& s, Font f) {
  useFont(f);
  return (int16_t)canvas_.textWidth(s.c_str());
}

int16_t Gfx::fontHeight(Font f) {
  useFont(f);
  return (int16_t)canvas_.fontHeight();
}

void Gfx::text(const std::string& s, int x, int y, Font f, const Rgb& color, uint8_t datum) {
  if (s.empty()) return;
  useFont(f);
  canvas_.setTextColor(col(color));
  canvas_.setTextDatum(datum);
  canvas_.drawString(s.c_str(), x, y);
}

static size_t prevCodepointStart(const std::string& s, size_t i) {
  if (i == 0) return 0;
  --i;
  while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) --i;
  return i;
}

int16_t Gfx::textFit(const std::string& s, int x, int y, int maxW, Font f, const Rgb& color, uint8_t datum) {
  if (s.empty() || maxW <= 0) return 0;
  int16_t w = textWidth(s, f);
  if (w <= maxW) {
    text(s, x, y, f, color, datum);
    return w;
  }
  static const std::string ell = "\xE2\x80\xA6";
  std::string t = s;
  while (!t.empty()) {
    t.erase(prevCodepointStart(t, t.size()));
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (textWidth(t + ell, f) <= maxW) break;
  }
  std::string out = t + ell;
  text(out, x, y, f, color, datum);
  return textWidth(out, f);
}

int Gfx::wrap(const std::string& s, const Rect& r, Font f, const Rgb& color, int maxLines, int halign, int valign) {
  if (s.empty() || maxLines <= 0) return 0;
  std::vector<std::string> lines;
  std::string cur;
  size_t i = 0;
  auto flushWord = [&](const std::string& word) {
    std::string cand = cur.empty() ? word : cur + " " + word;
    if (textWidth(cand, f) <= r.w || cur.empty()) {
      cur = cand;
    } else {
      lines.push_back(cur);
      cur = word;
    }
  };
  while (i <= s.size()) {
    size_t sp = s.find_first_of(" \n", i);
    if (sp == std::string::npos) sp = s.size();
    std::string word = s.substr(i, sp - i);
    if (!word.empty()) flushWord(word);
    if (sp < s.size() && s[sp] == '\n' && !cur.empty()) {
      lines.push_back(cur);
      cur.clear();
    }
    i = sp + 1;
  }
  if (!cur.empty()) lines.push_back(cur);
  if ((int)lines.size() > maxLines) {
    // Merge the overflow into the last visible line (it gets an ellipsis).
    std::string tail = lines[maxLines - 1];
    for (size_t k = maxLines; k < lines.size(); ++k) tail += " " + lines[k];
    lines.resize(maxLines);
    lines.back() = tail;
  }
  int lh = fontHeight(f);
  int total = lh * (int)lines.size();
  int y0 = valign == 0 ? r.y : (valign == 1 ? r.y + (r.h - total) / 2 : r.bottom() - total);
  for (size_t k = 0; k < lines.size(); ++k) {
    int y = y0 + (int)k * lh;
    if (halign == 1) textFit(lines[k], r.x + r.w / 2, y, r.w, f, color, align::kTC);
    else textFit(lines[k], r.x, y, r.w, f, color, align::kTL);
  }
  return (int)lines.size();
}

void Gfx::fillRound(const Rect& r, int radius, const Rgb& c) {
  if (r.empty()) return;
  if (radius <= 0) canvas_.fillRect(r.x, r.y, r.w, r.h, col(c));
  else canvas_.fillSmoothRoundRect(r.x, r.y, r.w, r.h, radius, col(c));
}

void Gfx::strokeRound(const Rect& r, int radius, int width, const Rgb& c, const Rgb& inner) {
  fillRound(r, radius, c);
  Rect in = r.inset(width);
  fillRound(in, radius > width ? radius - width : 0, inner);
}

void Gfx::line(float x0, float y0, float x1, float y1, float width, const Rgb& c) {
  canvas_.drawWideLine((int32_t)std::lround(x0), (int32_t)std::lround(y0), (int32_t)std::lround(x1),
                       (int32_t)std::lround(y1), width / 2.0f, col(c));
}

void Gfx::arc(float cx, float cy, float r, float a0, float a1, float width, const Rgb& c) {
  float span = a1 - a0;
  int segs = (int)(std::fabs(span) / 360.0f * (r * 0.9f + 8));
  if (segs < 3) segs = 3;
  if (segs > 48) segs = 48;
  const float d2r = 3.14159265f / 180.0f;
  float px = cx + r * std::cos(a0 * d2r), py = cy + r * std::sin(a0 * d2r);
  for (int i = 1; i <= segs; ++i) {
    float a = (a0 + span * i / segs) * d2r;
    float x = cx + r * std::cos(a), y = cy + r * std::sin(a);
    line(px, py, x, y, width, c);
    px = x;
    py = y;
  }
}

void Gfx::disc(float cx, float cy, float r, const Rgb& c) {
  canvas_.fillSmoothCircle((int32_t)std::lround(cx), (int32_t)std::lround(cy), (int32_t)std::lround(r), col(c));
}

bool Gfx::iconExists(const std::string& name) {
  if (name.rfind("u:", 0) == 0) return true;
  int lo = 0, hi = icons::kIconCount - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = std::strcmp(name.c_str(), icons::kIcons[mid].name);
    if (c == 0) return true;
    if (c < 0) hi = mid - 1;
    else lo = mid + 1;
  }
  return false;
}

bool Gfx::icon(const std::string& name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg) {
  if (name.empty()) return false;
  if (name.rfind("u:", 0) == 0) return userIcon(name.substr(2), cx, cy, size, fg, bg);
  return builtinIcon(name.c_str(), cx, cy, size, fg, bg);
}

bool Gfx::builtinIcon(const char* name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg) {
  int lo = 0, hi = icons::kIconCount - 1, found = -1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = std::strcmp(name, icons::kIcons[mid].name);
    if (c == 0) {
      found = mid;
      break;
    }
    if (c < 0) hi = mid - 1;
    else lo = mid + 1;
  }
  if (found < 0) return false;
  const float s = size / 24.0f;
  const float ox = cx - size / 2.0f, oy = cy - size / 2.0f;
  float stroke = 2.0f * s;
  if (stroke < 1.5f) stroke = 1.5f;
  auto X = [&](int16_t v) { return ox + v / 16.0f * s; };
  auto Y = [&](int16_t v) { return oy + v / 16.0f * s; };
  auto L = [&](int16_t v) { return v / 16.0f * s; };
  const int16_t* p = icons::kData + icons::kIcons[found].offset;
  while (*p) {
    char op = (char)p[0];
    int n = p[1];
    const int16_t* v = p + 2;
    switch (op) {
      case 'w': stroke = L(v[0]) < 1.5f ? 1.5f : L(v[0]); break;
      case 'l': line(X(v[0]), Y(v[1]), X(v[2]), Y(v[3]), stroke, fg); break;
      case 'p':
      case 'P':
        for (int i = 2; i + 1 < n; i += 2) line(X(v[i - 2]), Y(v[i - 1]), X(v[i]), Y(v[i + 1]), stroke, fg);
        if (op == 'P') line(X(v[n - 2]), Y(v[n - 1]), X(v[0]), Y(v[1]), stroke, fg);
        break;
      case 'F':
        for (int i = 4; i + 1 < n; i += 2)
          canvas_.fillTriangle((int32_t)X(v[0]), (int32_t)Y(v[1]), (int32_t)X(v[i - 2]), (int32_t)Y(v[i - 1]),
                               (int32_t)X(v[i]), (int32_t)Y(v[i + 1]), col(fg));
        for (int i = 2; i + 1 < n; i += 2) line(X(v[i - 2]), Y(v[i - 1]), X(v[i]), Y(v[i + 1]), 1.0f, fg);
        line(X(v[n - 2]), Y(v[n - 1]), X(v[0]), Y(v[1]), 1.0f, fg);
        break;
      case 'c': {
        float r = L(v[2]);
        disc(X(v[0]), Y(v[1]), r + stroke / 2, fg);
        disc(X(v[0]), Y(v[1]), r - stroke / 2, bg);
        break;
      }
      case 'C': disc(X(v[0]), Y(v[1]), L(v[2]), fg); break;
      case 'a': arc(X(v[0]), Y(v[1]), L(v[2]), v[3] / 16.0f, v[4] / 16.0f, stroke, fg); break;
      case 'r': {
        Rect outer((int16_t)std::lround(X(v[0]) - stroke / 2), (int16_t)std::lround(Y(v[1]) - stroke / 2),
                   (int16_t)std::lround(L(v[2]) + stroke), (int16_t)std::lround(L(v[3]) + stroke));
        int rad = (int)std::lround(L(v[4]) + stroke / 2);
        int sw = (int)std::lround(stroke);
        strokeRound(outer, rad, sw < 1 ? 1 : sw, fg, bg);
        break;
      }
      case 'R':
        fillRound(Rect((int16_t)std::lround(X(v[0])), (int16_t)std::lround(Y(v[1])), (int16_t)std::lround(L(v[2])),
                       (int16_t)std::lround(L(v[3]))),
                  (int)std::lround(L(v[4])), fg);
        break;
      default: break;
    }
    p += 2 + n;
  }
  return true;
}

bool Gfx::userIcon(const std::string& name, int cx, int cy, int size, const Rgb& fg, const Rgb& bg) {
  if (!icons_) return false;
  auto ic = icons_->get(name);
  if (!ic) return false;
  // Nearest-neighbour scale into the target box with per-pixel alpha blending.
  const int w = ic->w, h = ic->h;
  const float scale = (float)size / (w > h ? w : h);
  const int dw = (int)(w * scale), dh = (int)(h * scale);
  const int x0 = cx - dw / 2, y0 = cy - dh / 2;
  const uint8_t* alpha = ic->format == 0 ? ic->data.data() : ic->data.data() + (size_t)w * h * 2;
  for (int y = 0; y < dh; ++y) {
    int sy = (int)(y / scale);
    if (sy >= h) sy = h - 1;
    for (int x = 0; x < dw; ++x) {
      int sx = (int)(x / scale);
      if (sx >= w) sx = w - 1;
      size_t i = (size_t)sy * w + sx;
      uint8_t a = alpha[i];
      if (a < 8) continue;
      Rgb px = fg;
      if (ic->format == 1) {
        uint16_t c = ic->data[i * 2] | (ic->data[i * 2 + 1] << 8);
        px = Rgb((uint8_t)((c >> 8) & 0xF8), (uint8_t)((c >> 3) & 0xFC), (uint8_t)((c << 3) & 0xF8));
      }
      Rgb out = a > 247 ? px : blend(bg, px, a);
      canvas_.drawPixel(x0 + x, y0 + y, col(out));
    }
  }
  return true;
}

}  // namespace pcd
