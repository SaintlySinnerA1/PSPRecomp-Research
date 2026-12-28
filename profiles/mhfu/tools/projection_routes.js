#!/usr/bin/env node
// US v1.01. Static leads only. Use projection_coverage.js for execution.
"use strict";
const { loadCorpus } = require("../tests/mapped");
const { inventory } = require("./projection_coverage");

const constructors = new Map([
  [0x088c3b5c, 6], [0x088c435c, 13], [0x088c454c, 15], [0x088c566c, 32]
]);
const presets = 0x09cf8c80;
const hex = n => "0x" + n.toString(16).toUpperCase().padStart(8, "0");

function select(flags) {
  // Bit 0 skips both calls. Bit 1 takes precedence over bit 2.
  if (flags & 1) return null;
  if (flags & 2) return "0x09CC0E3C";
  return flags & 4 ? "0x09CC1118" : null;
}

function decode(game, index) {
  // Effect 13 stores a pointer to a 28-byte preset at object + 148.
  const offset = presets - game.start - game.code.length + index * 28;
  if (index >= 12 || offset < 0 || offset + 28 > game.data.length)
    throw Error("Unknown effect preset " + index);
  const count = game.data.readInt16LE(offset);
  if (count < 1 || count > 3) throw Error("Unexpected effect layer count");
  return Array.from({ length: count }, (_, i) => {
    const flags = game.data.readUInt32LE(offset + 4 + i * 4);
    return { flags: hex(flags), ra: select(flags) };
  });
}

function scan(stage, game) {
  const { name, start, code, data } = stage;
  const calls = [];
  for (let i = 0; i < code.length; i += 4) {
    const op = code.readUInt32LE(i);
    if (op >>> 26 !== 3) continue;
    const target = (op & 0x03ffffff) * 4;
    const type = constructors.get(target);
    if (!type) continue;
    const call = { stage: name, pc: hex(start + i), constructor: hex(target), type };
    if (type === 13) {
      // LUI a1 just before JAL or separated by LW a0. ADDIU in the delay slot.
      const bad = () => Error("Unexpected preset argument in " + name + " at " + call.pc);
      if (i < 8 || i + 8 > code.length) throw bad();
      const prev = code.readUInt32LE(i - 4);
      const hi = prev === 0x8c44f1a0 ? code.readUInt32LE(i - 8) : prev;
      const lo = code.readUInt32LE(i + 4);
      if (hi >>> 16 !== 0x3c05 || lo >>> 16 !== 0x24a5) throw bad();
      const offset = (hi << 16) + (lo << 16 >> 16) - start - code.length;
      if (offset < 0 || offset % 4 || offset + 4 > data.length) throw bad();
      call.index = data.readUInt16LE(offset + 2);
      call.layers = decode(game, call.index);
    }
    calls.push(call);
  }
  return calls;
}

function routes(images) {
  const stages = images.filter(im => im.region === 3);
  const game = images.find(im => im.name === "game_sub");
  if (!game || stages.length !== 267 || new Set(stages.map(im => im.name)).size !== stages.length)
    throw Error("Expected the complete US v1.01 stage set and game_sub");
  const calls = stages.flatMap(stage => scan(stage, game));
  const sites = inventory(images);
  const byReturn = new Map([
    ["0x09CBD48C", 6], ["0x09CC0E3C", 13], ["0x09CC1118", 13],
    ["0x09CC2BF4", 15], ["0x09CCAFD8", 32]
  ]);
  const leads = [];
  for (const [ra, type] of byReturn) {
    if (!sites.some(site => site.image === game.name && site.ra === ra))
      throw Error("Missing projection site " + ra);
    const matches = calls.filter(c => c.type === type &&
      (type !== 13 || c.layers.some(l => l.ra === ra)));
    leads.push({ ra, type, references: matches.length, stages: [...new Set(matches.map(c => c.stage))] });
  }
  return { stageCount: stages.length, leads, calls };
}

module.exports = { select, scan, routes };
if (require.main === module) {
  try {
    if (process.argv.length !== 3) throw Error("Expected WORK");
    console.log(JSON.stringify(routes(loadCorpus(process.argv[2])), null, 2));
  } catch (e) { console.error(e.message); process.exitCode = 2; }
}
