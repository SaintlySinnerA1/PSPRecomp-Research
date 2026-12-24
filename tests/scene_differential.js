"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { execFileSync } = require("node:child_process");
const { profiles, validate, run, replay } = require("../tools/test/scene_differential");
const { mhfu, codedarms } = profiles;

function output(profile, stop) {
  return [
    "SHA-256: " + profile.image, "Runtime stopped: VBlank diagnostic stop at " + stop,
    "GE backend requested: directx12", "GE backend active: directx12",
    "Internal resolution: test", "DX12 physical target: test", "Widescreen: off"
  ].join("\r\n");
}
function census(stop) {
  return "[present-census] swapchain=0 software=" + stop + " software_after_gpu=0 display_fb_sampled_draws=0";
}
const hall = [
  "[ovl] task: - -> demo_task", "[ovl] sub: - -> demo_sub", "[ovl] task: demo_task -> cont_task",
  "[ovl] task: cont_task -> lobby_task", "[ovl] sub: demo_sub -> game_sub", "[ovl] stage: - -> stage139"
];
for (let frame = 3720; frame <= 6960; frame += 120) {
  if (frame === 4440) hall.push("[walk] vblank=4433 reached 0 (0,0)");
  if (frame === 4800) hall.push("[ovl] stage: stage139 -> stage066");
  if (frame === 6120) hall.push("[ovl] stage: stage066 -> stage085");
  const area = frame < 4800 ? 139 : frame < 6120 ? 66 : 85;
  const pos = area === 139 ? "11088, -4, 12121" : area === 66 ? "2300, -0, 1200" : "4322, 5, 5698";
  hall.push("[mhfu] pos frame " + frame + " area " + area +
    " (" + pos + ") camera eye (0, 0, 0) target (1, 1, 1)");
}
hall.push(census(7000), "[ge-async-summary] submitted=7000 completed=7000 wait_calls=1");
const log = hall.join("\n");
const check = (err, out = output(mhfu, 7000)) => validate(mhfu, mhfu.scenes.hall, out, err);
const stream = check(log).stream;
assert.equal(stream.length, 8);
for (const [from, to, error] of [
  ["stage139 ->", "stage099 ->", /owner/], ["stage066 -> stage085", "stage066 -> stage139", /stage085/],
  ["sub: -", "task: -", /owner/], [hall[0], hall[0] + "\n" + hall[0], /owner/],
  [hall[2], "", /owner/], ["frame 3960", "frame 4080", /position/],
  ["area 66", "area 99", /area66/], ["reached 0", "reached 2", /walk0/],
  ["completed=7000", "completed=6999", /GE work/], ["software=7000", "software=6999", /present/],
  [hall.at(-1), "", /ge-async-summary/]
]) assert.throws(() => check(log.replace(from, to)), error);
assert.throws(() => check(log + "\nMissing AOT"), /Missing AOT/);
assert.throws(() => check(log, output(codedarms, 7000)), /boot/);
assert.throws(() => check(log, output(mhfu, 6999)), /stop/);
assert.throws(() => check(log, output(mhfu, 7000) + "\nRuntime stopped: bad"), /one Runtime/);
assert.throws(() => check(log.replaceAll("5698", "5699")), /checkpoint/);
assert.throws(() => check(log.replace("2300,", "2301,")), /checkpoint at 4800/);

const training = [
  "in level pos=0.0,0.0,0.0 health=100.0/100 time=36.5", "enemies after spawn=2", "spawn ok",
  "console ok", "walk from=340.0,0.0,721.5 time=78.0",
  "walk to=340.0,0.0,754.0 moved=32.5 units in 22.0 s", "walk ok"
].map(s => "[console] [probe] " + s).concat(census(6500)).join("\n");
function probe(err) { return validate(codedarms, codedarms.scenes.training, output(codedarms, 6500), err); }
assert.equal(probe(training).detail.length, 7);
assert.throws(() => probe(training.replace("spawn=2", "spawn=0")), /probe 2/);
assert.throws(() => probe(training.replace("[probe] console", "] echo [probe] console")), /probe 4/);
assert.throws(() => probe(training.replace("32.5", "0.0")), /probe 6/);

// Generate tiny unrelated captures. Exercise both modes and missing-on-both.
const dir = fs.mkdtempSync(path.join(os.tmpdir(), "scene-diff-"));
try {
  const paths = ["base", "test"].map(tag => {
    const prefix = "training_" + tag, shots = path.join(dir, "shots_" + prefix);
    fs.writeFileSync(path.join(dir, prefix + ".out"), output(codedarms, 6500));
    fs.writeFileSync(path.join(dir, prefix + ".err"), training);
    fs.mkdirSync(shots);
    return shots;
  });
  const args = ["codedarms", "training", dir, "base", "test"];
  function capture(shots, frame, color) {
    const file = path.join(shots, "shot_" + frame + ".ppm");
    fs.writeFileSync(file, "P6\n1 1\n255\n" + color);
    execFileSync(process.execPath, [require.resolve("../tools/test/ppm2png"), file]);
  }
  for (const shots of paths) for (const tick of [1700, 2000, 4600]) capture(shots, tick, "abc");
  assert.throws(() => run(args), /missing captures/);
  for (const shots of paths) capture(shots, 6400, "abc");
  assert.equal(run(args).exact, true);
  assert.throws(() => run([...args, "--repeat", "BASE"]), /distinct/);
  capture(paths[1], 6400, "abd");
  assert.equal(run(args).exact, false);
  assert.equal(run([...args, "--checkpoints-only"]).candidate.changed[0].changed, 1);
} finally {
  fs.rmSync(dir, { recursive: true, force: true });
}

if (process.argv.length > 2) {
  const [, , exe, images] = process.argv;
  assert.ok(replay(exe, images, stream) > 0);
  const quest = mhfu.scenes.quest1.route.split(" ").filter(s => /_task$|_sub$|^stage/.test(s));
  assert.equal(quest.length, 14);
  assert.ok(replay(exe, images, quest) > 0);
  assert.throws(() => replay(exe, images, [...stream, "--stale"]), /dispatch mismatch/);
  assert.throws(() => replay(exe, images, ["unknown"]), /unexpected image/);
}
