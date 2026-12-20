// Configuration schema v1 helpers for the web configurator: metadata for the
// editor forms, defaults and validation. The firmware (lib/pcd_core/ConfigParser)
// is authoritative and re-validates on save; this mirror gives instant feedback.
import { LAYOUTS, pageGrid } from "./rules.js";

export const SCHEMA_VERSION = 1;

export const WIDGET_TYPES = {
  button: { label: "Action button", icon: "play" },
  toggle: { label: "Toggle", icon: "switch", needsEntity: true },
  momentary: { label: "Momentary (hold)", icon: "dot" },
  status: { label: "Status", icon: "info", needsEntity: true },
  sensor: { label: "Numeric sensor", icon: "gauge", needsEntity: true },
  text: { label: "Text sensor", icon: "info", needsEntity: true },
  gauge: { label: "Gauge", icon: "gauge", needsEntity: true },
  progress: { label: "Progress bar", icon: "minus", needsEntity: true },
  slider: { label: "Slider", icon: "sun" },
  graph: { label: "History graph", icon: "film", needsEntity: true },
  select: { label: "Selector / scenes", icon: "grid" },
  nav: { label: "Navigation", icon: "chevron_right" },
  clock: { label: "Clock", icon: "clock" },
  battery: { label: "Battery", icon: "battery" },
  stepper: { label: "Stepper (- / +)", icon: "plus" },
  chip: { label: "Selection chip (rooms)", icon: "check" },
  spacer: { label: "Empty space", icon: "dot" },
};

// Fields of each action type for the action editor. kind: text | number | json | select | conn
export const ACTION_TYPES = {
  ha: { label: "Home Assistant action", fields: [
    { key: "service", kind: "text", placeholder: "light.toggle", required: true },
    { key: "target", kind: "json", placeholder: '{"entity_id":"light.office"}' },
    { key: "data", kind: "json", placeholder: '{"brightness_pct":50}' }] },
  ha_script: { label: "Home Assistant script", fields: [
    { key: "script", kind: "entity", domain: "script", placeholder: "script.clean_kitchen", required: true },
    { key: "variables", kind: "json", placeholder: '{"rooms":"${group:rooms}"}' }] },
  ha_event: { label: "Home Assistant event", fields: [
    { key: "event", kind: "text", placeholder: "tag_scanned", required: true },
    { key: "data", kind: "json", placeholder: '{"tag_id":"04A2B3C4D5E680"}' }] },
  ha_scene: { label: "Home Assistant scene", fields: [
    { key: "scene", kind: "entity", domain: "scene", placeholder: "scene.movie", required: true }] },
  companion: { label: "Companion button", fields: [
    { key: "connection", kind: "conn", list: "companion", required: true },
    { key: "page", kind: "number", min: 1, def: 1 }, { key: "row", kind: "number", min: 0, def: 0 },
    { key: "column", kind: "number", min: 0, def: 0 },
    { key: "mode", kind: "select", options: ["press", "press_release", "latch"], def: "press" }] },
  http: { label: "HTTP request", fields: [
    { key: "method", kind: "select", options: ["GET", "POST", "PUT", "PATCH", "DELETE"], def: "POST" },
    { key: "target", kind: "conn", list: "http", optional: true },
    { key: "url", kind: "text", placeholder: "/path or http://host/path", required: true },
    { key: "headers", kind: "json", placeholder: '{"X-Key":"${secret:my_key}"}' },
    { key: "body", kind: "json", placeholder: '{"level":40}' }] },
  osc: { label: "OSC (UDP)", fields: [
    { key: "target", kind: "conn", list: "osc", required: true },
    { key: "address", kind: "text", placeholder: "/composition/layers/1/clips/1/connect", required: true },
    { key: "args", kind: "json", placeholder: "[1]" }] },
  mqtt: { label: "MQTT publish", fields: [
    { key: "topic", kind: "text", placeholder: "home/lamp/set", required: true },
    { key: "payload", kind: "text", placeholder: "ON" },
    { key: "qos", kind: "select", options: [0, 1], def: 0 }, { key: "retain", kind: "bool", def: false }] },
  tcp: { label: "TCP message", fields: [
    { key: "host", kind: "text", required: true }, { key: "port", kind: "number", min: 1, required: true },
    { key: "payload", kind: "text" }, { key: "encoding", kind: "select", options: ["text", "hex"], def: "text" }] },
  udp: { label: "UDP message", fields: [
    { key: "host", kind: "text", required: true }, { key: "port", kind: "number", min: 1, required: true },
    { key: "payload", kind: "text" }, { key: "encoding", kind: "select", options: ["text", "hex"], def: "text" }] },
  obs: { label: "OBS request", fields: [
    { key: "connection", kind: "conn", list: "obs", required: true },
    { key: "request", kind: "text", placeholder: "SetCurrentProgramScene", required: true },
    { key: "data", kind: "json", placeholder: '{"sceneName":"Intro"}' }] },
  gateway: { label: "Gateway command", fields: [
    { key: "target", kind: "conn", list: "gateway", required: true },
    { key: "command", kind: "text", placeholder: "blackout", required: true }] },
  nav: { label: "Navigate", fields: [{ key: "to", kind: "text", placeholder: "next | prev | home | settings | page:<id> | profile:<id>", required: true }] },
  local: { label: "Device command", fields: [
    { key: "command", kind: "select", required: true, options: ["lock", "unlock", "brightness_up", "brightness_down", "set_brightness",
      "screen_off", "toggle_power_mode", "set_power_mode", "toggle_haptics", "toggle_sound", "toggle_demo", "start_setup_ap", "reboot",
      "web_unlock", "clear_group", "identify"] },
    { key: "group", kind: "text", placeholder: "for clear_group" }, { key: "mode", kind: "text", placeholder: "home | event" },
    { key: "value", kind: "text", placeholder: "for set_brightness" }] },
  sequence: { label: "Sequence", fields: [{ key: "steps", kind: "json", placeholder: '[{"type":"osc",...},{"type":"delay","ms":500}]', required: true },
    { key: "stop_on_error", kind: "bool", def: true }] },
};

export const LOCAL_COMMANDS = ACTION_TYPES.local.fields[0].options;

export const ICON_NAMES = []; // filled by app.js from gen/icons.js

export function newWidget(type, x, y) {
  const w = { id: `${type}_${Math.random().toString(36).slice(2, 7)}`, type, x, y, w: 1, h: 1, label: WIDGET_TYPES[type]?.label || type };
  if (type === "button") w.icon = "play";
  if (type === "toggle") (w.icon = "bulb"), (w.entity = "light.example");
  if (type === "sensor") (w.icon = "thermometer"), (w.entity = "sensor.example_temperature"), (w.label = "Temperature");
  if (type === "slider") Object.assign(w, { entity: "light.example", attribute: "brightness", min: 0, max: 255, step: 5, unit: "%" });
  if (type === "nav") w.action = { type: "nav", to: "next" };
  if (type === "chip") Object.assign(w, { group: "rooms", value: "kitchen", label: "Kitchen", icon: "kitchen" });
  if (type === "clock") w.label = "";
  if (type === "battery") w.entity = "local:battery";
  if (["status", "text", "gauge", "progress", "graph", "stepper"].includes(type)) w.entity = "sensor.example";
  if (type === "select") w.entity = "input_select.example";
  if (type === "momentary") w.action = { type: "osc", target: "", address: "/flash", args: [1] };
  return w;
}

export function newPage(id) {
  return { id, title: "New page", icon: "grid", layout: "3x2", widgets: [] };
}

export function newProfile(id) {
  return { id, name: id.toUpperCase().slice(0, 12), accent: "#3D8BFF", pages: [newPage("page1"), { id: "settings", title: "Settings", icon: "gear", kind: "settings" }] };
}

export function uniqueId(base, existing) {
  let id = base.replace(/[^a-zA-Z0-9_.-]/g, "_").toLowerCase() || "item";
  if (!existing.includes(id)) return id;
  for (let i = 2; ; i++) if (!existing.includes(`${id}${i}`)) return `${id}${i}`;
}

const ENTITY_RE = /^[a-z0-9_]+\.[a-z0-9_]+$/;
const COLOR_RE = /^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6})$/;

export function validEntity(e) {
  if (!e) return true;
  if (e.startsWith("mqtt:")) return e.length > 5 && !/[+#]/.test(e);
  if (e.startsWith("obs:") || e.startsWith("local:")) return e.length > 4;
  return ENTITY_RE.test(e);
}

export function validateAction(a, cfg, path, out, depth = 0) {
  const err = (p, m) => out.push({ level: "error", path: p, message: m });
  if (!a || typeof a !== "object") return err(path, "action must be an object");
  const t = ACTION_TYPES[a.type] || (a.type === "delay" ? { fields: [] } : null);
  if (!t) return err(path + ".type", `unknown action type '${a.type}'`);
  for (const f of t.fields) if (f.required && (a[f.key] === undefined || a[f.key] === "")) err(`${path}.${f.key}`, "is required");
  const be = cfg.backends || {};
  const has = (list, id) => (be[list] || []).some((x) => x.id === id);
  if (a.type === "ha" && a.service && !/^[a-z0-9_]+\.[a-z0-9_]+$/.test(a.service)) err(path + ".service", "must look like 'domain.service'");
  if (a.type === "ha_event" && a.event && !/^[A-Za-z0-9_.-]{1,64}$/.test(a.event)) err(path + ".event", "must be an event type such as tag_scanned");
  if (a.type === "companion" && a.connection && !has("companion", a.connection)) err(path + ".connection", "unknown Companion connection");
  if (a.type === "osc" && a.target && !has("osc", a.target)) err(path + ".target", "unknown OSC target");
  if (a.type === "osc" && a.address && !a.address.startsWith("/")) err(path + ".address", "must start with '/'");
  if (a.type === "obs" && a.connection && !has("obs", a.connection)) err(path + ".connection", "unknown OBS connection");
  if (a.type === "gateway" && a.target && !has("gateway", a.target)) err(path + ".target", "unknown gateway");
  if (a.type === "http" && a.url && !/^https?:\/\//.test(a.url) && !a.target) err(path + ".url", "relative URL requires a target");
  if (a.type === "mqtt" && /[+#]/.test(a.topic || "")) err(path + ".topic", "wildcards are not allowed when publishing");
  if (a.type === "delay" && depth === 0) err(path, "'delay' is only allowed inside a sequence");
  if (a.type === "sequence") {
    if (depth >= 2) err(path, "sequences can be nested at most two levels deep");
    if (!Array.isArray(a.steps) || !a.steps.length) err(path + ".steps", "must be a non-empty array");
    else (a.steps || []).forEach((s, i) => validateAction(s, cfg, `${path}.steps[${i}]`, out, depth + 1));
  }
}

export function validateConfig(cfg) {
  const out = [];
  const err = (p, m) => out.push({ level: "error", path: p, message: m });
  const warn = (p, m) => out.push({ level: "warning", path: p, message: m });
  if (!cfg || typeof cfg !== "object") return [{ level: "error", path: "", message: "configuration must be an object" }];
  if ((cfg.schema || 0) > SCHEMA_VERSION) err("schema", "configuration was created by newer firmware");
  if (!Array.isArray(cfg.profiles) || !cfg.profiles.length) err("profiles", "at least one profile is required");
  if ((cfg.profiles || []).length > 8) err("profiles", "at most 8 profiles");
  const pids = new Set();
  (cfg.profiles || []).forEach((p, pi) => {
    const pp = `profiles[${pi}]`;
    if (!p.id || !/^[A-Za-z0-9_.-]+$/.test(p.id)) err(pp + ".id", "profile id is required");
    if (pids.has(p.id)) err(pp + ".id", `duplicate profile id '${p.id}'`);
    pids.add(p.id);
    if (p.accent && !COLOR_RE.test(p.accent)) err(pp + ".accent", "invalid colour");
    if (!p.pages?.length) err(pp + ".pages", "a profile needs at least one page");
    if ((p.pages || []).length > 16) err(pp + ".pages", "at most 16 pages per profile");
    if (p.pages?.length && p.pages.every((x) => x.hidden)) err(pp + ".pages", "at least one page must be visible");
    const gids = new Set();
    (p.pages || []).forEach((pg, gi) => {
      const gp = `${pp}.pages[${gi}]`;
      if (!pg.id) err(gp + ".id", "page id is required");
      if (gids.has(pg.id)) err(gp + ".id", `duplicate page id '${pg.id}'`);
      gids.add(pg.id);
      if (pg.layout && !LAYOUTS[pg.layout]) err(gp + ".layout", `unknown layout preset '${pg.layout}'`);
      if (pg.kind === "satellite" && !(cfg.backends?.companion || []).some((c) => c.id === pg.connection))
        err(gp + ".connection", "satellite page needs a valid Companion connection");
      if (pg.kind === "settings" || pg.kind === "satellite") return;
      const [cols, rows] = pageGrid(pg, cfg);
      const occ = new Set();
      const wids = new Set();
      if ((pg.widgets || []).length > 24) err(gp + ".widgets", "at most 24 widgets per page");
      (pg.widgets || []).forEach((w, wi) => {
        const wp = `${gp}.widgets[${wi}]`;
        if (!WIDGET_TYPES[w.type] && w.type !== "sat_key") err(wp + ".type", `unknown widget type '${w.type}'`);
        if (wids.has(w.id)) err(wp + ".id", `duplicate widget id '${w.id}'`);
        wids.add(w.id);
        const x = w.x || 0, y = w.y || 0, ww = w.w || 1, hh = w.h || 1;
        if (x + ww > cols || y + hh > rows) err(wp, `widget does not fit in the ${cols}x${rows} grid`);
        for (let yy = y; yy < y + hh; yy++)
          for (let xx = x; xx < x + ww; xx++) {
            const k = `${xx},${yy}`;
            if (occ.has(k)) err(wp, "widget overlaps another widget");
            occ.add(k);
          }
        if (w.color && !COLOR_RE.test(w.color)) err(wp + ".color", "invalid colour (use #RRGGBB)");
        if (!validEntity(w.entity)) err(wp + ".entity", `invalid entity id '${w.entity}'`);
        if (WIDGET_TYPES[w.type]?.needsEntity && !w.entity) err(wp + ".entity", `${w.type} needs an entity`);
        if ((w.type === "slider" || w.type === "stepper") && !w.entity && !w.action) err(wp, `${w.type} needs an entity or an action`);
        if (w.type === "chip" && (!w.group || !w.value)) err(wp, "chip needs a group and a value");
        if ((w.label || "").length > 48) warn(wp + ".label", "too long, will be truncated");
        let last = -Infinity;
        (w.thresholds || []).forEach((t, ti) => {
          const m = t.max ?? Infinity;
          if (m < last) err(`${wp}.thresholds[${ti}]`, "thresholds must be sorted by ascending 'max'");
          last = m;
          if (!COLOR_RE.test(t.color || "")) err(`${wp}.thresholds[${ti}].color`, "is required");
        });
        for (const k of ["action", "long_action", "release_action"]) if (w[k]) validateAction(w[k], cfg, `${wp}.${k}`, out);
        if (w.guard && !["none", "confirm", "hold"].includes(w.guard)) err(wp + ".guard", "must be none, confirm or hold");
      });
    });
  });
  if (cfg.active_profile && !pids.has(cfg.active_profile)) warn("active_profile", "unknown profile, the first one is used");
  validateSensors(cfg, out);
  return out;
}

// Mirrors parseSensors() in the firmware.
export function normalizeUid(raw) {
  const hex = String(raw || "").replace(/[:\- ]/g, "").toUpperCase();
  return /^[0-9A-F]+$/.test(hex) && [8, 14, 20].includes(hex.length) ? hex : "";
}

function validateSensors(cfg, out) {
  const err = (p, m) => out.push({ level: "error", path: p, message: m });
  const s = cfg.sensors;
  if (!s) return;
  const t = s.tof;
  if (t) {
    const min = t.min_cm ?? 0, max = t.max_cm ?? 120;
    if (min < 0 || max > 400 || max - min < 5) err("sensors.tof.max_cm", "need 0 <= min_cm < max_cm <= 400 with at least 5 cm between them");
    if (t.rate_hz !== undefined && (t.rate_hz < 5 || t.rate_hz > 50)) err("sensors.tof.rate_hz", "must be between 5 and 50");
    if (t.smoothing !== undefined && (t.smoothing < 0 || t.smoothing > 0.95)) err("sensors.tof.smoothing", "must be between 0 and 0.95");
    if ((t.outputs || []).length > 4) err("sensors.tof.outputs", "at most 4 outputs");
    (t.outputs || []).forEach((o, i) => {
      const p = `sensors.tof.outputs[${i}]`;
      if (!(cfg.backends?.osc || []).some((x) => x.id === o.osc)) err(p + ".osc", `unknown OSC target '${o.osc || ""}' (add it under backends.osc)`);
      if (!o.address?.startsWith("/")) err(p + ".address", "must start with /");
      if (o.presence_address && !o.presence_address.startsWith("/")) err(p + ".presence_address", "must start with /");
      if (o.when_absent && !["zero", "hold", "max"].includes(o.when_absent)) err(p + ".when_absent", "must be zero, hold or max");
    });
  }
  const n = s.nfc;
  if (n) {
    if (n.unknown_action) validateAction(n.unknown_action, cfg, "sensors.nfc.unknown_action", out);
    const seen = new Set();
    (n.tags || []).forEach((tag, i) => {
      const p = `sensors.nfc.tags[${i}]`, uid = normalizeUid(tag.uid);
      if (!uid) err(p + ".uid", "must be the tag's UID in hex, e.g. 04:A2:B3:C4:D5:E6:80");
      else if (seen.has(uid)) err(p + ".uid", "duplicate tag " + uid);
      seen.add(uid);
      if (tag.action) validateAction(tag.action, cfg, p + ".action", out);
    });
  }
}

// Built-in settings page (mirrors builtinSettingsPage() in the firmware).
export const BUILTIN_SETTINGS = {
  id: "settings", title: "Settings", kind: "settings", columns: 4, rows: 3,
  widgets: [
    { id: "mode", type: "toggle", x: 0, y: 0, label: "Event mode", icon: "bolt", entity: "local:power_mode", action: { type: "local", command: "toggle_power_mode" } },
    { id: "haptics", type: "toggle", x: 1, y: 0, label: "Haptics", icon: "vibrate", entity: "local:haptics", action: { type: "local", command: "toggle_haptics" } },
    { id: "sound", type: "toggle", x: 2, y: 0, label: "Sound", icon: "volume", entity: "local:sound", action: { type: "local", command: "toggle_sound" } },
    { id: "demo", type: "toggle", x: 3, y: 0, label: "Demo", icon: "flask", entity: "local:demo", action: { type: "local", command: "toggle_demo" } },
    { id: "brightness", type: "slider", x: 0, y: 1, w: 2, label: "Brightness", icon: "sun", entity: "local:brightness", min: 5, max: 100, step: 5, unit: "%",
      action: { type: "local", command: "set_brightness", value: "${value}" } },
    { id: "network", type: "text", x: 2, y: 1, label: "Network", icon: "wifi", entity: "local:wifi", sublabel: "{attr:ip}" },
    { id: "battery", type: "battery", x: 3, y: 1, label: "Battery", entity: "local:battery" },
    { id: "lock", type: "button", x: 0, y: 2, label: "Lock", icon: "lock", action: { type: "local", command: "lock" } },
    { id: "setup", type: "button", x: 1, y: 2, label: "Wi-Fi setup", icon: "wifi", guard: "hold", action: { type: "local", command: "start_setup_ap" } },
    { id: "system", type: "text", x: 2, y: 2, label: "System", icon: "info", entity: "local:system", sublabel: "{attr:backends}",
      long_action: { type: "local", command: "web_unlock" } },
    { id: "reboot", type: "button", x: 3, y: 2, label: "Reboot", icon: "refresh", guard: "hold", action: { type: "local", command: "reboot" } },
  ],
};
