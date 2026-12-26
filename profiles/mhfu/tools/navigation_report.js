#!/usr/bin/env node
// Check one complete controller walk per log pair. Never advance the
// expected route on a walker message alone.
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { parseArgs } = require("node:util");
const { validate, profiles } = require("../../../tools/test/scene_differential");
const { select, plan } = require("../test/navigation_cases");

const first = 12990, interval = 30; // Last sample before the u13000 release.
function observe(c, lines) {
  const visits = [], claims = [], notes = [];
  let owner = "-", active, next = first, pending;
  for (const line of lines) {
    if (line.startsWith("[ovl] stage:")) {
      const m = /^\[ovl\] stage: (-|stage\d{3}) -> (stage\d{3})$/.exec(line);
      if (!m || m[1] !== owner || m[2] === owner) throw Error("Broken stage history");
      owner = m[2];
      if (active) {
        if (pending || active.samples < 2) throw Error("Unconfirmed stage before reload");
        pending = { area: Number(owner.slice(5)), since: next };
      }
    }
    if (line.startsWith("[mhfu] pos frame")) {
      const m = /^\[mhfu\] pos frame (\d+) area (\d+) \((-?\d+), (-?\d+), (-?\d+)\)/.exec(line);
      if (!m) throw Error("Malformed hunter position");
      const [, frame, area, ...xyz] = m.map(Number);
      if (frame < first && !active) continue;
      if (frame !== next || frame > c.stop) throw Error("Expected hunter sample at " + next);
      next += interval;
      if (!active && (area !== c.camp || Number(owner.slice(5)) !== c.camp))
        throw Error("Unexpected starting camp at " + first);
      // A streamed overlay may precede the hunter for a few samples.
      if (pending && frame - pending.since > 90) throw Error("Hunter did not follow stage load");
      if (!active || area === pending?.area) {
        active = { area, frame, entry: xyz, samples: 0 };
        visits.push(active);
        pending = undefined;
      }
      if (area !== active.area) throw Error("Hunter changed area without matching overlay");
      active.samples++;
      active.last = xyz;
    }
    if (!active) continue;
    const log = /^\[(walk|nav)\] vblank=(\d+) (.*)$/.exec(line);
    if (!log) continue;
    const [, source, tick, message] = log, frame = Number(tick);
    if (frame < first || frame > c.stop) throw Error("Diagnostic outside walk");
    const claim = /^took the exit to area (\d+)\b/.exec(message);
    if (source === "walk" && claim) claims.push({ frame, area: Number(claim[1]) });
    else if (/^(no exit to area |no route from |stuck at |could not climb |no progress at )/.test(message))
      notes.push({ frame, message });
  }
  if (!active || next <= c.stop || active.samples < 2 || pending) throw Error("Incomplete hunter or stage history");
  return { visits, claims, notes };
}

function assess(c, trace) {
  const { visits, claims, notes } = trace;
  const targets = c.walk.split(";").filter(t => /^x\d+$/.test(t)).map(t => Number(t.slice(1)));
  const blocked = c.blocked ? targets.pop() : null;
  const route = [c.camp, ...targets];
  // Pair reports only within the hand-off window. A later x token can
  // claim the current area again even when nothing has moved.
  const unused = new Set(claims);
  const crossings = [];
  let failure;
  for (let i = 1; i < visits.length; i++) {
    const { frame, area } = visits[i], from = visits[i - 1].area;
    const claim = claims.find(x => unused.has(x) && x.area === area &&
      x.frame >= frame - interval && x.frame <= frame + 180);
    unused.delete(claim);
    if (failure) continue;
    if (area !== route[i] || !claim) {
      failure = { kind: area !== route[i] ? "unexpected area" : "unacknowledged crossing",
        from, to: route[i] ?? blocked, actual: area, frame };
    } else {
      crossings.push({ from, to: area, frame, acknowledged: claim.frame });
    }
  }
  const unmatched = [...unused], stray = unmatched[0];
  let index = crossings.length;
  if (!failure && stray && crossings.length === targets.length) {
    index = visits.findLastIndex(v => v.frame <= stray.frame);
    const from = visits[index].area;
    failure = { kind: "unsupported exit claim", frame: stray.frame, from, to: stray.area };
  }
  const at = visits[index];
  const since = crossings[index - 1]?.acknowledged ?? first;
  const diagnostics = notes.filter(n => n.frame >= since && (!failure || n.frame <= failure.frame));
  if (!failure && index < targets.length) {
    failure = { kind: "stalled", from: at.area, to: targets[index], frame: c.stop };
  }
  if (!failure && blocked !== null &&
      !diagnostics.some(n => n.message === "no exit to area " + blocked + " here")) {
    failure = { kind: "missing denial", from: at.area, to: blocked, frame: c.stop };
  }
  return { name: c.name, map: c.map, save: c.save, card: c.card, stop: c.stop, walk: c.walk,
    route, blocked, observed: visits.map(v => v.area), crossings, unmatched, passed: !failure,
    failure: failure ? { ...failure, enteredFrom: visits[index - 1]?.area ?? null,
      enteredAt: at.frame, entry: at.entry, last: at.last, diagnostics } : null };
}

function compare(before, after) {
  if (before.name !== after.name || before.walk !== after.walk || before.stop !== after.stop ||
      JSON.stringify(before.config) !== JSON.stringify(after.config) || before.saveHash !== after.saveHash)
    throw Error("Different inputs or render configuration");
  const delta = after.crossings.length - before.crossings.length;
  const change = before.passed !== after.passed ? (after.passed ? "fixed" : "regressed") :
    delta > 0 ? "advanced" : delta < 0 ? "failed earlier" :
    ["kind", "from", "to", "actual"].some(k => before.failure?.[k] !== after.failure?.[k]) ? "changed" : "unchanged";
  return { change, delta, previous: before.failure, previousUnmatched: before.unmatched };
}

function readRun(dir, tag, c) {
  const base = tag === undefined ? c.name : tag + "-" + c.name;
  const read = ext => fs.readFileSync(path.join(dir, base + ext), "utf8");
  let saveHash;
  if (tag !== undefined) {
    const inputs = JSON.parse(read(".inputs.json"));
    if (inputs.signature !== c.signature || !/^[a-f0-9]{64}$/.test(inputs.saveHash)) throw Error("Invalid input record");
    saveHash = inputs.saveHash;
  }
  const err = read(".err");
  const out = read(".out");
  if (/native error:/i.test(err) || /native error:/i.test(out)) throw Error("Native error");
  const trace = validate({ image: profiles.mhfu.image, observe }, { ...c, async: true }, out, err);
  return { ...assess(c, trace), config: trace.config, saveHash };
}

function describe(r) {
  const label = (r.passed ? "PASS" : "FAIL") + (r.comparison ? " " + r.comparison.change : "");
  const count = r.crossings.length + "/" + (r.route.length - 1);
  const lines = [r.name + " [" + label + "] map " + r.map + " | " + count + " | " + r.observed.join(" -> ")];
  if (r.comparison?.previous) {
    const prev = r.comparison.previous;
    lines.push("  previous " + prev.kind + " | " + prev.from + " -> " + (prev.to ?? "stay"));
  }
  if (r.failure) {
    const f = r.failure;
    lines.push("  " + f.kind + " at " + f.frame + " | " + f.from + " -> " + (f.to ?? "stay") +
      (f.actual === undefined ? "" : " | observed " + f.actual) +
      " | entered at " + f.enteredAt + " (" + f.entry + "), last (" + f.last + ")");
    for (const n of f.diagnostics.slice(0, 3)) lines.push("  " + n.frame + " " + n.message);
  } else if (r.blocked !== null) lines.push("  confirmed no exit to " + r.blocked);
  for (const x of r.unmatched) lines.push("  unconfirmed claim at " + x.frame + " for " + x.area);
  return lines.join("\n");
}

function run(args) {
  const { positionals, values: v } = parseArgs({ args, allowPositionals: true, options: {
    tag: { type: "string" }, baseline: { type: "string" }, case: { type: "string", multiple: true },
    json: { type: "boolean" }
  } });
  if (positionals.length !== 1 || [v.tag, v.baseline].some(s => s !== undefined && !/^[\w-]+$/.test(s)) ||
      (v.baseline && (!v.tag || v.baseline.toLowerCase() === v.tag.toLowerCase())))
    throw Error("Expected RUNS [--tag NAME [--baseline OTHER]] [--case NAME ...] [--json]");
  const results = select(v.case ?? []).map(name => {
    const c = plan(name);
    try {
      const result = readRun(positionals[0], v.tag, c);
      if (v.baseline) result.comparison = compare(readRun(positionals[0], v.baseline, c), result);
      return result;
    } catch (e) { throw Error(name + " " + e.message); }
  });
  console.log(v.json ? JSON.stringify({ tag: v.tag, baseline: v.baseline, results }, null, 2) :
    results.map(describe).join("\n"));
  return results.every(r => r.passed) ? 0 : 1;
}

module.exports = { observe, assess, compare, readRun, describe, run };
if (require.main === module) {
  try { process.exitCode = run(process.argv.slice(2)); }
  catch (error) { console.error(error.message); process.exitCode = 2; }
}
