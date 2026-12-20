// Browser simulator: demo backend + interactive emulation of the device UI.
// Uses the same configuration schema and render code as the configurator.
import { drawStatusBar, drawToast, drawWidget, drawIcon, P, text, textFit, wrap } from "./render.js";
import * as R from "./rules.js";
import { BUILTIN_SETTINGS } from "./schema.js";

// ------------------------------------------------------------------ demo backend
const HINTS = [
  ["pm2_5", "µg/m³", "pm25", 4, 38, 0], ["pm25", "µg/m³", "pm25", 4, 38, 0], ["pm10", "µg/m³", "pm10", 8, 55, 0],
  ["pm1", "µg/m³", "pm1", 2, 18, 0], ["co2", "ppm", "carbon_dioxide", 480, 1300, 0], ["voc", "ppb", "volatile_organic_compounds_parts", 60, 450, 0],
  ["temp", "°C", "temperature", 20.5, 23.5, 1], ["humid", "%", "humidity", 38, 55, 0], ["aqi", "", "aqi", 15, 90, 0],
  ["battery", "%", "battery", 60, 100, 0], ["filter", "%", "", 60, 90, 0], ["power", "W", "power", 40, 300, 0],
];

export class DemoBackend {
  constructor() {
    this.states = {};
    this.pending = [];
    this.listeners = new Set();
    this.start = Date.now();
    this.failures = true;
    this.satKeys = [];
  }
  onChange(fn) { this.listeners.add(fn); }
  emit() { for (const f of this.listeners) f(); }
  set(id, state, attrs) {
    const prev = this.states[id] || {};
    this.states[id] = { state: String(state), attributes: { ...(prev.attributes || {}), ...(attrs || {}) }, known: true, online: true,
      updated: Date.now(), rev: (prev.rev || 0) + 1 };
  }
  setEntities(ids) {
    this.states = {};
    for (const id of ids) this.synth(id);
    this.configureSatKeys(8);
    this.local({ brightness: 70, power_mode: "off", haptics: "on", sound: "off", demo: "on" });
    this.emit();
  }
  local(v) {
    this.set("local:battery", "82", { charging: false, runtime: "3 h 40 min" });
    this.set("local:wifi", "Demo Wi-Fi", { ip: "192.168.1.42", rssi: -55 });
    this.set("local:system", "v0.1.0", { backends: "HA ● MQ ○" });
    for (const [k, x] of Object.entries(v)) this.set("local:" + k, x);
  }
  synth(id) {
    const d = R.domainOf(id), n = id.toLowerCase();
    const a = { friendly_name: id.split(/[.:]/).pop().replace(/_/g, " ") };
    let s = "on";
    if (d === "light") Object.assign(a, { brightness: 180, supported_color_modes: ["color_temp", "hs"], color_mode: "color_temp",
      color_temp_kelvin: 3200, min_color_temp_kelvin: 2200, max_color_temp_kelvin: 6500 }), (s = Math.random() > 0.5 ? "on" : "off");
    else if (["switch", "input_boolean", "automation"].includes(d)) s = Math.random() > 0.5 ? "on" : "off";
    else if (d === "fan") Object.assign(a, { percentage: 40, preset_modes: ["Auto", "Sleep", "Manual"], preset_mode: "Auto", supported_features: 57 });
    else if (d === "vacuum") (s = "docked"), Object.assign(a, { battery_level: 100, fan_speed: "balanced",
      fan_speed_list: ["off", "quiet", "balanced", "turbo", "max"], supported_features: 8192 | 4 | 8 | 16 | 32 | 256 | 512 | 1024 | 4096 });
    else if (d === "select" || d === "input_select") {
      const o = /mop_mode|route/.test(n) ? ["standard", "deep", "deep_plus", "fast"] : /intensity|water/.test(n) ? ["off", "low", "medium", "high"] : ["Day", "Evening", "Movie", "Night"];
      a.options = o;
      s = o[0];
    } else if (d === "media_player") (s = "paused"), Object.assign(a, { media_title: "Demo Track", volume_level: 0.35 });
    else if (d === "climate") (s = "heat"), Object.assign(a, { temperature: 21, current_temperature: 20.5 });
    else if (d === "number" || d === "input_number") (s = "50"), Object.assign(a, { min: 0, max: 100, step: 1 });
    else if (["scene", "script", "button"].includes(d)) s = "2024-01-01T00:00:00+00:00";
    else if (d === "binary_sensor") s = /charging/.test(n) ? "on" : "off";
    else if (d === "obs") s = /scene/.test(n) ? "Intro" : "off";
    else if (d === "local") return;
    else if (d === "sensor" || d === "mqtt") {
      s = d === "mqtt" ? "off" : "42";
      if (/status/.test(n)) s = "charging";
      else if (/error/.test(n)) s = "none";
      else if (/progress/.test(n)) (s = "0"), (a.unit_of_measurement = "%");
      else
        for (const [k, u, dc, lo, hi, dec] of HINTS)
          if (n.includes(k)) {
            s = (lo + Math.random() * (hi - lo)).toFixed(dec);
            if (u) a.unit_of_measurement = u;
            if (dc) a.device_class = dc;
            break;
          }
    }
    this.set(id, s, a);
  }
  configureSatKeys(n) {
    const labels = ["CAM 1", "CAM 2", "CAM 3", "REC", "STREAM", "GFX", "LOWER 3RD", "BLACK", "LOGO", "MUTE", "NEXT", "PREV"];
    this.satKeys = Array.from({ length: n }, (_, i) => ({ text: labels[i % 12], color: i === 0 ? "#C81E1E" : i < 3 ? "#1F2A44" : "#202530", online: true }));
  }
  satPress(k) {
    const key = this.satKeys[k];
    if (!key) return;
    if (key.text.startsWith("CAM")) {
      for (const o of this.satKeys) if (o.text.startsWith("CAM")) o.color = "#1F2A44";
      key.color = "#C81E1E";
    } else {
      key.latched = !key.latched;
      key.color = key.latched ? (key.text === "REC" || key.text === "BLACK" ? "#C81E1E" : "#1E9E4A") : "#202530";
    }
    this.emit();
  }
  schedule(ms, id, state, attrs) {
    this.pending.push({ at: Date.now() + ms, id, state, attrs });
  }
  fault() {
    if (!this.failures) return null;
    const t = Math.floor((Date.now() - this.start) / 1000) % 240;
    if (t >= 150 && t < 162) return "backend";
    if (t >= 200 && t < 208) return "wifi";
    return null;
  }
  tick() {
    const now = Date.now();
    let changed = false;
    this.pending = this.pending.filter((p) => {
      if (p.at > now) return true;
      if (this.states[p.id]) this.set(p.id, p.state ?? this.states[p.id].state, p.attrs), (changed = true);
      return false;
    });
    if (!this.lastWalk || now - this.lastWalk > 5000) {
      this.lastWalk = now;
      for (const [id, st] of Object.entries(this.states)) {
        if (!id.startsWith("sensor.") && !id.startsWith("mqtt:")) continue;
        const h = HINTS.find((x) => id.toLowerCase().includes(x[0]));
        const v = Number(st.state);
        if (!h || !Number.isFinite(v)) continue;
        const span = h[4] - h[3];
        const nv = Math.min(h[4], Math.max(h[3], v + (Math.random() - 0.5) * span * 0.08));
        this.set(id, nv.toFixed(h[5]));
        this.history(id).push([now, nv]);
        changed = true;
      }
      const vac = Object.keys(this.states).find((k) => k.startsWith("vacuum."));
      if (vac && this.states[vac].state === "cleaning") {
        const t = (now - (this.vacStart || now)) / 1000;
        const prog = Math.min(100, Math.round((t * 100) / 120));
        for (const k of Object.keys(this.states)) if (k.includes("progress")) this.set(k, String(prog));
        this.set(vac, prog >= 100 ? "returning" : "cleaning", { battery_level: Math.max(20, 100 - Math.round(t / 4)) });
        if (prog >= 100) this.schedule(8000, vac, "docked");
      }
    }
    const online = !this.fault();
    for (const [id, st] of Object.entries(this.states)) if (!id.startsWith("local:") && st.online !== online) (st.online = online), (st.rev += 1), (changed = true);
    if (changed) this.emit();
  }
  history(id) {
    this._hist = this._hist || {};
    if (!this._hist[id]) {
      const now = Date.now(), v = Number(this.states[id]?.state) || 10;
      this._hist[id] = Array.from({ length: 60 }, (_, i) => [now - (60 - i) * 60000, v * (0.8 + 0.4 * Math.abs(Math.sin(i / 7)))]);
    }
    return this._hist[id];
  }
  series(id, periodS) {
    const buckets = periodS > 3600 ? 96 : 60, width = (periodS * 1000) / buckets, now = Date.now();
    const out = new Array(buckets).fill(null);
    const sums = new Array(buckets).fill(0), counts = new Array(buckets).fill(0);
    for (const [t, v] of this.history(id)) {
      const i = buckets - 1 - Math.floor((now - t) / width);
      if (i >= 0 && i < buckets) (sums[i] += v), counts[i]++;
    }
    for (let i = 0; i < buckets; i++) if (counts[i]) out[i] = sums[i] / counts[i];
    return out;
  }
  // Returns {kind, message} after a simulated latency. Nothing leaves the browser.
  async execute(action) {
    await new Promise((r) => setTimeout(r, 80 + Math.random() * 200));
    if (this.failures && Math.random() < 0.025) return { kind: "failed", message: "simulated backend error" };
    const t = action.type;
    if (t === "ha_event") return this.fault() ? { kind: "rejected", message: "Home Assistant offline (simulated)" } : { kind: "acked", message: "event fired (demo)" };
    if (t === "ha" || t === "ha_script" || t === "ha_scene") {
      if (this.fault()) return { kind: "rejected", message: "Home Assistant offline (simulated)" };
      return this.ha(action);
    }
    if (t === "osc" || t === "udp") return { kind: "sent", message: "sent (demo)" };
    if (t === "mqtt") {
      if (this.states["mqtt:" + action.topic]) this.schedule(150, "mqtt:" + action.topic, String(action.payload ?? ""));
      return { kind: "acked", message: "published (demo)" };
    }
    if (t === "obs") {
      if (action.request === "SetCurrentProgramScene" && this.states["obs:scene"]) this.schedule(200, "obs:scene", action.data?.sceneName);
      for (const [req, ent] of [["ToggleRecord", "obs:record"], ["ToggleStream", "obs:stream"]])
        if (action.request === req && this.states[ent]) this.schedule(300, ent, this.states[ent].state === "on" ? "off" : "on");
      return { kind: "acked", message: "OBS request ok (demo)" };
    }
    if (t === "sequence") {
      for (const s of action.steps || []) {
        if (s.type === "delay") await new Promise((r) => setTimeout(r, s.ms));
        else if (s.type !== "nav" && s.type !== "local") {
          const r = await this.execute(s);
          if (["failed", "rejected"].includes(r.kind) && action.stop_on_error !== false) return r;
        }
      }
      return { kind: "acked", message: `${(action.steps || []).length} steps done (demo)` };
    }
    return { kind: "acked", message: "ok (demo)" };
  }
  ha(a) {
    let service = a.service;
    let targets = [].concat(a.target?.entity_id || [], a.data?.entity_id || []);
    if (a.type === "ha_scene") (service = "scene.turn_on"), (targets = [a.scene]);
    if (a.type === "ha_script") {
      if (/vacuum|clean/.test(a.script)) {
        const vac = Object.keys(this.states).find((k) => k.startsWith("vacuum."));
        if (vac) (this.vacStart = Date.now()), this.schedule(600, vac, "cleaning");
      }
      return { kind: "acked", message: "script started (demo)" };
    }
    const [dom, svc] = service.split(".");
    const delay = 350 + Math.random() * 500;
    let any = false;
    for (const id of targets) {
      const st = this.states[id];
      if (!st) continue;
      any = true;
      const d = R.domainOf(id), data = a.data || {};
      const onOff = (on, off) => this.schedule(delay, id, svc === "toggle" ? (st.state === on ? off : on) : svc === "turn_on" ? on : svc === "turn_off" ? off : undefined);
      if (["light", "switch", "input_boolean", "automation", "fan"].includes(d)) {
        onOff("on", "off");
        if (svc === "turn_on" && data.brightness !== undefined) this.schedule(delay, id, "on", { brightness: Number(data.brightness) });
        if (svc === "turn_on" && data.color_temp_kelvin) this.schedule(delay, id, "on", { color_temp_kelvin: Number(data.color_temp_kelvin) });
        if (svc === "set_percentage") this.schedule(delay, id, "on", { percentage: Number(data.percentage) });
        if (svc === "set_preset_mode") this.schedule(delay, id, "on", { preset_mode: data.preset_mode });
      } else if (d === "vacuum") {
        if (["start", "clean_area", "send_command", "clean_spot"].includes(svc)) (this.vacStart = Date.now()), this.schedule(delay, id, "cleaning");
        else if (svc === "pause") this.schedule(delay, id, "paused");
        else if (svc === "stop") this.schedule(delay, id, "idle");
        else if (svc === "return_to_base") this.schedule(delay, id, "returning"), this.schedule(delay + 10000, id, "docked");
        else if (svc === "set_fan_speed") this.schedule(delay, id, undefined, { fan_speed: data.fan_speed });
      } else if (d === "select" || d === "input_select") this.schedule(delay, id, data.option);
      else if (d === "number" || d === "input_number") this.schedule(delay, id, String(data.value));
      else if (d === "media_player") {
        if (svc === "media_play_pause" || svc === "toggle") this.schedule(delay, id, st.state === "playing" ? "paused" : "playing");
        if (svc === "volume_set") this.schedule(delay, id, undefined, { volume_level: Number(data.volume_level) });
      } else if (d === "climate" && svc === "set_temperature") this.schedule(delay, id, undefined, { temperature: Number(data.temperature) });
      else if (d === "cover") onOff("open", "closed");
      else this.schedule(delay, id, new Date().toISOString());
    }
    void dom;
    return { kind: "acked", message: any ? "executed (demo)" : "accepted (demo, no simulated entity)" };
  }
}

// ------------------------------------------------------------------ device emulator
export class Simulator {
  constructor(canvas, { config, backend, scale = 2 }) {
    this.canvas = canvas;
    this.ctx = canvas.getContext("2d");
    this.backend = backend;
    this.fb = new Map();
    this.groups = new Map();
    this.overlay = null;
    this.toast = null;
    this.spinner = 0;
    this.locked = false;
    this.setScale(scale);
    this.setConfig(config);
    this.bindPointer();
    backend.onChange(() => this.draw());
    this.timer = setInterval(() => {
      backend.tick?.();
      this.tickFeedback();
      this.spinner = (this.spinner + 1) & 7;
      this.draw();
    }, 150);
  }
  destroy() {
    clearInterval(this.timer);
  }
  setScale(s) {
    const dpr = window.devicePixelRatio || 1;
    this.canvas.width = 320 * s * dpr;
    this.canvas.height = 240 * s * dpr;
    this.canvas.style.width = 320 * s + "px";
    this.canvas.style.height = 240 * s + "px";
    this.k = s * dpr;
  }
  setConfig(cfg) {
    this.cfg = cfg;
    this.profileIdx = Math.max(0, (cfg.profiles || []).findIndex((p) => p.id === cfg.active_profile));
    this.pageIdx = this.visible()[0] ?? 0;
    this.draw();
  }
  profile() { return this.cfg.profiles?.[this.profileIdx]; }
  visible() { return (this.profile()?.pages || []).map((p, i) => (p.hidden ? -1 : i)).filter((i) => i >= 0); }
  page() {
    if (this.sheet) return this.sheet;
    const p = this.profile()?.pages?.[this.pageIdx];
    if (!p) return null;
    if (p.kind === "settings") return BUILTIN_SETTINGS;
    if (p.kind === "satellite") {
      const [c, r] = R.pageGrid(p, this.cfg);
      return { ...p, widgets: Array.from({ length: c * r }, (_, i) => ({ id: "k" + i, type: "sat_key", x: i % c, y: Math.floor(i / c), key: i })) };
    }
    return p;
  }
  accent() { return this.profile()?.accent || this.cfg.display?.accent || P.accent; }
  key(w) { return `${this.profile()?.id}/${this.page()?.id}/${w.id}`; }
  go(dir) {
    const v = this.visible();
    const pos = v.indexOf(this.pageIdx);
    this.pageIdx = v[(pos + dir + v.length) % v.length];
    this.sheet = null;
    this.draw();
  }
  goTo(to) {
    if (to === "next") return this.go(1);
    if (to === "prev") return this.go(-1);
    if (to === "home") return (this.pageIdx = this.visible()[0]), this.draw();
    if (to === "settings") {
      const i = this.profile().pages.findIndex((p) => p.kind === "settings");
      this.pageIdx = i >= 0 ? i : this.pageIdx;
      return this.draw();
    }
    if (to.startsWith("page:")) {
      const i = this.profile().pages.findIndex((p) => p.id === to.slice(5));
      if (i >= 0) this.pageIdx = i;
    }
    if (to.startsWith("profile:")) {
      const i = this.cfg.profiles.findIndex((p) => p.id === to.slice(8));
      if (i >= 0) (this.profileIdx = i), (this.pageIdx = this.visible()[0]);
    }
    this.sheet = null;
    this.draw();
  }
  showToast(msg, color = P.dim, ms = 2000) {
    this.toast = { msg, color, until: Date.now() + ms };
    this.draw();
  }
  button(which, long = false) {
    if (this.locked) {
      if (which === "B" && long) (this.locked = false), this.showToast("Unlocked", P.good);
      else this.showToast("Locked · hold the middle button", P.warn);
      return;
    }
    if (this.overlay) return (this.overlay = null), this.draw();
    if (which === "A") long ? this.goTo("page:" + (this.cfg.navigation?.favourite?.page || "")) : this.go(-1);
    else if (which === "C") long ? ((this.locked = true), this.showToast("Locked", P.warn)) : this.go(1);
    else if (which === "B") long ? this.goTo("settings") : ((this.overlay = { type: "selector", profile: this.profileIdx }), this.draw());
  }
  // ---- feedback tracker (same states as the firmware's ActionTracker)
  begin(w) {
    const st = w.entity ? this.backend.states[w.entity] : null;
    this.fb.set(this.key(w), { fb: "pending", since: Date.now(), entity: w.entity, rev0: st?.rev || 0,
      expect: w.expect_state_change !== false && !!w.entity, timeout: w.confirm_timeout_ms || (R.domainOf(w.entity) === "vacuum" ? 15000 : 6000) });
  }
  result(w, kind, message) {
    const e = this.fb.get(this.key(w));
    if (!e) return;
    e.fb = kind === "sent" ? "sent" : kind === "acked" ? "acked" : "failed";
    e.message = message;
    e.since = Date.now();
    if (e.fb === "failed") this.showToast(message, P.error);
    this.draw();
  }
  tickFeedback() {
    const now = Date.now();
    for (const [k, e] of this.fb) {
      const age = now - e.since;
      const st = e.entity ? this.backend.states[e.entity] : null;
      if ((e.fb === "acked" || e.fb === "pending") && e.expect && st && st.rev !== e.rev0) (e.fb = "confirmed"), (e.since = now);
      else if (e.fb === "acked" && e.expect && age > e.timeout) (e.fb = "unconfirmed"), (e.since = now);
      else if (e.fb === "pending" && age > 6000) (e.fb = "failed"), (e.message = "no response"), (e.since = now);
      else if ((e.fb === "acked" && !e.expect && age > 1200) || (e.fb === "sent" && age > 900) || (e.fb === "confirmed" && age > 1200) ||
        (e.fb === "unconfirmed" && age > 3000) || (e.fb === "failed" && age > 3500)) this.fb.delete(k);
    }
  }
  async run(w, action, opts = {}) {
    let a;
    try {
      a = R.expandPlaceholders(action, { value: opts.value, option: opts.option,
        group: (g, seg) => {
          const sel = [...(this.groups.get(g) || [])];
          if (!seg) return sel;
          return (this.page().widgets || []).filter((x) => x.type === "chip" && x.group === g && sel.includes(x.value)).flatMap((x) => x.segments || []);
        } });
    } catch (e) {
      return this.showToast(e.message, P.warn);
    }
    if (a.type === "nav") return this.goTo(a.to);
    if (a.type === "local") return this.local(a, opts.value);
    if (!opts.release) this.begin(w);
    const r = await this.backend.execute(a);
    if (!opts.release) this.result(w, r.kind, r.message);
  }
  local(a, value) {
    const c = a.command;
    if (c === "lock") return (this.locked = true), this.showToast("Locked · hold the middle button", P.warn);
    if (c === "clear_group") return this.groups.delete(a.group), this.draw();
    const map = { toggle_haptics: "haptics", toggle_sound: "sound", toggle_demo: "demo", toggle_power_mode: "power_mode" };
    if (map[c]) {
      const id = "local:" + map[c];
      this.backend.set(id, this.backend.states[id]?.state === "on" ? "off" : "on");
    } else if (c === "set_brightness") this.backend.set("local:brightness", String(Math.round(value ?? 70)));
    else this.showToast(`device command: ${c}`, P.dim);
    this.draw();
  }
  activate(w, opts = {}) {
    if (w.guard === "hold" && !opts.bypass) return this.showToast(w.confirm_text || "Hold to activate", P.warn);
    if (w.guard === "confirm" && !opts.bypass) return (this.overlay = { type: "confirm", w, opts, since: Date.now() }), this.draw();
    if (w.type === "chip" && !w.action) {
      const s = this.groups.get(w.group) || new Set();
      s.has(w.value) ? s.delete(w.value) : s.add(w.value);
      this.groups.set(w.group, s);
      return this.draw();
    }
    if (w.type === "select" && opts.option === undefined) return this.openPicker(w);
    const action = w.action || R.defaultActionFor(w);
    if (!action) return this.showToast("No action configured", P.dim);
    this.run(w, action, opts);
  }
  openPicker(w) {
    const st = this.backend.states[w.entity];
    let items = (w.options || []).map((o) => (typeof o === "string" ? { label: o, value: o } : o));
    if (!items.length && st) {
      const list = !w.attribute ? st.attributes?.options : w.attribute === "preset_mode" ? st.attributes?.preset_modes : st.attributes?.[w.attribute + "_list"];
      items = (list || []).map((v) => ({ label: String(v).replace(/_/g, " "), value: v }));
    }
    if (!items.length) return this.showToast("No options available", P.dim);
    this.overlay = { type: "picker", w, items, since: Date.now(), current: w.attribute ? st?.attributes?.[w.attribute] : st?.state };
    this.draw();
  }
  // ---- pointer / gestures
  bindPointer() {
    const pos = (e) => {
      const r = this.canvas.getBoundingClientRect();
      return [((e.clientX - r.left) / r.width) * 320, ((e.clientY - r.top) / r.height) * 240];
    };
    this.canvas.addEventListener("pointerdown", (e) => {
      this.canvas.setPointerCapture(e.pointerId);
      const [x, y] = pos(e);
      this.g = { x0: x, y0: y, x, y, t0: Date.now(), moved: false, long: false };
      const page = this.page();
      if (!this.overlay && page) {
        const i = R.hitTest(page, page.widgets || [], x, y, this.cfg);
        this.g.idx = i;
        const w = page.widgets?.[i];
        if (w && R.evaluateVisibility(w, this.backend.states) === "hidden") this.g.idx = -1;
        if (w?.type === "slider") this.g.drag = true;
        this.g.timer = setTimeout(() => this.longPress(), this.cfg.navigation?.long_press_ms || 550);
        this.g.press = setTimeout(() => this.pressConfirmed(), this.cfg.navigation?.press_delay_ms ?? 70);
      }
    });
    this.canvas.addEventListener("pointermove", (e) => {
      if (!this.g) return;
      [this.g.x, this.g.y] = pos(e);
      if (Math.abs(this.g.x - this.g.x0) > 12 || Math.abs(this.g.y - this.g.y0) > 12) {
        if (!this.g.moved) this.cancelPress();
        this.g.moved = true;
        if (this.g.drag && this.g.idx >= 0) {
          const w = this.page().widgets[this.g.idx];
          this.g.dragValue = this.sliderAt(w, this.g.x, this.g.y);
          this.draw();
        }
      }
    });
    this.canvas.addEventListener("pointerup", () => this.release());
    this.canvas.addEventListener("pointercancel", () => this.cancelPress());
  }
  sliderAt(w, x, y) {
    const r = R.widgetRect(this.page(), w, this.cfg);
    if (r.h > r.w * 1.2) return R.sliderValue(w, (r.y + 30 + (r.h - 58) - y) / (r.h - 58));
    const th = r.w < 150 ? (r.h >= 80 ? 22 : 16) : r.h >= 80 ? 26 : 18;
    return R.sliderValue(w, (x - r.x - 10 - th / 2) / (r.w - 20 - th));
  }
  pressConfirmed() {
    const g = this.g;
    if (!g || g.moved || g.idx < 0) return;
    g.pressed = true;
    const w = this.page().widgets[g.idx];
    if (w.type === "sat_key") return this.backend.satPress?.(w.key);
    if (w.type === "momentary" && w.action && !w.guard) (g.momentary = true), this.run(w, w.action);
    this.draw();
  }
  longPress() {
    const g = this.g;
    if (!g || g.moved || g.idx < 0) return;
    g.long = true;
    const w = this.page().widgets[g.idx];
    if (w.guard === "hold") {
      g.holdStart = Date.now();
      g.holdTimer = setInterval(() => {
        g.hold = (Date.now() - g.t0) / 1500;
        if (g.hold >= 1) clearInterval(g.holdTimer), (g.hold = -1), (g.done = true), this.activate(w, { bypass: true });
        this.draw();
      }, 50);
    } else if (w.long_action) this.run(w, w.long_action);
  }
  cancelPress() {
    const g = this.g;
    if (!g) return;
    clearTimeout(g.timer);
    clearTimeout(g.press);
    clearInterval(g.holdTimer);
    if (g.momentary) {
      const w = this.page().widgets[g.idx];
      if (w.release_action) this.run(w, w.release_action, { release: true });
      g.momentary = false;
    }
    g.pressed = false;
    g.hold = undefined;
  }
  release() {
    const g = this.g;
    if (!g) return;
    this.g = null;
    clearTimeout(g.timer);
    clearTimeout(g.press);
    clearInterval(g.holdTimer);
    const dt = Date.now() - g.t0, dx = g.x - g.x0, dy = g.y - g.y0;
    if (this.locked) return this.showToast("Locked · hold the middle button", P.warn);
    if (this.overlay) return this.overlayTap(g.x, g.y);
    const page = this.page();
    const w = g.idx >= 0 ? page.widgets[g.idx] : null;
    if (g.momentary && w) {
      if (w.release_action) this.run(w, w.release_action, { release: true });
      return this.draw();
    }
    if (g.drag && g.moved && w) return this.activate(w, { value: g.dragValue });
    if (g.moved) {
      if (dt < 700 && Math.abs(dx) > 50 && Math.abs(dx) > 2 * Math.abs(dy) && this.cfg.navigation?.swipe !== false) {
        if (this.sheet) return (this.sheet = null), this.draw();
        return this.go(dx < 0 ? 1 : -1);
      }
      return this.draw();
    }
    if (g.long || g.done || !w) {
      if (g.long && w?.guard === "hold" && !g.done) this.showToast("Hold longer to activate", P.warn);
      return this.draw();
    }
    if (w.type === "sat_key") return this.draw();
    if (w.type === "slider") return this.activate(w, { value: this.sliderAt(w, g.x, g.y) });
    if (w.type === "stepper") {
      const r = R.widgetRect(page, w, this.cfg);
      const cur = R.widgetNumber(w, this.backend.states[w.entity]) ?? w.min ?? 0;
      if (g.x < r.x + r.w / 3) this.activate(w, { value: Math.max(w.min ?? 0, cur - (w.step ?? 1)) });
      else if (g.x > r.x + (2 * r.w) / 3) this.activate(w, { value: Math.min(w.max ?? 100, cur + (w.step ?? 1)) });
      return;
    }
    this.activate(w);
  }
  overlayTap(x, y) {
    const o = this.overlay;
    if (o.type === "selector") {
      const prof = this.cfg.profiles;
      if (y > 240 - 39) {
        const i = Math.floor(((x - 5) * prof.length) / 310);
        if (i >= 0 && i < prof.length) o.profile = i;
        return this.draw();
      }
      const pages = prof[o.profile].pages.map((p, i) => [p, i]).filter(([p]) => !p.hidden);
      for (let k = 0; k < Math.min(12, pages.length); k++) {
        const r = R.cellRect(4, 4, k % 4, Math.floor(k / 4));
        if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) {
          this.profileIdx = o.profile;
          this.pageIdx = pages[k][1];
          break;
        }
      }
      this.overlay = null;
      return this.draw();
    }
    if (o.type === "confirm") {
      if (Date.now() - o.since < 350) return;
      this.overlay = null;
      if (x > 166 && x < 278 && y > 158 && y < 198) this.activate(o.w, { ...o.opts, bypass: true });
      else this.showToast("Cancelled", P.dim, 1200);
      return this.draw();
    }
    if (o.type === "picker") {
      if (Date.now() - o.since < 250) return;
      this.overlay = null;
      for (let k = 0; k < Math.min(8, o.items.length); k++) {
        const r = R.cellRect(2, 4, k % 2, Math.floor(k / 2));
        if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) {
          const it = o.items[k];
          if (it.action) this.run(o.w, it.action);
          else this.activate(o.w, { option: it.value });
          break;
        }
      }
      return this.draw();
    }
  }
  // ---- drawing
  status() {
    const prof = this.profile(), page = this.page();
    const fault = this.backend.fault?.();
    const be = [];
    if (this.cfg.backends?.home_assistant?.enabled) be.push({ label: "HA", state: fault ? "error" : "ok" });
    if ((this.cfg.backends?.companion || []).some((c) => c.satellite?.enabled)) be.push({ label: "CP", state: fault ? "error" : "ok" });
    if (this.cfg.backends?.mqtt?.enabled) be.push({ label: "MQ", state: fault ? "error" : "ok" });
    const bat = Number(this.backend.states["local:battery"]?.state);
    return { profile: prof?.name || "", page: page?.title || "", accent: this.accent(), pagePos: this.visible().indexOf(this.pageIdx),
      pageCount: this.visible().length, wifi: fault !== "wifi", battery: Number.isFinite(bat) ? bat : -1, charging: false,
      time: new Date().toTimeString().slice(0, 5), backends: be, demo: true, locked: this.locked };
  }
  wc(w) {
    const st = w.entity ? this.backend.states[w.entity] : undefined;
    const fb = this.fb.get(this.key(w));
    const g = this.g;
    const idx = this.page().widgets.indexOf(w);
    return { state: st, accent: this.accent(), feedback: fb?.fb || "idle", message: fb?.message, spinner: this.spinner,
      vis: R.evaluateVisibility(w, this.backend.states), now: Date.now(),
      pressed: !!g && g.idx === idx && (g.pressed || g.momentary) && !g.moved,
      hold: g && g.idx === idx && g.hold >= 0 ? g.hold : -1,
      drag: g && g.idx === idx && g.drag && g.moved ? g.dragValue : undefined,
      selected: w.type === "chip" && this.groups.get(w.group)?.has(w.value),
      history: w.type === "graph" ? this.backend.series(w.entity, w.period === "24h" ? 86400 : 3600) : null,
      sat: w.type === "sat_key" ? { ...this.backend.satKeys[w.key], online: !this.backend.fault?.() } : null };
  }
  draw() {
    const ctx = this.ctx;
    ctx.setTransform(this.k, 0, 0, this.k, 0, 0);
    ctx.fillStyle = P.bg;
    ctx.fillRect(0, 0, 320, 240);
    drawStatusBar(ctx, this.status());
    const page = this.page();
    if (this.overlay) this.drawOverlay(ctx);
    else if (page) for (const w of page.widgets || []) drawWidget(ctx, w, R.widgetRect(page, w, this.cfg), this.wc(w));
    if (this.toast && this.toast.until > Date.now()) drawToast(ctx, this.toast.msg, this.toast.color);
  }
  drawOverlay(ctx) {
    const o = this.overlay;
    if (o.type === "selector") {
      const prof = this.cfg.profiles[o.profile];
      const pages = prof.pages.filter((p) => !p.hidden);
      pages.slice(0, 12).forEach((p, k) => {
        const r = R.cellRect(4, 4, k % 4, Math.floor(k / 4));
        const cur = o.profile === this.profileIdx && this.profile().pages[this.pageIdx] === p;
        const bg = cur ? prof.accent || P.accent : P.surface, fg = cur ? R.readableOn(bg) : P.text;
        ctx.fillStyle = bg;
        ctx.beginPath();
        ctx.roundRect(r.x, r.y, r.w, r.h, 8);
        ctx.fill();
        drawIcon(ctx, p.icon || (p.kind === "settings" ? "gear" : "grid"), r.x + r.w / 2, r.y + 15, 18, fg, bg);
        textFit(ctx, p.title, r.x + r.w / 2, r.y + r.h - 5, r.w - 6, "XS", fg, "BC");
      });
      this.cfg.profiles.forEach((p, i) => {
        const n = this.cfg.profiles.length, x = 5 + (i * 310) / n + 2, w = 310 / n - 4;
        const sel = i === o.profile, bg = sel ? p.accent || P.accent : P.surface;
        ctx.fillStyle = bg;
        ctx.beginPath();
        ctx.roundRect(x, 240 - 39, w, 29, 14);
        ctx.fill();
        textFit(ctx, p.name, x + w / 2, 240 - 25, w - 8, "S", sel ? R.readableOn(bg) : P.dim, "MC");
      });
    } else if (o.type === "confirm") {
      ctx.fillStyle = P.raised;
      ctx.beginPath();
      ctx.roundRect(30, 50, 260, 160, 14);
      ctx.fill();
      const c = o.w.color || P.warn;
      drawIcon(ctx, "warning", 56, 76, 24, c, P.raised);
      textFit(ctx, o.w.label, 78, 76, 200, "L", P.text, "ML");
      wrap(ctx, o.w.confirm_text || "Are you sure?", { x: 46, y: 98, w: 228, h: 44 }, "M", P.dim, 2, 0, 1);
      ctx.fillStyle = P.surface;
      ctx.beginPath();
      ctx.roundRect(42, 158, 112, 40, 10);
      ctx.fill();
      text(ctx, "Cancel", 98, 178, "M", P.text, "MC");
      ctx.fillStyle = c;
      ctx.beginPath();
      ctx.roundRect(166, 158, 112, 40, 10);
      ctx.fill();
      text(ctx, "Confirm", 222, 178, "M", R.readableOn(c), "MC");
    } else if (o.type === "picker") {
      o.items.slice(0, 8).forEach((it, k) => {
        const r = R.cellRect(2, 4, k % 2, Math.floor(k / 2));
        const cur = String(it.value).toLowerCase() === String(o.current ?? "").toLowerCase();
        ctx.fillStyle = cur ? this.accent() : P.surface;
        ctx.beginPath();
        ctx.roundRect(r.x, r.y, r.w, r.h, 8);
        ctx.fill();
        textFit(ctx, it.label, r.x + 12, r.y + r.h / 2, r.w - 24, "M", cur ? R.readableOn(this.accent()) : P.text, "ML");
      });
    }
  }
}
