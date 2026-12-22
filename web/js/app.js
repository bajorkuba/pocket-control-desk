// Pocket Control Deck configurator / simulator entry point.
// Device mode: served by the deck, talks to its REST API.
// Simulator mode: opened from disk or with ?sim, uses the JS demo backend and
// keeps the configuration in localStorage (download it as JSON when done).
import { Api, detectDevice } from "./api.js";
import { h, $, clear, field, modal, toast, download } from "./dom.js";
import { Editor, pickFile, btn, input } from "./editor.js";
import { DEFAULT_CONFIG } from "./gen/default-config.js";
import { registerUserIcon } from "./render.js";
import * as R from "./rules.js";
import { normalizeUid, validateConfig } from "./schema.js";
import { DemoBackend, Simulator } from "./sim.js";

const api = new Api();
const demo = new DemoBackend();
const LS_KEY = "pcd-sim-config";
const state = { mode: "simulator", ping: null, cfg: null, saved: "", issues: [], deviceStates: {}, tab: "pages", status: null };
let editor, simulator, pollTimer;

const TIMEZONES = [
  ["UTC", "UTC0"], ["Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"], ["Europe/Warsaw, Berlin, Paris", "CET-1CEST,M3.5.0,M10.5.0/3"],
  ["Europe/Helsinki, Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4"], ["America/New_York", "EST5EDT,M3.2.0,M11.1.0"],
  ["America/Chicago", "CST6CDT,M3.2.0,M11.1.0"], ["America/Denver", "MST7MDT,M3.2.0,M11.1.0"], ["America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"],
  ["Asia/Tokyo", "JST-9"], ["Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"],
];

// ------------------------------------------------------------------ app context for the editor
const ctx = {
  cfg: () => state.cfg,
  changed: () => updateHeader(),
  setIssues: (i) => (state.issues = i),
  demo: () => state.mode === "simulator" || state.cfg?.demo?.enabled,
  states: () => (state.mode === "device" && !state.cfg?.demo?.enabled ? state.deviceStates : demo.states),
  series: (id) => demo.series(id, 3600),
  async testAction(a) {
    if (state.mode === "device") return api.testAction(a);
    return demo.execute(a);
  },
  async entities(q, domain) {
    if (state.mode === "device") return api.entities(q, domain);
    return Object.entries(demo.states).filter(([id]) => !id.startsWith("local:") && (!domain || R.domainOf(id) === domain) && id.includes((q || "").toLowerCase()))
      .map(([id, s]) => ({ e: id, n: s.attributes?.friendly_name, s: s.state, u: s.attributes?.unit_of_measurement }));
  },
  async userIcons() {
    if (state.mode !== "device") return [...(JSON.parse(localStorage.getItem("pcd-sim-icons") || "[]"))];
    try { return await api.get("/api/icons"); } catch { return []; }
  },
  async uploadIcon(name, b64, file) {
    registerUserIcon(name, await createImageBitmap(file));
    if (state.mode === "device") return api.post("/api/icons?name=" + encodeURIComponent(name), b64, { raw: true });
    const l = new Set(JSON.parse(localStorage.getItem("pcd-sim-icons") || "[]"));
    l.add(name);
    localStorage.setItem("pcd-sim-icons", JSON.stringify([...l]));
  },
};

// ------------------------------------------------------------------ boot
async function boot() {
  const ping = await detectDevice(api);
  if (ping) {
    state.mode = "device";
    state.ping = ping;
    // Setup network: run the wizard until the deck has a password and is online.
    if (ping.setup && (ping.needs_password || !ping.wifi_ok)) return setupWizard();
    // Shown behind the browser's own login window, which does not say what to type.
    clear($("#app")).append(h("div", { class: "wizard card pad" }, h("h2", {}, "Sign in"),
      h("p", {}, "User name: ", h("strong", {}, "admin")),
      h("p", {}, "Password: the admin password you chose during setup (not the Wi-Fi password and not the password of the PocketDeck setup network).")));
    try {
      state.cfg = await api.config();
    } catch (e) {
      return fatal(e);
    }
  } else {
    state.cfg = JSON.parse(localStorage.getItem(LS_KEY) || "null") || structuredClone(DEFAULT_CONFIG);
  }
  state.saved = JSON.stringify(state.cfg);
  demo.setEntities([...R.referencedEntities(state.cfg), "local:battery"]);
  demo.failures = state.cfg.demo?.simulate_failures !== false;
  editor = new Editor(h("div"), ctx);
  render();
  setInterval(() => (demo.tick(), state.tab === "pages" && editor?.draw()), 1000);
  if (state.mode === "device") startPolling();
}

function fatal(e) {
  clear($("#app")).append(h("div", { class: "card pad" }, h("h2", {}, e.status === 401 ? "Not signed in" : "Cannot reach the device API"), h("p", {}, e.message),
    e.status === 403 ? h("p", {}, "Set an admin password via the device's setup access point first (Settings › Wi-Fi setup).") : null,
    e.status === 401 ? [
      h("p", {}, "Sign-in was cancelled or the password was wrong. User name: admin; password: the admin password from setup."),
      h("p", { class: "hint" }, "Forgot it? On the deck open the Settings page and hold Wi-Fi setup, join the PocketDeck network shown on the screen, open http://192.168.4.1 and set a new password under Security."),
      btn("Try again", () => location.reload(), "primary")] : null,
    e.status === 423 ? h("p", {}, "The web configurator is locked. Unlock it on the device: long-press the System tile on the Settings page.") : null));
}

function startPolling() {
  clearInterval(pollTimer);
  pollTimer = setInterval(async () => {
    try {
      const ids = R.referencedEntities(state.cfg).slice(0, 60);
      const st = await api.states(ids);
      for (const [id, s] of Object.entries(st || {})) state.deviceStates[id] = { ...s, rev: (state.deviceStates[id]?.rev || 0) + 1 };
      if (state.tab === "pages") editor.draw();
    } catch {
      /* device busy or rebooting */
    }
  }, 2500);
}

// ------------------------------------------------------------------ layout
const TABS = [
  ["pages", "Pages"], ["simulator", "Simulator"], ["device", "Device"], ["backends", "Backends"], ["sensors", "Sensors"], ["wifi", "Wi-Fi"],
  ["security", "Security"], ["backup", "Backup"], ["firmware", "Firmware"], ["logs", "Logs"],
];

function dirty() { return JSON.stringify(state.cfg) !== state.saved; }

function updateHeader() {
  const s = $("#save-state");
  if (s) s.textContent = dirty() ? "● unsaved changes" : "saved";
  if (s) s.className = dirty() ? "warn" : "muted";
}

function render() {
  const root = clear($("#app"));
  root.append(
    h("header", { class: "topbar" },
      h("div", { class: "brand" }, h("span", { class: "logo" }), "Pocket Control Deck"),
      h("span", { class: "pill " + (state.mode === "device" ? "ok" : "demo") }, state.mode === "device" ? `Device ${state.ping?.firmware || ""}` : "Simulator"),
      state.cfg?.demo?.enabled ? h("span", { class: "pill demo" }, "DEMO MODE") : null,
      h("span", { id: "save-state" }),
      h("div", { class: "spacer" }),
      h("button", { class: "btn", onclick: () => download("pocketdeck-config.json", JSON.stringify(state.cfg, null, 2)) }, "Download JSON"),
      h("button", { class: "btn primary", onclick: save }, state.mode === "device" ? "Save to device" : "Save")),
    h("nav", { class: "tabs" }, TABS.map(([id, label]) => h("button", { class: state.tab === id ? "active" : "", onclick: () => ((state.tab = id), render()) }, label))),
    h("main", { id: "panel" }));
  updateHeader();
  const panel = $("#panel");
  simulator?.destroy();
  simulator = null;
  switch (state.tab) {
    case "pages":
      editor.root = panel;
      editor.render();
      break;
    case "simulator": return simulatorPanel(panel);
    case "device": return devicePanel(panel);
    case "backends": return backendsPanel(panel);
    case "sensors": return sensorsPanel(panel);
    case "wifi": return wifiPanel(panel);
    case "security": return securityPanel(panel);
    case "backup": return backupPanel(panel);
    case "firmware": return firmwarePanel(panel);
    case "logs": return logsPanel(panel);
  }
}

async function save() {
  const issues = validateConfig(state.cfg);
  const errors = issues.filter((i) => i.level === "error");
  if (errors.length) return showIssues("Fix these errors before saving", errors);
  if (state.mode !== "device") {
    localStorage.setItem(LS_KEY, JSON.stringify(state.cfg));
    state.saved = JSON.stringify(state.cfg);
    updateHeader();
    return toast("Saved in this browser. Use Download JSON to keep a copy.", "ok");
  }
  try {
    const r = await api.saveConfig(state.cfg);
    state.saved = JSON.stringify(state.cfg);
    updateHeader();
    const warns = (r.issues || []).filter((i) => i.level !== "error");
    toast(`Saved to the device${warns.length ? ` (${warns.length} warning(s))` : ""}`, "ok");
  } catch (e) {
    if (e.data?.issues) showIssues("The device rejected the configuration", e.data.issues);
    else toast("Save failed: " + e.message, "error");
  }
}

function showIssues(title, issues) {
  modal(title, h("ul", { class: "issue-list" }, issues.map((i) => h("li", { class: i.level }, h("code", {}, i.path || "(root)"), " ", i.message))));
}

// ------------------------------------------------------------------ simulator
function simulatorPanel(panel) {
  const canvas = h("canvas", { class: "preview sim", tabindex: 0 });
  const hold = (which) => {
    let t, long = false;
    return h("button", { class: "hw", onpointerdown: () => ((long = false), (t = setTimeout(() => ((long = true), simulator.button(which, true)), 700))),
      onpointerup: () => (clearTimeout(t), long || simulator.button(which)), onpointerleave: () => clearTimeout(t) }, which);
  };
  panel.append(h("div", { class: "sim-wrap" },
    h("div", { class: "device-body" }, canvas, h("div", { class: "hw-row" }, hold("A"), hold("B"), hold("C"))),
    h("div", { class: "card sim-help" }, h("h4", {}, "Simulator"),
      h("p", {}, "Tap and hold tiles like on the device. Swipe left/right to change pages. ", h("b", {}, "A"), " / ", h("b", {}, "C"), " = previous / next page, ",
        h("b", {}, "B"), " = page selector, hold ", h("b", {}, "B"), " = settings, hold ", h("b", {}, "C"), " = lock."),
      h("p", { class: "hint" }, "Everything runs in your browser with simulated Home Assistant, Roborock, lights, air quality, Companion keys and scripted outages. Nothing is sent to real devices."),
      h("label", { class: "check" }, h("input", { type: "checkbox", checked: demo.failures, onchange: (e) => (demo.failures = e.target.checked) }), "Simulate connection failures"),
      h("div", { class: "row" }, btn("Restart demo data", () => demo.setEntities([...R.referencedEntities(state.cfg), "local:battery"]))))));
  simulator = new Simulator(canvas, { config: state.cfg, backend: demo, scale: window.innerWidth < 720 ? 1 : 2 });
}

// ------------------------------------------------------------------ generic form binding
function get(obj, path) { return path.split(".").reduce((o, k) => (o == null ? undefined : o[k]), obj); }
function set(obj, path, v) {
  const keys = path.split(".");
  let o = obj;
  for (const k of keys.slice(0, -1)) o = o[k] = o[k] || {};
  if (v === undefined || v === "") delete o[keys.at(-1)];
  else o[keys.at(-1)] = v;
  updateHeader();
}
function bind(obj, path, label, kind = "text", opts = {}) {
  const v = get(obj, path) ?? opts.def;
  let el;
  if (kind === "bool") return h("label", { class: "check" }, h("input", { type: "checkbox", checked: !!v, onchange: (e) => set(obj, path, e.target.checked) }), label, opts.hint ? h("small", { class: "hint" }, " " + opts.hint) : null);
  if (kind === "select") el = h("select", { onchange: (e) => set(obj, path, opts.number ? Number(e.target.value) : e.target.value) },
    opts.options.map((o) => (Array.isArray(o) ? h("option", { value: o[1], selected: String(v) === String(o[1]) }, o[0]) : h("option", { selected: String(v) === String(o) }, o))));
  else if (kind === "number") el = h("input", { type: "number", value: v ?? "", min: opts.min, max: opts.max, onchange: (e) => set(obj, path, e.target.value === "" ? undefined : Number(e.target.value)) });
  else if (kind === "color") el = h("input", { type: "color", value: v || "#3D8BFF", onchange: (e) => set(obj, path, e.target.value.toUpperCase()) });
  else el = h("input", { type: "text", value: v ?? "", placeholder: opts.placeholder || "", onchange: (e) => set(obj, path, e.target.value) });
  return field(label, el, opts.hint);
}
const card = (title, ...children) => h("div", { class: "card" }, h("h4", {}, title), ...children);
const deviceOnly = (panel) => (panel.append(h("div", { class: "card pad" }, h("p", {}, "This section manages the physical device and is available when the configurator is opened from the deck (http://pocketdeck.local)."))), true);

// ------------------------------------------------------------------ device settings
function devicePanel(panel) {
  const c = state.cfg;
  panel.append(h("div", { class: "grid2" },
    card("Device", bind(c, "device.name", "Device name"), bind(c, "device.hostname", "Hostname (mDNS)", "text", { hint: "http://<hostname>.local" }),
      bind(c, "device.timezone", "Time zone", "select", { options: TIMEZONES })),
    card("Display", bind(c, "display.brightness", "Brightness %", "number", { min: 5, max: 100, def: 70 }), bind(c, "display.dim_brightness", "Dimmed brightness %", "number", { min: 1, max: 100, def: 15 }),
      bind(c, "display.accent", "Default accent colour", "color"), bind(c, "display.show_page_dots", "Show page indicator", "bool", { def: true }),
      bind(c, "display.transitions", "Page transitions", "bool", { def: true })),
    card("Power", bind(c, "power.mode", "Start in mode", "select", { options: [["HOME (power saving)", "home"], ["EVENT (always on, fastest)", "event"]] }),
      h("h5", {}, "HOME mode"), bind(c, "power.home.dim_after_s", "Dim after (s)", "number"), bind(c, "power.home.off_after_s", "Screen off after (s, 0 = never)", "number"),
      bind(c, "power.home.sleep_after_min", "Deep sleep after (min, 0 = never)", "number", { hint: "Wakes by touch; reconnects to Wi-Fi (~3 s)" }),
      bind(c, "power.home.lift_to_wake", "Lift to wake (IMU)", "bool"), bind(c, "power.home.wifi_power_save", "Wi-Fi power save", "bool"),
      h("h5", {}, "EVENT mode"), bind(c, "power.event.dim_after_s", "Dim after (s)", "number"), bind(c, "power.event.off_after_s", "Screen off after (s, 0 = never)", "number"),
      bind(c, "power.low_battery_pct", "Low battery warning %", "number"), bind(c, "power.critical_battery_pct", "Critical (sleep) %", "number"),
      bind(c, "power.stay_awake_on_usb", "Stay awake on USB power", "bool"), bind(c, "power.battery_mah", "Battery capacity (mAh)", "number", { hint: "500 for the stock cell" })),
    card("Feedback", bind(c, "feedback.haptics", "Vibration", "bool", { def: true }), bind(c, "feedback.haptic_strength", "Vibration strength (0-255)", "number"),
      bind(c, "feedback.sound", "Sound", "bool"), bind(c, "feedback.volume", "Volume %", "number"), bind(c, "feedback.connection_alerts", "Alert when a backend disconnects", "bool", { def: true })),
    card("Navigation", bind(c, "navigation.swipe", "Swipe between pages", "bool", { def: true }), bind(c, "navigation.remember_last_page", "Remember last page", "bool", { def: true }),
      bind(c, "navigation.long_press_ms", "Long press (ms)", "number"), bind(c, "navigation.press_delay_ms", "Press delay for hold buttons (ms)", "number", { hint: "Protects momentary buttons from swipes" }),
      bind(c, "navigation.nav_lockout_ms", "Ignore touches after a page change (ms)", "number"), bind(c, "navigation.lock_on_sleep", "Lock when the screen turns off", "bool")),
    card("Network & access", bind(c, "network.http_timeout_ms", "HTTP timeout (ms)", "number"), bind(c, "network.connect_timeout_ms", "Connect timeout (ms)", "number"),
      bind(c, "network.mdns", "mDNS hostname", "bool", { def: true }),
      bind(c, "web.access", "Web configurator", "select", { options: [["Always (password protected)", "always"], ["Only after unlocking on the device", "on_demand"]] }),
      bind(c, "ota.arduino_ota", "Enable ArduinoOTA (espota, needs OTA password)", "bool")),
    card("Demo mode", bind(c, "demo.enabled", "Demo mode (simulated data, nothing is sent)", "bool"), bind(c, "demo.simulate_failures", "Simulate outages", "bool", { def: true }),
      bind(c, "demo.simulate_battery", "Simulate battery level", "bool"))));
}

// ------------------------------------------------------------------ backends
function listEditor(title, list, fields, make, extra) {
  const box = card(title);
  list.forEach((item, i) => {
    const row = h("div", { class: "card inner" }, ...fields.map(([path, label, kind, opts]) => bind(item, path, label, kind, opts)),
      extra ? extra(item) : null, btn("Remove", () => (list.splice(i, 1), render()), "danger small"));
    box.append(row);
  });
  box.append(btn("Add", () => (list.push(make(list)), render())));
  return box;
}

// ------------------------------------------------------------------ Port A sensors
function sensorsPanel(panel) {
  const s = (state.cfg.sensors = state.cfg.sensors || {});
  const tof = (s.tof = s.tof || {});
  const nfc = (s.nfc = s.nfc || {});
  tof.outputs = tof.outputs || [];
  nfc.tags = nfc.tags || [];
  const oscIds = (state.cfg.backends?.osc || []).map((o) => [o.id, o.id]);
  const status = h("p", { class: "hint" }, state.mode === "device" ? "Reading sensor status…" : "Sensor status is shown when the configurator is opened from the deck.");
  if (state.mode === "device") {
    api.status().then((st) => {
      const sn = st.sensors || {};
      status.textContent = `ToF: ${sn.tof || "?"} · NFC: ${sn.nfc || "?"} · stream clients: ${sn.stream_clients ?? 0}`;
    }).catch(() => (status.textContent = "Sensor status unavailable"));
  }
  const lastTag = h("span", { class: "muted" });
  const useLast = btn("Add the last scanned tag", async () => {
    try {
      const st = (await api.states(["local:nfc"]))?.["local:nfc"];
      const uid = normalizeUid(st?.state);
      if (!uid) return toast("No tag scanned yet: hold a tag to the reader first", "error");
      if (nfc.tags.some((t) => normalizeUid(t.uid) === uid)) return toast(`${uid} is already in the list`, "error");
      nfc.tags.push({ uid, label: "" });
      render();
    } catch (e) {
      toast(e.message, "error");
    }
  });
  const outputs = card("Hand value outputs (OSC stream)",
    h("p", { class: "hint" }, "Sent continuously (rate above) as a float between min and max. Add Resolume or TouchDesigner under Backends > OSC targets first."),
    ...tof.outputs.map((o, i) => h("div", { class: "card inner" },
      bind(o, "osc", "OSC target", "select", { options: [["(choose)", ""], ...oscIds] }),
      bind(o, "address", "Address", "text", { hint: "e.g. /composition/layers/1/video/opacity" }),
      h("div", { class: "row wrap" }, bind(o, "min", "Min", "number", { def: 0 }), bind(o, "max", "Max", "number", { def: 1 })),
      bind(o, "when_absent", "Without a hand", "select", { options: [["send min (zero)", "zero"], ["keep last value (hold)", "hold"], ["send max", "max"]] }),
      bind(o, "presence_address", "Presence address (optional)", "text", { hint: "receives 1 / 0 when a hand appears / leaves" }),
      btn("Remove", () => (tof.outputs.splice(i, 1), render()), "danger small"))),
    tof.outputs.length < 4 ? btn("Add output", () => (tof.outputs.push({ osc: oscIds[0]?.[0] || "", address: "/pcd/hand", min: 0, max: 1 }), render())) : null);
  const tags = card("NFC tags",
    h("p", { class: "hint" }, "Each tag runs its action once per touch. Tag IDs are the UID in hex (the reader shows it on the deck as \"NFC: <UID>\")."),
    ...nfc.tags.map((t, i) => h("div", { class: "card inner" },
      bind(t, "uid", "Tag UID"), bind(t, "label", "Label"),
      h("div", { class: "field" }, h("span", { class: "field-label" }, "Action"), editor.actionEditor(t.action, (a) => ((t.action = a), updateHeader()))),
      btn("Remove", () => (nfc.tags.splice(i, 1), render()), "danger small"))),
    h("div", { class: "row" }, btn("Add tag", () => (nfc.tags.push({ uid: "", label: "" }), render())), state.mode === "device" ? useLast : null, lastTag));
  panel.append(h("div", { class: "grid2" },
    card("Status", status, h("p", { class: "hint" }, "Connect the units to Port A (red). For both at once use a Grove hub. Details: docs/SENSORS.md.")),
    card("Hand height (Unit ToF4M)",
      bind(tof, "enabled", "Enabled", "bool"),
      h("div", { class: "row wrap" }, bind(tof, "min_cm", "Bottom, cm (value 0)", "number", { def: 0 }), bind(tof, "max_cm", "Top, cm (value 1)", "number", { def: 120 })),
      bind(tof, "rate_hz", "Updates per second", "number", { def: 30, min: 5, max: 50 }),
      bind(tof, "smoothing", "Smoothing (0 = raw, 0.9 = very smooth)", "number", { def: 0.35, step: 0.05 }),
      bind(tof, "timeout_ms", "Hand gone after (ms)", "number", { def: 400 }),
      bind(tof, "invert", "Invert (top = 0)", "bool"),
      bind(tof, "websocket", "Stream for web visuals (ws://deck:81)", "bool", { def: true }),
      h("p", { class: "hint" }, "Particle visual: ", h("a", { href: "particles.html", target: "_blank" }, "particles.html"), " (open it from the deck; ?demo=1 works without a sensor).")),
    outputs,
    card("NFC reader (Unit NFC)",
      bind(nfc, "enabled", "Enabled", "bool"),
      bind(nfc, "ha_tag_event", "Send tag_scanned to Home Assistant", "bool", { def: true, hint: "needs an admin token" }),
      bind(nfc, "repeat_ms", "Same tag again after (ms away)", "number", { def: 2000 }),
      h("div", { class: "field" }, h("span", { class: "field-label" }, "Action for unknown tags"),
        editor.actionEditor(nfc.unknown_action, (a) => ((nfc.unknown_action = a), updateHeader())))),
    tags));
}

function secretInput(name, label, hint) {
  const inp = h("input", { type: "password", placeholder: "••• (unchanged)", autocomplete: "new-password" });
  return field(label, h("div", { class: "row" }, inp, btn("Set", async () => {
    if (state.mode !== "device") return toast("Secrets are stored on the device only", "error");
    try {
      await api.put("/api/secrets", { [name]: inp.value });
      inp.value = "";
      toast(`${label} updated`, "ok");
    } catch (e) {
      toast(e.message, "error");
    }
  })), hint || "Write-only: stored in the device's NVS, never exported or shown again.");
}

function backendsPanel(panel) {
  const b = (state.cfg.backends = state.cfg.backends || {});
  b.companion = b.companion || [];
  b.osc = b.osc || [];
  b.http = b.http || [];
  b.obs = b.obs || [];
  b.gateway = b.gateway || [];
  b.mqtt = b.mqtt || {};
  b.home_assistant = b.home_assistant || {};
  const idOf = (list, base) => {
    let i = 1;
    while (list.some((x) => x.id === `${base}${i}`)) i++;
    return `${base}${i}`;
  };
  const certUpload = btn("Upload CA certificate (PEM)…", async () => {
    const f = await pickFile(".pem,.crt");
    if (!f) return;
    const name = f.name.replace(/[^A-Za-z0-9_.-]/g, "_");
    try {
      const r = await api.post("/api/certs?name=" + encodeURIComponent(name), await f.text(), { raw: true });
      toast(`Stored as ${r.path} - use it as ca_file`, "ok");
    } catch (e) {
      toast(e.message, "error");
    }
  });
  panel.append(h("div", { class: "grid2" },
    card("Home Assistant",
      bind(b, "home_assistant.enabled", "Enabled", "bool"),
      bind(b, "home_assistant.url", "URL", "text", { placeholder: "http://homeassistant.local:8123", hint: "Local address. Never expose Home Assistant to the internet for the deck." }),
      secretInput("ha_token", "Long-lived access token", "HA profile › Security › Long-lived access tokens. Stored only on the device."),
      bind(b, "home_assistant.ca_file", "CA certificate (https)", "text", { placeholder: "/certs/ha.pem" }),
      bind(b, "home_assistant.insecure_tls", "Skip certificate validation (not recommended)", "bool"),
      bind(b, "home_assistant.ping_interval_s", "Heartbeat (s)", "number", { def: 20 }),
      state.mode === "device" ? certUpload : null,
      h("p", { class: "hint" }, "Status: ", h("span", { id: "ha-status" }, "…"))),
    listEditor("Bitfocus Companion", b.companion, [["id", "ID"], ["host", "Host / IP"], ["port", "HTTP port", "number", { def: 8000 }],
      ["satellite.enabled", "Register as Satellite surface", "bool"], ["satellite.port", "Satellite port", "number", { def: 16622 }],
      ["satellite.columns", "Surface columns", "number", { def: 4 }], ["satellite.rows", "Surface rows", "number", { def: 2 }],
      ["satellite.bitmaps", "Button images", "select", { options: [["Colours + text only", "off"], ["Raw RGB", "rgb"], ["PNG (Companion 4.x+)", "png"]] }],
      ["satellite.bitmap_size", "Image size (px)", "number", { def: 72 }]],
      (l) => ({ id: idOf(l, "companion"), host: "192.168.1.50", port: 8000, satellite: { enabled: false, port: 16622, columns: 4, rows: 2, bitmaps: "off", bitmap_size: 72 } })),
    listEditor("OSC targets (Resolume, TouchDesigner, …)", b.osc, [["id", "ID"], ["host", "Host / IP"], ["port", "UDP port", "number"]],
      (l) => ({ id: idOf(l, "osc"), host: "192.168.1.60", port: 7000 })),
    listEditor("HTTP targets", b.http, [["id", "ID"], ["base_url", "Base URL"], ["ca_file", "CA certificate (https)"], ["insecure_tls", "Skip certificate validation", "bool"]],
      (l) => ({ id: idOf(l, "http"), base_url: "http://192.168.1.70:8080" }),
      (item) => field("Headers (JSON)", h("textarea", { rows: 2, onchange: (e) => {
        try { item.headers = e.target.value.trim() ? JSON.parse(e.target.value) : undefined; updateHeader(); } catch { toast("Invalid JSON", "error"); }
      } }, item.headers ? JSON.stringify(item.headers) : ""), "Use ${secret:name} for tokens (set under Security).")),
    card("MQTT", bind(b, "mqtt.enabled", "Enabled", "bool"), bind(b, "mqtt.host", "Broker host"), bind(b, "mqtt.port", "Port", "number", { def: 1883 }),
      bind(b, "mqtt.tls", "TLS", "bool"), bind(b, "mqtt.ca_file", "CA certificate"), bind(b, "mqtt.client_id", "Client id (optional)"), bind(b, "mqtt.base_topic", "Base topic", "text", { def: "pocketdeck" }),
      secretInput("mqtt_user", "Username"), secretInput("mqtt_password", "Password")),
    listEditor("OBS (obs-websocket 5)", b.obs, [["id", "ID"], ["host", "Host / IP"], ["port", "Port", "number", { def: 4455 }], ["enabled", "Enabled", "bool"]],
      (l) => ({ id: idOf(l, "obs"), host: "192.168.1.80", port: 4455, enabled: true }),
      (item) => secretInput("obs_password:" + item.id, "OBS websocket password")),
    listEditor("Authenticated gateway (event operators)", b.gateway, [["id", "ID"], ["url", "Gateway URL", "text", { placeholder: "https://gateway.local:8443" }],
      ["ca_file", "CA certificate"], ["insecure_tls", "Skip certificate validation", "bool"]],
      (l) => ({ id: idOf(l, "gw"), url: "https://gateway.local:8443" }),
      (item) => secretInput("gateway_token:" + item.id, "Device token for this gateway"))));
  if (state.mode === "device") api.status().then((s) => ($("#ha-status").textContent = s.backends.home_assistant)).catch(() => {});
}

// ------------------------------------------------------------------ wifi
async function wifiPanel(panel) {
  if (state.mode !== "device" && deviceOnly(panel)) return;
  let nets = [];
  try { nets = await api.get("/api/wifi"); } catch (e) { return toast(e.message, "error"); }
  const list = h("div");
  const draw = () => {
    clear(list);
    nets.forEach((n, i) => list.append(h("div", { class: "card inner" },
      field("SSID", noAuto(input(n.ssid, (v) => (n.ssid = v)))),
      field("Password", h("input", { type: "password", placeholder: n.has_password ? "••• (unchanged)" : "", onchange: (e) => (n.password = e.target.value) })),
      field("Priority (higher first)", input(n.priority ?? 0, (v) => (n.priority = Number(v)), "number")),
      h("label", { class: "check" }, h("input", { type: "checkbox", checked: n.static_ip, onchange: (e) => ((n.static_ip = e.target.checked), draw()) }), "Static IP"),
      n.static_ip ? h("div", { class: "row wrap" }, ["ip", "gateway", "mask", "dns"].map((k) => field(k, input(n[k], (v) => (n[k] = v))))) : null,
      btn("Remove", () => (nets.splice(i, 1), draw()), "danger small"))));
  };
  draw();
  panel.append(card("Saved Wi-Fi networks", h("p", { class: "hint" }, "The deck joins the strongest known network (home and event Wi-Fi). Passwords are stored in NVS and never shown again."),
    list, h("div", { class: "row" }, btn("Add network", () => (nets.push({ ssid: "", priority: 0 }), draw())),
      btn("Scan", async () => {
        try {
          const found = await api.get("/api/wifi/scan");
          modal("Networks in range", h("div", { class: "list" }, found.map((f) => h("button", { class: "list-item", onclick: () => (nets.push({ ssid: f.ssid, priority: 0 }), draw()) },
            f.ssid, h("small", { class: "pill" }, `${f.rssi} dBm${f.secure ? " · secured" : ""}`)))));
        } catch (e) { toast(e.message, "error"); }
      }),
      btn("Save networks", async () => {
        try { await api.put("/api/wifi", nets); toast("Wi-Fi networks saved; reconnecting…", "ok"); } catch (e) { toast(e.message, "error"); }
      }, "primary"))));
}

// ------------------------------------------------------------------ security
async function securityPanel(panel) {
  if (state.mode !== "device" && deviceOnly(panel)) return;
  let set = [];
  try { set = (await api.get("/api/secrets")).set; } catch (e) { toast(e.message, "error"); }
  const name = h("input", { placeholder: "secret name, e.g. bridge_token" });
  const value = h("input", { type: "password", placeholder: "value" });
  panel.append(h("div", { class: "grid2" },
    card("Passwords", secretInput("admin_password", "Admin password (web configurator)", "At least 8 characters. Username: admin."),
      secretInput("ota_password", "OTA password (ArduinoOTA)", "Needed only if ArduinoOTA is enabled.")),
    card("Named secrets", h("p", { class: "hint" }, "Reference them in actions and headers as ${secret:name}. Values cannot be read back."),
      h("ul", {}, set.map((n) => h("li", {}, h("code", {}, n)))),
      h("div", { class: "row" }, name, value, btn("Store", async () => {
        try { await api.put("/api/secrets", { [name.value]: value.value }); toast("Stored", "ok"); render(); } catch (e) { toast(e.message, "error"); }
      }))),
    card("Security notes", h("ul", { class: "hint" },
      h("li", {}, "Credentials live in NVS, separate from the configuration; exports never include them."),
      h("li", {}, "Without ESP32 flash encryption anyone with physical USB access can read NVS. Treat the deck like a key."),
      h("li", {}, "Never expose Home Assistant or Companion to the internet for the deck. Hidden buttons are not a security boundary - use the gateway allow-list for operators.")))));
}

// ------------------------------------------------------------------ backup
function backupPanel(panel) {
  const dev = state.mode === "device";
  const importBtn = btn("Import JSON…", async () => {
    const f = await pickFile(".json");
    if (!f) return;
    try {
      const cfg = JSON.parse(await f.text());
      if (cfg.pcd_profile) throw new Error("this is a profile export - import it in the Pages tab");
      const issues = validateConfig(cfg);
      if (issues.some((i) => i.level === "error")) return showIssues("This file is not a valid configuration", issues);
      if (!confirm("Replace the current configuration with the imported one?")) return;
      state.cfg = cfg;
      editor.sel = { p: 0, g: 0, w: -1 };
      render();
      toast("Imported - review and press Save", "ok");
    } catch (e) {
      toast("Import failed: " + e.message, "error");
    }
  });
  panel.append(h("div", { class: "grid2" },
    card("Export & import", h("p", { class: "hint" }, "Exports never contain Wi-Fi passwords, tokens or other secrets."),
      h("div", { class: "row" }, btn("Export configuration", () => download("pocketdeck-config.json", JSON.stringify(state.cfg, null, 2))), importBtn)),
    dev ? card("Restore", h("p", { class: "hint" }, "The device keeps the previous working configuration on every save."),
      btn("Restore previous configuration", async () => {
        if (!confirm("Restore the previous configuration?")) return;
        try { await api.post("/api/config/restore-previous"); toast("Restored", "ok"); state.cfg = await api.config(); state.saved = JSON.stringify(state.cfg); render(); } catch (e) { toast(e.message, "error"); }
      })) : null,
    dev ? card("microSD backups", h("div", { class: "row" }, btn("Back up to microSD", async () => {
      try { const r = await api.post("/api/sd/backup"); toast("Saved " + r.file, "ok"); } catch (e) { toast(e.message, "error"); }
    }), btn("List backups", async () => {
      try {
        const files = await api.get("/api/sd/backups");
        modal("Backups on the microSD card", h("div", { class: "list" }, files.length ? files.map((f) => h("button", { class: "list-item", onclick: async () => {
          if (!confirm(`Restore ${f}?`)) return;
          try { await api.post("/api/sd/restore?file=" + encodeURIComponent(f)); toast("Restored", "ok"); location.reload(); } catch (e) { toast(e.message, "error"); }
        } }, f)) : h("p", {}, "No backups found.")));
      } catch (e) { toast(e.message, "error"); }
    }))) : null,
    card("Factory reset", h("p", { class: "hint" }, "Erases configuration, icons, Wi-Fi networks and all credentials, then reboots into the setup access point."),
      btn("Factory reset…", async () => {
        if (!dev) return (localStorage.removeItem(LS_KEY), location.reload());
        const t = prompt('Type RESET to erase everything on the device');
        if (t !== "RESET") return;
        try { await api.post("/api/config/factory-reset", { confirm: "RESET" }); toast("Resetting…", "ok"); } catch (e) { toast(e.message, "error"); }
      }, "danger"))));
}

// ------------------------------------------------------------------ firmware
async function firmwarePanel(panel) {
  if (state.mode !== "device" && deviceOnly(panel)) return;
  let s = {};
  try { s = await api.status(); } catch (e) { toast(e.message, "error"); }
  const prog = h("progress", { max: 100, value: 0, style: { width: "100%" } });
  const upload = (fs) => async () => {
    const f = await pickFile(".bin");
    if (!f) return;
    if (!confirm(`Install ${f.name} (${(f.size / 1024).toFixed(0)} KB)? The deck reboots afterwards.`)) return;
    const fd = new FormData();
    fd.append("firmware", f, f.name);
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/api/ota" + (fs ? "?fs=1" : ""));
    xhr.setRequestHeader("X-PCD-CSRF", "1");
    xhr.upload.onprogress = (e) => (prog.value = (e.loaded / e.total) * 100);
    xhr.onload = () => toast(xhr.status === 200 ? "Update installed - rebooting" : "Update failed: " + xhr.responseText, xhr.status === 200 ? "ok" : "error");
    xhr.onerror = () => toast("Upload failed: connection to the deck lost. The old firmware is still in place - try again.", "error");
    xhr.send(fd);
  };
  const shot = h("img", { class: "screenshot", alt: "Device screen" });
  panel.append(h("div", { class: "grid2" },
    card("Device", h("table", { class: "kv" }, [["Firmware", s.firmware], ["Device id", s.device_id], ["Uptime", `${Math.floor((s.uptime_s || 0) / 60)} min`],
      ["Reset reason", s.reset_reason], ["Running slot", s.ota_partition], ["Config source", s.config_source], ["Power mode", s.power_mode],
      ["Wi-Fi", `${s.wifi?.ssid || "-"} ${s.wifi?.ip || ""} (${s.wifi?.rssi} dBm)`], ["Battery", `${s.battery?.percent}% ${s.battery?.millivolts} mV ${s.battery?.charging ? "charging" : ""} (${s.battery?.pmic})`],
      ["Heap free / min", `${s.memory?.heap_free} / ${s.memory?.heap_min_free} B`], ["PSRAM free", `${s.memory?.psram_free} B`],
      ["Home Assistant", s.backends?.home_assistant], ["MQTT", s.backends?.mqtt], ["OBS", s.backends?.obs]].map(([k, v]) => h("tr", {}, h("th", {}, k), h("td", {}, v ?? "-"))))),
    card("Firmware update", h("p", { class: "hint" }, "Upload firmware.bin from a release or from .pio/build/core2/. The new image must run 60 s without crashing, otherwise the deck rolls back automatically."),
      h("div", { class: "row" }, btn("Upload firmware…", upload(false), "primary"), btn("Upload filesystem image…", upload(true))), prog,
      btn("Reboot", async () => { await api.post("/api/reboot"); toast("Rebooting", "ok"); })),
    card("Screen", shot, btn("Capture screenshot", () => (shot.src = "/api/screenshot?t=" + Date.now())))));
}

async function logsPanel(panel) {
  if (state.mode !== "device" && deviceOnly(panel)) return;
  const pre = h("pre", { class: "logs" }, "Loading…");
  panel.append(card("Device log", pre));
  const load = async () => {
    if (state.tab !== "logs") return;
    try { pre.textContent = await api.get("/api/logs", { text: true }); pre.scrollTop = pre.scrollHeight; } catch (e) { pre.textContent = e.message; }
    setTimeout(load, 3000);
  };
  load();
}

// ------------------------------------------------------------------ first-time setup
// Phones capitalise and autocorrect text fields; Wi-Fi names are case-sensitive.
const NO_AUTOCORRECT = { autocapitalize: "none", autocorrect: "off", spellcheck: "false", autocomplete: "off" };
const noAuto = (el) => {
  for (const [k, v] of Object.entries(NO_AUTOCORRECT)) el.setAttribute(k, v);
  return el;
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function setupWizard(problem) {
  const havePw = !state.ping.needs_password;
  const pw = h("input", { type: "password", placeholder: havePw ? "leave empty to keep it" : "admin password (8+ characters)", autocomplete: "new-password" });
  const ssid = noAuto(h("input", { placeholder: "Wi-Fi name (SSID)" }));
  const wpw = h("input", { type: "password", placeholder: "Wi-Fi password", autocomplete: "off" });
  const ha = noAuto(h("input", { type: "url", placeholder: "http://homeassistant.local:8123 (optional)" }));
  const finish = btn("Finish setup", async () => {
    if ((!havePw || pw.value) && pw.value.length < 8) return toast("Admin password: at least 8 characters", "error");
    if (!ssid.value) return toast("Enter your Wi-Fi name, or pick it with Scan", "error");
    if (wpw.value && (wpw.value.length < 8 || wpw.value.length > 63)) return toast("Wi-Fi password: 8-63 characters", "error");
    finish.disabled = true;
    try {
      if (pw.value) await api.put("/api/secrets", { admin_password: pw.value });
      state.ping.needs_password = false;
      if (ha.value) {
        const cfg = await api.config();
        cfg.backends = cfg.backends || {};
        cfg.backends.home_assistant = { ...(cfg.backends.home_assistant || {}), enabled: true, url: ha.value };
        await api.saveConfig(cfg);
      }
      // Wi-Fi last: right after this reply the deck starts joining the network,
      // and the setup network can drop out for a moment while it changes channel.
      await api.put("/api/wifi", [{ ssid: ssid.value, password: wpw.value, priority: 1 }]);
      waitForWifi(ssid.value);
    } catch (e) {
      finish.disabled = false;
      toast(e.message, "error");
    }
  }, "primary");
  clear($("#app")).append(h("div", { class: "wizard card pad" },
    h("h2", {}, "Welcome to Pocket Control Deck"),
    h("p", {}, "Connected through the setup network. Set an admin password and your Wi-Fi network."),
    problem ? h("p", { class: "error" }, problem) : null,
    field("Admin password", pw, havePw ? "Already set; leave empty to keep it. User name: admin." : "Protects the configurator (user name: admin)."),
    field("Wi-Fi network", ssid, "Names are case-sensitive. The deck supports 2.4 GHz Wi-Fi only."), field("Wi-Fi password", wpw),
    h("div", { class: "row" }, btn("Scan", async () => {
      const found = await api.get("/api/wifi/scan").catch(() => []);
      modal("Networks", h("div", { class: "list" }, found.length ? found.map((f) => h("button", { class: "list-item", onclick: (e) => ((ssid.value = f.ssid), e.target.closest(".modal-wrap").remove()) }, f.ssid, h("small", { class: "pill" }, f.rssi + " dBm"))) : h("p", { class: "hint" }, "No networks found. Try again.")));
    })),
    field("Home Assistant URL", ha, "You can add the access token later in Backends."),
    finish));
}

// Follow the deck while it joins the network. It reports success or the reason
// for a failure; its own screen shows the same, in case this page loses contact.
async function waitForWifi(name) {
  const status = h("p", {}, `The deck is joining ${name}. This takes up to half a minute.`);
  clear($("#app")).append(h("div", { class: "wizard card pad" }, h("h2", {}, "Connecting\u2026"), status));
  const until = Date.now() + 75000;
  while (Date.now() < until) {
    await sleep(1500);
    let s;
    try {
      s = await api.get("/api/wifi/status");
    } catch {
      status.textContent = "Lost contact with the deck for a moment (normal while it changes Wi-Fi channel)\u2026";
      continue;
    }
    if (s.connected && s.ip) {
      const url = "http://" + s.ip;
      clear($("#app")).append(h("div", { class: "wizard card pad" }, h("h2", {}, "Connected"),
        h("p", {}, `The deck joined ${s.ssid}. Its address is `, h("strong", {}, url), "."),
        h("p", {}, `Switch this phone or computer back to ${s.ssid}, then open that address (or http://pocketdeck.local) and sign in as admin with the password you set.`),
        h("p", { class: "hint" }, "The deck's screen shows the same address. This setup network closes by itself in 2 minutes.")));
      return;
    }
    if (s.error) {
      const why = s.error.endsWith("?") ? s.error : s.error + ".";
      return setupWizard(`The deck could not join ${s.error_ssid || name}: ${why} Check the name and password and try again.`);
    }
    status.textContent = `The deck is joining ${s.ssid || name}\u2026`;
  }
  clear($("#app")).append(h("div", { class: "wizard card pad" }, h("h2", {}, "No answer yet"),
    h("p", {}, "This page lost contact with the deck. Look at the deck's screen: it shows whether it joined the network and its new address, or why it could not."),
    h("p", { class: "hint" }, "If it could not join, reconnect to the setup network and open http://192.168.4.1 again.")));
}

boot();
