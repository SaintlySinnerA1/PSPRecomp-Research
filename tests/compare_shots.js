"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { spawnSync } = require("node:child_process");

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "compare shots "));
function run(script, status, ...args) {
  const r = spawnSync(process.execPath, [path.join(__dirname, "../tools/test", script), ...args],
    { encoding: "utf8", cwd: tmp, windowsHide: true });
  assert.equal(r.status, status, r.stderr + r.stdout);
  return r.stdout;
}
const shot = "shots_route/shot_100";
function prepare(dir, pixels, width = 2) {
  const f = dir + "/" + shot + ".ppm";
  fs.writeFileSync(path.join(tmp, f), Buffer.concat([Buffer.from("P6\n" + width + " " +
    (4 / width) + "\n255\n"), Buffer.from(pixels)]));
  run("ppm2png.js", 0, f);
}
function check(status, ...args) {
  const output = run("compare_shots.js", status, "a", "b", "--json", ...args);
  if (status !== 2) return JSON.parse(output);
}
try {
  for (const dir of ["a", "b", "repeat"]) fs.mkdirSync(path.join(tmp, dir, "shots_route"), { recursive: true });
  check(2);
  const pixels = Buffer.alloc(12);
  prepare("a", pixels);
  assert.equal(check(1).rows[0].status, "missing");
  prepare("b", pixels);
  assert.equal(check(0).differences, 0);
  run("compare_shots.js", 0, "a/shots_route", "b/shots_route", "--expected", "100");
  run("compare_shots.js", 2, "a/shots_route", "b/shots_route", "--expected", "100,200");
  prepare("repeat", pixels);
  prepare("b", pixels, 4);
  assert.equal(check(1).rows[0].status, "resized");
  pixels[9] = 17;
  pixels[11] = 211;
  prepare("b", pixels);
  const diff = check(1, "--repeat", "repeat").rows[0];
  assert.deepEqual([diff.changed, diff.pixels, diff.peak, diff.bounds, diff.repeat.status],
    [1, 4, 211, [1, 1, 1, 1], "same"]);
  prepare("repeat", pixels);
  assert.equal(check(1, "--repeat", "repeat").unstable, 1);
  prepare("b", Buffer.alloc(12));
  assert.equal(check(1, "--repeat", "repeat").differences, 0);
  const file = path.join(tmp, "b", shot + ".png");
  fs.copyFileSync(file, path.join(tmp, "b/shots_route/shot_200.png"));
  assert.equal(check(1).rows[1].status, "extra");
  const corrupted = fs.readFileSync(file);
  corrupted[42] ^= 1;
  fs.writeFileSync(file, corrupted);
  check(2);
  fs.writeFileSync(file, corrupted.subarray(0, 17));
  check(2);
  console.log("Visual checks passed.");
} finally {
  fs.rmSync(tmp, { recursive: true, force: true });
}
