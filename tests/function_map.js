"use strict";
const assert = require("node:assert/strict");
const { indexImages, report } = require("../tools/function_map");
const ret = 0x03e00008, start = 0x1000;
function image(name, words, starts = [0], base = start) {
  const code = Buffer.alloc(4 * words.length);
  words.forEach((w, i) => code.writeUInt32LE(w, 4 * i));
  return { name, start: base, code, end: base + 0x10000, seeds: new Set(starts.map(i => base + 4 * i)) };
}
const pair = (a, b, options = {}) => report(indexImages([a, b], options), options);
const op = (addr, offset = 8) => [
  0x3c020000 + ((addr + 0x8000) >>> 16), 0x24420000 + (addr & 65535),
  0x8c430000 + offset, 0x00641021, ret, 0
];
const a = image("a", op(0x9000));
const b = image("b", [...op(0x7600), 0, 0], [0], 0x2000);
const symbols = { "a:0x00001000": "lookup" };
const group = pair(a, b, { symbols }).matches[0];
assert.equal(group.confidence, "relocated");
assert.equal(group.members[1].suggestion, "lookup");
assert.equal(group.members[0].refs[0].target, "0x00009000");
assert.equal(pair(a, b, { exact: true }).families, 0);
assert.equal(pair(a, image("b", op(0x9000))).matches[0].confidence, "exact");
assert.equal(pair(a, image("b", op(0x7600, 12))).families, 0);
assert.equal(pair(image("a", op(0x100000)), image("b", op(0x110000))).families, 0);
assert.equal(pair(a, image("b", [...op(0x9000).slice(0, -1), 0x24420001])).families, 0);
assert.equal(pair(a, image("b", op(0x9000).slice(0, -1))).ranges, 1);
assert.equal(pair(a, image("b", [0x10000005, 0, ret, 0])).ranges, 1);
assert.equal(pair(a, image("b", [ret, 0, ret, 0])).ranges, 1);
assert.throws(() => pair(a, a), /duplicate/);
assert.throws(() => pair(a, image("b", [ret, 0], [2])), /seed/);
assert.throws(() => pair(a, b, { from: "a:0x00001004" }), /No complete/);

const duplicate = image("b", [...op(0x8000), ...op(0x8100)], [0, 6]);
const alternatives = pair(a, duplicate, { symbols }).matches[0];
assert.equal(alternatives.confidence, "ambiguous");
assert.equal(alternatives.members[1].alternatives, 2);
assert.ok(alternatives.members.every(m => !m.suggestion));
const conflict = pair(a, b, { symbols: { ...symbols, "b:0x00002000": "other" } });
assert.equal(conflict.ambiguous, 1);
const leaf = target => [0x3c020000, ret, 0x34420000 + target];
const short = pair(image("a", leaf(0x8000)), image("b", leaf(0x9000)), { symbols }).matches[0];
assert.equal(short.confidence, "short");
assert.equal(short.members[1].suggestion, undefined);

// Preserve call multiplicity and only normalize calls into known seeds.
const calls = (name, first, second) => image(name,
  [0x0c000000 + first, 0, 0x0c000000 + second, 0, ret, 0, ret, 0, ret, 0], [0, 6, 8]);
const source = calls("a", 0x406, 0x406), from = "a:0x00001000";
assert.equal(pair(source, calls("b", 0x408, 0x408), { from }).families, 1);
assert.equal(pair(source, calls("b", 0x406, 0x408), { from }).families, 0);
assert.equal(pair(source, calls("b", 0x407, 0x407), { from }).families, 0);
assert.equal(pair(image("a.x", op(0x8000)), image("a.y", op(0x8100)), { cross: true }).families, 0);
assert.equal(pair(image("a.x", op(0x8000)), image("b.x", op(0x8100)), { cross: true }).families, 1);

// Static role evidence is independent of the address pattern.
const { landmarks, annotate } = require("../profiles/mhfu/tools/map_functions");
const spot = image("stage", [0x3c020000, ret, 0x2442100c]);
spot.region = 3;
spot.data = Buffer.alloc(88);
spot.data.writeUInt32LE(0x104c, 16);
spot.data[62] = 1;
spot.data.writeUInt16LE(1, 66);
spot.data.writeFloatLE(3, 80);
assert.equal(landmarks(spot, 0x100c).spots, 1);
assert.equal(landmarks(spot, 0x1010), undefined);
const hint = { image: "stage", pc: "0x00001000", size: 12, refs: [{ kind: "data", target: "0x0000100c" }] };
const match = { matches: [{ members: [structuredClone(hint)] }] };
annotate([spot], match);
assert.equal(match.landmarkHints, 1);
assert.equal(match.matches[0].members[0].hint.role, "stage_landmarks");
const tie = { matches: [{ members: [hint, structuredClone(hint)] }] };
annotate([spot], tie);
assert.equal(tie.landmarkHints, 0);
spot.data[62] = 2;
assert.equal(landmarks(spot, 0x100c), undefined);
spot.data[62] = 1;
spot.data.writeFloatLE(NaN, 80);
assert.equal(landmarks(spot, 0x100c), undefined);
spot.data[62] = 0;
assert.equal(landmarks(spot, 0x100c), undefined);

// A tiny synthetic work directory exercises the public CLI without a game.
const fs = require("node:fs"), os = require("node:os"), path = require("node:path");
const { spawnSync } = require("node:child_process");
const dir = fs.mkdtempSync(path.join(os.tmpdir(), "function-map-"));
try {
  const write = (name, data) => fs.writeFileSync(path.join(dir, name), data);
  for (const name of ["images", "seeds"]) fs.mkdirSync(path.join(dir, name));
  const jobs = ["name\telf\tcode_lo\tcode_hi\tseeds\tout_dir\tprefix\textra_ranges"];
  const table = [];
  for (const [i, im] of [a, b].entries()) {
    const elf = Buffer.alloc(320 + im.code.length);
    elf.writeUInt32BE(0x7f454c46);
    elf[4] = elf[5] = 1;
    for (const [offset, value] of [[28, 52], [44, 1], [52, 1], [56, 256], [60, im.start - 64],
      [68, elf.length - 256], [72, 0x10040], [256, 0x336f574d], [260, i + 1],
      [264, im.start - 64], [268, im.code.length]]) elf.writeUInt32LE(value, offset);
    im.code.copy(elf, 320);
    write("images/" + im.name + ".elf", elf);
    write("seeds/" + im.name + ".txt", "0x" + im.start.toString(16).padStart(8, "0"));
    table.push("MHFU_OVERLAY(" + (i + 1) + ", 3, " + im.name + ")");
    jobs.push([im.name, "-", im.start, im.start + im.code.length, "-", "-", "-", "-"].join("\t"));
  }
  write("jobs.tsv", jobs.join("\n"));
  write("overlay_table.inc", table.join("\n"));
  write("symbols.json", JSON.stringify(symbols));
  const cli = (...args) => spawnSync(process.execPath,
    [require.resolve("../profiles/mhfu/tools/map_functions"), dir, "--json", ...args],
    { encoding: "utf8", windowsHide: true });
  const good = cli("--symbols", path.join(dir, "symbols.json"), "--from", "a:0x1000");
  assert.equal(good.status, 0, good.stderr);
  assert.equal(JSON.parse(good.stdout).matches[0].members[1].suggestion, "lookup");
  assert.equal(JSON.parse(cli("--exact").stdout).families, 0);
  assert.equal(JSON.parse(cli("--against", dir, "--from", "a.a:0x1000").stdout).candidates, 4);
  write("overlay_table.inc", [table[0], table[0]].join("\n"));
  assert.match(cli().stderr, /overlay table/);
  write("overlay_table.inc", table.join("\n"));
  write("images/a.elf", Buffer.alloc(15));
  assert.match(cli().stderr, /Wrong ELF/);
} finally {
  fs.rmSync(dir, { recursive: true, force: true });
}
