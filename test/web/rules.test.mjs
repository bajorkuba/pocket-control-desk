// Same cases as test/native/tests/test_rules_codec.cpp (behavioural parity).
import { test } from "node:test";
import assert from "node:assert/strict";
import * as R from "../../web/js/rules.js";

test("thresholds and state rules", () => {
  const t = [{ max: 9, label: "Good" }, { max: 35.4, label: "Moderate" }, { label: "Bad" }];
  assert.equal(R.thresholdFor(t, 3).label, "Good");
  assert.equal(R.thresholdFor(t, 9).label, "Good");
  assert.equal(R.thresholdFor(t, 20).label, "Moderate");
  assert.equal(R.thresholdFor(t, 999).label, "Bad");
  const rules = [{ state: "paused|idle", label: "Resume" }, { above: 1000, label: "High" }];
  assert.equal(R.matchRule(rules, "idle", null), rules[0]);
  assert.equal(R.matchRule(rules, "1200", 1200), rules[1]);
  assert.equal(R.matchRule(rules, "900", 900), null);
});

test("active states per domain", () => {
  assert.ok(R.isActiveState("light.a", "on"));
  assert.ok(!R.isActiveState("light.a", "off"));
  assert.ok(R.isActiveState("cover.a", "open"));
  assert.ok(R.isActiveState("vacuum.r", "cleaning"));
  assert.ok(!R.isActiveState("vacuum.r", "docked"));
  assert.ok(R.isActiveState("mqtt:x", "ON"));
});

test("values never invent data", () => {
  const w = { entity: "sensor.t", decimals: 1 };
  const st = { known: true, state: "21.456", attributes: { unit_of_measurement: "°C", friendly_name: "Office" } };
  assert.equal(R.widgetValueText(w, st), "21.5");
  assert.equal(R.expandTemplate("{name}: {value}{unit}", w, st), "Office: 21.5°C");
  assert.equal(R.widgetValueText(w, { ...st, state: "unavailable" }), R.DASH);
  assert.equal(R.widgetValueText(w, undefined), R.DASH);
  assert.equal(R.formatNumber(-0.04, 1), "0.0");
  assert.equal(R.formatNumber(1250, -1), "1250");
});

test("capability visibility", () => {
  const states = { "vacuum.r": { known: true, state: "docked", attributes: { supported_features: 12316 } }, "select.mop": { missing: true } };
  assert.equal(R.evaluateVisibility({ visible_if: [{ feature: { entity: "vacuum.r", bit: 8192 } }] }, states), "visible");
  assert.equal(R.evaluateVisibility({ visible_if: [{ feature: { entity: "vacuum.r", bit: 32 } }] }, states), "hidden");
  assert.equal(R.evaluateVisibility({ hide_when_unsupported: false, visible_if: [{ feature: { entity: "vacuum.r", bit: 32 } }] }, states), "disabled");
  assert.equal(R.evaluateVisibility({ visible_if: [{ exists: "select.mop" }] }, states), "hidden");
  assert.equal(R.evaluateVisibility({ visible_if: [{ exists: "select.unknown_yet" }] }, states), "visible");
});

test("implicit actions and placeholders", () => {
  assert.equal(R.defaultActionFor({ type: "toggle", entity: "light.office" }).service, "light.toggle");
  assert.equal(R.defaultActionFor({ type: "toggle", entity: "lock.front" }), null);
  assert.equal(R.defaultActionFor({ type: "select", entity: "vacuum.r", attribute: "fan_speed" }).service, "vacuum.set_fan_speed");
  const a = R.expandPlaceholders({ data: { cleaning_area_id: "${group:rooms}", b: "${value}", label: "lvl ${value}%" } },
    { value: 128, group: (g, seg) => (seg ? [16, 17] : ["kitchen", "office"]) });
  assert.deepEqual(a.data.cleaning_area_id, ["kitchen", "office"]);
  assert.equal(a.data.b, 128);
  assert.equal(a.data.label, "lvl 128%");
  assert.throws(() => R.expandPlaceholders({ x: "${group:none}" }, { group: () => [] }), /nothing selected/);
  const sec = R.expandPlaceholders({ h: "Bearer ${secret:tok}" }, {});
  assert.equal(sec.h, "Bearer ${secret:tok}"); // secrets are resolved on the device only
});

test("slider quantisation", () => {
  const w = { min: 0, max: 255, step: 5 };
  assert.equal(R.sliderValue(w, 0.5), 130);
  assert.equal(R.sliderValue(w, 1.2), 255);
  assert.equal(R.sliderValue(w, -1), 0);
  assert.ok(Math.abs(R.sliderFraction(w, 51) - 0.2) < 1e-9);
});
