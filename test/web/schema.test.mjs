import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { validateConfig, newWidget } from "../../web/js/schema.js";
import { DEFAULT_CONFIG } from "../../web/js/gen/default-config.js";

const examples = new URL("../../examples/configs/", import.meta.url);

test("all example configurations are valid", () => {
  const files = readdirSync(examples).filter((f) => f.endsWith(".json"));
  assert.ok(files.length >= 1);
  for (const f of files) {
    const cfg = JSON.parse(readFileSync(new URL(f, examples)));
    const errors = validateConfig(cfg).filter((i) => i.level === "error");
    assert.deepEqual(errors, [], f);
  }
});

test("embedded default equals examples/configs/default.json", () => {
  assert.deepEqual(DEFAULT_CONFIG, JSON.parse(readFileSync(new URL("default.json", examples))));
});

test("invalid configurations are rejected", () => {
  const base = () => ({ schema: 1, backends: { companion: [{ id: "main", host: "h", port: 8000 }] },
    profiles: [{ id: "p", pages: [{ id: "a", layout: "3x2", widgets: [] }] }] });
  const errs = (cfg) => validateConfig(cfg).filter((i) => i.level === "error").map((i) => i.message).join("|");
  let c = base();
  c.profiles[0].pages[0].widgets = [{ id: "a", type: "button", x: 0, y: 0, w: 2 }, { id: "b", type: "button", x: 1, y: 0 }];
  assert.match(errs(c), /overlaps/);
  c = base();
  c.profiles[0].pages[0].widgets = [{ id: "a", type: "rocket" }];
  assert.match(errs(c), /unknown widget type/);
  c = base();
  c.profiles[0].pages[0].widgets = [{ id: "a", type: "button", action: { type: "companion", connection: "nope", page: 1, row: 0, column: 0 } }];
  assert.match(errs(c), /unknown Companion connection/);
  c = base();
  c.profiles[0].pages[0].widgets = [{ id: "a", type: "button", action: { type: "delay", ms: 10 } }];
  assert.match(errs(c), /only allowed inside a sequence/);
  c = base();
  c.profiles[0].pages[0].widgets = [{ id: "a", type: "sensor", entity: "sensor.x", thresholds: [{ max: 50, color: "#00FF00" }, { max: 10, color: "#FF0000" }] }];
  assert.match(errs(c), /ascending/);
  c = base();
  c.schema = 99;
  assert.match(errs(c), /newer firmware/);
  c = base();
  c.profiles[0].pages[0].hidden = true;
  assert.match(errs(c), /visible/);
});

test("new widgets are valid by construction", () => {
  for (const t of ["button", "toggle", "sensor", "slider", "nav", "chip", "clock", "battery", "graph", "select", "stepper"]) {
    const cfg = { schema: 1, profiles: [{ id: "p", pages: [{ id: "a", layout: "1x1", widgets: [newWidget(t, 0, 0)] }] }] };
    const errors = validateConfig(cfg).filter((i) => i.level === "error");
    assert.deepEqual(errors, [], t);
  }
});
