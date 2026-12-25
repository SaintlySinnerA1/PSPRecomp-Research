"use strict";
const assert = require("node:assert/strict");
const { program } = require("../../../tests/game_differential.js");
const { run, compare } = require("../../../tools/test/differential.js");
const p = program("mhfu", true);
const vectors = p.cases(25);
const a = vectors.find(v => v.overlay === "stage066");
const b = vectors.find(v => v.overlay === "stage139");
assert.equal(a.input.pc, b.input.pc);
assert.notEqual(a.expected.gpr[2], b.expected.gpr[2]);

// Keep every input bit identical except the overlay selection. Switching
// back must restore A, and staying on A for B must be detectable.
const middle = structuredClone(a);
middle.input.overlay = b.input.overlay;
middle.name = b.name;
middle.overlay = b.overlay;
middle.expected.gpr[2] = b.expected.gpr[2];
const planned = [a, middle, a];
assert.equal(process.argv.length, 4);
for (const binary of process.argv.slice(2)) {
  const actual = run(binary, planned, false, p);
  assert.deepEqual(compare(planned, actual, undefined, false, p).failures, []);
  const stale = run(binary, [a, a, a], false, p);
  const diff = compare(planned, stale, actual, false, p);
  assert.deepEqual(diff.changed, [b.name]);
  assert.equal(diff.failures.length, 1);
  assert.equal(diff.failures[0].candidate.field, "gpr[2]");
  assert.equal(diff.failures[0].overlay, b.overlay);
  const invalid = structuredClone(a);
  invalid.input.overlay = p.overlays.game_task.index;
  assert.throws(() => run(binary, [invalid], false, p), /Unknown overlay entry/);
}
