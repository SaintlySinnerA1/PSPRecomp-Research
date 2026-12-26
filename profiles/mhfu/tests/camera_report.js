"use strict";
const assert = require("node:assert/strict");
const { validate } = require("../tools/camera_evidence");
const { turn, corner, wide, report } = require("../tools/camera_report");
const { image } = require("./scenes");

const out = ["SHA-256: " + image, "Runtime stopped: VBlank diagnostic stop at 14400",
  "GE backend requested: directx12", "GE backend active: directx12"].join("\n");
const err = "[present-census] swapchain=14400 software=0 software_after_gpu=0\n" +
  "[ge-async-summary] submitted=14400 completed=14400 wait_calls=1";
assert.equal(validate(out, err, 14400).presentation, "swapchain");
assert.equal(validate(out, err.replace("14400 software=0", "0 software=14400")).presentation, "headless");
assert.throws(() => validate(out, err, 14760), /stop/);
assert.throws(() => validate(out.replace(image, "other"), err), /boot/);
assert.throws(() => validate(out, err + "\nguest error"), /fault/);
assert.throws(() => validate(out, err.replace("completed=14400", "completed=14399")), /DX12/);
assert.throws(() => validate(out, err.replace("software=0", "software=1")), /present/);
assert.throws(() => validate(out + "\n" + out, err), /one/);
assert.throws(() => report(".", "corner", "../x"), /Bad run/);

function trace(aim, edit = () => {}) {
  const lines = ["[ovl] task: - -> game_task", "[ovl] stage: - -> stage098"];
  for (let t = aim ? 13700 : 14390; t <= (aim ? 14390 : 14758); t += aim ? 10 : 2) {
    if (!aim && t % 10 === 0) lines.push("[mhfu] pos frame " + t + " area 98 (15106, 1250, 15606)");
    const yaw = aim ? 0 : (50000 + Math.round(Math.max(0, Math.min(1, (t - 14400) / 314)) * 65536)) % 65536;
    const active = aim && t >= 13810 && t <= 14000;
    const s = { yaw, heading: yaw, x: active ? 15200 : 15500, fov: active ? 50 : 65 };
    edit(t, s);
    const prefix = "[camera] vblank=" + t;
    lines.push(prefix + " obj=0x8000000 yaw target " + s.yaw + " current " + s.yaw + ";");
    lines.push(prefix + " drawn: camera 0, record 0x8000000 kind 0, eye (" + s.x +
      ", 1400, 15606), heading " + s.heading + ", reach 490, fov " + s.fov.toFixed(1));
  }
  return lines;
}
assert.equal(turn(65535, 0), 360 / 65536);
assert.equal(turn(0, 65535), -360 / 65536);
assert.deepEqual(corner(trace(false)).failures, []);
const frozen = corner(trace(false, (t, s) => { s.heading = 50000; }));
assert.equal(frozen.drawn, 0);
assert.ok(frozen.failures.includes("frozen view"));
const jump = corner(trace(false, (t, s) => { if (t >= 14600 && t < 14710) s.x -= 220; }));
assert.equal(jump.outward.frame, 14710);
assert.deepEqual(jump.failures, ["abrupt wall release"]);
assert.deepEqual(corner(trace(false, (t, s) => { if (t >= 14600) s.x -= 300; })).failures, []);
assert.throws(() => corner(trace(false, (t, s) => { s.yaw = 0; })), /scripted/);
assert.throws(() => corner(trace(false).slice(0, -1)), /Incomplete/);
assert.throws(() => corner(trace(false).filter(l => !l.includes("vblank=14522"))), /cadence/);
assert.throws(() => corner(trace(false).filter(l => !l.includes("pos frame 14610"))), /stationary/);
assert.deepEqual(wide(trace(true)).failures, []);
assert.ok(wide(trace(true, (t, s) => { if (t === 13900) s.fov = 65; })).failures.includes("aim FOV at 13900"));
assert.ok(wide(trace(true, (t, s) => { if (t === 13830) s.fov = 55; })).failures.includes("FOV transition at 13830"));
assert.ok(wide(trace(true, (t, s) => { s.x = 15500; })).failures.includes("missing aim movement"));
assert.ok(wide(trace(true, (t, s) => { if (t >= 14010) s.x -= 50; })).failures.includes("view did not return after aim"));
assert.throws(() => wide(trace(true).map(l => l.split(", fov")[0])), /FOV telemetry/);
assert.throws(() => wide(trace(true).map(l => l.replace("stage098", "stage099"))), /Wrong area/);
assert.throws(() => wide(trace(true), 50), /wider/);

// Optional original positive and negative gameplay recordings.
if (process.argv[2]) {
  const check = (name, angle) => report(process.argv[2], name.startsWith("camera") ? "corner" : "wide", name, angle);
  assert.deepEqual(check("camera_corner_w26").failures, []);
  assert.ok(check("camera_corner_cc_zones").failures.includes("frozen view"));
  assert.deepEqual(check("camera_corner_cc_jump").failures, ["abrupt wall release"]);
  assert.deepEqual(check("wide_view_w26").failures, []);
  assert.deepEqual(check("wide_view_wv1", 58).failures, []);
  assert.equal(check("wide_view_wvc").failures.length, 2);
  console.log("Camera replay controls passed");
}
