"use strict";
const assert = require("node:assert/strict");
const { readMaps, readQuests, readGallery, template, classify, investigate } = require("../tools/stage_usage");

const data = Buffer.alloc(260);
const image = { start: 0x09ce4808, code: Buffer.alloc(0), data };
data.writeUInt32LE(1, 8);
data.writeUInt32LE(image.start + 256, 12);
data.writeUInt16LE(266, 256);
const maps = readMaps(image);
assert.deepEqual(maps[0], []);
assert.deepEqual(maps[1], [266]);
data.writeUInt32LE(image.start + 260, 12);
assert.throws(() => readMaps(image), /map row/);
const pack = Buffer.alloc(48);
pack.writeUInt32LE(8);
pack.writeUInt16LE(500, 8 + 24);
pack[8 + 28] = 1;
assert.deepEqual(readQuests(pack, maps), [{ id: 500, map: 1 }]);
pack[8 + 28] = 0;
assert.throws(() => readQuests(pack, maps), /no map/);
pack.writeUInt32LE(12, 4);
assert.throws(() => readQuests(pack, maps), /directory/);

const table = Buffer.alloc(61 * 12);
for (let n = 0; n < 61; n++) {
  table[n * 12 + 3] = n;
  table[n * 12 + 4] = 1;
  table[n * 12 + 6] = n;
}
table[4] = 0;
table.writeUInt16LE(99, 8);
table.writeUInt16LE(257, 10);
const gallery = readGallery(table);
assert.deepEqual(gallery.scenes, [{ id: 0, stages: [99, 257] }]);
assert.equal(gallery.movies.length, 60);
table[20] = 1;
assert.throws(() => readGallery(table), /prerecorded/);

const test = { id: 9, maps: [], scenes: [], incoming: [], landmarks: false,
  minimal: true, pack: "empty", samePack: [] };
assert.equal(classify(test), "empty-slot");
assert.equal(classify({ ...test, id: 0, pack: "overlay" }), "reset");
assert.equal(classify({ ...test, pack: "populated", samePack: [1] }), "stage001-copy");
for (const change of [{ maps: [0] }, { scenes: [0] }, { incoming: [5] }, { minimal: false }, { landmarks: true }])
  assert.equal(classify({ ...test, ...change }), "other");

// Only the immediates of the checked address loads may vary.
const code = Buffer.alloc(432);
for (const off of [0x54, 0x94]) {
  code.writeUInt32LE(0x3c02089c, off);
  code.writeUInt32LE(0x2442fff0, off + 4);
}
const info = { vtable: 0x089bfff0, pc: 0x09d63220, table: 0x09d60000 };
const before = template(code, info);
code.writeUInt16LE(16, 0xe8);
info.table += 16;
assert.equal(template(code, info), before);
code[0] ^= 1;
assert.notEqual(template(code, info), before);
code[0x94] ^= 1;
assert.throws(() => template(code, info), /vtable/);

// Optional local controls using the owner's US corpus.
if (process.argv.length > 2) {
  const { summary, rows } = investigate(...process.argv.slice(2));
  assert.deepEqual(summary.reset, [0]);
  assert.deepEqual(summary.empty, [86, 87, 131, 132, 133, 134, 135, 136, 137, 170, 171, 172, 173, 174, 175, 180, 181, 182, 183]);
  assert.deepEqual(summary.copies, [198, 199, 200]);
  assert.equal(rows.filter(r => r.minimal).length, 23);
  assert.equal(rows[17].pack, "empty");
  assert.deepEqual(rows[17].maps, [0]);
  assert.equal(rows[126].classification, "other");
  assert.deepEqual(rows[126].maps, []);
  assert.deepEqual(rows[1].samePack, summary.copies);
  assert.deepEqual(rows[1].scenes, [37]);
  assert.equal(rows[1].quests, 31);
  assert.deepEqual(rows[100].scenes, [2]);
  console.log("Stage usage controls passed");
}
