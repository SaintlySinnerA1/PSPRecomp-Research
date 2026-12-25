"use strict";
// Summarize the host's frame-time log. Keep wall time separate from GE
// worker time and the nested diagnostic counters. These can overlap.
const fs = require("node:fs");
const path = require("node:path");
const { parseArgs } = require("node:util");

function parse(log) {
  const rows = new Map();
  const required = {
    "frame-time": ["frame_us"],
    "texture-reserve": ["side", "us", "hits", "n64", "n128"],
    "ge-phase": ["draws", "texupload_us"],
    "gpu-time": ["tex_uploads"]
  };
  for (const line of log.split(/\r?\n/)) {
    const match = /^\[(frame-time|ge-phase|gpu-time|texture-reserve)\] (.*)$/.exec(line);
    if (!match) continue;
    const [, kind, data] = match;
    const values = Object.fromEntries([...data.matchAll(/(?:^| )(\w+)=(-?\d+)(?= |$)/g)]
      .map(m => [m[1], Number(m[2])]));
    for (const key of ["vblank", ...required[kind]]) {
      if (!Number.isSafeInteger(values[key]) || values[key] < 0)
        throw Error("Invalid or missing " + key + " in " + kind);
    }
    const n = values.vblank;
    const row = rows.get(n) || {};
    if (row[kind]) throw Error("Duplicate " + kind + " at vblank " + n);
    row[kind] = values;
    rows.set(n, row);
  }
  return rows;
}

function distribution(values) {
  if (!values.length) return null;
  const a = values.slice().sort((x, y) => x - y);
  const percentile = p => a[Math.ceil(a.length * p) - 1];
  return { count: a.length, p50: percentile(.5), p95: percentile(.95),
    p99: percentile(.99), max: a[a.length - 1] };
}

// A complete trace starts empty. If stock changes cannot be explained by
// hits and preparation (e.g. pressure released blocks), keep only the totals.
function reserveSummary(rows, keys, start, end) {
  let previous64 = 0, previous128 = 0, trusted = true;
  const bySize = { prepared64: 0, prepared128: 0, taken64: 0, taken128: 0 };
  const events = [];
  for (const n of keys) {
    const e = rows.get(n)["texture-reserve"];
    if (!e || n > end) continue;
    if (![0, 64, 128].includes(e.side)) throw Error("Invalid prepared side");
    const used64 = previous64 + Number(e.side === 64) - e.n64;
    const used128 = previous128 + Number(e.side === 128) - e.n128;
    if (used64 < 0 || used128 < 0 || used64 + used128 !== e.hits) trusted = false;
    previous64 = e.n64;
    previous128 = e.n128;
    if (n < start) continue;
    events.push(e);
    if (e.side) bySize["prepared" + e.side]++;
    bySize.taken64 += used64;
    bySize.taken128 += used128;
  }
  const prepared = events.filter(e => e.side);
  const last = events.at(-1);
  return { events, reserve: last ? {
    prepared: prepared.length, taken: events.reduce((s, e) => s + e.hits, 0),
    by_size: trusted ? bySize : null,
    prep_us: distribution(prepared.map(e => e.us)),
    total_prep_us: prepared.reduce((s, e) => s + e.us, 0),
    last_event: last.vblank, remaining64: last.n64, remaining128: last.n128
  } : null };
}

// The host computes list_us by subtraction. It includes untimed work
// inside render_ge_primitive as well as display-list interpretation.
function geSummary(pictures) {
  const fields = ["ge_us", "ge_commands", "draws", "verts", "setup_us",
    "texupload_us", "vdecode_us", "stage_us", "triprep_us", "accum_us",
    "pixel_us", "list_us"];
  const complete = pictures.filter(p => fields.every(k => Number.isSafeInteger(p[k])));
  if (!complete.length) throw Error("No complete GE phase groups in range");
  const sum = key => complete.reduce((total, p) => total + p[key], 0);
  const draws = sum("draws");
  const gpu = complete.filter(p => Number.isSafeInteger(p.tex_uploads));
  const perPicture = {};
  for (const field of fields) {
    const name = field === "list_us" ? "unaccounted_us" : field;
    perPicture[name] = distribution(complete.map(p => p[field]));
  }
  return {
    groups: complete.length, incomplete_groups: pictures.length - complete.length,
    draws, verts: sum("verts"), ge_commands: sum("ge_commands"),
    vertices_per_draw: draws ? sum("verts") / draws : null,
    groups_with_upload_counts: gpu.length,
    groups_without_uploads: gpu.filter(p => p.tex_uploads === 0).length,
    per_picture: perPicture
  };
}

function analyze(log, { span = 1, start = 1, end, budget = Math.floor(span * 1e6 / 60), top = 5, ge = false, workload = false, reserveOnly = false } = {}) {
  const rows = parse(log);
  const keys = [...rows.keys()].sort((x, y) => x - y);
  end ??= keys.at(-1);
  if (!keys.length) throw Error("No timing records");
  if (![1, 2, 3].includes(span) || ![start, end, budget, top].every(Number.isSafeInteger) ||
      start < 0 || start > end || budget < 1 || top < 0)
    throw Error("Expected a valid vblank range, span 1, 2 or 3 and a positive budget");
  const { events, reserve } = reserveSummary(rows, keys, start, end);
  const pictures = [];
  if (reserveOnly) {
    if (ge || workload) throw Error("--ge and --workload require frame timing, incompatible with --reserve-only");
    if (!reserve) throw Error("No reserve events in range");
    return { summary: { start, end, reserve }, pictures, events };
  }
  for (const n of keys) {
    if (n < start || n > end) continue;
    if ((n - start) % span || n + span - 1 > end) continue;
    const group = Array.from({ length: span }, (_, i) => rows.get(n + i));
    if (!group.every(r => r?.["frame-time"])) continue;
    const picture = { vblank: n };
    // Never treat a missing diagnostic as a measured zero.
    for (const [kind, fields] of Object.entries({
      "frame-time": ["frame_us", "ge_us", "ge_async_wait_us", "present_us", "io_us", "hooks_us", "ge_calls"],
      "ge-phase": ["draws", "texupload_us", "setup_us", "accum_us", "list_us",
        "verts", "ge_commands", "vdecode_us", "stage_us", "triprep_us", "pixel_us"],
      "gpu-time": ["tex_uploads", "tex_evictions", "fence_us", "game_draws", "game_tris"]
    })) {
      for (const field of fields) {
        if (group.every(r => Number.isSafeInteger(r[kind]?.[field])))
          picture[field] = group.reduce((sum, r) => sum + r[kind][field], 0);
      }
    }
    const samples = group.map(r => r["texture-reserve"]).filter(Boolean);
    if (samples.length) {
      picture.prep_us = samples.reduce((s, e) => s + (e.side ? e.us : 0), 0);
      picture.reserve_hits = samples.reduce((s, e) => s + e.hits, 0);
    }
    pictures.push(picture);
  }
  if (!pictures.length) throw Error("No complete frame-time samples in range");
  const slow = pictures.filter(p => p.frame_us > budget);
  if (reserve) {
    reserve.slow_with_prep = slow.filter(p => p.prep_us > 0).length;
    reserve.within_budget_if_subtracted = slow.filter(p => p.frame_us - p.prep_us <= budget).length;
  }
  const summary = {
    start, end, span, budget_us: budget,
    missing_groups: Math.floor((end - start + 1) / span) - pictures.length,
    frame_us: distribution(pictures.map(p => p.frame_us)),
    over_budget: slow.length,
    reserve,
    worst: pictures.slice().sort((a, b) => b.frame_us - a.frame_us).slice(0, top)
  };
  if (ge) summary.ge = geSummary(pictures);
  if (workload) {
    // Timing and GPU counters can be enabled independently. Require all
    // vblanks of a picture for each field and report its own sample count.
    summary.workload = {};
    for (const field of ["hooks_us", "ge_us", "ge_async_wait_us", "present_us",
      "game_draws", "game_tris", "tex_uploads", "tex_evictions"]) {
      summary.workload[field] = distribution(pictures.map(p => p[field]).filter(Number.isSafeInteger));
    }
  }
  return { summary, pictures, events };
}

module.exports = { analyze };
if (require.main === module) {
  try {
    const { values, positionals } = parseArgs({
      options: {
        "reserve-only": { type: "boolean" },
        ge: { type: "boolean" },
        workload: { type: "boolean" },
        ...Object.fromEntries(["span", "start", "end", "budget", "top"].map(k => [k, { type: "string" }]))
      },
      allowPositionals: true
    });
    if (!positionals.length) throw Error("Expected one or more .err files");
    const options = Object.fromEntries(Object.entries(values).map(([k, v]) => {
      if (k === "reserve-only") return ["reserveOnly", v];
      if (k === "ge" || k === "workload") return [k, v];
      if (!/^\d+$/.test(v)) throw Error("Invalid --" + k);
      return [k, Number(v)];
    }));
    const report = positionals.map(file => ({
      file: path.basename(file), ...analyze(fs.readFileSync(file, "utf8"), options).summary
    }));
    console.log(JSON.stringify(report, null, 2));
  } catch (e) {
    console.error(e.message);
    process.exitCode = 1;
  }
}
