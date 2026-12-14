// The simulator's demo backend must never contact the network.
import { test } from "node:test";
import assert from "node:assert/strict";
import { DemoBackend } from "../../web/js/sim.js";

test("demo actions are isolated and simulate ack -> state change", async () => {
  let fetched = 0;
  globalThis.fetch = () => (fetched++, Promise.reject(new Error("network used")));
  const d = new DemoBackend();
  d.failures = false;
  d.setEntities(["vacuum.roborock_s8", "light.office", "sensor.air_quality_pm25"]);
  assert.equal(d.states["vacuum.roborock_s8"].state, "docked");
  assert.equal(d.states["sensor.air_quality_pm25"].attributes.unit_of_measurement, "µg/m³");
  const r = await d.execute({ type: "ha", service: "vacuum.start", target: { entity_id: "vacuum.roborock_s8" } });
  assert.equal(r.kind, "acked");
  assert.equal(d.states["vacuum.roborock_s8"].state, "docked"); // not yet: ack != confirmed
  await new Promise((res) => setTimeout(res, 900));
  d.tick();
  assert.equal(d.states["vacuum.roborock_s8"].state, "cleaning");
  for (const a of [{ type: "osc", target: "x", address: "/a" }, { type: "companion", connection: "main", page: 1, row: 0, column: 0 },
    { type: "http", url: "http://example.invalid/x" }, { type: "mqtt", topic: "a/b", payload: "1" }]) await d.execute(a);
  assert.equal(fetched, 0);
});

test("scripted outage schedule", () => {
  const d = new DemoBackend();
  d.start = Date.now() - 155000;
  assert.equal(d.fault(), "backend");
  d.failures = false;
  assert.equal(d.fault(), null);
});
