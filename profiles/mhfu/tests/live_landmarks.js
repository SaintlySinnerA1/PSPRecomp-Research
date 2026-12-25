// Synthetic control. No game files, snapshots or native build required.
"use strict";
const assert = require("node:assert/strict");
const { verify, captures } = require("../tools/live_landmarks");
const boot = require("./differential")({}).image;
const out = "SHA-256:   " + boot + "\nRuntime stopped: VBlank diagnostic stop at 300\n";
const err = [
  "[ovl] stage: - -> stage006",
  "[mhfu] pos frame 60 area 6 (0, 0, 0)",
  "[ovl] stage: stage006 -> stage007",
  "[ram-dump] vblank=70 path=first sample.bin bytes=67108864",
  "[mhfu] pos frame 80 area 7 (0, 0, 0)",
  "[mhfu] pos frame 240 area 7 (0, 0, 0)",
  "[ram-dump] trigger vblank=246 path=second.bin",
  "[present-census] swapchain=0 software=300 software_after_gpu=0 display_fb_sampled_draws=0"
].join("\r\n");
const events = captures(out, err);
assert.equal(events.length, 2);
assert.equal(events[0].previous, "stage006");
assert.equal(events[0].since, undefined);
assert.equal(events[1].since, 80);
const boundary = captures(out, err.replace("frame 80", "frame 70"));
assert.equal(boundary[0].pose.area, 7);
assert.equal(boundary[0].since, 70);
for (const bad of [out.replace(boot, "bad"), out.replace("300", "301"), out + out,
  out.replace("VBlank diagnostic stop at 300", "GE display list PC is invalid")])
  assert.throws(() => captures(bad, err));
for (const bad of [err + "\nMHFUNative guest error: fault", err.replace("software=300", "software=0"),
  err.replace("stage006 ->", "stage009 ->"), err.replace("frame 240", "frame 130"),
  err.replace("246", "301"), err.replace("second", "first sample"), err.replace("246", "70"),
  err.replace("67108864", "128"), ""])
  assert.throws(() => captures(out, bad));

const overlay = 0x09d63100, vtable = 0x089c1000, pc = overlay + 128;
const table = 0x09d6a000, header = Buffer.alloc(64);
const lists = [{ name: "spots", address: table + 64, bytes: Buffer.alloc(24, 1) },
  { name: "exits", address: table + 88, bytes: Buffer.alloc(52, 2) }];
header.writeUInt32LE(lists[0].address, 16);
header.writeUInt32LE(lists[1].address, 48);
header[61] = header[62] = 1;
const c = { id: 7, index: 39, vtable, pc, table, header, lists };
const words = (...values) => {
  const data = Buffer.alloc(values.length * 4);
  values.forEach((x, i) => data.writeUInt32LE(x, 4 * i));
  return data;
};
const ram = new Map([
  [overlay, words(0x336f574d)], [overlay + 4, words(39)], [overlay + 8, words(overlay)],
  [0x089cbd04, words(0x08800000)], [0x08800000 + 2692, words(0x08810000)],
  [0x08810298, words(7 << 16)], [0x09a4f1a0, words(0x08820000)],
  [0x08820000, words(0x08830000)], [0x08830000, words(vtable)], [vtable + 40, words(pc)],
  // Negative addiu immediate, including a nonzero carry into the high half.
  [pc, words(0x3c0209d7, 0x03e00008, 0x2442a000)], [table, header],
  ...lists.map(r => [r.address, r.bytes])
]);
const read = (a, n) => {
  const b = ram.get(a);
  assert.equal(b.length, n);
  return Buffer.from(b);
};
assert.equal(verify(read, c), 7);
assert.equal(verify(read, { ...c, id: 8 }), 7); // The caller must exclude this sample.
assert.throws(() => verify(read, { ...c, vtable: vtable + 188 }), /vtable/);
assert.throws(() => verify(read, { ...c, index: 40 }), /overlay/);
for (const [address, offset, reason] of [
  [vtable + 40, 0, /method/], [pc, 4, /instructions/], [pc, 8, /table/],
  [table, 16, /header/], [table, 61, /header/],
  [table + 64, 23, /spots/], [table + 88, 51, /exits/]
]) {
  assert.throws(() => verify((a, n) => {
    const b = read(a, n);
    if (a === address) b[offset] ^= 1;
    return b;
  }, c), reason);
}

// Upper-half flags describe separate records. Do not strip them into
// normal exits, even when a flagged record has the same destination.
const { destinations, variants, stageInfo } = require("../tools/stage_exits");
const exits = Buffer.alloc(104);
exits.writeUInt32LE(12);
exits.writeUInt32LE(0x1000c, 52);
assert.deepEqual(destinations(exits), { exits: [12], flagged: [12] });
assert.throws(() => destinations(exits.subarray(4)), /Incomplete/);
for (const invalid of [0, 267, 0x2000c]) {
  exits.writeUInt32LE(invalid);
  assert.throws(() => destinations(exits), /encoding/);
}

const choices = variants(128, table);
assert.deepEqual(choices.map(x => [x.key, x.address, x.count]),
  [[14, table - 208, 2], [15, table - 104, 2]]);
assert.deepEqual(variants(8, table).map(x => x.key), [8, 29]);
assert.deepEqual(variants(89, table).map(x => x.key), [9, 10, 22]);
assert.deepEqual(variants(131, table), []);
const special = { ...c, pointer: pc + 16, count: pc + 72,
  choices: [{ key: 14, exits: [1] }, { key: 15, exits: [2] }] };
ram.set(vtable + 44, words(special.pointer));
ram.set(vtable + 48, words(special.count));
for (const [selector, expected] of [[14, [1]], [15, [2]], [11, []], [0x1000e, []]]) {
  ram.set(0x08820284, words(selector));
  const sample = {};
  verify(read, special, sample);
  assert.deepEqual(sample, { selector, selectedExits: expected });
}
assert.throws(() => verify(read, { ...special, pointer: special.pointer + 4 }), /pair/);

// A zero-filled table qualifies only through the constructor and slot.
// A stale pointer with a zero count must never cause a record read.
const start = overlay + 64, code = Buffer.alloc(256), data = Buffer.alloc(64);
words(0x3c02089c, 0x24421000, 0xae020000).copy(code, 0x54);
words(0x3c0209d6, 0x03e00008, 0x24423240).copy(code, pc - start);
data.writeUInt32LE(0xdeadbeef, 16);
const image = { name: "stage000", index: 32, start, code, data, seeds: new Set([pc]) };
const slots = new Map([[vtable + 40, pc], [vtable + 44, 0x088cab34], [vtable + 48, 0x088cab64]]);
const info = () => stageInfo(image, a => slots.get(a));
assert.deepEqual(info().lists, []);
data[62] = 1;
assert.throws(info, /outside stage/);
data[62] = 0;
slots.set(vtable + 40, pc + 4);
assert.throws(info, /method/);
