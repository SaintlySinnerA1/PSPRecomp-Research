"use strict";
const assert = require("node:assert/strict");
const { cases, id } = require("./differential_cases.js");
const { run, parse, compare, words } = require("../tools/test/differential.js");

const suite = cases(25);
assert.deepEqual(suite, cases(25));
assert.notDeepEqual(suite, cases(26));
const key = v => [v.input.pc, v.region, v.vector].join("/");
assert.equal(new Set(suite.map(key)).size, suite.length);

// Alter the operand actually passed to the compiled function, retaining
// the original expected answer. The first difference must be the return.
const vector = suite.find(v => v.name === "integer" && v.vector === 0);
const altered = structuredClone(vector);
altered.input.gpr[4]++;
const good = run(process.argv[2], [vector], false);
const bad = run(process.argv[2], [altered], false);
const report = compare([vector], bad, good, false);
assert.deepEqual(report.changed, ["integer"]);
assert.equal(report.failures.length, 1);
assert.equal(report.failures[0].candidate.field, "gpr[2]");
assert.equal(report.failures[0].baseline, null);
assert.deepEqual(report.failures[0].change, report.failures[0].candidate);
const shared = compare([vector], bad, bad, false);
assert.deepEqual(shared.changed, []);
assert.equal(shared.failures.length, 1);
assert.equal(compare([vector], good, bad, false).failures[0].candidate, null);

// Check bit comparisons in every bank, including preserved lanes and
// negative zero, and changes that only an ordered write trace reveals.
const sample = suite.find(v => v.name === "overwrite");
const expected = sample.expected;
for (const [field, mutate] of [
  ["pc", s => s.pc++], ["lo", s => s.lo = 0], ["hi", s => s.hi = 0],
  ["fcr31", s => s.fcr31++], ["fpr[0]", s => s.fpr[0] = 0],
  ["vfpu[127]", s => s.vfpu[127] = 0], ["ctrl[7]", s => s.ctrl[7] = 0],
  ["memory[7]", s => s.memory[7] = 0],
  ["writes[0]", s => s.writes.reverse()], ["writes[1]", s => s.writes.pop()],
  ["writes[2]", s => s.writes.push(s.writes[1])]
]) {
  const state = structuredClone(expected);
  mutate(state);
  const actual = { values: words(state), writes: state.writes };
  assert.equal(compare([sample], [actual], undefined, true).failures[0].candidate.field, field);
}

const line = "case 0\nstate " + good[0].values.join(" ") + "\n";
const log = "diff1 " + id + "\n" + line;
assert.deepEqual(parse(log, 1, false), good);
assert.throws(() => parse(log.replace(id, "old"), 1, false), /program/);
assert.throws(() => parse(log, 2, false), /Missing/);
assert.throws(() => parse(log + line, 2, false), /order/);
assert.throws(() => parse(log + line, 1, false), /trailing/);
assert.throws(() => parse(log.replace("state ", "state NaN "), 1, false), /Bad state/);
assert.throws(() => parse(log.replace("state", "[watch-write]\nstate"), 1, true), /trace/);
assert.throws(() => compare([sample], good, [], false), /Incomplete/);
assert.throws(() => compare([], [], [], false), /Incomplete/);
