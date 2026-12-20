// Visual page builder: profiles/pages sidebar, live 320x240 preview with
// drag & drop placement and resizing, and form-based property editors.
import { ICONS } from "./gen/icons.js";
import { h, clear, field, modal, toast, debounce, download } from "./dom.js";
import { drawIcon, drawStatusBar, drawWidget, P } from "./render.js";
import * as R from "./rules.js";
import { ACTION_TYPES, BUILTIN_SETTINGS, WIDGET_TYPES, newPage, newProfile, newWidget, uniqueId, validateConfig } from "./schema.js";
import { convertIcon, toBase64 } from "./iconconv.js";

const SCALE = 2;

export class Editor {
  constructor(root, app) {
    this.root = root;
    this.app = app; // {cfg(), changed(), states(), api, mode, testAction(a)}
    this.sel = { p: 0, g: 0, w: -1 };
    this.armed = null;
  }
  get cfg() { return this.app.cfg(); }
  profile() { return this.cfg.profiles[this.sel.p]; }
  page() { return this.profile()?.pages[this.sel.g]; }
  widget() { return this.page()?.widgets?.[this.sel.w]; }
  changed(redrawPanels = true) {
    this.app.changed();
    if (redrawPanels) this.render();
    else this.draw();
  }

  render() {
    if (!this.cfg.profiles[this.sel.p]) this.sel = { p: 0, g: 0, w: -1 };
    clear(this.root);
    this.canvas = h("canvas", { class: "preview", width: 320 * SCALE * devicePixelRatio, height: 240 * SCALE * devicePixelRatio,
      style: { width: 320 * SCALE + "px", height: 240 * SCALE + "px" }, ondragover: (e) => e.preventDefault(), ondrop: (e) => this.onDrop(e) });
    this.bindCanvas();
    this.root.append(
      h("div", { class: "editor" },
        h("aside", { class: "ed-side" }, this.profilesPanel(), this.pagesPanel()),
        h("section", { class: "ed-center" },
          h("div", { class: "preview-frame" }, this.canvas,
            h("div", { class: "hw-buttons" }, ["A \u00b7 prev", "B \u00b7 pages", "C \u00b7 next"].map((t) => h("span", {}, t)))),
          this.palette(), this.issuesBox()),
        h("aside", { class: "ed-props" }, this.widget() ? this.widgetPanel() : this.pagePanel())));
    this.draw();
  }

  // ------------------------------------------------------------------ sidebar
  profilesPanel() {
    const c = this.cfg;
    const list = h("div", { class: "list" }, c.profiles.map((p, i) =>
      h("button", { class: "list-item" + (i === this.sel.p ? " active" : ""), onclick: () => ((this.sel = { p: i, g: 0, w: -1 }), this.render()) },
        h("span", { class: "swatch", style: { background: p.accent || P.accent } }), p.name || p.id,
        c.active_profile === p.id ? h("small", { class: "pill" }, "start") : null)));
    const add = () => {
      if (c.profiles.length >= 8) return toast("At most 8 profiles", "error");
      const id = uniqueId(prompt("Profile name", "Custom") || "", c.profiles.map((x) => x.id));
      c.profiles.push(newProfile(id));
      this.sel = { p: c.profiles.length - 1, g: 0, w: -1 };
      this.changed();
    };
    const dup = () => {
      const p = structuredClone(this.profile());
      p.id = uniqueId(p.id + "_copy", c.profiles.map((x) => x.id));
      p.name = (p.name + " copy").slice(0, 24);
      c.profiles.splice(this.sel.p + 1, 0, p);
      this.sel.p++;
      this.changed();
    };
    const del = () => {
      if (c.profiles.length <= 1) return toast("A configuration needs at least one profile", "error");
      if (!confirm(`Delete profile "${this.profile().name}"?`)) return;
      c.profiles.splice(this.sel.p, 1);
      if (!c.profiles.some((p) => p.id === c.active_profile)) c.active_profile = c.profiles[0].id;
      this.sel = { p: 0, g: 0, w: -1 };
      this.changed();
    };
    const exp = () => download(`profile-${this.profile().id}.json`, JSON.stringify({ pcd_profile: 1, profile: this.profile() }, null, 2));
    const imp = async () => {
      const f = await pickFile(".json");
      if (!f) return;
      try {
        const j = JSON.parse(await f.text());
        const p = j.profile || j;
        if (!p.pages) throw new Error("not a profile export");
        p.id = uniqueId(p.id || "imported", c.profiles.map((x) => x.id));
        c.profiles.push(p);
        this.sel = { p: c.profiles.length - 1, g: 0, w: -1 };
        this.changed();
      } catch (e) {
        toast("Import failed: " + e.message, "error");
      }
    };
    return h("div", { class: "card" }, h("h4", {}, "Profiles"), list,
      h("div", { class: "row wrap" }, btn("Add", add), btn("Duplicate", dup), btn("Delete", del, "danger"), btn("Export", exp), btn("Import", imp)));
  }

  pagesPanel() {
    const p = this.profile();
    const items = p.pages.map((pg, i) => {
      const el = h("div", { class: "list-item draggable" + (i === this.sel.g ? " active" : ""), draggable: "true",
        onclick: () => ((this.sel.g = i), (this.sel.w = -1), this.render()),
        ondragstart: (e) => e.dataTransfer.setData("text/pcd-page", String(i)),
        ondragover: (e) => e.preventDefault(),
        ondrop: (e) => {
          const from = Number(e.dataTransfer.getData("text/pcd-page"));
          if (Number.isNaN(from) || from === i) return;
          const [m] = p.pages.splice(from, 1);
          p.pages.splice(i, 0, m);
          this.sel.g = i;
          this.changed();
        } },
        h("span", { class: "grip" }, "\u2630"), iconChip(pg.icon || (pg.kind === "settings" ? "gear" : "grid")), pg.title || pg.id,
        pg.hidden ? h("small", { class: "pill muted" }, "hidden") : null,
        pg.kind && pg.kind !== "grid" ? h("small", { class: "pill" }, pg.kind) : null);
      return el;
    });
    const add = () => {
      if (p.pages.length >= 16) return toast("At most 16 pages per profile", "error");
      const id = uniqueId("page", p.pages.map((x) => x.id));
      p.pages.push(newPage(id));
      this.sel.g = p.pages.length - 1;
      this.sel.w = -1;
      this.changed();
    };
    const del = () => {
      if (p.pages.length <= 1) return toast("A profile needs at least one page", "error");
      if (!confirm(`Delete page "${this.page().title}"?`)) return;
      p.pages.splice(this.sel.g, 1);
      this.sel.g = Math.max(0, this.sel.g - 1);
      this.changed();
    };
    return h("div", { class: "card" }, h("h4", {}, "Pages ", h("small", { class: "hint" }, "drag to reorder")), h("div", { class: "list" }, items),
      h("div", { class: "row" }, btn("Add page", add), btn("Delete", del, "danger")));
  }

  palette() {
    return h("div", { class: "palette" }, h("span", { class: "hint" }, this.armed ? `Tap an empty cell to place: ${WIDGET_TYPES[this.armed].label}` : "Drag a widget onto the screen (or tap one, then tap a cell):"),
      h("div", { class: "palette-items" }, Object.entries(WIDGET_TYPES).map(([t, m]) =>
        h("button", { class: "pal-item" + (this.armed === t ? " active" : ""), draggable: "true",
          ondragstart: (e) => e.dataTransfer.setData("text/pcd-widget", t),
          onclick: () => ((this.armed = this.armed === t ? null : t), this.render()) }, iconChip(m.icon), m.label))));
  }

  issuesBox() {
    const issues = validateConfig(this.cfg);
    this.app.setIssues?.(issues);
    if (!issues.length) return h("div", { class: "issues ok" }, "\u2713 Configuration is valid");
    return h("div", { class: "issues" }, h("strong", {}, `${issues.filter((i) => i.level === "error").length} error(s), ${issues.filter((i) => i.level !== "error").length} warning(s)`),
      h("ul", {}, issues.slice(0, 12).map((i) => h("li", { class: i.level }, `${i.path}: ${i.message}`))));
  }

  // ------------------------------------------------------------------ preview
  grid() { return R.pageGrid(this.page(), this.cfg); }
  pageForDraw() {
    const pg = this.page();
    if (pg.kind === "settings") return BUILTIN_SETTINGS;
    if (pg.kind === "satellite") {
      const [c, r] = this.grid();
      return { ...pg, widgets: Array.from({ length: c * r }, (_, i) => ({ id: "k" + i, type: "sat_key", x: i % c, y: Math.floor(i / c), key: i })) };
    }
    return pg;
  }
  draw() {
    const ctx = this.canvas.getContext("2d");
    const k = SCALE * devicePixelRatio;
    ctx.setTransform(k, 0, 0, k, 0, 0);
    ctx.fillStyle = P.bg;
    ctx.fillRect(0, 0, 320, 240);
    const prof = this.profile(), pg = this.pageForDraw();
    const vis = prof.pages.filter((x) => !x.hidden);
    drawStatusBar(ctx, { profile: prof.name, page: pg.title || pg.id, accent: prof.accent || P.accent, pagePos: vis.indexOf(this.page()),
      pageCount: vis.length, wifi: true, battery: 82, time: new Date().toTimeString().slice(0, 5), demo: this.app.demo?.(), backends: [] });
    const [cols, rows] = R.pageGrid(pg, this.cfg);
    const states = this.app.states();
    const occ = new Set();
    for (const w of pg.widgets || []) for (let y = w.y || 0; y < (w.y || 0) + (w.h || 1); y++) for (let x = w.x || 0; x < (w.x || 0) + (w.w || 1); x++) occ.add(`${x},${y}`);
    if (this.page().kind !== "settings" && this.page().kind !== "satellite") {
      ctx.setLineDash([3, 3]);
      ctx.strokeStyle = P.outline;
      for (let y = 0; y < rows; y++)
        for (let x = 0; x < cols; x++) {
          if (occ.has(`${x},${y}`)) continue;
          const r = R.cellRect(cols, rows, x, y);
          ctx.strokeRect(r.x + 0.5, r.y + 0.5, r.w - 1, r.h - 1);
        }
      ctx.setLineDash([]);
    }
    (pg.widgets || []).forEach((w, i) => {
      let r = R.cellRect(cols, rows, w.x || 0, w.y || 0, w.w || 1, w.h || 1);
      if (this.drag && this.drag.idx === i && this.drag.ghost) r = this.drag.ghost;
      const st = states[w.entity];
      drawWidget(ctx, w, r, { state: st, accent: prof.accent || P.accent, vis: R.evaluateVisibility(w, states), now: Date.now(),
        history: w.type === "graph" ? this.app.series?.(w.entity) : null, sat: w.type === "sat_key" ? { online: true, text: `Key ${i}`, color: "#202530" } : null });
      if (i === this.sel.w && pg === this.page()) {
        ctx.strokeStyle = "#FFFFFF";
        ctx.lineWidth = 2;
        ctx.strokeRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
        ctx.fillStyle = "#FFFFFF";
        ctx.fillRect(r.x + r.w - 8, r.y + r.h - 8, 8, 8);
      }
    });
  }
  pointToCell(x, y) {
    const [cols, rows] = this.grid();
    for (let cy = 0; cy < rows; cy++)
      for (let cx = 0; cx < cols; cx++) {
        const r = R.cellRect(cols, rows, cx, cy);
        if (x >= r.x - 3 && y >= r.y - 3 && x < r.x + r.w + 3 && y < r.y + r.h + 3) return [cx, cy];
      }
    return null;
  }
  fits(x, y, w, hh, ignore) {
    const [cols, rows] = this.grid();
    if (x < 0 || y < 0 || x + w > cols || y + hh > rows) return false;
    return !(this.page().widgets || []).some((o, i) => i !== ignore && x < (o.x || 0) + (o.w || 1) && (o.x || 0) < x + w && y < (o.y || 0) + (o.h || 1) && (o.y || 0) < y + hh);
  }
  canvasPos(e) {
    const r = this.canvas.getBoundingClientRect();
    return [((e.clientX - r.left) / r.width) * 320, ((e.clientY - r.top) / r.height) * 240];
  }
  bindCanvas() {
    const c = this.canvas;
    c.addEventListener("pointerdown", (e) => {
      const pg = this.page();
      if (pg.kind === "settings" || pg.kind === "satellite") return;
      const [x, y] = this.canvasPos(e);
      const idx = R.hitTest(pg, pg.widgets || [], x, y, this.cfg);
      if (idx < 0) {
        const cell = this.pointToCell(x, y);
        if (cell && this.armed) return this.addWidget(this.armed, cell);
        this.sel.w = -1;
        return this.render();
      }
      const w = pg.widgets[idx];
      const r = R.widgetRect(pg, w, this.cfg);
      const resize = x > r.x + r.w - 12 && y > r.y + r.h - 12 && idx === this.sel.w;
      this.drag = { idx, x0: x, y0: y, resize, moved: false };
      c.setPointerCapture(e.pointerId);
      if (this.sel.w !== idx) (this.sel.w = idx), this.render(), (this.drag = { idx, x0: x, y0: y, resize: false, moved: false });
    });
    c.addEventListener("pointermove", (e) => {
      if (!this.drag) return;
      const [x, y] = this.canvasPos(e);
      const d = this.drag, w = this.page().widgets[d.idx];
      if (Math.abs(x - d.x0) + Math.abs(y - d.y0) > 4) d.moved = true;
      if (!d.moved) return;
      const r = R.widgetRect(this.page(), w, this.cfg);
      d.ghost = d.resize ? { x: r.x, y: r.y, w: Math.max(20, x - r.x), h: Math.max(20, y - r.y) } : { ...r, x: r.x + x - d.x0, y: r.y + y - d.y0 };
      this.draw();
    });
    c.addEventListener("pointerup", (e) => {
      const d = this.drag;
      this.drag = null;
      if (!d || !d.moved) return this.draw();
      const [x, y] = this.canvasPos(e);
      const w = this.page().widgets[d.idx];
      if (d.resize) {
        const cell = this.pointToCell(x, y);
        if (cell) {
          const nw = cell[0] - (w.x || 0) + 1, nh = cell[1] - (w.y || 0) + 1;
          if (nw >= 1 && nh >= 1 && this.fits(w.x || 0, w.y || 0, nw, nh, d.idx)) (w.w = nw), (w.h = nh);
          else toast("Does not fit there", "error");
        }
      } else {
        const r = R.widgetRect(this.page(), w, this.cfg);
        const cell = this.pointToCell(r.x + x - d.x0 + 10, r.y + y - d.y0 + 10);
        if (cell && this.fits(cell[0], cell[1], w.w || 1, w.h || 1, d.idx)) (w.x = cell[0]), (w.y = cell[1]);
        else toast("Does not fit there", "error");
      }
      this.changed();
    });
  }
  onDrop(e) {
    e.preventDefault();
    const t = e.dataTransfer.getData("text/pcd-widget");
    if (!t) return;
    const [x, y] = this.canvasPos(e);
    const cell = this.pointToCell(x, y);
    if (cell) this.addWidget(t, cell);
  }
  addWidget(type, [x, y]) {
    const pg = this.page();
    if (pg.kind === "settings" || pg.kind === "satellite") return toast("This page kind has fixed content", "error");
    if (!this.fits(x, y, 1, 1, -1)) return toast("That cell is occupied", "error");
    if ((pg.widgets || []).length >= 24) return toast("At most 24 widgets per page", "error");
    pg.widgets = pg.widgets || [];
    const w = newWidget(type, x, y);
    w.id = uniqueId(type, pg.widgets.map((o) => o.id));
    pg.widgets.push(w);
    this.sel.w = pg.widgets.length - 1;
    this.armed = null;
    this.changed();
  }

  // ------------------------------------------------------------------ page / profile props
  pagePanel() {
    const p = this.profile(), pg = this.page();
    const layoutSel = h("select", { onchange: (e) => {
      pg.layout = e.target.value;
      delete pg.columns;
      delete pg.rows;
      const [c, r] = R.LAYOUTS[pg.layout];
      pg.widgets = (pg.widgets || []).filter((w) => (w.x || 0) + (w.w || 1) <= c && (w.y || 0) + (w.h || 1) <= r);
      this.changed();
    } }, Object.keys(R.LAYOUTS).map((k) => h("option", { value: k, selected: pg.layout === k }, `${k}  (${R.LAYOUTS[k].join("\u00d7")})`)));
    const conns = this.cfg.backends?.companion || [];
    return h("div", {},
      h("div", { class: "card" }, h("h4", {}, "Profile"),
        field("Name", input(p.name, (v) => ((p.name = v), this.changed(false)))),
        field("ID", input(p.id, (v) => {
          const old = p.id;
          p.id = v.replace(/[^A-Za-z0-9_.-]/g, "_");
          if (this.cfg.active_profile === old) this.cfg.active_profile = p.id;
          this.changed();
        })),
        field("Accent colour", colorInput(p.accent || P.accent, (v) => ((p.accent = v), this.changed(false)))),
        h("label", { class: "check" }, h("input", { type: "checkbox", checked: this.cfg.active_profile === p.id,
          onchange: () => ((this.cfg.active_profile = p.id), this.changed()) }), "Start with this profile")),
      h("div", { class: "card" }, h("h4", {}, "Page"),
        field("Title", input(pg.title, (v) => ((pg.title = v), this.changed(false)))),
        field("ID", input(pg.id, (v) => ((pg.id = v.replace(/[^A-Za-z0-9_.-]/g, "_")), this.changed()))),
        field("Icon", this.iconButton(pg.icon, (v) => ((pg.icon = v), this.changed()))),
        field("Kind", h("select", { onchange: (e) => ((pg.kind = e.target.value === "grid" ? undefined : e.target.value), this.changed()) },
          [["grid", "Widgets (grid)"], ["settings", "Device settings"], ["satellite", "Companion Satellite surface"]].map(([v, l]) =>
            h("option", { value: v, selected: (pg.kind || "grid") === v }, l)))),
        pg.kind === "satellite" ? field("Companion connection", h("select", { onchange: (e) => ((pg.connection = e.target.value), this.changed()) },
          conns.map((c) => h("option", { value: c.id, selected: pg.connection === c.id }, c.id))), "Grid size comes from the connection's Satellite settings (Backends tab).") : null,
        !pg.kind || pg.kind === "grid" ? field("Layout", layoutSel, "Four small + one wide = 4+1; sensor dashboards = sensor") : null,
        h("label", { class: "check" }, h("input", { type: "checkbox", checked: !!pg.hidden, onchange: (e) => ((pg.hidden = e.target.checked || undefined), this.changed()) }), "Hidden (skipped by swipes and A/C)"),
        h("label", { class: "check" }, h("input", { type: "checkbox", checked: this.cfg.navigation?.favourite?.page === pg.id && this.cfg.navigation?.favourite?.profile === p.id,
          onchange: (e) => {
            this.cfg.navigation = this.cfg.navigation || {};
            this.cfg.navigation.favourite = e.target.checked ? { profile: p.id, page: pg.id } : undefined;
            this.changed();
          } }), "Favourite page (hold button A)")),
      h("p", { class: "hint pad" }, "Select a widget on the preview to edit it."));
  }

  // ------------------------------------------------------------------ widget props
  widgetPanel() {
    const w = this.widget(), pg = this.page();
    const upd = (k, v, redraw = false) => {
      if (v === "" || v === undefined || (typeof v === "number" && Number.isNaN(v))) delete w[k];
      else w[k] = v;
      this.changed(redraw);
    };
    const num = (k, v, ph) => input(w[k] ?? "", (x) => upd(k, x === "" ? undefined : Number(x)), "number", ph ?? v);
    const t = w.type;
    const usesRange = ["slider", "gauge", "progress", "stepper"].includes(t);
    const els = [
      h("div", { class: "row between" }, h("h4", {}, WIDGET_TYPES[t]?.label || t),
        h("div", { class: "row" }, btn("Duplicate", () => this.duplicateWidget()), btn("Delete", () => {
          pg.widgets.splice(this.sel.w, 1);
          this.sel.w = -1;
          this.changed();
        }, "danger"))),
      field("Type", h("select", { onchange: (e) => upd("type", e.target.value, true) }, Object.entries(WIDGET_TYPES).map(([k, m]) => h("option", { value: k, selected: k === t }, m.label)))),
      field("Label", input(w.label, (v) => upd("label", v)), "Templates: {state} {value} {unit} {name} {attr:key}"),
      field("Icon", this.iconButton(w.icon, (v) => upd("icon", v, true))),
      field("Colour (active)", colorInput(w.color || "", (v) => upd("color", v), true)),
    ];
    if (!["clock", "spacer", "nav"].includes(t)) {
      els.push(field("Entity", this.entityInput(w.entity, (v) => upd("entity", v, true)), "Home Assistant entity, mqtt:<topic>, obs:scene|record|stream or local:*"));
      els.push(field("Attribute (optional)", input(w.attribute, (v) => upd("attribute", v)), "Use an attribute instead of the state, e.g. brightness, battery_level"));
    }
    if (["sensor", "gauge", "progress", "graph", "slider", "stepper", "text"].includes(t)) {
      els.push(h("div", { class: "row" }, field("Unit", input(w.unit, (v) => upd("unit", v))), field("Decimals", num("decimals", "auto"))));
    }
    if (usesRange) els.push(h("div", { class: "row" }, field("Min", num("min", "0")), field("Max", num("max", "100")), field("Step", num("step", "1"))));
    if (["button", "toggle", "status", "text", "select"].includes(t)) els.push(field("Sublabel", input(w.sublabel, (v) => upd("sublabel", v))));
    if (["button", "toggle"].includes(t)) els.push(field("Active when value is", input(w.value, (v) => upd("value", v)), "Optional. Highlights the tile when the state/attribute equals this value (e.g. an OBS scene)."));
    if (t === "chip") {
      els.push(field("Group", input(w.group, (v) => upd("group", v))), field("Value", input(w.value, (v) => upd("value", v)), "e.g. the Home Assistant area id (kitchen)"),
        field("Vendor segment ids (optional)", input((w.segments || []).join(","), (v) => upd("segments", v ? v.split(",").map((x) => Number(x.trim())).filter((x) => !Number.isNaN(x)) : undefined)),
          "Roborock room ids for app_segment_clean, comma separated"));
    }
    if (t === "graph") els.push(field("Period", h("select", { onchange: (e) => upd("period", e.target.value, true) }, ["1h", "24h"].map((p) => h("option", { selected: (w.period || "1h") === p }, p)))));
    if (t === "select") els.push(this.optionsEditor(w));
    if (["sensor", "gauge", "progress", "graph"].includes(t)) els.push(this.thresholdsEditor(w));
    if (w.entity) els.push(field("Stale after (s)", num("stale_after_s", "off"), "Mark data stale when not updated for this long (sensors that report periodically)."));
    // actions
    const showActions = !["sensor", "graph", "clock", "battery", "spacer", "text", "status", "gauge", "progress"].includes(t);
    if (showActions) {
      els.push(h("div", { class: "card inner" }, h("h5", {}, t === "momentary" ? "Press action" : "Tap action"),
        this.actionEditor(w.action, (a) => upd("action", a), R.defaultActionFor(w))));
      if (t === "momentary") els.push(h("div", { class: "card inner" }, h("h5", {}, "Release action"), this.actionEditor(w.release_action, (a) => upd("release_action", a))));
      else els.push(h("details", { class: "card inner" }, h("summary", {}, "Long-press action"), this.actionEditor(w.long_action, (a) => upd("long_action", a))));
      els.push(field("Protection", h("select", { onchange: (e) => upd("guard", e.target.value === "none" ? undefined : e.target.value, true) },
        [["none", "None"], ["confirm", "Ask for confirmation"], ["hold", "Hold 1.5 s to activate"]].map(([v, l]) => h("option", { value: v, selected: (w.guard || "none") === v }, l))),
        "Use for disruptive actions such as BLACKOUT."));
      if (w.guard) els.push(field("Confirmation text", input(w.confirm_text, (v) => upd("confirm_text", v))));
      if (w.entity) {
        els.push(h("label", { class: "check" }, h("input", { type: "checkbox", checked: w.expect_state_change !== false, onchange: (e) => upd("expect_state_change", e.target.checked ? undefined : false) }),
          "Wait for the entity state to confirm the action"));
        els.push(field("Confirmation timeout (ms)", num("confirm_timeout_ms", "6000")));
      }
    }
    els.push(h("details", { class: "card inner" }, h("summary", {}, "Dynamic state rules"), this.rulesEditor(w)));
    els.push(h("details", { class: "card inner" }, h("summary", {}, "Show only if supported"), this.visibilityEditor(w)));
    els.push(field("ID", input(w.id, (v) => upd("id", v.replace(/[^A-Za-z0-9_.-]/g, "_")))));
    return h("div", { class: "card" }, els);
  }
  duplicateWidget() {
    const pg = this.page(), w = structuredClone(this.widget());
    w.id = uniqueId(w.id, pg.widgets.map((o) => o.id));
    const [cols, rows] = this.grid();
    for (let y = 0; y < rows; y++)
      for (let x = 0; x < cols; x++)
        if (this.fits(x, y, w.w || 1, w.h || 1, -1)) {
          Object.assign(w, { x, y });
          pg.widgets.push(w);
          this.sel.w = pg.widgets.length - 1;
          return this.changed();
        }
    toast("No free space on this page", "error");
  }

  actionEditor(action, onChange, implicit) {
    const box = h("div", { class: "action" });
    const draw = () => {
      clear(box);
      const a = action;
      box.append(h("select", { onchange: (e) => {
        action = e.target.value ? { type: e.target.value } : undefined;
        for (const f of ACTION_TYPES[e.target.value]?.fields || []) if (f.def !== undefined) action[f.key] = f.def;
        onChange(action);
        draw();
      } }, h("option", { value: "" }, implicit ? `Automatic (${implicit.service})` : "No action"),
        Object.entries(ACTION_TYPES).map(([k, m]) => h("option", { value: k, selected: a?.type === k }, m.label))));
      if (!a) return;
      for (const f of ACTION_TYPES[a.type]?.fields || []) box.append(field(f.key, this.actionField(a, f, () => onChange(a)), f.hint));
      box.append(h("div", { class: "row" }, btn("Test", async () => {
        try {
          const r = await this.app.testAction(a);
          toast(`${r.kind}${r.message ? ": " + r.message : ""}`, r.kind === "failed" || r.kind === "rejected" ? "error" : "ok");
        } catch (e) {
          toast("Test failed: " + e.message, "error");
        }
      }), h("small", { class: "hint" }, this.app.demo?.() ? "Demo mode: nothing is sent to real devices" : "Runs on the real system")));
    };
    draw();
    return box;
  }
  actionField(a, f, commit) {
    const set = (v) => {
      if (v === "" || v === undefined) delete a[f.key];
      else a[f.key] = v;
      commit();
    };
    if (f.kind === "select") return h("select", { onchange: (e) => set(typeof f.options[0] === "number" ? Number(e.target.value) : e.target.value) },
      f.options.map((o) => h("option", { value: o, selected: String(a[f.key] ?? f.def) === String(o) }, String(o))));
    if (f.kind === "bool") return h("input", { type: "checkbox", checked: a[f.key] ?? f.def, onchange: (e) => set(e.target.checked) });
    if (f.kind === "number") return input(a[f.key] ?? "", (v) => set(v === "" ? undefined : Number(v)), "number");
    if (f.kind === "conn") {
      const list = (this.cfg.backends?.[f.list] || []).map((x) => x.id);
      return h("select", { onchange: (e) => set(e.target.value || undefined) }, f.optional ? h("option", { value: "" }, "(absolute URL)") : null,
        list.length ? list.map((id) => h("option", { selected: a[f.key] === id }, id)) : h("option", { value: "" }, `(add a ${f.list} backend first)`));
    }
    if (f.kind === "entity") return this.entityInput(a[f.key], set, f.domain);
    if (f.kind === "json") {
      const ta = h("textarea", { rows: 2, placeholder: f.placeholder, onchange: (e) => {
        const v = e.target.value.trim();
        if (!v) return set(undefined);
        try {
          set(JSON.parse(v));
          ta.classList.remove("invalid");
        } catch {
          if (f.key === "body" || f.key === "payload") return set(v);
          ta.classList.add("invalid");
          toast(`${f.key}: invalid JSON`, "error");
        }
      } });
      ta.value = a[f.key] === undefined ? "" : typeof a[f.key] === "string" ? a[f.key] : JSON.stringify(a[f.key]);
      return ta;
    }
    return input(a[f.key] ?? "", set, "text", f.placeholder);
  }

  optionsEditor(w) {
    const box = h("div", { class: "card inner" }, h("h5", {}, "Options"), h("small", { class: "hint" }, "Leave empty to use the entity's own options (select, input_select, fan presets, vacuum suction)."));
    (w.options || []).forEach((o, i) => {
      const opt = typeof o === "string" ? { label: o, value: o } : o;
      w.options[i] = opt;
      box.append(h("div", { class: "row" }, input(opt.label, (v) => ((opt.label = v), this.changed(false)), "text", "Label"),
        input(opt.value, (v) => ((opt.value = v), this.changed(false)), "text", "Value"),
        btn("\u2715", () => (w.options.splice(i, 1), this.changed()), "danger small")));
      box.append(h("details", {}, h("summary", {}, "Option action"), this.actionEditor(opt.action, (a) => ((opt.action = a), this.changed(false)))));
    });
    box.append(btn("Add option", () => ((w.options = [...(w.options || []), { label: "Option", value: "option" }]), this.changed())));
    return box;
  }
  thresholdsEditor(w) {
    const box = h("div", { class: "card inner" }, h("h5", {}, "Quality thresholds"), h("small", { class: "hint" }, "Value \u2264 max uses that colour/label. Leave max empty for the top band."));
    (w.thresholds || []).forEach((t, i) => box.append(h("div", { class: "row" },
      input(t.max ?? "", (v) => ((t.max = v === "" ? undefined : Number(v)), this.changed(false)), "number", "max"),
      colorInput(t.color || "#2ECC71", (v) => ((t.color = v), this.changed(false))),
      input(t.label, (v) => ((t.label = v || undefined), this.changed(false)), "text", "label"),
      btn("\u2715", () => (w.thresholds.splice(i, 1), this.changed()), "danger small"))));
    box.append(btn("Add band", () => ((w.thresholds = [...(w.thresholds || []), { max: 100, color: "#2ECC71", label: "" }]), this.changed())));
    return box;
  }
  rulesEditor(w) {
    const box = h("div", {}, h("small", { class: "hint" }, "Change label, icon, colour or text when the state matches (a|b alternatives, * = any) or a number is above/below a value."));
    (w.states || []).forEach((r, i) => box.append(h("div", { class: "rule" },
      input(r.state, (v) => ((r.state = v || undefined), this.changed(false)), "text", "state"),
      input(r.above ?? "", (v) => ((r.above = v === "" ? undefined : Number(v)), this.changed(false)), "number", "above"),
      input(r.below ?? "", (v) => ((r.below = v === "" ? undefined : Number(v)), this.changed(false)), "number", "below"),
      colorInput(r.color || "", (v) => ((r.color = v || undefined), this.changed(false)), true),
      input(r.label, (v) => ((r.label = v || undefined), this.changed(false)), "text", "label"),
      input(r.text, (v) => ((r.text = v || undefined), this.changed(false)), "text", "text"),
      this.iconButton(r.icon, (v) => ((r.icon = v), this.changed())),
      btn("\u2715", () => (w.states.splice(i, 1), this.changed()), "danger small"))));
    box.append(btn("Add rule", () => ((w.states = [...(w.states || []), { state: "on" }]), this.changed())));
    return box;
  }
  visibilityEditor(w) {
    const box = h("div", {}, h("small", { class: "hint" }, "Hide (or grey out) the widget when the device does not support it."));
    (w.visible_if || []).forEach((v, i) => {
      const kind = Object.keys(v)[0];
      const body = v[kind];
      const row = h("div", { class: "rule" }, h("select", { onchange: (e) => {
        const k = e.target.value;
        w.visible_if[i] = k === "exists" ? { exists: w.entity || "" } : { [k]: { entity: w.entity || "", ...(k === "feature" ? { bit: 1 } : k === "attr_contains" ? { attr: "", value: "" } : { state: "" }) } };
        this.changed();
      } }, ["exists", "feature", "attr_contains", "state_is", "state_not"].map((k) => h("option", { selected: k === kind }, k))));
      if (kind === "exists") row.append(this.entityInput(body, (x) => ((w.visible_if[i] = { exists: x }), this.changed(false))));
      else {
        row.append(this.entityInput(body.entity, (x) => ((body.entity = x), this.changed(false))));
        if (kind === "feature") row.append(input(body.bit, (x) => ((body.bit = Number(x)), this.changed(false)), "number", "bit mask"));
        if (kind === "attr_contains") row.append(input(body.attr, (x) => ((body.attr = x), this.changed(false)), "text", "attribute"), input(body.value, (x) => ((body.value = x), this.changed(false)), "text", "value"));
        if (kind === "state_is" || kind === "state_not") row.append(input(body.state, (x) => ((body.state = x), this.changed(false)), "text", "state"));
      }
      row.append(btn("\u2715", () => (w.visible_if.splice(i, 1), this.changed()), "danger small"));
      box.append(row);
    });
    box.append(btn("Add condition", () => ((w.visible_if = [...(w.visible_if || []), { exists: w.entity || "" }]), this.changed())),
      h("label", { class: "check" }, h("input", { type: "checkbox", checked: w.hide_when_unsupported === false, onchange: (e) => ((w.hide_when_unsupported = e.target.checked ? false : undefined), this.changed()) }), "Grey out instead of hiding"));
    return box;
  }

  entityInput(value, onChange, domain) {
    const inp = input(value, onChange, "text", domain ? `${domain}.example` : "light.office");
    return h("div", { class: "row" }, inp, btn("Browse", () => this.browseEntities((id) => ((inp.value = id), onChange(id)), domain)));
  }
  browseEntities(pick, domain) {
    const list = h("div", { class: "entity-list" }, "Loading\u2026");
    const search = h("input", { type: "search", placeholder: "Search entities\u2026", autofocus: true });
    const m = modal("Choose an entity", h("div", {}, search, list));
    let seq = 0;
    const load = debounce(async () => {
      const mine = ++seq;
      try {
        const items = await this.app.entities(search.value, domain);
        if (mine !== seq) return;  // a newer search is on its way
        if (!Array.isArray(items)) throw new Error("The deck sent an incomplete entity list. Try again in a moment.");
        clear(list);
        if (!items.length) list.append(h("p", { class: "hint" }, "No matching entities."));
        for (const e of items.slice(0, 300))
          list.append(h("button", { class: "list-item", onclick: () => (pick(e.e), m.close()) }, h("code", {}, e.e), h("span", { class: "muted" }, e.n || ""),
            e.s !== undefined ? h("small", { class: "pill" }, String(e.s) + (e.u ? " " + e.u : "")) : null));
      } catch (err) {
        if (mine === seq) clear(list).append(h("p", { class: "error" }, err.message));
      }
    }, 250);
    search.addEventListener("input", load);
    load();
  }
  iconButton(value, onChange) {
    const c = h("canvas", { width: 48, height: 48, style: { width: "24px", height: "24px" } });
    const ctx = c.getContext("2d");
    ctx.scale(2, 2);
    if (value) drawIcon(ctx, value, 12, 12, 22, "#F2F4F8", "#161A22");
    return h("button", { class: "icon-pick", onclick: () => this.pickIcon(onChange) }, c, value || "none");
  }
  async pickIcon(onChange) {
    const grid = h("div", { class: "icon-grid" });
    const m = modal("Choose an icon", h("div", {}, grid, h("div", { class: "row" }, btn("No icon", () => (onChange(undefined), m.close())),
      btn("Upload PNG\u2026", async () => {
        const f = await pickFile("image/*");
        if (!f) return;
        const name = (prompt("Icon name (letters, digits, - _)", f.name.replace(/\.[^.]+$/, "")) || "").replace(/[^A-Za-z0-9_-]/g, "_").slice(0, 32);
        if (!name) return;
        try {
          const { bytes, mono } = await convertIcon(f, 48);
          await this.app.uploadIcon(name, toBase64(bytes), f);
          toast(`Icon "${name}" uploaded (${mono ? "tintable mask" : "colour"})`, "ok");
          onChange("u:" + name);
          m.close();
        } catch (e) {
          toast("Upload failed: " + e.message, "error");
        }
      }))));
    const names = [...Object.keys(ICONS).sort(), ...(await this.app.userIcons()).map((n) => "u:" + n)];
    for (const n of names) {
      const c = h("canvas", { width: 64, height: 64, style: { width: "32px", height: "32px" } });
      const ctx = c.getContext("2d");
      ctx.scale(2, 2);
      drawIcon(ctx, n, 16, 16, 26, "#F2F4F8", "#161A22");
      grid.append(h("button", { class: "icon-cell", title: n, onclick: () => (onChange(n), m.close()) }, c, h("small", {}, n.replace(/^u:/, "\u2191"))));
    }
  }
}

// ------------------------------------------------------------------ helpers
function btn(label, onclick, cls = "") {
  return h("button", { class: "btn " + cls, onclick, type: "button" }, label);
}
function input(value, onChange, type = "text", placeholder = "") {
  return h("input", { type, value: value ?? "", placeholder, onchange: (e) => onChange(e.target.value) });
}
function colorInput(value, onChange, optional = false) {
  const c = h("input", { type: "color", value: /^#[0-9a-fA-F]{6}$/.test(value) ? value : "#3D8BFF", onchange: (e) => onChange(e.target.value.toUpperCase()) });
  return h("div", { class: "row" }, c, optional ? h("button", { class: "btn small", type: "button", onclick: () => onChange(undefined) }, value ? "clear" : "default") : null);
}
function iconChip(name) {
  const c = h("canvas", { width: 36, height: 36, style: { width: "18px", height: "18px" } });
  const ctx = c.getContext("2d");
  ctx.scale(2, 2);
  drawIcon(ctx, name, 9, 9, 16, "#9AA3B5", "#161A22");
  return c;
}
export function pickFile(accept) {
  return new Promise((res) => {
    const i = h("input", { type: "file", accept, style: { display: "none" }, onchange: () => (res(i.files[0] || null), i.remove()) });
    document.body.append(i);
    i.click();
  });
}
export { btn, input, colorInput };
