"use strict";
// Compare compiled synthetic PSP functions with independent reference results
// and optionally with a second build. A matching pair alone cannot pass.
const { spawnSync } = require("node:child_process");
const { resolve } = require("node:path");
const { parseArgs } = require("node:util");
const synthetic = require("../../tests/differential_cases.js");

const fields = ["pc", "hi", "lo", "fcr31"];
for (const [name, count] of Object.entries({ gpr: 32, fpr: 32, vfpu: 128, ctrl: 16 }))
  for (let i = 0; i < count; ++i) fields.push(name + "[" + i + "]");
const fieldCount = p => fields.length + (p.memoryWords ?? 8);
const hex = x => "0x" + x.toString(16).padStart(8, "0");

function words(s, program = synthetic) {
  const values = [s.pc, s.hi, s.lo, s.fcr31, ...s.gpr, ...s.fpr, ...s.vfpu, ...s.ctrl, ...s.memory];
  if (values.length !== fieldCount(program) || values.some(v => (v >>> 0) !== v)) throw Error("Invalid state");
  return values;
}

function parse(output, count, watched, program = synthetic) {
  const lines = output.trimEnd().split(/\r?\n/);
  let pos = 0;
  if (lines[pos++] !== "diff1 " + program.id) throw Error("Wrong program or protocol. Rebuild the runner.");
  const results = [];
  for (let i = 0; i < count; ++i) {
    if (lines[pos++] !== "case " + i) throw Error("Missing or out-of-order case " + i);
    const writes = [];
    while (lines[pos]?.startsWith("[watch-write]")) {
      const match = / address=(0x[\da-f]+) size=(1|2|4) old=(0x[\da-f]+) new=(0x[\da-f]+)$/i.exec(lines[pos++]);
      if (!watched || !match) throw Error("Unexpected write trace in case " + i);
      writes.push(match.slice(1).map(Number));
    }
    const row = lines[pos++]?.split(" ");
    if (row?.shift() !== "state" || row.length !== fieldCount(program) ||
        !row.every(v => /^\d+$/.test(v) && Number(v) <= 0xffffffff))
      throw Error("Bad state in case " + i);
    results.push({ values: row.map(Number), writes });
  }
  if (pos !== lines.length) throw Error("Unexpected trailing results");
  return results;
}

function run(binary, vectors, watched, program = synthetic) {
  const env = { ...process.env };
  for (const k of Object.keys(env)) if (/^PSPRECOMP_/i.test(k)) delete env[k];
  if (watched) {
    env.PSPRECOMP_WATCH_WRITE = "0x04000000";
    env.PSPRECOMP_WATCH_WRITE_SIZE = "0x05000000";
  }
  const input = (program === synthetic ? "" : program.id + "\n") + vectors.map(({ input }, i) => {
    const row = words(input, program);
    if (program !== synthetic) row.splice(fields.length, 0, input.address);
    if (program.overlays) row.splice(fields.length + 1, 0, input.overlay);
    return i + " " + row.join(" ");
  }).join("\n") + "\n";
  const r = spawnSync(resolve(binary), [], { env, input, encoding: "utf8",
    timeout: 20000, maxBuffer: 8 * 1024 * 1024, windowsHide: true });
  if (r.error) throw r.error;
  if (r.status !== 0) {
    const at = Number(/^case (\d+):/m.exec(r.stderr)?.[1]);
    const v = vectors[at];
    const label = v ? v.name + " " + hex(v.input.pc) + " " + v.region + " vector " + v.vector : binary;
    throw Error(label + " failed: " + (r.stderr || r.signal || r.status));
  }
  return parse(r.stdout, vectors.length, watched, program);
}

function firstDifference(expected, actual) {
  for (const [i, value] of expected.values.entries()) {
    if (value !== actual.values[i])
      return { field: fields[i] ?? "memory[" + (i - fields.length) + "]", expected: hex(value), actual: hex(actual.values[i]) };
  }
  for (let i = 0; i < Math.max(expected.writes.length, actual.writes.length); ++i) {
    const a = expected.writes[i]?.map(hex) ?? null, b = actual.writes[i]?.map(hex) ?? null;
    if (JSON.stringify(a) !== JSON.stringify(b)) return { field: "writes[" + i + "]", expected: a, actual: b };
  }
  return null;
}

function compare(vectors, candidate, baseline, watched, program = synthetic) {
  if (!vectors.length || candidate.length !== vectors.length || (baseline && baseline.length !== vectors.length))
    throw Error("Incomplete comparison");
  const failures = [], changed = new Set();
  vectors.forEach(({ input, name, overlay, vector, region, expected }, i) => {
    const reference = { values: words(expected, program), writes: watched ? expected.writes : [] };
    const diff = firstDifference(reference, candidate[i]);
    const before = baseline && firstDifference(reference, baseline[i]);
    const delta = baseline && firstDifference(baseline[i], candidate[i]);
    if (delta) changed.add(name);
    if (diff || before) failures.push({ name, overlay, pc: hex(input.pc), vector, region,
      candidate: diff, baseline: before, change: delta });
  });
  return { functions: new Set(vectors.map(v => v.name)).size, cases: vectors.length,
    watched, changed: baseline ? [...changed] : null, failures };
}

module.exports = { run, parse, compare, words };
if (require.main === module) {
  try {
    const { values, positionals } = parseArgs({ allowPositionals: true, options: {
      overlays: { type: "boolean" }, game: { type: "string" }, baseline: { type: "string" },
      seed: { type: "string", default: "25" },
      watched: { type: "boolean", default: false }, json: { type: "boolean" }
    } });
    if (positionals.length !== 1 || values.baseline === "" || (values.overlays && !values.game))
      throw Error("Usage: differential.js [--game profile [--overlays]] [--baseline runner] [--seed uint32] [--watched] [--json] runner");
    const seed = Number(values.seed);
    if (!/^\d+$/.test(values.seed) || (seed >>> 0) !== seed) throw Error("Expected a uint32 seed");
    const program = values.game === undefined ? synthetic :
      require("../../tests/game_differential.js").program(values.game, values.overlays);
    const vectors = program.cases(seed);
    const candidate = run(positionals[0], vectors, values.watched, program);
    const baseline = values.baseline && run(values.baseline, vectors, values.watched, program);
    const report = { program: program.id, game: values.game, overlays: values.overlays, seed,
      ...compare(vectors, candidate, baseline, values.watched, program) };
    if (values.json) console.log(JSON.stringify(report, null, 2));
    else {
      console.log(report.functions + " functions, " + report.cases + " cases, seed " + seed +
        ", watched=" + report.watched + ", failures=" + report.failures.length);
      if (baseline) console.log("Changed functions: " + (report.changed.join(", ") || "none"));
      for (const failure of report.failures.slice(0, 8)) console.error(JSON.stringify(failure));
      if (report.failures.length > 8) console.error("Use --json for all failures");
    }
    if (report.failures.length) process.exitCode = 1;
  } catch (error) {
    console.error(error.message);
    process.exitCode = 2;
  }
}
