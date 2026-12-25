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
