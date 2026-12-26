"use strict";
const assert = require("node:assert/strict");
const { trace, coverage, inventory, audit } = require("../tools/projection_coverage");

const name = "game_sub", code = Buffer.alloc(64);
const image = { name, start: 0x09000000, region: 1, code };
code.writeUInt32LE(0x3c023f5f, 4);
code.writeUInt32LE(0x344266f4, 8);
code.writeUInt32LE(0x0e20512d, 24);
code.writeUInt32LE(0x44826000, 28);
code.writeUInt32LE(0x0e20512d, 48);
code.writeUInt32LE(0x4600bb06, 52);
const sites = inventory([image]);
assert.equal(sites.length, 2);
assert.deepEqual(sites.map(s => s.ra), ["0x09000020", "0x09000038"]);
assert.deepEqual(sites.map(s => s.source), ["literal", "f23"]);
code.writeUInt32LE(0, 52);
assert.throws(() => inventory([image]), /angle source/);

const loaded = ["[ovl] task: - -> game_task", "[ovl] sub: - -> game_sub",
  "[ovl] em: - -> em14", "[ovl] stage: - -> stage047"];
const event = "[camera] vblank 20: a projection of its own at 0x09000020";
const dispatch = "[trace-pc] 0x088144B4 func sp=0x09FEF900 ra=0x09000020";
const chain = "[count-pc] pc=0x088144B4 hit=1 a0=0x00000000 ra=0x09000020";
const main = dispatch.replace("09000020", "088145DC");
const count = "[count-pc] pc=0x088144B4 hits=3";
const run = (tag, ...lines) => ({ tag, stop: 100, lines: [...loaded, ...lines] });
const check = (...lines) => trace(sites, run("test", ...lines));
const r = coverage(sites, [run("on", chain, dispatch, event, main, count), run("off", dispatch)]);
assert.equal(r.observed, 1);
assert.equal(r.overridden, 1);
assert.deepEqual(r.sites[0].observed, ["on", "off"]);
assert.deepEqual(r.sites[0].overridden, ["on"]);
assert.deepEqual(r.sites[1].loaded, ["on", "off"]);
assert.deepEqual(r.sites[1].observed, []);
assert.deepEqual(r.runs[0].hits[0].override, { frame: 20, stage: "stage047", task: "game_task" });
assert.deepEqual(r.runs[0].main, { trace: 1, chain: 0 });
assert.equal(r.runs[0].hits[0].chain, 1);
assert.equal(r.runs[0].hits[0].trace, 1);
assert.equal(r.runs[0].unattributed, 0);
assert.equal(check(main, count).unattributed, 2);
assert.equal(check(main, count).hits.length, 0);
assert.deepEqual(check(event).hits[0].stages, ["stage047"]);
assert.throws(() => check(event, event), /override/);
assert.throws(() => check(event.replace("20:", "101:")), /override/);
assert.throws(() => check(event.replace("09000020", "09000018")), /caller/);
assert.throws(() => check("[ovl] sub: game_sub -> demo_sub", event), /nonresident/);
assert.throws(() => check("[ovl] sub: demo_sub -> game_sub", event), /history/);
assert.throws(() => check(count, count), /summary/);
assert.throws(() => check(chain, chain), /chained/);
assert.throws(() => check(chain, count.replace("hits=3", "hits=0")), /counter/);
assert.throws(() => check("[trace-pc] 0x088144B4 bad"), /return/);
assert.throws(() => check(), /diagnostics/);

// Local control tags come from a matched pair of field_monoblos runs.
if (process.argv.length > 2) {
  const [work, dir, on, off] = process.argv.slice(2);
  const report = audit(work, dir, dir ? [on, off] : []);
  assert.deepEqual(report.sites.map(s => s.ra),
    ["0x09AF9374", "0x09C6CF9C", "0x09CBD48C", "0x09CC0E3C", "0x09CC1118", "0x09CC2BF4", "0x09CCAFD8"]);
  assert.equal(report.sites.filter(s => s.source === "literal").length, 5);
  assert.equal(report.sites.filter(s => s.image === "game_sub").length, 6);
  if (dir) {
    const site = report.sites.find(s => s.ra === "0x09CC0E3C");
    assert.deepEqual(site.observed, [on, off]);
    assert.deepEqual(site.overridden, [on]);
    for (const run of report.runs) {
      assert.ok(run.main.trace > 0);
      assert.ok(run.hits.some(h => h.ra === site.ra && h.stages.includes("stage047")));
    }
  }
  console.log("Projection coverage controls passed");
}
