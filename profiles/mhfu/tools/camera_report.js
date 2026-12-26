#!/usr/bin/env node
// Analyze the actual view reported by MHFU, independently of requested yaw.
"use strict";
const { parseArgs } = require("node:util");
const { readRun, update } = require("./camera_evidence");
const degrees = ticks => ticks * 360 / 65536;
const turn = (a, b) => degrees(((b - a + 98304) % 65536) - 32768);
const round = n => Math.round(n * 100) / 100;

function samples(lines, start, end, stride) {
  const rows = [], owners = new Map();
  let pending;
  for (const line of lines) {
    update(owners, line);
    const m = /^\[camera\] vblank=(\d+) (obj=|drawn: )/.exec(line);
    if (!m || +m[1] < start || +m[1] > end) continue;
    const frame = +m[1];
    if (owners.get("stage") !== "stage098" || owners.get("task") !== "game_task" ||
        frame !== start + stride * rows.length) throw Error("Wrong area or camera cadence at " + frame);
    if (m[2] === "obj=") {
      const input = / yaw target (\d+) current (\d+);/.exec(line);
      if (pending || !input || +input[1] > 65535 || +input[2] > 65535) throw Error("Bad yaw at " + frame);
      pending = { frame, yaw: +input[2] };
    } else {
      const view = /drawn: camera (\d+), record 0x[\da-f]+ kind (\d+), eye \((-?\d+), (-?\d+), (-?\d+)\), heading (\d+), reach (\d+)(?:, fov (\d+\.\d+))?$/i.exec(line);
      if (!pending || !view || +view[6] > 65535) throw Error("Bad drawn view at " + frame);
      const [, camera, kind, x, y, z, heading, , fov] = view.map(Number);
      rows.push({ ...pending, camera, kind, eye: [x, y, z], heading, fov });
      pending = undefined;
    }
  }
  if (pending || rows.at(-1)?.frame !== end) throw Error("Incomplete camera samples");
  return rows;
}

function corner(lines) {
  const pose = lines.map(l => /^\[mhfu\] pos frame (\d+) area (\d+) \((-?\d+), (-?\d+), (-?\d+)\)/.exec(l))
    .filter(m => m && +m[1] >= 14390 && +m[1] <= 14750);
  if (pose.length !== 37 || pose.some((m, i) => +m[1] !== 14390 + 10 * i || +m[2] !== 98 ||
      Math.hypot(+m[3] - 15106, +m[5] - 15606) > 100 ||
      Math.hypot(m[3] - pose[0][3], m[5] - pose[0][5]) > 5))
    throw Error("Expected stationary hunter in the tent corner");
  const rows = samples(lines, 14390, 14758, 2);
  const radius = ([x, , z]) => Math.hypot(x - pose[0][3], z - pose[0][5]);
  const failures = [];
  let input = 0, drawn = 0, frozen = 0, longest = 0, maxTurn = 0;
  let outward = { distance: 0 }, inward = { distance: 0 }, release = 0;
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i], frame = b.frame;
    const delta = turn(a.heading, b.heading);
    if (frame > 14400 && frame <= 14714) {
      input += turn(a.yaw, b.yaw);
      drawn += delta;
      frozen = Math.abs(delta) < 0.1 ? frozen + 1 : 0;
      longest = Math.max(longest, frozen);
    }
    maxTurn = Math.max(maxTurn, Math.abs(delta));
    // Measure actual eye movement. The look point shifts near walls.
    const distance = Math.hypot(...b.eye.map((v, j) => v - a.eye[j]));
    const step = { frame, distance: round(distance) };
    if (radius(b.eye) < radius(a.eye)) {
      if (distance > inward.distance) inward = step;
    } else if (distance > outward.distance) outward = step;
    if (frame === 14710) release = step.distance;
  }
  if (Math.abs(input - 360) > 10) throw Error("Missing scripted turn");
  if (rows.some(r => r.camera !== 0 || r.kind !== 0)) failures.push("camera takeover");
  if (longest >= 3) failures.push("frozen view");
  if (Math.abs(input - drawn) > 10) failures.push("turn mismatch");
  if (maxTurn > 6) failures.push("heading jump");
  if (outward.distance > 100) failures.push("abrupt wall release");
  return { input: round(input), drawn: round(drawn), longestFreeze: longest * 2,
    maxTurn: round(maxTurn), outward, inward, release, failures };
}

function wide(lines, wanted = 65) {
  if (!Number.isFinite(wanted) || wanted <= 50 || wanted >= 180) throw Error("Expected a wider hunt angle");
  const rows = samples(lines, 13700, 14390, 10), failures = [];
  if (rows.some(r => !Number.isFinite(r.fov))) throw Error("Missing FOV telemetry");
  const phases = [
    ["before", 13700, 13790, wanted], ["aim", 13850, 13990, 50], ["after", 14050, 14390, wanted]
  ];
  for (const [name, from, to, fov] of phases) {
    const bad = rows.find(r => r.frame >= from && r.frame <= to && Math.abs(r.fov - fov) > 0.2);
    if (bad) failures.push(name + " FOV at " + bad.frame);
  }
  for (let i = 1; i < rows.length; i++) {
    const { frame, fov } = rows[i], delta = fov - rows[i - 1].fov;
    if (fov < 49.8 || fov > wanted + 0.2 || (frame > 13790 && frame <= 13850 && delta > 0.2) ||
        (frame > 13990 && frame <= 14050 && delta < -0.2)) {
      failures.push("FOV transition at " + frame);
      break;
    }
  }
  const at = frame => rows.find(r => r.frame === frame);
  const checkpoints = [13790, 13950, 14200].map(t => at(t).fov);
  const aimTravel = Math.hypot(...at(13950).eye.map((x, i) => x - at(13790).eye[i]));
  if (aimTravel < 50) failures.push("missing aim movement");
  const returnError = Math.hypot(...at(14200).eye.map((x, i) => x - at(13790).eye[i]));
  if (returnError > 10 || Math.abs(turn(at(13790).heading, at(14200).heading)) > 1)
    failures.push("view did not return after aim");
  if (rows.some(r => r.camera !== 0 || r.kind !== 0)) failures.push("camera takeover");
  return { wanted, checkpoints, aimTravel: round(aimTravel), returnError: round(returnError), failures };
}

function report(dir, name, tag, angle) {
  const isCorner = name === "corner";
  const { lines, presentation } = readRun(dir, tag, isCorner ? 14760 : 14400);
  return { name, tag, presentation, ...(isCorner ? corner(lines) : wide(lines, angle)) };
}
module.exports = { turn, samples, corner, wide, report };
if (require.main === module) {
  try {
    const { positionals, values: v } = parseArgs({ allowPositionals: true, options: {
      corner: { type: "string" }, wide: { type: "string" }, fov: { type: "string" }
    } });
    if (positionals.length !== 1 || (!v.corner && !v.wide) || (v.fov !== undefined && !v.wide))
      throw Error("Expected RUNS [--corner TAG] [--wide TAG [--fov DEGREES]]");
    const results = ["corner", "wide"].filter(k => v[k] !== undefined)
      .map(k => report(positionals[0], k, v[k], Number(v.fov ?? 65)));
    console.log(JSON.stringify(results, null, 2));
    if (results.some(r => r.failures.length)) process.exitCode = 1;
  } catch (error) { console.error(error.message); process.exitCode = 2; }
}
