"use strict";
const assert = require("node:assert/strict");
const { select, scan, routes } = require("../tools/projection_routes");
const { loadCorpus } = require("./mapped");

const moon = "0x09CC0E3C", alternate = "0x09CC1118";
assert.deepEqual(Array.from({ length: 8 }, (_, i) => select(0x600 + i)),
  [null, null, moon, null, alternate, null, moon, null]);

const game = { start: 0x09cf8c80, code: Buffer.alloc(0), data: Buffer.alloc(56) };
const stage = { name: "stage900", start: 0x09d67ff0, code: Buffer.alloc(16), data: Buffer.alloc(4) };
const { code, data } = stage;
// Negative offset in the delay slot. The two layers take different branches.
const put = (i, word) => code.writeUInt32LE(word, i);
put(0, 0x3c0509d7);
put(4, 0x8c44f1a0);
put(8, 0x0c000000 | 0x088c435c >>> 2);
put(12, 0x24a58000);
data.writeUInt16LE(1, 2);
game.data.writeUInt16LE(2, 28);
game.data.writeUInt32LE(6, 32);
game.data.writeUInt32LE(4, 36);
const layers = () => scan(stage, game)[0].layers.map(l => l.ra);
assert.deepEqual(layers(), [moon, alternate]);
put(4, 0x3c0509d7);
assert.deepEqual(layers(), [moon, alternate]);
put(12, 0x24a58004);
assert.throws(layers, /argument/);
put(12, 0x24a58000);
data.writeUInt16LE(12, 2);
assert.throws(layers, /preset/);
data.writeUInt16LE(0, 2);
game.data.writeUInt16LE(4);
assert.throws(layers, /layer/);
put(8, 0x08000000 | 0x088c435c >>> 2);
assert.deepEqual(scan(stage, game), []);
assert.throws(() => routes([stage]), /stage set/);

if (process.argv[2]) {
  const result = routes(loadCorpus(process.argv[2]));
  assert.equal(result.calls.filter(c => c.type === 13).length, 63);
  assert.deepEqual(result.leads.map(l => [l.type, l.references, l.stages.length]),
    [[6, 2, 2], [13, 61, 51], [13, 0, 0], [15, 1, 1], [32, 4, 4]]);
  assert.deepEqual(result.leads[0].stages, ["stage021", "stage184"]);
  assert.deepEqual(result.leads[3].stages, ["stage124"]);
  assert.deepEqual(result.leads[4].stages, ["stage034", "stage035", "stage187", "stage188"]);
}
console.log("projection routes passed");
