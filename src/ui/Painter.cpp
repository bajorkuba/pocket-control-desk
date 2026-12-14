#include "ui/Painter.h"

#include <cmath>
#include <cstring>

#include "pcd/Layout.h"
#include "pcd/Util.h"

namespace pcd {

using namespace palette;

namespace {

const Rgb kWhite(0xFFFFFF);

struct Look {
  Rgb bg, fg, dim, outline;
  bool outlined = false;
  bool active = false;
};

bool hasNumber(const std::string& v) {
  for (char ch : v)
    if (std::isdigit((unsigned char)ch)) return true;
  return false;
}

bool isButtonLike(WidgetType t) {
  return t == WidgetType::Button || t == WidgetType::Toggle || t == WidgetType::Momentary || t == WidgetType::Nav ||
         t == WidgetType::Chip || t == WidgetType::Select;
}

Font labelFont(const Rect& r) {
  switch (layout::sizeClass(r)) {
    case layout::SizeClass::Tiny: return Font::XS;
    case layout::SizeClass::Small: return Font::S;
    case layout::SizeClass::Medium: return Font::M;
    default: return Font::L;
  }
}

std::string defaultIcon(const Widget& w) {
  switch (w.type) {
    case WidgetType::Toggle: return "power";
    case WidgetType::Nav: return "chevron_right";
    case WidgetType::Select: return "grid";
    case WidgetType::Momentary: return "dot";
    case WidgetType::Status: return "info";
    default: return "";
  }
}

// Whether the widget shows live entity data that can be stale/offline.
struct DataState {
  bool bound = false, waiting = false, offline = false, unavailable = false, stale = false;
};

DataState dataState(const WidgetCtx& c) {
  DataState d;
  const Widget& w = *c.w;
  if (w.entity.empty()) return d;
  d.bound = true;
  if (!c.hasState || !c.st.known) {
    d.waiting = true;
    return d;
  }
  d.offline = !c.st.online;
  d.unavailable = w.attribute.empty() && c.st.unavailable();
  if (w.staleAfterS && c.st.updatedEpochMs > 0 && c.nowEpochS > 0 &&
      c.nowEpochS * 1000 - c.st.updatedEpochMs > (int64_t)w.staleAfterS * 1000)
    d.stale = true;
  return d;
}

Look computeLook(const WidgetCtx& c, const DataState& ds, const StateRule* rule) {
  Look l;
  const Widget& w = *c.w;
  Rgb accent = w.hasColor ? w.color : c.accent;
  l.bg = kSurface;
  l.fg = kText;
  l.dim = kTextDim;
  if (isButtonLike(w.type)) {
    bool on = false;
    if (w.type == WidgetType::Chip) on = c.selected;
    else if (ds.bound && !ds.waiting && !ds.unavailable && !ds.offline && w.type != WidgetType::Select)
      on = widgetActive(w, c.st);
    if (w.type == WidgetType::Momentary && c.pressed) on = true;
    if (rule && rule->hasColor && on) accent = rule->color;
    if (on) {
      l.active = true;
      l.bg = accent;
      l.fg = readableOn(accent);
      l.dim = blend(l.bg, l.fg, 170);
    }
  }
  if (c.pressed) l.bg = blend(l.bg, kWhite, 46);
  if (c.vis == Visibility::Disabled || (ds.bound && (ds.unavailable || ds.offline) && isButtonLike(w.type))) {
    l.bg = blend(kSurface, kBackground, 110);
    l.fg = kTextFaint;
    l.dim = kTextFaint;
  }
  switch (c.fb) {
    case Feedback::Pending: l.outlined = true; l.outline = kPending; break;
    case Feedback::Confirmed: l.outlined = true; l.outline = kGood; break;
    case Feedback::Unconfirmed: l.outlined = true; l.outline = kWarn; break;
    case Feedback::Failed: l.outlined = true; l.outline = kError; break;
    default: break;
  }
  return l;
}

void paintBadge(Gfx& g, const WidgetCtx& c, const Look& l) {
  const Rect& r = c.r;
  float cx = r.right() - 12, cy = r.y + 12;
  switch (c.fb) {
    case Feedback::Pending:
      g.arc(cx, cy, 6, c.spinner * 45.0f, c.spinner * 45.0f + 250, 2.5f, kPending);
      break;
    case Feedback::Sent:
      g.disc(cx, cy, 8, blend(l.bg, l.fg, 60));
      g.icon("arrow_up", (int)cx, (int)cy, 12, l.fg, blend(l.bg, l.fg, 60));
      break;
    case Feedback::Acked:
      g.disc(cx, cy, 8, blend(l.bg, l.fg, 60));
      g.icon("check", (int)cx, (int)cy, 12, l.fg, blend(l.bg, l.fg, 60));
      break;
    case Feedback::Confirmed:
      g.disc(cx, cy, 8, kGood);
      g.icon("check", (int)cx, (int)cy, 12, Rgb(0x0A0C10), kGood);
      break;
    case Feedback::Unconfirmed:
      g.disc(cx, cy, 8, kWarn);
      g.text("?", (int)cx, (int)cy + 1, Font::S, Rgb(0x0A0C10), align::kMC);
      break;
    case Feedback::Failed:
      g.disc(cx, cy, 8, kError);
      g.text("!", (int)cx, (int)cy + 1, Font::S, kWhite, align::kMC);
      break;
    default: break;
  }
}

void paintTile(Gfx& g, const WidgetCtx& c, const Look& l) {
  int rad = layout::cornerRadius(c.r);
  if (l.outlined) g.strokeRound(c.r, rad, 2, l.outline, l.bg);
  else g.fillRound(c.r, rad, l.bg);
}

// Status tag at the bottom-right ("offline", "stale" ...).
void paintTag(Gfx& g, const Rect& r, const char* text, const Rgb& color) {
  g.text(text, r.right() - 8, r.bottom() - 6, Font::XS, color, align::kBR);
}

std::string labelOf(const WidgetCtx& c, const StateRule* rule) {
  const Widget& w = *c.w;
  std::string lbl = rule && !rule->label.empty() ? rule->label : w.label;
  return expandTemplate(lbl, w, c.hasState ? &c.st : nullptr);
}

std::string iconOf(const WidgetCtx& c, const StateRule* rule) {
  if (rule && !rule->icon.empty()) return rule->icon;
  if (!c.w->icon.empty()) return c.w->icon;
  return defaultIcon(*c.w);
}

// ---------------------------------------------------------------------------
void paintButton(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  std::string label = labelOf(c, rule);
  std::string icon = iconOf(c, rule);
  std::string sub;
  if (w.type == WidgetType::Select) {
    // Current option: entity state (select/input_select) or the configured attribute.
    if (c.hasState && c.st.known) {
      std::string cur = w.attribute.empty() ? c.st.state : "";
      if (!w.attribute.empty()) attrString(c.st.attrs, w.attribute, cur);
      for (const auto& o : w.options)
        if (iequals(o.value, cur)) cur = o.label;
      sub = cur;
    }
  } else if (!w.sublabel.empty()) {
    sub = expandTemplate(w.sublabel, w, c.hasState ? &c.st : nullptr);
  }
  if (c.fb == Feedback::Failed && !c.fbMsg.empty()) sub = c.fbMsg;
  else if (c.fb == Feedback::Unconfirmed) sub = "no state change";
  else if (ds.bound && ds.offline) sub = "offline";
  else if (ds.bound && ds.unavailable) sub = "unavailable";
  else if (c.vis == Visibility::Disabled) sub = "not supported";
  else if (c.holdProgress >= 0) sub = "keep holding\xE2\x80\xA6";

  const bool horizontal = r.w >= r.h * 2 && r.h < 90;
  const int isz = layout::iconSize(r);
  Font lf = labelFont(r);
  // Stateless coloured buttons (event cues) show their colour on the icon.
  const Rgb iconCol = (!l.active && w.entity.empty() && w.hasColor && c.vis != Visibility::Disabled) ? w.color : l.fg;
  if (horizontal) {
    int ix = r.x + 12 + isz / 2;
    int cy = r.y + r.h / 2;
    if (!icon.empty()) g.icon(icon, ix, cy, isz, iconCol, l.bg);
    int tx = icon.empty() ? r.x + 12 : r.x + 12 + isz + 10;
    const bool corner = w.type == WidgetType::Toggle || w.type == WidgetType::Nav || w.type == WidgetType::Select ||
                        w.type == WidgetType::Chip || w.guard == Guard::Hold || c.fb != Feedback::Idle;
    int tw = r.right() - (corner ? 30 : 12) - tx;
    Font f = r.h >= 56 && r.w >= 200 && g.textWidth(label, Font::L) <= tw ? Font::L : Font::M;
    if (sub.empty() && g.textWidth(label, f) > tw && r.h >= 2 * g.fontHeight(Font::M) + 8) {
      g.wrap(label, Rect(tx, r.y + 4, tw, r.h - 8), Font::M, l.fg, 2, 0, 1);  // two lines before truncating
    } else if (sub.empty()) {
      g.textFit(label, tx, cy, tw, f, l.fg, align::kML);
    } else {
      g.textFit(label, tx, cy - 2, tw, f, l.fg, align::kBL);
      g.textFit(sub, tx, cy + 3, tw, Font::S, c.fb == Feedback::Failed ? kError : l.dim, align::kTL);
    }
  } else if (layout::sizeClass(r) == layout::SizeClass::Large) {
    int cy = r.y + r.h / 2 - 14;
    if (!icon.empty()) g.icon(icon, r.x + r.w / 2, cy, 56, iconCol, l.bg);
    g.textFit(label, r.x + r.w / 2, cy + 40, r.w - 24, Font::L, l.fg, align::kTC);
    if (!sub.empty()) g.textFit(sub, r.x + r.w / 2, cy + 66, r.w - 24, Font::M, l.dim, align::kTC);
  } else {
    if (!icon.empty()) g.icon(icon, r.x + 9 + isz / 2, r.y + 9 + isz / 2, isz, iconCol, l.bg);
    Rect text(r.x + 9, r.y + 9 + isz + 2, r.w - 16, r.h - isz - 15);
    int subH = sub.empty() ? 0 : g.fontHeight(Font::XS) + 1;
    Rect lblRect(text.x, text.y, text.w, text.h - subH);
    g.wrap(label, lblRect, lf, l.fg, lblRect.h >= g.fontHeight(lf) * 2 ? 2 : 1, 0, 2);
    if (!sub.empty())
      g.textFit(sub, text.x, r.bottom() - 7, text.w, Font::XS, c.fb == Feedback::Failed ? kError : l.dim, align::kBL);
  }

  // Corner indicator (replaced by the feedback badge while one is shown).
  if (c.fb == Feedback::Idle) {
    float cx = r.right() - 14, cy = r.y + 12;
    if (w.type == WidgetType::Toggle) {
      bool on = l.active;
      Rect pill((int16_t)(cx - 11), (int16_t)(cy - 6), 22, 12);
      if (on) {
        g.fillRound(pill, 6, l.fg);
        g.disc(cx + 5, cy, 4, l.bg);
      } else {
        g.strokeRound(pill, 6, 2, kTextFaint, l.bg);
        g.disc(cx - 5, cy, 3, kTextFaint);
      }
    } else if (w.type == WidgetType::Nav || w.type == WidgetType::Select) {
      g.icon(w.type == WidgetType::Nav ? "chevron_right" : "arrow_down", (int)cx + 2, (int)cy, 12, l.dim, l.bg);
    } else if (w.type == WidgetType::Chip && c.selected) {
      g.disc(cx, cy, 8, l.fg);
      g.icon("check", (int)cx, (int)cy, 12, l.bg, l.fg);
    } else if (w.guard == Guard::Hold) {
      g.icon("lock", (int)cx, (int)cy, 12, l.dim, l.bg);
    }
  }
  // Hold-to-activate progress bar along the bottom edge.
  if (c.holdProgress >= 0) {
    int bw = (int)((r.w - 16) * (c.holdProgress > 1 ? 1 : c.holdProgress));
    g.fillRound(Rect(r.x + 8, r.bottom() - 5, r.w - 16, 3), 1, blend(l.bg, l.fg, 50));
    if (bw > 0) g.fillRound(Rect(r.x + 8, r.bottom() - 5, bw, 3), 1, l.fg);
  }
}

void paintSensor(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  float v = NAN;
  bool hasNum = c.hasState && widgetNumber(w, c.st, v);
  const Threshold* th = hasNum ? thresholdFor(w.thresholds, v) : nullptr;
  Rgb qcol = th ? th->color : (rule && rule->hasColor ? rule->color : c.accent);
  bool degraded = ds.waiting || ds.offline || ds.unavailable || ds.stale;
  if (degraded) qcol = kTextFaint;
  // accent bar
  g.fillRound(Rect(r.x, r.y + 8, 3, r.h - 16), 1, qcol);
  std::string label = labelOf(c, rule);
  std::string unit = c.hasState ? widgetUnit(w, c.st) : w.unit;
  layout::SizeClass sc = layout::sizeClass(r);
  Font lblF = sc >= layout::SizeClass::Medium ? Font::M : Font::S;
  g.textFit(label, r.x + 10, r.y + 8, r.w - 18, lblF, kTextDim, align::kTL);

  std::string val = ds.waiting ? "\xE2\x80\xA6" : (c.hasState ? widgetValueText(w, c.st) : "\xE2\x80\x94");
  if (rule && !rule->text.empty()) val = rule->text;
  bool numeric = hasNumber(val);
  Font vf = sc == layout::SizeClass::Large ? Font::XXL : Font::XL;
  if (vf == Font::XXL) {
    for (char ch : val)
      if (!(std::isdigit((unsigned char)ch) || std::strchr(".,:-+% ", ch))) vf = Font::XL;
  }
  int maxW = r.w - 18;
  // The unit sits right after the value when that fits at full size; otherwise it
  // moves to the bottom-right corner so the value stays large and readable.
  int uwInline = numeric && !unit.empty() ? g.textWidth(unit, Font::S) + 3 : 0;
  bool unitInline = uwInline && g.textWidth(val, vf) + uwInline <= maxW;
  int uw = unitInline ? uwInline : 0;
  if (g.textWidth(val, vf) + uw > maxW) vf = Font::L;
  if (g.textWidth(val, vf) + uw > maxW) vf = Font::M;
  int cy = r.y + r.h / 2 + (sc == layout::SizeClass::Small ? 3 : 2);
  int vw = g.textFit(val, r.x + 10, cy, maxW - uw, vf, degraded ? kTextDim : kText, align::kML);
  if (unitInline) g.text(unit, r.x + 10 + vw + 3, cy + g.fontHeight(vf) / 2 - 3, Font::S, kTextFaint, align::kBL);
  // Otherwise top-right next to the label if both fit; small tiles may omit it.
  const int cornerUnitW = 0;
  if (numeric && !unit.empty() && !unitInline &&
      g.textWidth(label, lblF) + g.textWidth(unit, Font::XS) + 6 <= r.w - 18)
    g.text(unit, r.right() - 8, r.y + 10, Font::XS, kTextFaint, align::kTR);

  const char* tag = nullptr;
  Rgb tagCol = kTextFaint;
  if (ds.waiting) tag = "waiting";
  else if (ds.offline) tag = "offline", tagCol = kWarn;
  else if (ds.unavailable) tag = "unavailable", tagCol = kWarn;
  else if (ds.stale) tag = "stale", tagCol = kWarn;
  if (tag) {
    g.textFit(tag, r.x + 10, r.bottom() - 6, r.w - 18 - cornerUnitW, Font::XS, tagCol, align::kBL);
  } else if (th && !th->label.empty()) {
    g.disc(r.x + 13, r.bottom() - 11, 3, qcol);
    g.textFit(th->label, r.x + 20, r.bottom() - 6, r.w - 28 - cornerUnitW, Font::XS, qcol, align::kBL);
  } else if (!w.sublabel.empty()) {
    g.textFit(expandTemplate(w.sublabel, w, &c.st), r.x + 10, r.bottom() - 6, r.w - 18 - cornerUnitW, Font::XS, kTextDim,
              align::kBL);
  }
  (void)l;
}

void paintTextStatus(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  std::string label = labelOf(c, rule);
  std::string val = ds.waiting ? "\xE2\x80\xA6" : (c.hasState ? widgetValueText(w, c.st) : "\xE2\x80\x94");
  if (rule && !rule->text.empty()) val = rule->text;
  // Humanise common snake_case states ("returning_home" -> "returning home").
  for (auto& ch : val)
    if (ch == '_') ch = ' ';
  Rgb vcol = rule && rule->hasColor ? rule->color : kText;
  if (ds.offline || ds.unavailable || ds.waiting) vcol = kTextDim;
  int isz = 16;
  std::string icon = iconOf(c, rule);
  int lx = r.x + 9;
  if (!icon.empty()) {
    g.icon(icon, r.x + 9 + isz / 2, r.y + 9 + isz / 2, isz, kTextDim, l.bg);
    lx += isz + 6;
  }
  g.textFit(label, lx, r.y + 9 + isz / 2, r.right() - 10 - lx, Font::S, kTextDim, align::kML);
  int y0 = r.y + 9 + isz + 4;
  int subH = w.sublabel.empty() ? 0 : 14;
  Rect vr(r.x + 9, y0, r.w - 18, r.bottom() - 7 - subH - y0);
  if (w.type == WidgetType::Status) {
    g.disc(r.x + 15, vr.y + vr.h / 2, 5, vcol);
    Rect tr(vr.x + 14, vr.y, vr.w - 14, vr.h);
    Font f = r.w >= 140 ? Font::L : Font::M;
    g.wrap(val, tr, f, kText, 1, 0, 1);
  } else {
    Font f = layout::sizeClass(r) >= layout::SizeClass::Medium ? Font::L : Font::M;
    g.wrap(val, vr, f, vcol, vr.h >= g.fontHeight(f) * 2 ? 2 : 1, 0, 1);
  }
  std::string sub;
  if (ds.offline) sub = "offline";
  else if (!w.sublabel.empty()) sub = expandTemplate(w.sublabel, w, c.hasState ? &c.st : nullptr);
  if (!sub.empty()) g.textFit(sub, r.x + 9, r.bottom() - 6, r.w - 18, Font::XS, ds.offline ? kWarn : kTextDim, align::kBL);
}

void paintGauge(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  float v = NAN;
  bool has = c.hasState && widgetNumber(w, c.st, v);
  float frac = has ? sliderFraction(w, v) : 0;
  const Threshold* th = has ? thresholdFor(w.thresholds, v) : nullptr;
  Rgb vc = th ? th->color : (w.hasColor ? w.color : c.accent);
  if (ds.offline || ds.unavailable || ds.waiting || ds.stale) vc = kTextFaint;
  int labelH = 16;
  float rad = std::min(r.w / 2.0f - 10, (r.h - labelH - 10) / 1.7f);
  if (rad < 12) rad = 12;
  float th2 = rad > 30 ? 6 : 4;
  float cx = r.x + r.w / 2.0f, cy = r.y + 8 + rad + 2;
  g.arc(cx, cy, rad, 150, 390, th2, kOutline);
  if (has && frac > 0.005f) g.arc(cx, cy, rad, 150, 150 + 240 * frac, th2, vc);
  std::string val = ds.waiting ? "\xE2\x80\xA6" : (has ? formatNumber(v, w.decimals) : "\xE2\x80\x94");
  std::string unit = c.hasState ? widgetUnit(w, c.st) : w.unit;
  Font f = rad > 34 ? Font::XL : (rad > 22 ? Font::L : Font::M);
  bool compact = rad <= 27;  // small tiles: unit inline, no second line
  if (compact && has && unit.size() <= 2) val += unit;
  if (g.textWidth(val, f) > rad * 1.7f) f = Font::M;
  g.text(val, (int)cx, (int)cy, f, ds.offline ? kTextDim : kText, align::kMC);
  if (!compact && !unit.empty()) g.text(unit, (int)cx, (int)(cy + g.fontHeight(f) / 2 + 1), Font::XS, kTextDim, align::kTC);
  std::string label = labelOf(c, rule);
  g.textFit(ds.offline ? "offline" : label, r.x + r.w / 2, r.bottom() - 6, r.w - 12, Font::S,
            ds.offline ? kWarn : kTextDim, align::kBC);
  (void)l;
}

void paintProgress(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  float v = NAN;
  bool has = c.hasState && widgetNumber(w, c.st, v);
  float frac = has ? sliderFraction(w, v) : 0;
  const Threshold* th = has ? thresholdFor(w.thresholds, v) : nullptr;
  Rgb vc = th ? th->color : (w.hasColor ? w.color : c.accent);
  if (ds.offline || ds.unavailable || ds.waiting) vc = kTextFaint;
  g.textFit(labelOf(c, rule), r.x + 9, r.y + 9, r.w - 18, Font::S, kTextDim, align::kTL);
  std::string unit = c.hasState ? widgetUnit(w, c.st) : w.unit;
  std::string val = ds.waiting ? "\xE2\x80\xA6" : (has ? formatNumber(v, w.decimals < 0 ? 0 : w.decimals) + unit : "\xE2\x80\x94");
  Font f = layout::sizeClass(r) >= layout::SizeClass::Medium ? Font::XL : Font::L;
  g.textFit(val, r.x + 9, r.y + r.h / 2, r.w - 18, f, ds.offline ? kTextDim : kText, align::kML);
  Rect track(r.x + 9, r.bottom() - 15, r.w - 18, 7);
  g.fillRound(track, 3, kOutline);
  int fw = (int)(track.w * frac);
  if (fw > 0) g.fillRound(Rect(track.x, track.y, fw < 7 ? 7 : fw, track.h), 3, vc);
  if (ds.offline) paintTag(g, r, "offline", kWarn);
  (void)l;
}

void paintSlider(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  float v = NAN;
  bool has = c.dragging ? true : (c.hasState && widgetNumber(w, c.st, v));
  if (c.dragging) v = c.dragValue;
  // Lights report brightness even when off -> show 0 when the entity is off.
  if (!c.dragging && has && c.hasState && w.attribute == "brightness" && c.st.state == "off") v = 0;
  if (!c.dragging && !has && c.hasState && w.attribute == "brightness" && c.st.state == "off") {
    v = 0;
    has = true;
  }
  if (!has && w.entity.empty()) {
    v = w.min;  // stateless slider (e.g. OSC): shows its minimum until moved
    has = true;
  }
  float frac = has ? sliderFraction(w, v) : 0;
  Rgb ac = w.hasColor ? w.color : c.accent;
  if (ds.offline || ds.unavailable) ac = kTextFaint;
  std::string label = labelOf(c, rule);
  std::string valText;
  if (has) {
    if (w.unit == "%" && !(w.min == 0 && w.max == 100)) valText = formatNumber(frac * 100, 0) + "%";
    else valText = formatNumber(v, w.decimals) + (w.unit.empty() ? "" : (w.unit == "%" ? "%" : " " + w.unit));
  } else {
    valText = ds.waiting ? "\xE2\x80\xA6" : "\xE2\x80\x94";
  }
  bool vertical = r.h > r.w * 1.2f;
  if (vertical) {
    Rect track(r.x + r.w / 2 - 14, r.y + 30, 28, r.h - 58);
    g.fillRound(track, 10, kOutline);
    int fh = (int)(track.h * frac);
    if (fh > 0) g.fillRound(Rect(track.x, track.bottom() - fh, track.w, fh < 10 ? 10 : fh), 10, ac);
    g.textFit(valText, r.x + r.w / 2, r.y + 9, r.w - 10, Font::M, kText, align::kTC);
    g.textFit(label, r.x + r.w / 2, r.bottom() - 7, r.w - 10, Font::S, kTextDim, align::kBC);
  } else if (r.w < 150) {
    // Narrow tile: label, then value, then the track.
    g.textFit(label, r.x + 10, r.y + 9, r.w - 18, Font::S, kTextDim, align::kTL);
    g.textFit(valText, r.x + 10, r.y + 26, r.w - 18, r.h >= 80 ? Font::L : Font::M, c.dragging ? ac : kText, align::kTL);
    int th = r.h >= 80 ? 22 : 16;
    Rect track(r.x + 10, r.bottom() - 10 - th, r.w - 20, th);
    g.fillRound(track, th / 2, kOutline);
    int fw = (int)(track.w * frac);
    if (fw > 0) g.fillRound(Rect(track.x, track.y, fw < th ? th : fw, track.h), th / 2, ac);
    g.disc(track.x + (track.w - th) * frac + th / 2.0f, track.y + th / 2.0f, th / 2.0f - 3, kText);
  } else {
    int isz = 18;
    std::string icon = iconOf(c, rule);
    int lx = r.x + 10;
    if (!icon.empty()) {
      g.icon(icon, r.x + 10 + isz / 2, r.y + 10 + isz / 2, isz, kTextDim, l.bg);
      lx += isz + 6;
    }
    int vw = g.textWidth(valText, Font::M);
    g.textFit(label, lx, r.y + 10 + isz / 2, r.right() - 16 - vw - lx, Font::S, kTextDim, align::kML);
    g.text(valText, r.right() - 10, r.y + 10 + isz / 2, Font::M, c.dragging ? ac : kText, align::kMR);
    int th = r.h >= 80 ? 26 : 18;
    Rect track(r.x + 10, r.bottom() - 10 - th, r.w - 20, th);
    g.fillRound(track, th / 2, kOutline);
    int fw = (int)(track.w * frac);
    if (fw > 0) g.fillRound(Rect(track.x, track.y, fw < th ? th : fw, track.h), th / 2, ac);
    float kx = track.x + (track.w - th) * frac + th / 2.0f;
    g.disc(kx, track.y + th / 2.0f, th / 2.0f - 3, kText);
  }
  if (ds.offline) paintTag(g, r, "offline", kWarn);
}

void paintGraph(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  g.textFit(labelOf(c, rule), r.x + 9, r.y + 8, r.w - 70, Font::S, kTextDim, align::kTL);
  float cur = NAN;
  bool has = c.hasState && widgetNumber(w, c.st, cur);
  std::string unit = c.hasState ? widgetUnit(w, c.st) : w.unit;
  std::string vt = has ? formatNumber(cur, w.decimals) + (unit.empty() ? "" : " " + unit) : "\xE2\x80\x94";
  g.text(vt, r.right() - 9, r.y + 7, Font::M, ds.offline ? kTextDim : kText, align::kTR);
  Rect plot(r.x + 9, r.y + 28, r.w - 18, r.h - 36);
  std::vector<float> s;
  float mn = 0, mx = 0;
  bool any = c.hist && c.hist->minMax(c.nowEpochS, mn, mx);
  if (any) s = c.hist->series(c.nowEpochS);
  if (!any) {
    g.text(ds.offline ? "offline" : "collecting history\xE2\x80\xA6", plot.x + plot.w / 2, plot.y + plot.h / 2, Font::XS,
           kTextFaint, align::kMC);
    return;
  }
  if (mx - mn < 1e-3f) {
    mx += 1;
    mn -= 1;
  }
  float pad = (mx - mn) * 0.1f;
  mn -= pad;
  mx += pad;
  // baseline grid
  g.line(plot.x, plot.bottom(), plot.right(), plot.bottom(), 1, kOutline);
  const Threshold* th = has ? thresholdFor(w.thresholds, cur) : nullptr;
  Rgb lc = th ? th->color : (w.hasColor ? w.color : c.accent);
  if (ds.offline) lc = kTextFaint;
  Rgb fill = blend(l.bg, lc, 50);
  float px = -1, py = -1;
  size_t n = s.size();
  for (size_t i = 0; i < n; ++i) {
    if (std::isnan(s[i])) {
      px = -1;
      continue;
    }
    float x = plot.x + plot.w * (n > 1 ? (float)i / (n - 1) : 0.5f);
    float y = plot.bottom() - plot.h * (s[i] - mn) / (mx - mn);
    g.canvas().drawFastVLine((int)x, (int)y, plot.bottom() - (int)y, col(fill));
    if (px >= 0) g.line(px, py, x, y, 2, lc);
    px = x;
    py = y;
  }
  g.text(formatNumber(mx - pad, w.decimals), plot.x + 2, plot.y, Font::XS, kTextFaint, align::kTL);
  g.text(formatNumber(mn + pad, w.decimals), plot.x + 2, plot.bottom() - 2, Font::XS, kTextFaint, align::kBL);
}

void paintClock(Gfx& g, const WidgetCtx& c, const Look& l) {
  const Rect& r = c.r;
  Font f = r.h >= 80 && r.w >= 140 ? Font::XXL : Font::XL;
  g.text(c.clockText.empty() ? "--:--" : c.clockText, r.x + r.w / 2, r.y + r.h / 2 - 6, f, kText, align::kMC);
  g.textFit(c.dateText, r.x + r.w / 2, r.bottom() - 8, r.w - 16, Font::S, kTextDim, align::kBC);
  (void)l;
}

void paintBattery(Gfx& g, const WidgetCtx& c, const Look& l) {
  const Rect& r = c.r;
  int pct = -1;
  long tmp;
  if (c.hasState && parseIntStrict(c.st.state, tmp)) pct = (int)tmp;
  std::string charging, runtime;
  if (c.hasState) {
    attrString(c.st.attrs, "charging", charging);
    attrString(c.st.attrs, "runtime", runtime);
  }
  bool chg = charging == "true";
  Rgb fc = pct < 0 ? kTextFaint : (pct <= 15 ? kError : (pct <= 30 ? kWarn : kGood));
  Rect body(r.x + 10, r.y + 12, 34, 16);
  g.strokeRound(body, 3, 2, kTextDim, l.bg);
  g.fillRound(Rect(body.right(), body.y + 5, 3, 6), 1, kTextDim);
  if (pct > 0) g.fillRound(Rect(body.x + 3, body.y + 3, (int16_t)((body.w - 6) * pct / 100), body.h - 6), 1, fc);
  if (chg) g.icon("bolt", body.right() + 14, body.y + body.h / 2, 14, kPending, l.bg);
  std::string val = pct < 0 ? "\xE2\x80\x94" : std::to_string(pct) + "%";
  Font f = layout::sizeClass(r) >= layout::SizeClass::Medium ? Font::XL : Font::L;
  g.text(val, r.x + 10, r.y + r.h / 2 + 6, f, kText, align::kML);
  std::string sub = chg ? "charging" : (runtime.empty() ? c.w->label : "~" + runtime);
  g.textFit(sub, r.x + 10, r.bottom() - 6, r.w - 18, Font::XS, kTextDim, align::kBL);
}

void paintStepper(Gfx& g, const WidgetCtx& c, const Look& l, const DataState& ds, const StateRule* rule) {
  const Widget& w = *c.w;
  const Rect& r = c.r;
  float v = NAN;
  bool has = c.dragging ? true : (c.hasState && widgetNumber(w, c.st, v));
  if (c.dragging) v = c.dragValue;
  g.textFit(labelOf(c, rule), r.x + r.w / 2, r.y + 8, r.w - 16, Font::S, kTextDim, align::kTC);
  std::string unit = c.hasState ? widgetUnit(w, c.st) : w.unit;
  std::string val = has ? formatNumber(v, w.decimals) + unit : (ds.waiting ? "\xE2\x80\xA6" : "\xE2\x80\x94");
  Font f = layout::sizeClass(r) >= layout::SizeClass::Medium ? Font::XL : Font::L;
  g.textFit(val, r.x + r.w / 2, r.y + r.h / 2 + 4, r.w - 60, f, ds.offline ? kTextDim : kText, align::kMC);
  int bs = r.h >= 80 ? 15 : 12;
  Rgb bc = blend(l.bg, kText, 40);
  g.disc(r.x + 8 + bs, r.y + r.h / 2 + 4, bs, bc);
  g.icon("minus", r.x + 8 + bs, r.y + r.h / 2 + 4, bs, kText, bc);
  g.disc(r.right() - 8 - bs, r.y + r.h / 2 + 4, bs, bc);
  g.icon("plus", r.right() - 8 - bs, r.y + r.h / 2 + 4, bs, kText, bc);
  if (ds.offline) paintTag(g, r, "offline", kWarn);
}

void paintSatKey(Gfx& g, const WidgetCtx& c) {
  const Rect& r = c.r;
  const SatKeyView& k = c.sat;
  Rgb bg = k.hasColor ? Rgb(k.color) : kSurface;
  if (!k.online) bg = blend(kSurface, kBackground, 110);
  if (c.pressed || k.pressed) bg = blend(bg, kWhite, 60);
  int rad = layout::cornerRadius(r);
  if (c.fb == Feedback::Failed) g.strokeRound(r, rad, 2, kError, bg);
  else g.fillRound(r, rad, bg);
  Rect inner = r.inset(6);
  bool drewBitmap = false;
  if (k.online && k.bitmap && !k.bitmap->empty()) {
    if (k.png) {
      float sc = std::min((float)inner.w / (k.bw ? k.bw : 72), (float)inner.h / (k.bh ? k.bh : 72));
      drewBitmap = g.canvas().drawPng(k.bitmap->data(), k.bitmap->size(), inner.x + (inner.w - (int)(k.bw * sc)) / 2,
                                      inner.y + (inner.h - (int)(k.bh * sc)) / 2, inner.w, inner.h, 0, 0, sc, sc);
    } else if (k.bw && k.bh && k.bitmap->size() >= (size_t)k.bw * k.bh * 2) {
      int side = std::min<int>(inner.w, inner.h);
      int ox = inner.x + (inner.w - side) / 2, oy = inner.y + (inner.h - side) / 2;
      const uint16_t* px = (const uint16_t*)k.bitmap->data();
      for (int y = 0; y < side; ++y) {
        int sy = y * k.bh / side;
        for (int x = 0; x < side; ++x) {
          int sx = x * k.bw / side;
          g.canvas().drawPixel(ox + x, oy + y, px[sy * k.bw + sx]);
        }
      }
      drewBitmap = true;
    }
  }
  if (!drewBitmap) {
    Rgb tc = k.hasColor ? Rgb(k.textColor) : kText;
    if (!k.online) tc = kTextFaint;
    std::string text = k.online ? k.text : (c.w->label.empty() ? "" : c.w->label);
    for (auto& ch : text)
      if (ch == '\n') ch = ' ';
    if (text.empty() && !k.online) text = "\xE2\x80\x94";
    g.wrap(text, inner, inner.h >= 60 ? Font::M : Font::S, tc, 3, 1, 1);
  }
  if (!k.online) g.text("offline", r.x + r.w / 2, r.bottom() - 4, Font::XS, kTextFaint, align::kBC);
}

}  // namespace

// ---------------------------------------------------------------------------
void paintWidget(Gfx& g, const WidgetCtx& c) {
  if (!c.w) return;
  g.canvas().fillRect(c.r.x, c.r.y, c.r.w, c.r.h, col(kBackground));
  g.invalidate(c.r);
  if (c.vis == Visibility::Hidden || c.w->type == WidgetType::Spacer) return;
  const Widget& w = *c.w;
  DataState ds = dataState(c);
  float num = NAN;
  bool hasNum = c.hasState && widgetNumber(w, c.st, num);
  const StateRule* rule = (c.hasState && c.st.known) ? matchRule(w.rules, c.st.state, hasNum, num) : nullptr;
  if (w.type == WidgetType::SatKey) {
    paintSatKey(g, c);
    return;
  }
  Look l = computeLook(c, ds, rule);
  paintTile(g, c, l);
  switch (w.type) {
    case WidgetType::Sensor: paintSensor(g, c, l, ds, rule); break;
    case WidgetType::Text:
    case WidgetType::Status: paintTextStatus(g, c, l, ds, rule); break;
    case WidgetType::Gauge: paintGauge(g, c, l, ds, rule); break;
    case WidgetType::Progress: paintProgress(g, c, l, ds, rule); break;
    case WidgetType::Slider: paintSlider(g, c, l, ds, rule); break;
    case WidgetType::Graph: paintGraph(g, c, l, ds, rule); break;
    case WidgetType::Clock: paintClock(g, c, l); break;
    case WidgetType::Battery: paintBattery(g, c, l); break;
    case WidgetType::Stepper: paintStepper(g, c, l, ds, rule); break;
    default: paintButton(g, c, l, ds, rule); break;
  }
  if (!isButtonLike(w.type) || c.fb != Feedback::Idle) paintBadge(g, c, l);
  if (c.vis == Visibility::Disabled && !isButtonLike(w.type))
    g.text("not supported", c.r.right() - 8, c.r.bottom() - 6, Font::XS, kTextFaint, align::kBR);
}

uint32_t widgetRenderKey(const WidgetCtx& c) {
  uint32_t h = 2166136261u;
  auto mix = [&h](const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
  };
  auto mixs = [&](const std::string& s) { mix(s.data(), s.size()); };
  mix(&c.r, sizeof(c.r));
  uint8_t flags[8] = {(uint8_t)c.fb, (uint8_t)c.pressed, (uint8_t)c.vis, (uint8_t)c.selected, (uint8_t)c.dragging,
                      (uint8_t)c.hasState, (uint8_t)c.st.online, (uint8_t)c.st.known};
  mix(flags, sizeof(flags));
  if (c.fb == Feedback::Pending) mix(&c.spinner, 1);
  int hp = c.holdProgress < 0 ? -1 : (int)(c.holdProgress * 20);
  mix(&hp, sizeof(hp));
  int dv = (int)(c.dragValue * 1000);
  if (c.dragging) mix(&dv, sizeof(dv));
  mix(&c.st.rev, sizeof(c.st.rev));
  mixs(c.fbMsg);
  mix(&c.accent, sizeof(c.accent));
  if (c.hist) {
    size_t n = c.hist->sampleCount();
    mix(&n, sizeof(n));
    int64_t m = c.nowEpochS / 60;
    mix(&m, sizeof(m));
  }
  if (c.w && c.w->staleAfterS) {
    int64_t b = c.nowEpochS / 15;
    mix(&b, sizeof(b));
  }
  mixs(c.clockText);
  mixs(c.dateText);
  mix(&c.sat.rev, sizeof(c.sat.rev));
  uint8_t so = c.sat.online;
  mix(&so, 1);
  return h;
}

// ---------------------------------------------------------------------------
bool StatusInfo::operator==(const StatusInfo& o) const {
  if (profile != o.profile || page != o.page || accent != o.accent || pagePos != o.pagePos ||
      pageCount != o.pageCount || wifi != o.wifi || wifiConnecting != o.wifiConnecting ||
      (rssi / 10) != (o.rssi / 10) || battery != o.battery || charging != o.charging || usb != o.usb ||
      lowBattery != o.lowBattery || time != o.time || nBackends != o.nBackends || demo != o.demo ||
      locked != o.locked || safeMode != o.safeMode || setupAp != o.setupAp)
    return false;
  for (int i = 0; i < nBackends; ++i)
    if (backends[i].state != o.backends[i].state || std::strcmp(backends[i].label, o.backends[i].label)) return false;
  return true;
}

void paintStatusBar(Gfx& g, const StatusInfo& s) {
  const Rect bar = layout::statusBar();
  LGFX_Sprite& cv = g.canvas();
  cv.fillRect(bar.x, bar.y, bar.w, bar.h, col(kBackground));
  g.invalidate(bar);
  const int cy = bar.h / 2;
  // Left: profile pill + page title
  int x = 4;
  if (!s.profile.empty()) {
    int pw = g.textWidth(s.profile, Font::XS) + 12;
    g.fillRound(Rect(x, 4, pw, bar.h - 8), 6, s.accent);
    g.text(s.profile, x + pw / 2, cy, Font::XS, readableOn(s.accent), align::kMC);
    x += pw + 6;
  }
  // Right cluster, right to left
  int rx = bar.w - 4;
  if (!s.time.empty()) {
    g.text(s.time, rx, cy, Font::S, kText, align::kMR);
    rx -= g.textWidth(s.time, Font::S) + 7;
  }
  // battery
  if (s.battery >= 0 || s.usb) {
    Rgb bc = s.battery >= 0 && s.battery <= 15 ? kError : kTextDim;
    Rect body(rx - 21, cy - 5, 18, 10);
    g.strokeRound(body, 2, 1, bc, kBackground);
    g.fillRound(Rect(body.right(), cy - 2, 2, 4), 1, bc);
    if (s.battery > 0) {
      Rgb fc = s.battery <= 15 ? kError : (s.battery <= 30 ? kWarn : kGood);
      g.fillRound(Rect(body.x + 2, body.y + 2, (int16_t)(14 * s.battery / 100 < 1 ? 1 : 14 * s.battery / 100), 6), 1, fc);
    }
    if (s.charging) g.icon("bolt", body.x + body.w / 2, cy, 10, kText, kBackground);
    rx = body.x - 3;
    if (s.battery >= 0) {
      std::string pct = std::to_string(s.battery) + "%";
      g.text(pct, rx, cy, Font::XS, s.lowBattery ? kError : kTextDim, align::kMR);
      rx -= g.textWidth(pct, Font::XS) + 6;
    }
  }
  // wifi
  {
    Rgb wc = s.wifi ? (s.rssi > -67 ? kText : (s.rssi > -78 ? kWarn : kError)) : (s.wifiConnecting ? kPending : kError);
    g.icon(s.setupAp ? "broadcast" : (s.wifi || s.wifiConnecting ? "wifi" : "wifi_off"), rx - 7, cy + 1, 15, wc,
           kBackground);
    rx -= 19;
  }
  // backends
  for (int i = s.nBackends - 1; i >= 0; --i) {
    const auto& b = s.backends[i];
    Rgb bc = b.state == LinkState::Ok ? kGood : (b.state == LinkState::Connecting ? kPending : (b.state == LinkState::Error ? kError : kTextFaint));
    int w = g.textWidth(b.label, Font::XS);
    g.disc(rx - w - 6, cy, 3, bc);
    g.text(b.label, rx, cy, Font::XS, b.state == LinkState::Off ? kTextFaint : kTextDim, align::kMR);
    rx -= w + 14;
  }
  if (s.locked) {
    g.icon("lock", rx - 7, cy, 13, kWarn, kBackground);
    rx -= 18;
  }
  if (s.demo || s.safeMode) {
    const char* t = s.safeMode ? "SAFE" : "DEMO";
    int w = g.textWidth(t, Font::XS) + 10;
    Rgb bc = s.safeMode ? kError : kDemo;
    g.fillRound(Rect(rx - w, 4, w, bar.h - 8), 6, bc);
    g.text(t, rx - w / 2, cy, Font::XS, kWhite, align::kMC);
    rx -= w + 5;
  }
  // Page title fills the remaining space; page dots underneath.
  int titleW = rx - x - 4;
  if (titleW > 20) g.textFit(s.page, x, cy - (s.pageCount > 1 ? 2 : 0), titleW, Font::S, kText, align::kML);
  if (s.pageCount > 1 && s.pageCount <= 16 && titleW > 20) {
    int dotsW = s.pageCount * 6;
    int dx = x + 1;
    if (dotsW < titleW) {
      for (int i = 0; i < s.pageCount; ++i)
        g.disc(dx + i * 6 + 1, bar.h - 3, i == s.pagePos ? 1.6f : 1.1f, i == s.pagePos ? s.accent : kTextFaint);
    }
  }
}

}  // namespace pcd
