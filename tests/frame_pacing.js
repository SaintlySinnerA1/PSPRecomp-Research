"use strict";
const assert = require("node:assert/strict");
const { analyze } = require("../tools/test/frame_pacing.js");

const log = [
  "[frame-time] vblank=2 frame_us=5000",
  "[texture-reserve] vblank=1 side=128 us=37 hits=0 n64=0 n128=1",
  "[frame-time] vblank=3 frame_us=32000 ge_us=31200",
  "[ge-phase] vblank=3 draws=8800 texupload_us=88",
  "[frame-time] vblank=4 frame_us=1400 ge_us=0",
  "[texture-reserve] vblank=3 side=64 us=72 hits=0 n64=1 n128=1",
  "[ge-phase] vblank=4 draws=0 texupload_us=0",
  "[frame-time] vblank=5 frame_us=1000",
  "[frame-time] vblank=7 frame_us=29000",
  "[frame-time] vblank=8 frame_us=4333",
  "[texture-reserve] vblank=7 side=0 us=2 hits=2 n64=0 n128=0",
  "[frame-time] vblank=9 frame_us=20000"
].join("\r\n");

const { summary, pictures } = analyze(log, { span: 2 });
assert.deepEqual(pictures.map(p => p.vblank), [3, 7]); // No bridging the gap at 6.
assert.equal(summary.missing_groups, 2);
assert.equal(summary.over_budget, 1);
assert.equal(summary.frame_us.p50, 33333);
assert.equal(summary.frame_us.p99, 33400);
assert.equal(summary.worst[0].frame_us, 33400); // GE time overlaps.
assert.equal(summary.worst[0].ge_us, 31200);
assert.equal(summary.worst[0].texupload_us, 88);
assert.equal(summary.worst[1].texupload_us, undefined);
assert.equal(summary.reserve.prepared, 2);
assert.equal(summary.reserve.total_prep_us, 109);
assert.equal(summary.reserve.taken, 2);
assert.equal(summary.reserve.remaining64, 0);
assert.equal(summary.reserve.within_budget_if_subtracted, 1);
assert.equal(analyze(log, { start: 2, span: 2, end: 3 }).summary.worst[0].frame_us, 37000);
assert.equal(analyze(log, { start: 9, budget: 20000 }).summary.over_budget, 0);
assert.equal(analyze(log, { start: 9 }).summary.reserve, null);
assert.equal(analyze(log, { top: 0 }).summary.worst.length, 0);
assert.throws(() => analyze(log + "\n" + log), /Duplicate/);
assert.throws(() => analyze(log.replace("32000", "bad")), /frame_us/);
assert.throws(() => analyze(log, { start: 10, end: 11 }), /No complete/);
assert.throws(() => analyze(log, { span: 4 }), /span/);
assert.throws(() => analyze("unrelated"), /No timing/);
assert.equal(analyze(log, { start: 2, span: 3 }).pictures[0].frame_us, 38400);
assert.equal(analyze(log, { start: 2, span: 3 }).summary.budget_us, 50000);
assert.deepEqual(summary.reserve.by_size, { prepared64: 1, prepared128: 1, taken64: 1, taken128: 1 });
assert.equal(analyze(log, { start: 7 }).summary.reserve.by_size.taken128, 1);
assert.equal(analyze(log.replace("hits=2", "hits=1")).summary.reserve.by_size, null);
const trace = log.split("\r\n").filter(l => l.startsWith("[texture-reserve]")).join("\n");
assert.equal(analyze(trace, { reserveOnly: true }).summary.reserve.taken, 2);
assert.throws(() => analyze(trace), /No complete/);
assert.throws(() => analyze(log, { start: 9, reserveOnly: true }), /No reserve/);

// Work on entire pictures. A missing phase or GPU line cannot turn
// into a cheap picture or a zero-upload observation.
const diagnostics = [1, 2, 3, 4, 5, 6].map(n => [
  `[frame-time] vblank=${n} frame_us=200 ge_us=100`,
  n === 4 ? "" : `[ge-phase] vblank=${n} draws=${n} verts=${n * 4} ge_commands=20` +
    " setup_us=10 texupload_us=0 accum_us=25 vdecode_us=5 stage_us=0 triprep_us=0 pixel_us=0 list_us=60",
  n === 6 ? "" : `[gpu-time] vblank=${n} tex_uploads=0`
].join("\n")).join("\n");
const detail = analyze(diagnostics, { span: 2, ge: true }).summary;
assert.equal(detail.ge.groups, 2);
assert.equal(detail.workload, undefined);
const counters = diagnostics.replace(/(tex_uploads=0)/g, "$1 game_draws=7 game_tris=21")
  .replace("game_tris=21", "hooks_us=1");
const work = analyze(counters, { span: 2, workload: true }).summary.workload;
assert.deepEqual(work.game_draws, { count: 2, p50: 14, p95: 14, p99: 14, max: 14 });
assert.equal(work.game_tris.count, 1);
assert.equal(work.game_tris.max, 42);
assert.equal(work.tex_uploads.max, 0);
assert.equal(work.ge_us.count, 3);
assert.equal(work.hooks_us, null);
assert.equal(analyze(log, { workload: true }).summary.workload.game_draws, null);
assert.throws(() => analyze(trace, { workload: true, reserveOnly: true }), /incompatible/);
assert.equal(detail.ge.incomplete_groups, 1);
assert.equal(detail.ge.draws, 14);
assert.equal(detail.ge.ge_commands, 80);
assert.equal(detail.ge.verts, 56);
assert.equal(detail.ge.vertices_per_draw, 4);
assert.equal(detail.ge.per_picture.draws.max, 11);
assert.equal(detail.ge.per_picture.unaccounted_us.p50, 120);
assert.equal(detail.ge.groups_with_upload_counts, 1);
assert.equal(detail.ge.groups_without_uploads, 1);
assert.equal(detail.frame_us.max, 400);
assert.equal(analyze(diagnostics.replace(/draws=\d+/g, "draws=0"), { ge: true })
  .summary.ge.vertices_per_draw, null);
assert.throws(() => analyze(log, { ge: true }), /No complete GE/);
assert.throws(() => analyze(trace, { ge: true, reserveOnly: true }), /incompatible/);
