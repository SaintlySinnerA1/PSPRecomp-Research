#!/usr/bin/env node
// US v1.01. A missing map reference alone is not a test for unused code.
"use strict";
const fs = require("node:fs");
const { DataBin } = require("./databin");
const { mainWords, stageInfo } = require("./stage_exits");
const { loadCorpus } = require("../tests/mapped");
const { digest } = require("../../../tools/function_map");

function check(ok, message) {
  if (!ok) throw Error(message);
}

function readMaps(image) {
  const address = image.start + image.code.length, data = image.data;
  // GameSys + 0x6af10 indexes this table. The loader takes the first
  // halfword for camp. The lobby uses row zero.
  return Array.from({ length: 32 }, (_, i) => {
    const row = 0x09ce4808 + i * 8 - address;
    const count = data.readUInt32LE(row), pointer = data.readUInt32LE(row + 4);
    const offset = pointer - address;
    check(count <= 13 && (count ? offset >= 0 && !(offset % 2) && offset + count * 2 <= data.length :
      pointer === 0), "Invalid map row " + i);
    const ids = Array.from({ length: count }, (_, j) => data.readUInt16LE(offset + 2 * j));
    check(ids.every(n => n > 0 && n <= 266), "Invalid stage in map " + i);
    return ids;
  });
}

function readQuests(pack, maps) {
  const first = pack.readUInt32LE();
  check(first >= 8 && !(first % 4) && first <= pack.length && !pack.readUInt32LE(first - 4),
    "Invalid quest directory");
  const quests = [];
  for (let p = 0; p < first - 4; p += 4) {
    const start = pack.readUInt32LE(p), end = pack.readUInt32LE(p + 4) || pack.length;
    check(start >= first && end >= start + 0x1d && end <= pack.length, "Invalid quest extent");
    const id = pack.readUInt16LE(start + 0x18), map = pack[start + 0x1c];
    check(map && maps[map]?.length, "Quest has no map " + id);
    quests.push({ id, map });
  }
  return quests;
}

// Gallery +4 distinguishes prerecorded films. For an in-engine scene
// the low bit of the variant selects +8 or +10. Zero is padding here.
function readGallery(table) {
  check(table.length === 61 * 12, "Incomplete Gallery");
  const scenes = [], movies = [];
  for (let off = 0; off < table.length; off += 12) {
    const kind = table.readUInt16LE(off + 4), id = table.readUInt16LE(off + 6);
    const first = table.readUInt16LE(off + 8), second = table.readUInt16LE(off + 10);
    check(table[off + 3] === off / 12 && kind <= 1, "Invalid Gallery entry");
    if (kind) {
      check(!first && !second, "Unexpected stage on prerecorded film");
      movies.push(id);
    } else {
      check(first > 0 && first <= 266 && second <= 266, "Invalid Gallery stage");
      scenes.push({ id, stages: second ? [first, second] : [first] });
    }
  }
  return { scenes, movies };
}

function archive(file, boot) {
  const db = new DataBin(file, boot);
  try {
    const hash = require("node:crypto").createHash("sha256");
    function entry(id) {
      const at = db.header.readUInt32LE(id * 4), end = db.header.readUInt32LE(id * 4 + 4);
      check(at > 0 && end > at && end * 2048 <= db.size, "Invalid asset bounds " + id);
      const bytes = db.readSectorRun(at, (end - at) * 2048);
      hash.update(bytes);
      return bytes;
    }
    // game_task 0x09a62d98/0x09a62ddc. This is the ordinary field path.
    // Some rooms (farm) can select a different pack. Index zero actually
    // addresses the final stage *code* overlay immediately before scenery.
    const packs = Array.from({ length: 267 }, (_, id) => {
      const b = entry(0x16b0 + id);
      if (!id) {
        check(b.readUInt32LE() === 0x336f574d && b.readUInt32LE(4) === 298,
          "Expected the stage266 overlay before the scenery packs");
        return { type: "overlay" };
      }
      const count = b.readUInt32LE();
      check(count >= 6 && count <= 8, "Invalid scenery directory " + id);
      const empty = b.subarray(4, 4 + count * 8).every(v => !v);
      return { type: empty ? "empty" : "populated", hash: digest(b) };
    });
    const questPacks = Array.from({ length: 11 }, (_, i) => entry(5342 + i));
    check(hash.digest("hex") === "9bf673e07b9389d8829d5ff4f59daf1a301eadcdaf9f9c88df7ed36d11eaa742",
      "Unexpected US scenery or quest corpus");
    return { packs, questPacks };
  } finally { fs.closeSync(db.fd); }
}

// Normalize only the known vptr loads in the constructor and destructor
// and the low half of the slot +40 getter. Keep all other bytes exact.
function template(code, info) {
  if (code.length !== 432) return;
  const copy = Buffer.from(code);
  for (const off of [0x54, 0x94]) {
    check(code.readUInt16LE(off + 2) === 0x3c02 && code.readUInt16LE(off + 6) === 0x2442 &&
      code.readUInt16LE(off) * 65536 + code.readInt16LE(off + 4) === info.vtable,
      "Unexpected vtable materialization");
    copy.writeUInt16LE(0, off);
    copy.writeUInt16LE(0, off + 4);
  }
  check(info.pc === 0x09d63220 && code.readUInt16LE(0xe8) === (info.table & 65535),
    "Unexpected getter");
  copy.writeUInt16LE(0, 0xe8);
  return digest(copy);
}

function classify(row) {
  if (row.maps.length || row.scenes.length || row.incoming.length || row.landmarks || !row.minimal)
    return "other";
  if (!row.id && row.pack === "overlay") return "reset";
  if (row.pack === "empty") return "empty-slot";
  if (row.samePack.includes(1)) return "stage001-copy";
  return "unresolved";
}

function investigate(work, boot, data) {
  const word = mainWords(boot), images = loadCorpus(work);
  const maps = readMaps(images.find(i => i.name === "game_sub"));
  const gallery = images.find(i => i.name === "gallery_task");
  const offset = 0x09a61080 - gallery.start - gallery.code.length;
  const { scenes, movies } = readGallery(gallery.data.subarray(offset, offset + 61 * 12));
  const { packs, questPacks } = archive(data, boot);
  const quests = questPacks.flatMap(pack => readQuests(pack, maps));
  check(quests.length === 403 && new Set(quests.map(q => q.id)).size === quests.length,
    "Expected 403 distinct packaged quests");
  const stages = images.filter(i => i.region === 3).map(image => {
    const info = stageInfo(image, word);
    return { ...info, signature: template(image.code, info) };
  }).sort((a, b) => a.id - b.id);
  check(stages.length === 267 && stages.every((s, i) => s.id === i) && stages[0].signature,
    "Incomplete stage inventory");
  const incoming = stages.map(() => new Set());
  for (const s of stages) {
    for (const to of [...s.explicit.exits, ...s.explicit.flagged, ...s.choices.flatMap(c => c.exits)])
      incoming[to].add(s.id);
  }
  const rows = stages.map(s => {
    const id = s.id, pack = packs[id];
    const row = {
      id, maps: maps.flatMap((list, i) => list.includes(id) ? [i] : []),
      quests: quests.filter(q => maps[q.map].includes(id)).length,
      scenes: scenes.filter(g => g.stages.includes(id)).map(g => g.id),
      incoming: [...incoming[id]], landmarks: !!(s.spots || s.exits || s.choices.length),
      minimal: s.signature === stages[0].signature, pack: pack.type,
      samePack: packs.flatMap((p, i) => i !== id && p.hash && p.hash === pack.hash ? [i] : [])
    };
    return { ...row, classification: classify(row) };
  });
  return {
    summary: { stages: stages.length, maps: maps.length, mappedStages: new Set(maps.flat()).size,
      quests: quests.length, questStages: rows.filter(r => r.quests).length,
      scenes: scenes.length, sceneStages: rows.filter(r => r.scenes.length).length, movies: movies.length,
      noMap: rows.filter(r => !r.maps.length).map(r => r.id),
      reset: rows.filter(r => r.classification === "reset").map(r => r.id),
      empty: rows.filter(r => r.classification === "empty-slot").map(r => r.id),
      copies: rows.filter(r => r.classification === "stage001-copy").map(r => r.id) },
    rows
  };
}

module.exports = { classify, readMaps, readQuests, readGallery, template, investigate };
if (require.main === module) {
  try {
    const { positionals, values } = require("node:util").parseArgs({
      allowPositionals: true, options: { json: { type: "boolean" } }
    });
    if (positionals.length !== 3) throw Error("Expected WORK BOOT.BIN DATA.BIN [--json]");
    const result = investigate(...positionals);
    console.log(JSON.stringify(values.json ? result : result.summary, null, 2));
  } catch (e) { console.error(e.message); process.exitCode = 2; }
}
