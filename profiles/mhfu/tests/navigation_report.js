"use strict";
const assert = require("node:assert/strict");
const { cases, plan, select } = require("../test/navigation_cases");
const { observe, assess, compare, readRun, describe } = require("../tools/navigation_report");

const c = { name: "test", camp: 1, stop: 13200, walk: "x2;x3" };
const stage = (from, to) => "[ovl] stage: " + (from ? "stage00" + from : "-") + " -> stage00" + to;
const pos = (frame, area) => "[mhfu] pos frame " + frame + " area " + area + " (1, -2, 3)";
const walk = (frame, to) => "[walk] vblank=" + frame + " took the exit to area " + to;
const denied = "[walk] vblank=13045 no exit to area 2 here";
const start = [stage(0, 1), pos(12990, 1), pos(13020, 1), denied];
const middle = [...start, stage(1, 2), pos(13050, 1), pos(13080, 2), pos(13110, 2), walk(13120, 2)];
const finish = [stage(2, 3), pos(13140, 3), pos(13170, 3), walk(13190, 3), pos(13200, 3)];
const good = [...middle, ...finish];
const still = [pos(13140, 2), pos(13170, 2), pos(13200, 2)];
const check = (lines, opts = c) => assess(opts, observe(opts, lines));
const success = check(good);
assert.ok(success.passed);
assert.deepEqual(success.observed, [1, 2, 3]);
assert.equal(success.crossings[0].frame, 13080);
const miss = check([...middle, "[nav] vblank=13125 no route from here", walk(13130, 2), ...still]);
assert.equal(miss.failure.kind, "stalled");
assert.equal(miss.failure.to, 3);
assert.equal(miss.failure.enteredFrom, 1);
assert.equal(miss.failure.diagnostics[0].frame, 13125);
assert.deepEqual(miss.unmatched, [{ frame: 13130, area: 2 }]);
assert.match(describe(miss), /unconfirmed claim/);
assert.equal(check([...middle, walk(13121, 2), ...finish]).failure.kind, "unsupported exit claim");
assert.equal(check(good.filter(l => l !== walk(13190, 3))).failure.kind, "unacknowledged crossing");
const detour = check(good, { ...c, walk: "x2;x1" });
assert.equal(detour.failure.actual, 3);
assert.equal(detour.failure.kind, "unexpected area");
const negative = { ...c, blocked: true };
assert.equal(check([...middle, ...still], negative).failure.kind, "missing denial");
assert.ok(check([...middle, "[walk] vblank=13125 no exit to area 3 here", ...still], negative).passed);
assert.equal(check(good, negative).passed, false);
const back = check([...middle, stage(2, 1), pos(13140, 1), pos(13170, 1), walk(13180, 1), pos(13200, 1)],
  { ...c, walk: "x2;x1" });
assert.ok(back.passed);
assert.throws(() => check(good.slice(0, -1)), /Incomplete/);
assert.throws(() => check(good.filter(l => l !== pos(13050, 1))), /Expected hunter/);
assert.throws(() => check(good.filter(l => l !== stage(1, 2))), /without matching/);
assert.throws(() => check([...middle, stage(1, 3), ...still]), /Broken/);
assert.throws(() => check([...middle, stage(2, 3), ...still]), /Incomplete/);
assert.throws(() => check([...middle, ...still, stage(2, 3)]), /Incomplete/);
assert.throws(() => check([...middle, ...still, pos(13200, 2)]), /Expected/);
assert.throws(() => check(good, { ...c, camp: 2 }), /camp/);
assert.throws(() => check([...start, stage(1, 2), stage(2, 3)]), /Unconfirmed/);
assert.equal(compare(success, miss).change, "regressed");
assert.equal(compare(miss, success).change, "fixed");
assert.equal(compare(miss, miss).change, "unchanged");
assert.equal(compare(miss, { ...miss, crossings: [] }).change, "failed earlier");
assert.throws(() => compare(success, { ...success, config: ["other"] }), /Different inputs/);
assert.throws(() => compare(success, { ...success, saveHash: "other" }), /Different inputs/);
assert.throws(() => select(["../bad"]), /Unknown/);
assert.throws(() => select(["walkv", "walkv"]), /Duplicate/);

const short = plan("jungshort"), direct = plan("walkv");
assert.ok(short.script.endsWith(";u13000;x114;x113;x120;x113"));
assert.equal(short.buttons.split(";").filter(x => x.endsWith(":0x20")).length, 11);
assert.ok(direct.buttons.includes(";7200:0x2000;7380:0x4000;"));
assert.ok(direct.script.includes(";u10080;"));
assert.notEqual(short.signature, direct.signature);

// Optional check against the original private #33 logs and stage tables.
if (process.argv.length > 2) {
  const [dir, work, boot] = process.argv.slice(2);
  const { maps } = require("../tools/world_navigation").inspect(work, boot);
  const rows = Object.keys(cases).map(name => readRun(dir, undefined, plan(name)));
  for (const r of rows) {
    const map = maps.find(m => m.key === r.map);
    assert.equal(r.route[0], map.camp);
    for (const [i, area] of r.route.entries()) {
      const links = map.areas.find(a => a.id === area).links;
      if (i + 1 < r.route.length) assert.ok(links.some(l => l.to === r.route[i + 1]), r.name);
      else if (r.blocked !== null) assert.ok(!links.some(l => l.to === r.blocked), r.name);
    }
  }
  assert.deepEqual(rows.filter(r => r.passed).map(r => r.name), ["jungshort", "walkj", "nojump"]);
  assert.deepEqual(rows.filter(r => r.unmatched.length).map(r => r.name), ["voleast", "volwest", "cliff167"]);
  assert.equal(rows.find(r => r.name === "noj").failure.actual, 3);
  assert.equal(rows.find(r => r.name === "walkv").failure.to, 163);
  console.log("Navigation replay and route checks passed");
}
