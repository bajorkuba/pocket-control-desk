// Parity: the browser layout must match the firmware layout pixel for pixel.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { cellRect, hitTest, LAYOUTS, pageGrid } from "../../web/js/rules.js";

const golden = JSON.parse(readFileSync(new URL("./layout_golden.json", import.meta.url)));

test("cellRect matches the C++ golden values", () => {
  let n = 0;
  for (const [key, [x, y, w, h]] of Object.entries(golden)) {
    const [grid, pos] = key.split(":");
    const [cols, rows] = grid.split("x").map(Number);
    const [cx, cy] = pos.split(",").map(Number);
    assert.deepEqual(cellRect(cols, rows, cx, cy), { x, y, w, h }, key);
    n++;
  }
  assert.ok(n > 40);
});

test("layout presets", () => {
  assert.deepEqual(LAYOUTS["4+1"], [2, 3]);
  assert.deepEqual(pageGrid({ layout: "sensor" }), [4, 3]);
  assert.deepEqual(pageGrid({ layout: "3x2", columns: 4 }), [4, 2]);
  assert.deepEqual(pageGrid({ kind: "settings" }), [4, 3]);
});

test("hit test ignores gaps and the status bar", () => {
  const page = { layout: "2x2" };
  const ws = [{ x: 0, y: 0 }, { x: 1, y: 1 }];
  assert.equal(hitTest(page, ws, 20, 40), 0);
  assert.equal(hitTest(page, ws, 300, 230), 1);
  assert.equal(hitTest(page, ws, 100, 5), -1);
});
