// Pure presentation/layout rules shared by the configurator preview and the
// simulator. Mirrors lib/pcd_core (Layout.cpp, Rules.cpp); parity is covered by
// test/web/*.test.mjs against golden values produced by the C++ tests.

export const SCREEN_W = 320;
export const SCREEN_H = 240;
export const STATUS_H = 22;
export const PAD = 5;
export const GAP = 6;

export const LAYOUTS = {
  "1x1": [1, 1], "2x2": [2, 2], "3x2": [3, 2], "2x3": [2, 3], "4+1": [2, 3], sensor: [4, 3],
  mixed: [4, 3], sliders: [4, 1], "4x3": [4, 3], "3x3": [3, 3], "4x2": [4, 2], "2x1": [2, 1],
};

export function pageGrid(page, cfg) {
  if (page.kind === "satellite" && cfg) {
    const c = (cfg.backends?.companion || []).find((x) => x.id === page.connection);
    const s = c?.satellite || {};
    return [s.columns || 3, s.rows || 2];
  }
  if (page.kind === "settings") return [4, 3];
  let [c, r] = LAYOUTS[page.layout] || [3, 2];
  if (page.columns) c = page.columns;
  if (page.rows) r = page.rows;
  return [c, r];
}

// Integer distribution identical to layout::cellRect (C++ truncating division).
export function cellRect(cols, rows, x, y, w = 1, h = 1) {
  const cx = 0, cy = STATUS_H, cw = SCREEN_W, ch = SCREEN_H - STATUS_H;
  const ix = cx + PAD, iy = cy + PAD, iw = cw - 2 * PAD, ih = ch - 2 * PAD;
  const edge = (start, total, n, i) => start + Math.trunc((i * (total + GAP)) / n);
  const x0 = edge(ix, iw, cols, x), x1 = edge(ix, iw, cols, x + w) - GAP;
  const y0 = edge(iy, ih, rows, y), y1 = edge(iy, ih, rows, y + h) - GAP;
  return { x: x0, y: y0, w: x1 - x0, h: y1 - y0 };
}

export function widgetRect(page, w, cfg) {
  const [c, r] = pageGrid(page, cfg);
  return cellRect(c, r, w.x || 0, w.y || 0, w.w || 1, w.h || 1);
}

export function hitTest(page, widgets, px, py, cfg) {
  for (let i = 0; i < widgets.length; i++) {
    const r = widgetRect(page, widgets[i], cfg);
    if (px >= r.x && py >= r.y && px < r.x + r.w && py < r.y + r.h) return i;
  }
  return -1;
}

export function sizeClass(r) {
  const m = Math.min(r.w, r.h);
  if (m < 50) return 0; // tiny
  if (m < 70) return 1; // small
  if (m < 110) return 2; // medium
  return 3; // large
}
export const iconSize = (r) => [18, 22, 28, 40][sizeClass(r)];
export function cornerRadius(r) {
  const m = Math.min(r.w, r.h);
  return m >= 80 ? 12 : m >= 50 ? 10 : 8;
}

// --------------------------------------------------------------------------- values
export function domainOf(id) {
  if (!id) return "";
  if (id.startsWith("mqtt:") || id.startsWith("obs:") || id.startsWith("local:")) return id.split(":")[0];
  const i = id.indexOf(".");
  return i < 0 ? "" : id.slice(0, i);
}

export function isActiveState(id, state) {
  const s = String(state ?? "").toLowerCase();
  const d = domainOf(id);
  if (d === "mqtt" || d === "obs" || d === "local") return ["on", "true", "1", "active", "connected"].includes(s);
  if (d === "cover" || d === "valve") return s === "open" || s === "opening";
  if (d === "media_player") return ["playing", "on", "buffering"].includes(s);
  if (d === "vacuum" || d === "lawn_mower") return ["cleaning", "returning", "mowing"].includes(s);
  if (d === "climate") return s !== "off" && s !== "" && s !== "unavailable" && s !== "unknown";
  if (d === "lock") return s === "unlocked";
  if (d === "alarm_control_panel") return s.startsWith("armed");
  if (d === "person" || d === "device_tracker") return s === "home";
  return ["on", "true", "home", "open", "playing", "active"].includes(s);
}

export function unavailable(st) {
  return !st || !st.known || st.state === "unavailable" || st.state === "unknown" || st.state === "";
}

export function formatNumber(v, decimals = -1) {
  if (v === null || v === undefined || Number.isNaN(v)) return "-";
  let d = decimals;
  if (d < 0) {
    const a = Math.abs(v);
    d = a >= 100 ? 0 : a >= 1 ? 1 : 2;
    if (Math.abs(v - Math.round(v)) < 0.0001) d = 0;
  }
  d = Math.min(d, 4);
  let s = v.toFixed(d);
  if (/^-0(\.0+)?$/.test(s)) s = s.slice(1);
  return s;
}

export function widgetNumber(w, st) {
  if (!st || !st.known) return null;
  const raw = w.attribute ? st.attributes?.[w.attribute] : st.state;
  if (raw === null || raw === undefined || raw === "") return null;
  const n = Number(raw);
  return Number.isFinite(n) ? n : null;
}

export function widgetUnit(w, st) {
  if (w.unit !== undefined && w.unit !== "") return w.unit;
  if (w.attribute) return "";
  return st?.attributes?.unit_of_measurement || "";
}

export const DASH = "—";

export function widgetValueText(w, st) {
  if (!st || !st.known) return DASH;
  if (!w.attribute && unavailable(st)) return DASH;
  const n = widgetNumber(w, st);
  if (n !== null) return formatNumber(n, w.decimals ?? -1);
  if (w.attribute) {
    const v = st.attributes?.[w.attribute];
    return v === undefined || v === null ? DASH : String(v);
  }
  return String(st.state);
}

export function widgetActive(w, st) {
  if (!st || !st.known || unavailable(st)) return false;
  if (w.value && w.type !== "chip") {
    const v = w.attribute ? st.attributes?.[w.attribute] : st.state;
    return String(v ?? "").toLowerCase() === String(w.value).toLowerCase();
  }
  return isActiveState(w.entity, st.state);
}

export function thresholdFor(list, v) {
  if (!list || !list.length) return null;
  for (const t of list) if (t.max === undefined || t.max === null || v <= t.max) return t;
  return list[list.length - 1];
}

export function matchRule(rules, state, num) {
  for (const r of rules || []) {
    let ok = true;
    if (r.state && r.state !== "*") ok = r.state.split("|").some((a) => a.toLowerCase() === String(state).toLowerCase());
    if (ok && (r.above !== undefined || r.below !== undefined)) {
      if (num === null) ok = false;
      if (r.above !== undefined && !(num > r.above)) ok = false;
      if (r.below !== undefined && !(num < r.below)) ok = false;
    }
    if (ok) return r;
  }
  return null;
}

// states: map id -> {state, attributes, known, online, missing}
export function evaluateVisibility(w, states) {
  for (const v of w.visible_if || []) {
    let pass = true;
    if (v.exists) {
      const st = states[v.exists];
      pass = !(st && st.missing);
    } else if (v.feature) {
      const st = states[v.feature.entity];
      if (!st || !st.known) pass = !(st && st.missing);
      else pass = ((Number(st.attributes?.supported_features) || 0) & v.feature.bit) === v.feature.bit;
    } else if (v.attr_contains) {
      const st = states[v.attr_contains.entity];
      if (!st || !st.known) pass = !(st && st.missing);
      else {
        const a = st.attributes?.[v.attr_contains.attr];
        pass = Array.isArray(a)
          ? a.some((x) => String(x).toLowerCase() === String(v.attr_contains.value ?? "").toLowerCase())
          : !v.attr_contains.value && a !== undefined;
      }
    } else if (v.state_is) {
      const st = states[v.state_is.entity];
      pass = !!st && String(st.state).toLowerCase() === String(v.state_is.state).toLowerCase();
    } else if (v.state_not) {
      const st = states[v.state_not.entity];
      pass = !st || String(st.state).toLowerCase() !== String(v.state_not.state).toLowerCase();
    }
    if (!pass) return w.hide_when_unsupported === false ? "disabled" : "hidden";
  }
  return "visible";
}

export function expandTemplate(tpl, w, st) {
  if (!tpl || !tpl.includes("{")) return tpl || "";
  return tpl.replace(/\{([^}]+)\}/g, (m, key) => {
    if (key === "state") return st?.known ? String(st.state) : DASH;
    if (key === "value") return widgetValueText(w, st);
    if (key === "unit") return widgetUnit(w, st);
    if (key === "name") return st?.attributes?.friendly_name || w.label || "";
    if (key.startsWith("attr:")) {
      const v = st?.attributes?.[key.slice(5)];
      return v === undefined || v === null ? DASH : String(v);
    }
    return m;
  });
}

export function defaultActionFor(w) {
  const e = w.entity;
  if (!e || domainOf(e) === "mqtt" || domainOf(e) === "obs" || domainOf(e) === "local") return null;
  const d = domainOf(e);
  const ha = (service, data) => ({ type: "ha", service, target: { entity_id: e }, ...(data ? { data } : {}) });
  switch (w.type) {
    case "toggle":
    case "button":
      if (["light", "switch", "fan", "input_boolean", "automation", "siren", "humidifier", "cover", "media_player", "climate"].includes(d))
        return ha(`${d}.toggle`);
      if (d === "scene" || d === "script") return ha(`${d}.turn_on`);
      if (d === "button" || d === "input_button") return ha(`${d}.press`);
      if (d === "vacuum") return ha("vacuum.start");
      return null;
    case "slider":
      if (d === "light") return ha("light.turn_on", { brightness: "${value}" });
      if (d === "fan") return ha("fan.set_percentage", { percentage: "${value}" });
      if (d === "number" || d === "input_number") return ha(`${d}.set_value`, { value: "${value}" });
      if (d === "media_player") return ha("media_player.volume_set", { volume_level: "${value}" });
      if (d === "cover") return ha("cover.set_cover_position", { position: "${value}" });
      return null;
    case "stepper":
      if (d === "number" || d === "input_number") return ha(`${d}.set_value`, { value: "${value}" });
      if (d === "climate") return ha("climate.set_temperature", { temperature: "${value}" });
      return null;
    case "select":
      if (d === "select" || d === "input_select") return ha(`${d}.select_option`, { option: "${option}" });
      if (d === "fan" && w.attribute === "preset_mode") return ha("fan.set_preset_mode", { preset_mode: "${option}" });
      if (d === "vacuum" && w.attribute === "fan_speed") return ha("vacuum.set_fan_speed", { fan_speed: "${option}" });
      return null;
    default:
      return null;
  }
}

export function expandPlaceholders(action, ctx) {
  const walk = (v) => {
    if (Array.isArray(v)) return v.map(walk);
    if (v && typeof v === "object") {
      const o = {};
      for (const [k, x] of Object.entries(v)) o[k] = walk(x);
      return o;
    }
    if (typeof v !== "string" || !v.includes("${")) return v;
    if (v === "${value}") {
      if (ctx.value === undefined) throw new Error("no value for ${value}");
      return Math.abs(ctx.value - Math.round(ctx.value)) < 1e-4 ? Math.round(ctx.value) : ctx.value;
    }
    const g = /^\$\{group:([^}]+)\}$/.exec(v);
    if (g) {
      let name = g[1];
      const seg = name.endsWith(".segments");
      if (seg) name = name.slice(0, -9);
      const arr = ctx.group ? ctx.group(name, seg) : [];
      if (!arr || !arr.length) throw new Error(`nothing selected in group '${name}'`);
      return arr;
    }
    return v.replace(/\$\{(value|option)\}/g, (m, k) =>
      k === "value" && ctx.value !== undefined ? formatNumber(ctx.value) : k === "option" ? ctx.option ?? "" : m);
  };
  return walk(action);
}

export function sliderValue(w, f) {
  const min = w.min ?? 0, max = w.max ?? 100, step = w.step ?? 1;
  f = Math.max(0, Math.min(1, f));
  let v = min + f * (max - min);
  if (step > 0) v = min + Math.round((v - min) / step) * step;
  return Math.max(min, Math.min(max, v));
}

export function sliderFraction(w, v) {
  const min = w.min ?? 0, max = w.max ?? 100;
  if (max <= min) return 0;
  return Math.max(0, Math.min(1, (v - min) / (max - min)));
}

export function readableOn(hex) {
  const [r, g, b] = hexToRgb(hex);
  return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255 > 0.55 ? "#0A0C10" : "#F2F4F8";
}

export function hexToRgb(hex) {
  let s = String(hex || "#000000").replace("#", "");
  if (s.length === 3) s = s.split("").map((c) => c + c).join("");
  const v = parseInt(s, 16) || 0;
  return [(v >> 16) & 255, (v >> 8) & 255, v & 255];
}

export function blend(a, b, t) {
  const x = hexToRgb(a), y = hexToRgb(b);
  const m = (i) => Math.round((x[i] * (255 - t) + y[i] * t) / 255);
  return "#" + [m(0), m(1), m(2)].map((v) => v.toString(16).padStart(2, "0")).join("");
}

// Every entity referenced by the configuration (for the simulator and state polling).
export function referencedEntities(cfg) {
  const ids = new Set();
  for (const p of cfg.profiles || [])
    for (const pg of p.pages || [])
      for (const w of pg.widgets || []) {
        if (w.entity) ids.add(w.entity);
        for (const v of w.visible_if || []) {
          const e = v.exists || v.feature?.entity || v.attr_contains?.entity || v.state_is?.entity || v.state_not?.entity;
          if (e) ids.add(e);
        }
      }
  return [...ids];
}
