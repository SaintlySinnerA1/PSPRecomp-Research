#!/usr/bin/env node
// Map the primary overlay text from prepare_recomp.js. Do not interpret
// the main executable, constructor tables or resources as stage code.
"use strict";
const fs = require("node:fs");
const { join } = require("node:path");
const { parseArgs } = require("node:util");
const { indexImages, report, hex, digest } = require("../../../tools/function_map");

function load(work, prefix = "") {
  const read = file => fs.readFileSync(join(work, file), "utf8").trim().split(/\r?\n/);
  const table = new Map(), ids = new Set(), images = [];
  for (const line of read("overlay_table.inc")) {
    if (line.startsWith("//")) continue;
    const m = /^MHFU_OVERLAY\((\d+), ([0-3]), (\w+)\)$/.exec(line);
    if (!m || table.has(m[3]) || ids.has(+m[1])) throw Error("Invalid overlay table");
    ids.add(+m[1]);
    table.set(m[3], { index: +m[1], region: +m[2] });
  }
  const rows = read("jobs.tsv");
  if (!rows.shift().startsWith("name\telf\tcode_lo\tcode_hi\tseeds\t")) throw Error("Invalid jobs.tsv");
  for (const row of rows) {
    const [name, , lo, hi] = row.split("\t");
    if (name === "main") continue;
    const spec = table.get(name);
    if (!spec || !table.delete(name)) throw Error("Unexpected or duplicate job " + name);
    const b = fs.readFileSync(join(work, "images", name + ".elf"));
    const start = Number(lo), size = Number(hi) - start;
    // The profile emits one ELF32 little-endian PT_LOAD and a 64-byte MWo3 header.
    if (b.length < 320 || b.readUInt32BE(0) !== 0x7f454c46 || b[4] !== 1 || b[5] !== 1 ||
        b.readUInt32LE(28) !== 52 || b.readUInt16LE(44) !== 1 || b.readUInt32LE(52) !== 1 ||
        b.readUInt32LE(56) !== 256 || b.readUInt32LE(60) !== start - 64 ||
        b.readUInt32LE(68) !== b.length - 256 || b.readUInt32LE(72) < b.length - 256 ||
        b.readUInt32LE(256) !== 0x336f574d || b.readUInt32LE(260) !== spec.index ||
        b.readUInt32LE(264) !== start - 64 || b.readUInt32LE(268) !== size || size + 320 > b.length)
      throw Error("Wrong ELF, header or range for " + name);
    const seeds = new Set();
    for (const s of read(join("seeds", name + ".txt"))) {
      if (!s) continue;
      const pc = Number(s);
      if (!/^0x[\da-f]{8}$/i.test(s) || pc % 4 || seeds.has(pc)) throw Error("Invalid seed in " + name);
      if (pc >= start && pc < +hi) seeds.add(pc);
    }
    images.push({ name: prefix + name, start, code: b.subarray(320, 320 + size), data: b.subarray(320 + size), seeds,
      end: start - 64 + b.readUInt32LE(72), ...spec, sha: digest(b) });
  }
  if (table.size || images.length < 2) throw Error("Incomplete overlay jobs");
  return images;
}

// Layout from mhfu_adapter.cpp landmarks() and the profile's spot table
// notes. Several methods return a local pointer. Only propose this role
// when a single one points to plausible nonempty records in the ELF.
function landmarks(image, address) {
  const { data, code, start } = image;
  const base = start + code.length, table = address - base;
  if (table < 0 || table % 4 || table + 64 > data.length) return;
  const spots = data.readInt8(table + 62), exits = data.readUInt8(table + 61);
  if (spots < 0 || !(spots || exits)) return;
  for (const [offset, count, stride] of [[16, spots, 24], [48, exits, 52]]) {
    if (!count) continue;
    const first = data.readUInt32LE(table + offset) - base;
    if (first < 0 || first % 4 || first + count * stride > data.length ||
        (first < table + 64 && table < first + count * stride)) return;
    for (let i = 0; i < count; ++i) {
      const r = first + i * stride;
      for (const j of [4, 8, 12, 16])
        if (!Number.isFinite(data.readFloatLE(r + j))) return;
      if (!(data.readFloatLE(r + 16) > 0)) return;
      if (stride === 24) {
        if (!data.readUInt16LE(r + 2)) return;
      } else {
        const to = data.readUInt32LE(r);
        if (!to || to >= 1024 || !(data.readFloatLE(r + 20) > 0) || !Number.isFinite(data.readFloatLE(r + 20))) return;
      }
    }
  }
  return { role: "stage_landmarks", spots, exits };
}

function annotate(images, result) {
  const byName = new Map(images.map(i => [i.name, i]));
  const roles = new Map();
  for (const family of result.matches) {
    for (const m of family.members) {
      const image = byName.get(m.image);
      if (image.region !== 3 || m.size !== 12 || m.refs.length !== 1 || m.refs[0].kind !== "data") continue;
      const off = Number(m.pc) - image.start;
      if (image.code.readUInt16LE(off + 2) !== 0x3c02 || image.code.readUInt32LE(off + 4) !== 0x03e00008 ||
          image.code.readUInt16LE(off + 10) !== 0x2442) continue;
      const hint = landmarks(image, Number(m.refs[0].target));
      if (hint) roles.set(m.image, roles.has(m.image) ? null : { m, hint });
    }
  }
  result.landmarkHints = 0;
  for (const match of roles.values()) {
    if (!match) continue;
    match.m.hint = match.hint;
    result.landmarkHints++;
  }
}

function main(args) {
  const { values, positionals } = parseArgs({ args, allowPositionals: true, options: {
    against: { type: "string" }, from: { type: "string" }, symbols: { type: "string" },
    exact: { type: "boolean" }, json: { type: "boolean" }
  } });
  if (positionals.length !== 1) throw Error("Expected WORK [--against WORK] [--symbols JSON] [--from IMAGE:PC] [--exact] [--json]");
  const cross = values.against !== undefined;
  const images = load(positionals[0], cross ? "a." : "");
  if (cross) images.push(...load(values.against, "b."));
  const symbols = {};
  function key(s) {
    const m = /^([\w.]+):(0x[\da-f]{1,8})$/i.exec(s);
    if (!m) throw Error("Expected IMAGE:0xPC");
    return m[1] + ":" + hex(Number(m[2]));
  }
  if (values.symbols) {
    const data = JSON.parse(fs.readFileSync(values.symbols, "utf8"));
    if (!data || typeof data !== "object" || Array.isArray(data)) throw Error("Expected a symbol object");
    for (const [s, name] of Object.entries(data)) {
      const k = key(s);
      if (symbols[k] || typeof name !== "string" || !/^[\w.:$-]+$/.test(name)) throw Error("Invalid symbol " + s);
      symbols[k] = name;
    }
  }
  const from = values.from === undefined ? undefined : key(values.from);
  const result = report(indexImages(images, values), { symbols, from, cross });
  if (!values.exact) annotate(images, result);
  if (values.json) console.log(JSON.stringify(result, null, 2));
  else {
    const { matches, ...summary } = result;
    console.log(JSON.stringify(summary));
    for (const group of matches) {
      const first = group.members[0];
      console.log(first.image + ":" + first.pc, first.size + "B", group.members.length + " candidates",
        group.images + " images", group.confidence);
      for (const m of group.members)
        if (from || m.suggestion || m.symbol || m.hint)
          console.log(" ", m.image + ":" + m.pc, m.symbol || (m.suggestion ? "? " + m.suggestion : ""),
            m.refs.map(r => r.kind + "=" + r.target).join(" "), m.hint ?? "");
    }
  }
}

module.exports = { load, main, landmarks, annotate };
if (require.main === module) {
  try { main(process.argv.slice(2)); }
  catch (err) { console.error(err.message); process.exitCode = 2; }
}
