#!/usr/bin/env node
// Compare tagged regress.ps1 runs. A matching pair of incomplete runs fails.
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { parseArgs } = require("node:util");
const { spawnSync } = require("node:child_process");
const { report } = require("./compare_shots");
const profiles = {
  mhfu: require("../../profiles/mhfu/tests/scenes"),
  codedarms: require("../../profiles/codedarms/tests/scenes")
};

function one(lines, prefix) {
  const hits = lines.filter(l => l.startsWith(prefix));
  if (hits.length !== 1) throw Error("expected one " + prefix + " record");
  return hits[0].slice(prefix.length).trim();
}

function validate(profile, scene, out, err) {
  const lines = (out + "\n" + err).split(/\r?\n/);
  const fault = lines.find(l => /missing (?:HLE import|AOT)|guest error|lua error|device removed/i.test(l));
  if (fault) throw Error(fault);
  if (one(lines, "SHA-256:") !== profile.image) throw Error("wrong boot image");
  if (one(lines, "Runtime stopped:") !== "VBlank diagnostic stop at " + scene.stop)
    throw Error("wrong stop");
  const census = one(lines, "[present-census]");
  if (!census.startsWith("swapchain=0 software=" + scene.stop + " software_after_gpu=0 "))
    throw Error("wrong headless present count");
  if (scene.async || lines.some(l => l.startsWith("[ge-async-summary]"))) {
    const async = one(lines, "[ge-async-summary]");
    if (!async.startsWith("submitted=" + scene.stop + " completed=" + scene.stop + " "))
      throw Error("incomplete GE work");
  }
  const backend = one(lines, "GE backend active:");
  if (backend !== "directx12" || one(lines, "GE backend requested:") !== backend)
    throw Error("expected active DX12");
  const config = ["Internal resolution:", "DX12 physical target:", "Widescreen:"].map(k => one(lines, k));
  return { ...profile.observe(scene, err.split(/\r?\n/)), config };
}

function replay(exe, images, stream) {
  if (!exe || !images) throw Error("overlay replay requires --runner and --images");
  const r = spawnSync(path.resolve(exe), [images, ...stream], { encoding: "utf8", timeout: 60000 });
  if (r.error) throw r.error;
  const counts = /^transitions=(\d+) registrations=(\d+)$/.exec(r.stdout.trim());
  if (r.status || !counts || +counts[1] !== stream.length || !+counts[2])
    throw Error("overlay replay failed: " + r.stderr.trim());
  return +counts[2];
}

function compare(base, run, scene) {
  if (base.config.join("\n") !== run.config.join("\n")) throw Error("renderer settings differ");
  if (base.stream.join() !== run.stream.join()) throw Error("overlay streams differ");
  const shots = report(base.shots, run.shots);
  const expected = new Set(scene.shots.map(v => "shot_" + v + ".png"));
  for (const row of shots.rows) {
    if (!expected.delete(row.name) || !["changed", "same"].includes(row.status))
      throw Error("unexpected capture " + row.name + " " + row.status);
  }
  if (expected.size) throw Error("missing captures: " + [...expected].join());
  let first, differentRecords = 0, differentPositions = 0, peakDistance = 0;
  for (let i = 0; i < Math.max(base.detail.length, run.detail.length); i++) {
    if (base.detail[i] === run.detail[i]) continue;
    differentRecords++;
    first ??= { record: i + 1, baseline: base.detail[i], actual: run.detail[i] };
  }
  for (const [i, [frame, area, x, y, z]] of base.samples.entries()) {
    const [tick, place, a, b, c] = run.samples[i];
    if (tick !== frame || place !== area) throw Error("area timeline differs at " + frame);
    const distance = Math.hypot(x - a, y - b, z - c);
    if (distance) differentPositions++;
    peakDistance = Math.max(peakDistance, distance);
  }
  return { differentRecords, first, differentPositions, peakDistance, shots: shots.shots,
    changed: shots.rows.filter(r => r.status !== "same") };
}

function run(args) {
  const string = { type: "string" };
  const { positionals: [game, name, dir, before, after, ...extra], values } = parseArgs({
    args, allowPositionals: true, options: { runner: string, images: string, repeat: string,
      "checkpoints-only": { type: "boolean" } }
  });
  const profile = Object.hasOwn(profiles, game) && profiles[game];
  if (!profile || !Object.hasOwn(profile.scenes, name) || !dir || !before || !after || extra.length)
    throw Error("expected GAME SCENE RUNS BASE_TAG RUN_TAG [--repeat TAG] [--runner EXE --images DIR] [--checkpoints-only]");
  const scene = profile.scenes[name];
  const tags = [before, after];
  if (values.repeat !== undefined) tags.push(values.repeat);
  if (!tags.every(t => /^[\w-]+$/.test(t)) || new Set(tags.map(t => t.toLowerCase())).size !== tags.length)
    throw Error("use distinct simple run tags");
  const [base, candidate, repeat] = tags.map(tag => {
    const file = name + "_" + tag;
    const read = ext => fs.readFileSync(path.join(dir, file + ext), "utf8");
    try {
      return { ...validate(profile, scene, read(".out"), read(".err")), shots: path.join(dir, "shots_" + file) };
    } catch (error) { throw Error(file + ": " + error.message); }
  });
  const result = { game, name, tags, records: base.detail.length, positions: base.samples.length,
    stream: base.stream, candidate: compare(base, candidate, scene), repeat: repeat && compare(base, repeat, scene) };
  // Replay once after all input streams have independently passed and matched.
  if (base.stream.length) result.registrations = replay(values.runner, values.images, base.stream);
  result.exact = [result.candidate, result.repeat].every(r => !r || (!r.differentRecords && !r.changed.length));
  result.mode = values["checkpoints-only"] ? "checkpoints" : "exact";
  return result;
}

module.exports = { profiles, validate, replay, compare, run };
if (require.main === module) {
  try {
    const result = run(process.argv.slice(2));
    console.log(JSON.stringify(result, null, 2));
    if (!result.exact && result.mode === "exact") process.exitCode = 1;
  } catch (error) {
    console.error(error.message);
    process.exitCode = 2;
  }
}
