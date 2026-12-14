// Canvas renderer for the 320x240 preview and simulator. Mirrors
// src/ui/Painter.cpp (same layout, fonts, sizes and colours) so the editor
// shows what the device will show.
import { ICONS } from "./gen/icons.js";
import * as R from "./rules.js";

export const P = {
  bg: "#0A0C10", surface: "#161A22", raised: "#1E2330", outline: "#2A3040", text: "#F2F4F8", dim: "#9AA3B5",
  faint: "#5C6577", accent: "#3D8BFF", good: "#2ECC71", warn: "#F5A623", error: "#FF4D4F", pending: "#F5C451", demo: "#B07CFF",
};
export const FONTS = {
  XS: "600 10px 'PCD Inter', sans-serif", S: "500 12px 'PCD Inter', sans-serif", M: "600 15px 'PCD Inter', sans-serif",
  L: "600 20px 'PCD Inter', sans-serif", XL: "700 28px 'PCD Inter', sans-serif", XXL: "700 44px 'PCD Inter', sans-serif",
};
const FONT_H = { XS: 12, S: 15, M: 18, L: 24, XL: 34, XXL: 53 };

// ---------------------------------------------------------------------------- primitives
function rr(ctx, x, y, w, h, r, color) {
  if (w <= 0 || h <= 0) return;
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.roundRect ? ctx.roundRect(x, y, w, h, Math.min(r, w / 2, h / 2)) : ctx.rect(x, y, w, h);
  ctx.fill();
}
function strokeRR(ctx, x, y, w, h, r, width, color, inner) {
  rr(ctx, x, y, w, h, r, color);
  rr(ctx, x + width, y + width, w - 2 * width, h - 2 * width, Math.max(0, r - width), inner);
}
function disc(ctx, x, y, r, color) {
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.arc(x, y, Math.max(0.5, r), 0, Math.PI * 2);
  ctx.fill();
}
function line(ctx, x0, y0, x1, y1, w, color) {
  ctx.strokeStyle = color;
  ctx.lineWidth = w;
  ctx.lineCap = "round";
  ctx.beginPath();
  ctx.moveTo(x0, y0);
  ctx.lineTo(x1, y1);
  ctx.stroke();
}
function arc(ctx, cx, cy, r, a0, a1, w, color) {
  ctx.strokeStyle = color;
  ctx.lineWidth = w;
  ctx.lineCap = "round";
  ctx.beginPath();
  const d = Math.PI / 180;
  ctx.arc(cx, cy, r, a0 * d, a1 * d, a1 < a0);
  ctx.stroke();
}

const ALIGN = { TL: ["left", "top"], TC: ["center", "top"], TR: ["right", "top"], ML: ["left", "middle"], MC: ["center", "middle"],
  MR: ["right", "middle"], BL: ["left", "bottom"], BC: ["center", "bottom"], BR: ["right", "bottom"] };

export function text(ctx, s, x, y, font, color, align = "TL") {
  if (s === undefined || s === null || s === "") return 0;
  ctx.font = FONTS[font];
  ctx.fillStyle = color;
  const [a, b] = ALIGN[align];
  ctx.textAlign = a;
  ctx.textBaseline = b;
  ctx.fillText(String(s), x, y);
  return ctx.measureText(String(s)).width;
}
export function textWidth(ctx, s, font) {
  ctx.font = FONTS[font];
  return ctx.measureText(String(s ?? "")).width;
}
export function textFit(ctx, s, x, y, maxW, font, color, align = "TL") {
  s = String(s ?? "");
  if (!s || maxW <= 0) return;
  if (textWidth(ctx, s, font) <= maxW) return text(ctx, s, x, y, font, color, align);
  let t = s;
  while (t.length && textWidth(ctx, t + "…", font) > maxW) t = t.slice(0, -1).trimEnd();
  return text(ctx, t + "…", x, y, font, color, align);
}
export function wrap(ctx, s, r, font, color, maxLines, halign, valign) {
  s = String(s ?? "");
  if (!s) return 0;
  const words = s.split(/\s+/).filter(Boolean);
  const lines = [];
  let cur = "";
  for (const w of words) {
    const cand = cur ? cur + " " + w : w;
    if (textWidth(ctx, cand, font) <= r.w || !cur) cur = cand;
    else {
      lines.push(cur);
      cur = w;
    }
  }
  if (cur) lines.push(cur);
  if (lines.length > maxLines) {
    const tail = lines.slice(maxLines - 1).join(" ");
    lines.length = maxLines;
    lines[maxLines - 1] = tail;
  }
  const lh = FONT_H[font];
  const total = lh * lines.length;
  const y0 = valign === 0 ? r.y : valign === 1 ? r.y + (r.h - total) / 2 : r.y + r.h - total;
  lines.forEach((l, k) => {
    if (halign === 1) textFit(ctx, l, r.x + r.w / 2, y0 + k * lh, r.w, font, color, "TC");
    else textFit(ctx, l, r.x, y0 + k * lh, r.w, font, color, "TL");
  });
  return lines.length;
}

// ---------------------------------------------------------------------------- icons
const userIconCache = new Map();
export function registerUserIcon(name, imageBitmap) {
  userIconCache.set(name, imageBitmap);
}

export function drawIcon(ctx, name, cx, cy, size, fg, bg) {
  if (!name) return false;
  if (name.startsWith("u:")) {
    const img = userIconCache.get(name.slice(2));
    if (!img) return false;
    ctx.drawImage(img, cx - size / 2, cy - size / 2, size, size);
    return true;
  }
  const cmds = ICONS[name];
  if (!cmds) return false;
  const s = size / 24, ox = cx - size / 2, oy = cy - size / 2;
  let stroke = Math.max(1.5, 2 * s);
  const X = (v) => ox + v * s, Y = (v) => oy + v * s;
  ctx.save();
  ctx.lineJoin = "round";
  ctx.lineCap = "round";
  for (const c of cmds) {
    const [op, ...v] = c;
    ctx.strokeStyle = fg;
    ctx.fillStyle = fg;
    ctx.lineWidth = stroke;
    switch (op) {
      case "w": stroke = Math.max(1.5, v[0] * s); break;
      case "l": line(ctx, X(v[0]), Y(v[1]), X(v[2]), Y(v[3]), stroke, fg); break;
      case "p":
      case "P":
      case "F":
        ctx.beginPath();
        ctx.moveTo(X(v[0]), Y(v[1]));
        for (let i = 2; i + 1 < v.length; i += 2) ctx.lineTo(X(v[i]), Y(v[i + 1]));
        if (op !== "p") ctx.closePath();
        if (op === "F") ctx.fill();
        else ctx.stroke();
        break;
      case "c":
        disc(ctx, X(v[0]), Y(v[1]), v[2] * s + stroke / 2, fg);
        disc(ctx, X(v[0]), Y(v[1]), v[2] * s - stroke / 2, bg);
        break;
      case "C": disc(ctx, X(v[0]), Y(v[1]), v[2] * s, fg); break;
      case "a": arc(ctx, X(v[0]), Y(v[1]), v[2] * s, v[3], v[4], stroke, fg); break;
      case "r":
        strokeRR(ctx, X(v[0]) - stroke / 2, Y(v[1]) - stroke / 2, v[2] * s + stroke, v[3] * s + stroke, v[4] * s + stroke / 2,
          Math.max(1, Math.round(stroke)), fg, bg);
        break;
      case "R": rr(ctx, X(v[0]), Y(v[1]), v[2] * s, v[3] * s, v[4] * s, fg); break;
    }
  }
  ctx.restore();
  return true;
}

// ---------------------------------------------------------------------------- widgets
const BUTTON_LIKE = new Set(["button", "toggle", "momentary", "nav", "chip", "select"]);
const DEFAULT_ICON = { toggle: "power", nav: "chevron_right", select: "grid", momentary: "dot", status: "info" };

function dataState(w, wc) {
  const d = { bound: !!w.entity, waiting: false, offline: false, unavailable: false, stale: false };
  if (!d.bound) return d;
  const st = wc.state;
  if (!st || !st.known) {
    d.waiting = true;
    return d;
  }
  d.offline = st.online === false;
  d.unavailable = !w.attribute && R.unavailable(st);
  if (w.stale_after_s && st.updated && wc.now && wc.now - st.updated > w.stale_after_s * 1000) d.stale = true;
  return d;
}

function look(w, wc, ds, rule) {
  const l = { bg: P.surface, fg: P.text, dim: P.dim, outline: null, active: false };
  let accent = w.color || wc.accent;
  if (BUTTON_LIKE.has(w.type)) {
    let on = false;
    if (w.type === "chip") on = !!wc.selected;
    else if (ds.bound && !ds.waiting && !ds.unavailable && !ds.offline && w.type !== "select") on = R.widgetActive(w, wc.state);
    if (w.type === "momentary" && wc.pressed) on = true;
    if (rule && rule.color && on) accent = rule.color;
    if (on) {
      l.active = true;
      l.bg = accent;
      l.fg = R.readableOn(accent);
      l.dim = R.blend(l.bg, l.fg, 170);
    }
  }
  if (wc.pressed) l.bg = R.blend(l.bg, "#FFFFFF", 46);
  if (wc.vis === "disabled" || (ds.bound && (ds.unavailable || ds.offline) && BUTTON_LIKE.has(w.type))) {
    l.bg = R.blend(P.surface, P.bg, 110);
    l.fg = l.dim = P.faint;
  }
  l.outline = { pending: P.pending, confirmed: P.good, unconfirmed: P.warn, failed: P.error }[wc.feedback] || null;
  return l;
}

function badge(ctx, r, wc, l) {
  const cx = r.x + r.w - 12, cy = r.y + 12;
  const soft = R.blend(l.bg, l.fg, 60);
  switch (wc.feedback) {
    case "pending": arc(ctx, cx, cy, 6, (wc.spinner || 0) * 45, (wc.spinner || 0) * 45 + 250, 2.5, P.pending); break;
    case "sent": disc(ctx, cx, cy, 8, soft); drawIcon(ctx, "arrow_up", cx, cy, 12, l.fg, soft); break;
    case "acked": disc(ctx, cx, cy, 8, soft); drawIcon(ctx, "check", cx, cy, 12, l.fg, soft); break;
    case "confirmed": disc(ctx, cx, cy, 8, P.good); drawIcon(ctx, "check", cx, cy, 12, "#0A0C10", P.good); break;
    case "unconfirmed": disc(ctx, cx, cy, 8, P.warn); text(ctx, "?", cx, cy + 1, "S", "#0A0C10", "MC"); break;
    case "failed": disc(ctx, cx, cy, 8, P.error); text(ctx, "!", cx, cy + 1, "S", "#FFFFFF", "MC"); break;
  }
}

function labelOf(w, wc, rule) {
  return R.expandTemplate(rule?.label || w.label || "", w, wc.state);
}
function iconOf(w, rule) {
  return rule?.icon || w.icon || DEFAULT_ICON[w.type] || "";
}
const labelFont = (r) => ["XS", "S", "M", "L"][R.sizeClass(r)];

function paintButton(ctx, w, r, wc, l, ds, rule) {
  const label = labelOf(w, wc, rule);
  const icon = iconOf(w, rule);
  let sub = "";
  if (w.type === "select") {
    const st = wc.state;
    if (st?.known) {
      let cur = w.attribute ? st.attributes?.[w.attribute] : st.state;
      const o = (w.options || []).find((x) => String(typeof x === "string" ? x : x.value).toLowerCase() === String(cur).toLowerCase());
      if (o) cur = typeof o === "string" ? o : o.label;
      sub = cur ?? "";
    }
  } else if (w.sublabel) sub = R.expandTemplate(w.sublabel, w, wc.state);
  if (wc.feedback === "failed" && wc.message) sub = wc.message;
  else if (wc.feedback === "unconfirmed") sub = "no state change";
  else if (ds.bound && ds.offline) sub = "offline";
  else if (ds.bound && ds.unavailable) sub = "unavailable";
  else if (wc.vis === "disabled") sub = "not supported";
  else if (wc.hold >= 0) sub = "keep holding…";
  const horizontal = r.w >= r.h * 2 && r.h < 90;
  const isz = R.iconSize(r);
  const lf = labelFont(r);
  const iconCol = !l.active && !w.entity && w.color && wc.vis !== "disabled" ? w.color : l.fg;
  if (horizontal) {
    const cy = r.y + r.h / 2;
    if (icon) drawIcon(ctx, icon, r.x + 12 + isz / 2, cy, isz, iconCol, l.bg);
    const tx = icon ? r.x + 12 + isz + 10 : r.x + 12;
    const corner = ["toggle", "nav", "select", "chip"].includes(w.type) || w.guard === "hold" || (wc.feedback && wc.feedback !== "idle");
    const tw = r.x + r.w - (corner ? 30 : 12) - tx;
    const f = r.h >= 56 && r.w >= 200 && textWidth(ctx, label, "L") <= tw ? "L" : "M";
    if (!sub && textWidth(ctx, label, f) > tw && r.h >= 2 * FONT_H.M + 8) wrap(ctx, label, { x: tx, y: r.y + 4, w: tw, h: r.h - 8 }, "M", l.fg, 2, 0, 1);
    else if (!sub) textFit(ctx, label, tx, cy, tw, f, l.fg, "ML");
    else {
      textFit(ctx, label, tx, cy - 2, tw, f, l.fg, "BL");
      textFit(ctx, sub, tx, cy + 3, tw, "S", wc.feedback === "failed" ? P.error : l.dim, "TL");
    }
  } else if (R.sizeClass(r) === 3) {
    const cy = r.y + r.h / 2 - 14;
    if (icon) drawIcon(ctx, icon, r.x + r.w / 2, cy, 56, iconCol, l.bg);
    textFit(ctx, label, r.x + r.w / 2, cy + 40, r.w - 24, "L", l.fg, "TC");
    if (sub) textFit(ctx, sub, r.x + r.w / 2, cy + 66, r.w - 24, "M", l.dim, "TC");
  } else {
    if (icon) drawIcon(ctx, icon, r.x + 9 + isz / 2, r.y + 9 + isz / 2, isz, iconCol, l.bg);
    const t = { x: r.x + 9, y: r.y + 9 + isz + 2, w: r.w - 16, h: r.h - isz - 15 };
    const subH = sub ? FONT_H.XS + 1 : 0;
    const lr = { x: t.x, y: t.y, w: t.w, h: t.h - subH };
    wrap(ctx, label, lr, lf, l.fg, lr.h >= FONT_H[lf] * 2 ? 2 : 1, 0, 2);
    if (sub) textFit(ctx, sub, t.x, r.y + r.h - 7, t.w, "XS", wc.feedback === "failed" ? P.error : l.dim, "BL");
  }
  if (!wc.feedback || wc.feedback === "idle") {
    const cx = r.x + r.w - 14, cy = r.y + 12;
    if (w.type === "toggle") {
      if (l.active) {
        rr(ctx, cx - 11, cy - 6, 22, 12, 6, l.fg);
        disc(ctx, cx + 5, cy, 4, l.bg);
      } else {
        strokeRR(ctx, cx - 11, cy - 6, 22, 12, 6, 2, P.faint, l.bg);
        disc(ctx, cx - 5, cy, 3, P.faint);
      }
    } else if (w.type === "nav" || w.type === "select") {
      drawIcon(ctx, w.type === "nav" ? "chevron_right" : "arrow_down", cx + 2, cy, 12, l.dim, l.bg);
    } else if (w.type === "chip" && wc.selected) {
      disc(ctx, cx, cy, 8, l.fg);
      drawIcon(ctx, "check", cx, cy, 12, l.bg, l.fg);
    } else if (w.guard === "hold") {
      drawIcon(ctx, "lock", cx, cy, 12, l.dim, l.bg);
    }
  }
  if (wc.hold >= 0) {
    rr(ctx, r.x + 8, r.y + r.h - 5, r.w - 16, 3, 1, R.blend(l.bg, l.fg, 50));
    rr(ctx, r.x + 8, r.y + r.h - 5, (r.w - 16) * Math.min(1, wc.hold), 3, 1, l.fg);
  }
}

function paintSensor(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  const v = R.widgetNumber(w, st);
  const th = v !== null ? R.thresholdFor(w.thresholds, v) : null;
  const degraded = ds.waiting || ds.offline || ds.unavailable || ds.stale;
  const q = degraded ? P.faint : th?.color || rule?.color || wc.accent;
  rr(ctx, r.x, r.y + 8, 3, r.h - 16, 1, q);
  const unit = R.widgetUnit(w, st);
  const sc = R.sizeClass(r);
  textFit(ctx, labelOf(w, wc, rule), r.x + 10, r.y + 8, r.w - 18, sc >= 2 ? "M" : "S", P.dim, "TL");
  let val = ds.waiting ? "\u2026" : R.widgetValueText(w, st);
  if (rule?.text) val = rule.text;
  const numeric = /\d/.test(val);
  let vf = sc === 3 && /^[0-9.,:\-+% ]+$/.test(val) ? "XXL" : "XL";
  const maxW = r.w - 18;
  const uwInline = numeric && unit ? textWidth(ctx, unit, "S") + 3 : 0;
  const unitInline = uwInline && textWidth(ctx, val, vf) + uwInline <= maxW;
  const uw = unitInline ? uwInline : 0;
  if (textWidth(ctx, val, vf) + uw > maxW) vf = "L";
  if (textWidth(ctx, val, vf) + uw > maxW) vf = "M";
  const cy = r.y + r.h / 2 + (sc === 1 ? 3 : 2);
  const vw = textFit(ctx, val, r.x + 10, cy, maxW - uw, vf, degraded ? P.dim : P.text, "ML") || 0;
  if (unitInline) text(ctx, unit, r.x + 10 + vw + 3, cy + FONT_H[vf] / 2 - 3, "S", P.faint, "BL");
  const cornerUnitW = 0;
  const lblF = sc >= 2 ? "M" : "S";
  if (numeric && unit && !unitInline && textWidth(ctx, labelOf(w, wc, rule), lblF) + textWidth(ctx, unit, "XS") + 6 <= r.w - 18)
    text(ctx, unit, r.x + r.w - 8, r.y + 10, "XS", P.faint, "TR");
  let tag = null, tc = P.faint;
  if (ds.waiting) tag = "waiting";
  else if (ds.offline) (tag = "offline"), (tc = P.warn);
  else if (ds.unavailable) (tag = "unavailable"), (tc = P.warn);
  else if (ds.stale) (tag = "stale"), (tc = P.warn);
  if (tag) textFit(ctx, tag, r.x + 10, r.y + r.h - 6, r.w - 18 - cornerUnitW, "XS", tc, "BL");
  else if (th?.label) {
    disc(ctx, r.x + 13, r.y + r.h - 11, 3, q);
    textFit(ctx, th.label, r.x + 20, r.y + r.h - 6, r.w - 28 - cornerUnitW, "XS", q, "BL");
  } else if (w.sublabel) textFit(ctx, R.expandTemplate(w.sublabel, w, st), r.x + 10, r.y + r.h - 6, r.w - 18 - cornerUnitW, "XS", P.dim, "BL");
}

function paintTextStatus(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  let val = ds.waiting ? "…" : R.widgetValueText(w, st);
  if (rule?.text) val = rule.text;
  val = String(val).replace(/_/g, " ");
  let vc = rule?.color || P.text;
  if (ds.offline || ds.unavailable || ds.waiting) vc = P.dim;
  const icon = iconOf(w, rule);
  let lx = r.x + 9;
  if (icon) {
    drawIcon(ctx, icon, r.x + 17, r.y + 17, 16, P.dim, l.bg);
    lx += 22;
  }
  textFit(ctx, labelOf(w, wc, rule), lx, r.y + 17, r.x + r.w - 10 - lx, "S", P.dim, "ML");
  const y0 = r.y + 29;
  const subH = w.sublabel ? 14 : 0;
  const vr = { x: r.x + 9, y: y0, w: r.w - 18, h: r.y + r.h - 7 - subH - y0 };
  if (w.type === "status") {
    disc(ctx, r.x + 15, vr.y + vr.h / 2, 5, vc);
    wrap(ctx, val, { x: vr.x + 14, y: vr.y, w: vr.w - 14, h: vr.h }, r.w >= 140 ? "L" : "M", P.text, 1, 0, 1);
  } else {
    const f = R.sizeClass(r) >= 2 ? "L" : "M";
    wrap(ctx, val, vr, f, vc, vr.h >= FONT_H[f] * 2 ? 2 : 1, 0, 1);
  }
  const sub = ds.offline ? "offline" : w.sublabel ? R.expandTemplate(w.sublabel, w, st) : "";
  if (sub) textFit(ctx, sub, r.x + 9, r.y + r.h - 6, r.w - 18, "XS", ds.offline ? P.warn : P.dim, "BL");
}

function paintGauge(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  const v = R.widgetNumber(w, st);
  const frac = v !== null ? R.sliderFraction(w, v) : 0;
  const th = v !== null ? R.thresholdFor(w.thresholds, v) : null;
  let vc = th?.color || w.color || wc.accent;
  if (ds.offline || ds.unavailable || ds.waiting || ds.stale) vc = P.faint;
  const rad = Math.max(12, Math.min(r.w / 2 - 10, (r.h - 26) / 1.7));
  const tw = rad > 30 ? 6 : 4;
  const cx = r.x + r.w / 2, cy = r.y + 10 + rad;
  arc(ctx, cx, cy, rad, 150, 390, tw, P.outline);
  if (v !== null && frac > 0.005) arc(ctx, cx, cy, rad, 150, 150 + 240 * frac, tw, vc);
  let f = rad > 34 ? "XL" : rad > 22 ? "L" : "M";
  const unit = R.widgetUnit(w, st);
  const compact = rad <= 27; // small tiles: unit inline, no second line
  let val = ds.waiting ? "…" : v !== null ? R.formatNumber(v, w.decimals ?? -1) : R.DASH;
  if (compact && v !== null && unit.length <= 2) val += unit;
  if (textWidth(ctx, val, f) > rad * 1.7) f = "M";
  text(ctx, val, cx, cy, f, ds.offline ? P.dim : P.text, "MC");
  if (!compact && unit) text(ctx, unit, cx, cy + FONT_H[f] / 2 + 1, "XS", P.dim, "TC");
  textFit(ctx, ds.offline ? "offline" : labelOf(w, wc, rule), cx, r.y + r.h - 6, r.w - 12, "S", ds.offline ? P.warn : P.dim, "BC");
}

function paintProgress(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  const v = R.widgetNumber(w, st);
  const frac = v !== null ? R.sliderFraction(w, v) : 0;
  const th = v !== null ? R.thresholdFor(w.thresholds, v) : null;
  let vc = th?.color || w.color || wc.accent;
  if (ds.offline || ds.unavailable || ds.waiting) vc = P.faint;
  textFit(ctx, labelOf(w, wc, rule), r.x + 9, r.y + 9, r.w - 18, "S", P.dim, "TL");
  const unit = R.widgetUnit(w, st);
  const val = ds.waiting ? "…" : v !== null ? R.formatNumber(v, Math.max(0, w.decimals ?? 0)) + unit : R.DASH;
  textFit(ctx, val, r.x + 9, r.y + r.h / 2, r.w - 18, R.sizeClass(r) >= 2 ? "XL" : "L", ds.offline ? P.dim : P.text, "ML");
  rr(ctx, r.x + 9, r.y + r.h - 15, r.w - 18, 7, 3, P.outline);
  const fw = (r.w - 18) * frac;
  if (fw > 0) rr(ctx, r.x + 9, r.y + r.h - 15, Math.max(7, fw), 7, 3, vc);
}

function paintSlider(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  let v = wc.drag !== undefined ? wc.drag : R.widgetNumber(w, st);
  if (wc.drag === undefined && w.attribute === "brightness" && st?.state === "off") v = 0;
  if (v === null && !w.entity) v = w.min ?? 0;
  const frac = v !== null ? R.sliderFraction(w, v) : 0;
  let ac = w.color || wc.accent;
  if (ds.offline || ds.unavailable) ac = P.faint;
  let vt;
  if (v !== null) {
    if (w.unit === "%" && !((w.min ?? 0) === 0 && (w.max ?? 100) === 100)) vt = R.formatNumber(frac * 100, 0) + "%";
    else vt = R.formatNumber(v, w.decimals ?? -1) + (w.unit ? (w.unit === "%" ? "%" : " " + w.unit) : "");
  } else vt = ds.waiting ? "…" : R.DASH;
  const label = labelOf(w, wc, rule);
  if (r.h > r.w * 1.2) {
    const t = { x: r.x + r.w / 2 - 14, y: r.y + 30, w: 28, h: r.h - 58 };
    rr(ctx, t.x, t.y, t.w, t.h, 10, P.outline);
    const fh = t.h * frac;
    if (fh > 0) rr(ctx, t.x, t.y + t.h - fh, t.w, Math.max(10, fh), 10, ac);
    textFit(ctx, vt, r.x + r.w / 2, r.y + 9, r.w - 10, "M", P.text, "TC");
    textFit(ctx, label, r.x + r.w / 2, r.y + r.h - 7, r.w - 10, "S", P.dim, "BC");
  } else if (r.w < 150) {
    textFit(ctx, label, r.x + 10, r.y + 9, r.w - 18, "S", P.dim, "TL");
    textFit(ctx, vt, r.x + 10, r.y + 26, r.w - 18, r.h >= 80 ? "L" : "M", wc.drag !== undefined ? ac : P.text, "TL");
    const th = r.h >= 80 ? 22 : 16;
    const t = { x: r.x + 10, y: r.y + r.h - 10 - th, w: r.w - 20, h: th };
    rr(ctx, t.x, t.y, t.w, t.h, th / 2, P.outline);
    const fw = t.w * frac;
    if (fw > 0) rr(ctx, t.x, t.y, Math.max(th, fw), t.h, th / 2, ac);
    disc(ctx, t.x + (t.w - th) * frac + th / 2, t.y + th / 2, th / 2 - 3, P.text);
  } else {
    const icon = iconOf(w, rule);
    let lx = r.x + 10;
    if (icon) {
      drawIcon(ctx, icon, r.x + 19, r.y + 19, 18, P.dim, l.bg);
      lx += 24;
    }
    const vw = textWidth(ctx, vt, "M");
    textFit(ctx, label, lx, r.y + 19, r.x + r.w - 16 - vw - lx, "S", P.dim, "ML");
    text(ctx, vt, r.x + r.w - 10, r.y + 19, "M", wc.drag !== undefined ? ac : P.text, "MR");
    const th = r.h >= 80 ? 26 : 18;
    const t = { x: r.x + 10, y: r.y + r.h - 10 - th, w: r.w - 20, h: th };
    rr(ctx, t.x, t.y, t.w, t.h, th / 2, P.outline);
    const fw = t.w * frac;
    if (fw > 0) rr(ctx, t.x, t.y, Math.max(th, fw), t.h, th / 2, ac);
    disc(ctx, t.x + (t.w - th) * frac + th / 2, t.y + th / 2, th / 2 - 3, P.text);
  }
  if (ds.offline) text(ctx, "offline", r.x + r.w - 8, r.y + r.h - 6, "XS", P.warn, "BR");
}

function paintGraph(ctx, w, r, wc, l, ds, rule) {
  const st = wc.state;
  textFit(ctx, labelOf(w, wc, rule), r.x + 9, r.y + 8, r.w - 70, "S", P.dim, "TL");
  const cur = R.widgetNumber(w, st);
  const unit = R.widgetUnit(w, st);
  text(ctx, cur !== null ? R.formatNumber(cur, w.decimals ?? -1) + (unit ? " " + unit : "") : R.DASH, r.x + r.w - 9, r.y + 7, "M",
    ds.offline ? P.dim : P.text, "TR");
  const plot = { x: r.x + 9, y: r.y + 28, w: r.w - 18, h: r.h - 36 };
  const s = (wc.history || []).filter((x) => x !== null);
  if (!s.length) {
    text(ctx, ds.offline ? "offline" : "collecting history…", plot.x + plot.w / 2, plot.y + plot.h / 2, "XS", P.faint, "MC");
    return;
  }
  let mn = Math.min(...s), mx = Math.max(...s);
  if (mx - mn < 1e-3) (mx += 1), (mn -= 1);
  const pad = (mx - mn) * 0.1;
  mn -= pad;
  mx += pad;
  line(ctx, plot.x, plot.y + plot.h, plot.x + plot.w, plot.y + plot.h, 1, P.outline);
  const th = cur !== null ? R.thresholdFor(w.thresholds, cur) : null;
  const lc = ds.offline ? P.faint : th?.color || w.color || wc.accent;
  const fill = R.blend(l.bg, lc, 50);
  const n = wc.history.length;
  let prev = null;
  wc.history.forEach((v, i) => {
    if (v === null) return (prev = null);
    const x = plot.x + (plot.w * i) / Math.max(1, n - 1);
    const y = plot.y + plot.h - (plot.h * (v - mn)) / (mx - mn);
    line(ctx, x, y, x, plot.y + plot.h, 1, fill);
    if (prev) line(ctx, prev[0], prev[1], x, y, 2, lc);
    prev = [x, y];
  });
  text(ctx, R.formatNumber(mx - pad, w.decimals ?? -1), plot.x + 2, plot.y, "XS", P.faint, "TL");
  text(ctx, R.formatNumber(mn + pad, w.decimals ?? -1), plot.x + 2, plot.y + plot.h - 2, "XS", P.faint, "BL");
}

function paintClock(ctx, w, r) {
  const d = new Date();
  const t = d.toTimeString().slice(0, 5);
  text(ctx, t, r.x + r.w / 2, r.y + r.h / 2 - 6, r.h >= 80 && r.w >= 140 ? "XXL" : "XL", P.text, "MC");
  const date = d.toLocaleDateString("en-GB", { weekday: "short", day: "2-digit", month: "short" }).replace(",", "");
  textFit(ctx, date, r.x + r.w / 2, r.y + r.h - 8, r.w - 16, "S", P.dim, "BC");
}

function paintBattery(ctx, w, r, wc, l) {
  const st = wc.state;
  const pct = st?.known ? Number(st.state) : NaN;
  const chg = st?.attributes?.charging === true || st?.attributes?.charging === "true";
  const fc = Number.isNaN(pct) ? P.faint : pct <= 15 ? P.error : pct <= 30 ? P.warn : P.good;
  strokeRR(ctx, r.x + 10, r.y + 12, 34, 16, 3, 2, P.dim, l.bg);
  rr(ctx, r.x + 44, r.y + 17, 3, 6, 1, P.dim);
  if (pct > 0) rr(ctx, r.x + 13, r.y + 15, (28 * pct) / 100, 10, 1, fc);
  if (chg) drawIcon(ctx, "bolt", r.x + 58, r.y + 20, 14, P.pending, l.bg);
  text(ctx, Number.isNaN(pct) ? R.DASH : pct + "%", r.x + 10, r.y + r.h / 2 + 6, R.sizeClass(r) >= 2 ? "XL" : "L", P.text, "ML");
  textFit(ctx, chg ? "charging" : st?.attributes?.runtime ? "~" + st.attributes.runtime : w.label, r.x + 10, r.y + r.h - 6, r.w - 18, "XS", P.dim, "BL");
}

function paintStepper(ctx, w, r, wc, l, ds, rule) {
  const v = wc.drag !== undefined ? wc.drag : R.widgetNumber(w, wc.state);
  textFit(ctx, labelOf(w, wc, rule), r.x + r.w / 2, r.y + 8, r.w - 16, "S", P.dim, "TC");
  const unit = R.widgetUnit(w, wc.state);
  textFit(ctx, v !== null ? R.formatNumber(v, w.decimals ?? -1) + unit : R.DASH, r.x + r.w / 2, r.y + r.h / 2 + 4, r.w - 60,
    R.sizeClass(r) >= 2 ? "XL" : "L", P.text, "MC");
  const bs = r.h >= 80 ? 15 : 12;
  const bc = R.blend(l.bg, P.text, 40);
  disc(ctx, r.x + 8 + bs, r.y + r.h / 2 + 4, bs, bc);
  drawIcon(ctx, "minus", r.x + 8 + bs, r.y + r.h / 2 + 4, bs, P.text, bc);
  disc(ctx, r.x + r.w - 8 - bs, r.y + r.h / 2 + 4, bs, bc);
  drawIcon(ctx, "plus", r.x + r.w - 8 - bs, r.y + r.h / 2 + 4, bs, P.text, bc);
}

function paintSatKey(ctx, w, r, wc) {
  const k = wc.sat || { online: false };
  let bg = k.color || P.surface;
  if (!k.online) bg = R.blend(P.surface, P.bg, 110);
  if (wc.pressed) bg = R.blend(bg, "#FFFFFF", 60);
  rr(ctx, r.x, r.y, r.w, r.h, R.cornerRadius(r), bg);
  const inner = { x: r.x + 6, y: r.y + 6, w: r.w - 12, h: r.h - 12 };
  wrap(ctx, k.online ? k.text : w.label || R.DASH, inner, inner.h >= 60 ? "M" : "S", k.online ? k.textColor || P.text : P.faint, 3, 1, 1);
  if (!k.online) text(ctx, "offline", r.x + r.w / 2, r.y + r.h - 4, "XS", P.faint, "BC");
}

export function drawWidget(ctx, w, r, wc) {
  ctx.fillStyle = P.bg;
  ctx.fillRect(r.x, r.y, r.w, r.h);
  if (wc.vis === "hidden" || w.type === "spacer") return;
  const ds = dataState(w, wc);
  const num = R.widgetNumber(w, wc.state);
  const rule = wc.state?.known ? R.matchRule(w.states, wc.state.state, num) : null;
  if (w.type === "sat_key") return paintSatKey(ctx, w, r, wc);
  const l = look(w, wc, ds, rule);
  const rad = R.cornerRadius(r);
  if (l.outline) strokeRR(ctx, r.x, r.y, r.w, r.h, rad, 2, l.outline, l.bg);
  else rr(ctx, r.x, r.y, r.w, r.h, rad, l.bg);
  const painters = { sensor: paintSensor, text: paintTextStatus, status: paintTextStatus, gauge: paintGauge, progress: paintProgress,
    slider: paintSlider, graph: paintGraph, clock: paintClock, battery: paintBattery, stepper: paintStepper };
  (painters[w.type] || paintButton)(ctx, w, r, wc, l, ds, rule);
  if (!BUTTON_LIKE.has(w.type) || (wc.feedback && wc.feedback !== "idle")) badge(ctx, r, wc, l);
  if (wc.vis === "disabled" && !BUTTON_LIKE.has(w.type)) text(ctx, "not supported", r.x + r.w - 8, r.y + r.h - 6, "XS", P.faint, "BR");
}

export function drawStatusBar(ctx, s) {
  ctx.fillStyle = P.bg;
  ctx.fillRect(0, 0, R.SCREEN_W, R.STATUS_H);
  const cy = R.STATUS_H / 2;
  let x = 4;
  if (s.profile) {
    const pw = textWidth(ctx, s.profile, "XS") + 12;
    rr(ctx, x, 4, pw, R.STATUS_H - 8, 6, s.accent);
    text(ctx, s.profile, x + pw / 2, cy, "XS", R.readableOn(s.accent), "MC");
    x += pw + 6;
  }
  let rx = R.SCREEN_W - 4;
  if (s.time) {
    text(ctx, s.time, rx, cy, "S", P.text, "MR");
    rx -= textWidth(ctx, s.time, "S") + 7;
  }
  if (s.battery >= 0) {
    const bc = s.battery <= 15 ? P.error : P.dim;
    strokeRR(ctx, rx - 21, cy - 5, 18, 10, 2, 1, bc, P.bg);
    rr(ctx, rx - 3, cy - 2, 2, 4, 1, bc);
    rr(ctx, rx - 19, cy - 3, Math.max(1, (14 * s.battery) / 100), 6, 1, s.battery <= 15 ? P.error : s.battery <= 30 ? P.warn : P.good);
    if (s.charging) drawIcon(ctx, "bolt", rx - 12, cy, 10, P.text, P.bg);
    rx -= 24;
    const pct = s.battery + "%";
    text(ctx, pct, rx, cy, "XS", s.lowBattery ? P.error : P.dim, "MR");
    rx -= textWidth(ctx, pct, "XS") + 6;
  }
  drawIcon(ctx, s.wifi ? "wifi" : "wifi_off", rx - 7, cy + 1, 15, s.wifi ? P.text : P.error, P.bg);
  rx -= 19;
  for (const b of [...(s.backends || [])].reverse()) {
    const c = { ok: P.good, connecting: P.pending, error: P.error }[b.state] || P.faint;
    const w = textWidth(ctx, b.label, "XS");
    disc(ctx, rx - w - 6, cy, 3, c);
    text(ctx, b.label, rx, cy, "XS", b.state === "off" ? P.faint : P.dim, "MR");
    rx -= w + 14;
  }
  if (s.locked) {
    drawIcon(ctx, "lock", rx - 7, cy, 13, P.warn, P.bg);
    rx -= 18;
  }
  if (s.demo) {
    const w = textWidth(ctx, "DEMO", "XS") + 10;
    rr(ctx, rx - w, 4, w, R.STATUS_H - 8, 6, P.demo);
    text(ctx, "DEMO", rx - w / 2, cy, "XS", "#FFFFFF", "MC");
    rx -= w + 5;
  }
  const tw = rx - x - 4;
  if (tw > 20) textFit(ctx, s.page, x, cy - (s.pageCount > 1 ? 2 : 0), tw, "S", P.text, "ML");
  if (s.pageCount > 1 && s.pageCount * 6 < tw)
    for (let i = 0; i < s.pageCount; i++) disc(ctx, x + 2 + i * 6, R.STATUS_H - 3, i === s.pagePos ? 1.6 : 1.1, i === s.pagePos ? s.accent : P.faint);
}

export function drawToast(ctx, msg, color) {
  const w = Math.min(300, textWidth(ctx, msg, "S") + 28);
  const x = 160 - w / 2, y = 200;
  rr(ctx, x, y, w, 30, 15, P.raised);
  rr(ctx, x + 10, y + 12, 6, 6, 3, color || P.dim);
  textFit(ctx, msg, x + 22, y + 15, w - 30, "S", P.text, "ML");
}
