#!/usr/bin/env node
// Read-only check of the US v1.01 stage objects in private gameplay snapshots.
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { parseArgs } = require("node:util");
const { indexImages, report } = require("../../../tools/function_map");
const { annotate } = require("./map_functions");
const { loadCorpus } = require("../tests/mapped");
const { mainWords, vtableOf, stageInfo, inventory } = require("./stage_exits");
const boot = require("../tests/differential")({}).image;
const base = 0x08000000, size = 64 * 1024 * 1024, overlay = 0x09d63100;

function candidates(work, bootFile) {
  const images = loadCorpus(work), result = report(indexImages(images));
  annotate(images, result);
  const byName = new Map(images.map(i => [i.name, i]));
  const stages = new Map();
  for (const { image, pc, refs, hint } of result.matches.flatMap(g => g.members)) {
    if (!hint) continue;
    const { code, start, data, index } = byName.get(image);
    if (stages.has(image)) throw Error("Duplicate stage " + image);
    const vtable = vtableOf(byName.get(image));
    const table = Number(refs[0].target), dataBase = start + code.length;
    const header = data.subarray(table - dataBase, table - dataBase + 64);
    const lists = [];
    for (const [name, field, stride] of [["spots", 16, 24], ["exits", 48, 52]]) {
      if (!hint[name]) continue;
      const address = header.readUInt32LE(field), offset = address - dataBase;
      lists.push({ name, address, bytes: data.subarray(offset, offset + stride * hint[name]) });
    }
    stages.set(image, { id: +image.slice(5), index, vtable, pc: +pc, table, header, lists,
      spots: hint.spots, exits: hint.exits });
  }
  if (stages.size !== 223) throw Error("Expected 223 distinct landmark hints");
  if (!bootFile) return stages;
  const word = mainWords(bootFile), full = new Map();
  for (const image of images.filter(i => i.region === 3)) {
    const info = stageInfo(image, word), hint = stages.get(image.name);
    if (hint && (hint.pc !== info.pc || hint.table !== info.table))
      throw Error("Hint disagrees with vtable in " + image.name);
    full.set(image.name, { ...info, hint: !!hint });
  }
  if (full.size !== 267) throw Error("Incomplete stage inventory");
  return full;
}

// Read only the ranges in use. Hundreds of complete RAM files would cost GiB.
function snapshot(file, inspect) {
  const fd = fs.openSync(file, "r");
  try {
    if (fs.fstatSync(fd).size !== size) throw Error("Wrong dump size");
    return inspect((address, length) => {
      if (address < base || address + length > base + size || address % 4)
        throw Error("Invalid RAM address " + address.toString(16));
      const bytes = Buffer.alloc(length);
      if (fs.readSync(fd, bytes, 0, length, address - base) !== length) throw Error("Short read");
      return bytes;
    });
  } finally { fs.closeSync(fd); }
}

function verify(read, c, sample = {}) {
  const word = a => read(a, 4).readUInt32LE();
  const area = read(word(word(0x089cbd04) + 2692) + 0x298, 4).readUInt16LE(2);
  if (word(overlay) !== 0x336f574d || word(overlay + 4) !== c.index || word(overlay + 8) !== overlay)
    throw Error("Wrong overlay header");
  if (area !== c.id) return area; // A new overlay can precede the hunter by several frames.
  const quest = word(0x09a4f1a0), vtable = word(word(quest));
  if (vtable !== c.vtable) throw Error("Wrong active stage vtable");
  if (c.choices) {
    if (word(vtable + 44) !== c.pointer || word(vtable + 48) !== c.count)
      throw Error("Wrong exit method pair");
    if (c.choices.length) {
      sample.selector = word(quest + 0x284);
      sample.selectedExits = c.choices.find(g => g.key === sample.selector)?.exits ?? [];
    }
  }
  const pc = word(vtable + 40);
  if (pc !== c.pc) throw Error("Wrong landmark method");
  const code = read(pc, 12);
  if (code.readUInt16LE(2) !== 0x3c02 || code.readUInt32LE(4) !== 0x03e00008 ||
      code.readUInt16LE(10) !== 0x2442) throw Error("Wrong getter instructions");
  const table = code.readUInt16LE() * 65536 + code.readInt16LE(8);
  if (table !== c.table || !read(table, 64).equals(c.header)) throw Error("Wrong table address or header");
  for (const { name, address, bytes } of c.lists)
    if (!read(address, bytes.length).equals(bytes)) throw Error("Changed " + name);
  return area;
}

function captures(out, err) {
  const stops = out.match(/^Runtime stopped:.*$/gm) || [];
  const stop = Number(stops[0]?.match(/^Runtime stopped: VBlank diagnostic stop at (\d+)$/)?.[1]);
  const census = err.match(/^\[present-census\].*$/gm) || [];
  const hashes = out.match(/^SHA-256:.*$/gm) || [];
  if (hashes.length !== 1 || hashes[0].slice(8).trim() !== boot ||
      stops.length !== 1 || !stop || census.length !== 1 ||
      +census[0].match(/swapchain=0 software=(\d+) software_after_gpu=0\b/)?.[1] !== stop ||
      /guest error:|Native error:/i.test(err)) throw Error("Expected a clean US v1.01 headless run");

  let stage, previous, pose, since;
  const dumps = [], files = new Set();
  for (const line of err.split(/\r?\n/)) {
    if (line.startsWith("[ovl] stage:")) {
      const change = line.match(/^\[ovl\] stage: (-|stage\d+) -> (stage\d+)$/);
      if (!change || change[1] !== (stage || "-")) throw Error("Broken stage sequence");
      previous = stage;
      stage = change[2];
      since = undefined;
    }
    const p = line.match(/^\[mhfu\] pos frame (\d+) area (\d+) \(/);
    if (p) {
      if (pose && +p[1] <= pose.frame) throw Error("Out-of-order position log");
      pose = { frame: +p[1], area: +p[2] };
      if (pose.area === Number(stage?.slice(5))) since ??= pose.frame;
      else since = undefined;
      // The host dumps before logging this frame's position.
      const last = dumps.at(-1);
      if (last?.frame === pose.frame && last.stage === stage) Object.assign(last, { pose, since });
    }
    if (!line.startsWith("[ram-dump]")) continue;
    const m = line.match(/^\[ram-dump\] (?:trigger )?vblank=(\d+) path=(.+\.bin)(?: bytes=67108864)?$/);
    if (!m || !stage || !pose || +m[1] > stop || +m[1] <= (dumps.at(-1)?.frame || 0) ||
        +m[1] < pose.frame || +m[1] - pose.frame > 60 || files.has(m[2])) throw Error("Invalid or stale dump log");
    files.add(m[2]);
    dumps.push({ stage, previous, pose, since, file: m[2], frame: +m[1] });
  }
  if (!dumps.length) throw Error("No dumps");
  return dumps;
}

function audit(stages, root, tags) {
  const confirmed = new Map(), transitions = [];
  for (const tag of tags) {
    if (!/^[\w-]+$/.test(tag)) throw Error("Invalid run name");
    const log = ext => fs.readFileSync(path.join(root, "mhfu", tag + ext), "utf8");
    const dir = path.resolve(root, tag);
    let accepted = 0;
    for (const { stage, previous, pose, since, file, frame } of captures(log(".out"), log(".err"))) {
      const c = stages.get(stage);
      if (!c || path.dirname(path.resolve(file)) !== dir) throw Error("Unexpected stage or dump path in " + tag);
      try {
        const sample = {};
        const area = snapshot(file, read => verify(read, c, sample));
        // At an area change either the actor or the last logged pose can
        // still belong to the previous stage. Never credit either case.
        if (area !== c.id || pose.area !== c.id) {
          if (pose.area !== Number(previous?.slice(5)) || since !== undefined ||
              (area !== pose.area && (area !== c.id || pose.frame === frame)))
            throw Error("Unexpected area or inconsistent position log");
          transitions.push({ tag, frame, stage, previous });
          continue;
        }
        const record = confirmed.get(stage) || { stage, spots: c.spots, exits: c.exits, samples: [] };
        if (c.explicit) record.flagged = c.explicit.flagged.length;
        record.samples.push({ tag, frame, elapsed: frame - (since ?? frame), ...sample });
        confirmed.set(stage, record);
        accepted++;
      } catch (e) { throw Error([tag, stage, frame, e.message].join(" ")); }
    }
    if (!accepted) throw Error("No active samples in " + tag);
  }
  const records = [...confirmed.values()].sort((a, b) => a.stage.localeCompare(b.stage));
  const sum = key => records.reduce((n, r) => n + r[key], 0);
  return { verified: records.length, candidates: stages.size, spots: sum("spots"), exits: sum("exits"),
    ...(records[0]?.flagged !== undefined ? { flagged: sum("flagged") } : {}),
    samples: records.reduce((n, r) => n + r.samples.length, 0), transitions,
    entryOnly: records.filter(r => r.samples.every(s => s.elapsed < 120)).map(r => r.stage),
    missing: [...stages.keys()].filter(k => !confirmed.has(k)).sort(), records };
}

module.exports = { candidates, captures, verify, snapshot, audit };
if (require.main === module) {
  try {
    const { positionals: [work, root, ...tags], values } = parseArgs({ allowPositionals: true,
      options: { json: { type: "boolean" }, partial: { type: "boolean" },
        boot: { type: "string" }, inventory: { type: "boolean" } } });
    if (values.inventory) {
      if (!work || root || !values.boot || values.partial) throw Error("Expected WORK --boot BOOT.BIN --inventory");
      console.log(JSON.stringify(inventory(candidates(work, values.boot)), null, 2));
      return;
    }
    if (!tags.length || new Set(tags).size !== tags.length)
      throw Error("Expected WORK CAPTURE_ROOT RUN [RUN ...] [--boot BOOT.BIN] [--partial] [--json]");
    const result = audit(candidates(work, values.boot), root, tags);
    const { records, ...summary } = result;
    console.log(JSON.stringify(values.json ? result : summary, null, 2));
    if (result.missing.length && !values.partial) process.exitCode = 1;
  } catch (err) { console.error(err.message); process.exitCode = 2; }
}
