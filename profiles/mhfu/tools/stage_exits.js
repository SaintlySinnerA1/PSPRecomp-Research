// ULUS-10391 only. Use with the pinned overlay corpus, never to infer
// symbols from empty tables in an unknown build.
"use strict";
const fs = require("node:fs");
const { digest } = require("../../../tools/function_map");

function mainWords(file) {
  const b = fs.readFileSync(file);
  if (digest(b) !== require("../tests/differential")({}).image) throw Error("Wrong US BOOT.BIN");
  const ph = b.readUInt32LE(28), offset = b.readUInt32LE(ph + 4);
  const base = b.readUInt32LE(ph + 8), size = b.readUInt32LE(ph + 16);
  return a => {
    if (a % 4 || a < base || a + 4 > base + size) throw Error("Outside main load segment");
    return b.readUInt32LE(a - base + offset);
  };
}

function vtableOf({ name, code, start }) {
  // Constructor sets the vptr at 0(s0). Vtables are not uniformly spaced.
  if (!/^stage\d{3}$/.test(name) || start !== 0x09d63140 ||
      code.readUInt16LE(0x56) !== 0x3c02 || code.readUInt16LE(0x5a) !== 0x2442 ||
      code.readUInt32LE(0x5c) !== 0xae020000) throw Error("Unexpected constructor in " + name);
  return code.readUInt16LE(0x54) * 65536 + code.readInt16LE(0x58);
}

function records(data, base, address, length) {
  const off = address - base;
  if (off < 0 || address % 4 || off + length > data.length) throw Error("Record outside stage data");
  return data.subarray(off, off + length);
}

function destinations(bytes) {
  const exits = [], flagged = [];
  if (bytes.length % 52) throw Error("Incomplete exit");
  for (let off = 0; off < bytes.length; off += 52) {
    const id = bytes.readUInt16LE(off), flag = bytes.readUInt16LE(off + 2);
    if (!id || id > 266 || flag > 1) throw Error("Unknown exit encoding");
    (flag ? flagged : exits).push(id);
  }
  return { exits, flagged };
}

// Reviewed branches in the six local overrides. The two main wrappers
// at 0x088c7280/98 pass *(quest + 0x284) in a1. Offsets are relative to
// the header returned by slot 40. Single-record alternatives have padding.
function variants(id, table) {
  let keys, first, stride, count;
  if (id === 8) [keys, first, stride, count] = [[8, 29], -112, 56, 1];
  else if (id === 89) [keys, first, stride, count] = [[9, 10, 22], -232, 56, 1];
  else if (id >= 127 && id <= 130) [keys, first, stride, count] = [[14, 15], -208, 104, 2];
  else return [];
  return keys.map((key, i) => ({ key, address: table + first + stride * i, count }));
}

function stageInfo(image, word) {
  const { code, start, data, index, seeds } = image;
  const id = +image.name.slice(5), vtable = vtableOf(image);
  const pc = word(vtable + 40), pointer = word(vtable + 44), count = word(vtable + 48);
  const j = pc - start, base = start + code.length;
  if (!seeds.has(pc) || j < 0 || j + 12 > code.length || code.readUInt16LE(j + 2) !== 0x3c02 ||
      code.readUInt32LE(j + 4) !== 0x03e00008 || code.readUInt16LE(j + 10) !== 0x2442)
    throw Error("Unexpected landmark method in " + image.name);
  const table = code.readUInt16LE(j) * 65536 + code.readInt16LE(j + 8);
  const header = records(data, base, table, 64);
  const spots = header.readInt8(62), exits = header[61], lists = [];
  if (spots < 0) throw Error("Negative spot count");
  function add(name, address, length) {
    const bytes = records(data, base, address, length);
    lists.push({ name, address, bytes });
    return bytes;
  }
  if (spots) add("spots", header.readUInt32LE(16), spots * 24);
  const explicit = destinations(exits ? add("exits", header.readUInt32LE(48), exits * 52) : Buffer.alloc(0));
  const choices = variants(id, table);
  if (choices.length) {
    if (exits || !seeds.has(pointer) || !seeds.has(count) || pointer !== pc + 16 ||
        count !== pointer + (choices.length === 3 ? 72 : 56)) throw Error("Unexpected exit override");
    for (const choice of choices) {
      const group = destinations(add("selector " + choice.key, choice.address, choice.count * 52));
      if (group.flagged.length) throw Error("Flagged alternate exit");
      choice.exits = group.exits;
    }
  } else if (pointer !== 0x088cab34 || count !== 0x088cab64) throw Error("Unknown exit method pair");
  return { id, vtable, pc, index, table, header, spots, exits, lists, pointer, count, explicit, choices };
}

function inventory(stages) {
  return [...stages].map(([stage, c]) => ({
    stage, hint: c.hint, spots: c.spots, ...c.explicit,
    alternatives: c.choices.map(({ key, exits }) => ({ key, exits }))
  }));
}

module.exports = { mainWords, vtableOf, destinations, variants, stageInfo, inventory };
