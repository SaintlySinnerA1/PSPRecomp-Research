#!/usr/bin/env node
// Compare local shots from ppm2png.js. No resampling or image output.
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const zlib = require("node:zlib");
const { parseArgs } = require("node:util");
const { crc } = require("./ppm2png");

const usage = "node tools/test/compare_shots.js BASE RUN [--repeat BASE_REPEAT] [--json] [--expected 100,200]\n" +
  "Compare two shot directories, or two runs roots with shots_* subdirectories.";

function read(file) {
  // This deliberately accepts only the harness's bounded RGB8 format.
  const bad = () => { throw Error("Invalid or unsupported harness PNG " + file); };
  if (fs.statSync(file).size > 128 * 1024 * 1024) bad();
  const b = fs.readFileSync(file);
  if (b.subarray(0, 8).toString("hex") !== "89504e470d0a1a0a") bad();
  let offset = 8;
  function chunk(name) {
    if (offset + 12 > b.length) bad();
    const start = offset + 4;
    const end = start + 4 + b.readUInt32BE(offset);
    if (end + 4 > b.length || b.toString("latin1", start, start + 4) !== name ||
        crc(b.subarray(start, end)) !== b.readUInt32BE(end)) bad();
    offset = end + 4;
    return b.subarray(start + 4, end);
  }
  const header = chunk("IHDR");
  if (header.length !== 13 || header.subarray(8).toString("hex") !== "0802000000") bad();
  const w = header.readUInt32BE(), h = header.readUInt32BE(4);
  if (!w || !h || w * h > 33554432) bad();
  const stride = 1 + 3 * w;
  const packed = chunk("IDAT");
  if (chunk("IEND").length || offset !== b.length) bad();
  const data = zlib.inflateSync(packed, { maxOutputLength: stride * h });
  if (data.length !== stride * h) bad();
  for (let i = 0; i < data.length; i += stride) if (data[i]) bad();
  return { w, h, data };
}

function inventory(root) {
  const files = new Map();
  function collect(dir) {
    for (const f of fs.readdirSync(path.join(root, dir), { withFileTypes: true })) {
      if (f.isFile() && /^shot_.*\.png$/i.test(f.name))
        files.set(dir ? dir + "/" + f.name : f.name, path.join(root, dir, f.name));
      if (!dir && f.isDirectory() && f.name.startsWith("shots_")) collect(f.name);
    }
  }
  collect("");
  return files;
}

function compare(a, b) {
  if (!a && !b) return { status: "same" };
  if (!a || !b) return { status: a ? "missing" : "extra" };
  const { w, h, data } = a;
  if (w !== b.w || h !== b.h) return { status: "resized", before: [w, h], after: [b.w, b.h] };
  let changed = 0, peak = 0, left = w, right = 0, top = h, bottom = 0;
  if (!data.equals(b.data)) {
    let i = 0;
    for (let y = 0; y < h; y++) {
      i++; // filter byte
      for (let x = 0; x < w; x++, i += 3) {
        const delta = Math.max(Math.abs(data[i] - b.data[i]), Math.abs(data[i+1] - b.data[i+1]),
          Math.abs(data[i+2] - b.data[i+2]));
        if (!delta) continue;
        changed++;
        peak = Math.max(peak, delta);
        left = Math.min(left, x);
        right = Math.max(right, x);
        top = Math.min(top, y);
        bottom = y;
      }
    }
  }
  return { status: changed ? "changed" : "same", changed, pixels: w * h, peak,
    bounds: changed ? [left, top, right, bottom] : null };
}

function report(base, run, repeat) {
  const a = inventory(base), b = inventory(run), control = repeat && inventory(repeat);
  if (!a.size) throw Error("No reference shots in " + base);
  const names = new Set([...a.keys(), ...b.keys(), ...(control?.keys() || [])]);
  const rows = [];
  let differences = 0, unstable = 0;
  for (const name of [...names].sort()) {
    const get = files => files.has(name) ? read(files.get(name)) : null;
    const ref = get(a);
    const result = { name, ...compare(ref, get(b)) };
    if (result.status !== "same") differences++;
    if (control) {
      result.repeat = compare(ref, get(control));
      if (result.repeat.status !== "same") unstable++;
    }
    rows.push(result);
  }
  return { shots: rows.length, differences, unstable, rows };
}

module.exports = { report };
if (require.main === module) try {
  const { positionals, values } = parseArgs({ allowPositionals: true, options: {
    expected: { type: "string" }, repeat: { type: "string" }, json: { type: "boolean" }, help: { type: "boolean" }
  } });
  if (values.help) console.log(usage);
  else {
    if (positionals.length !== 2) throw Error(usage);
    if (values.expected !== undefined) {
      if (!/^\d+(,\d+)*$/.test(values.expected)) throw Error("Invalid expected vblanks");
      const run = inventory(positionals[1]);
      for (const v of values.expected.split(",")) {
        if (!run.has("shot_" + v + ".png")) throw Error("Missing requested shot at vblank " + v);
      }
    }
    const r = report(...positionals, values.repeat);
    if (values.json) console.log(JSON.stringify(r, null, 2));
    else {
      for (const row of r.rows) if (row.status !== "same" || (row.repeat && row.repeat.status !== "same"))
        console.log(JSON.stringify(row));
      console.log(r.shots + " shots, " + r.differences + " differences" +
        (values.repeat ? ", " + r.unstable + " baseline repeat differences" : ""));
    }
    if (r.differences || r.unstable) process.exitCode = 1;
  }
} catch (error) {
  console.error(error.message);
  process.exitCode = 2;
}
