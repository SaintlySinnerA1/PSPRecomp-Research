// Real main and overlay functions, synthetic inputs. Keep guest images, source generated
// from them and the linked runners in a private build directory.
"use strict";
const fs = require("node:fs");
const { resolve } = require("node:path");
const { createHash } = require("node:crypto");
const { execFileSync } = require("node:child_process");
const exit = 0x0bff0000;
const windowOffsets = Array.from({ length: 20 }, (_, i) => i * 4 - 8);
const hex = x => "0x" + x.toString(16);
const sha = data => createHash("sha256").update(data).digest("hex");

// The data pointer is 8 bytes into an 80-byte scratch window. Some cases
// add specific words outside it. Record old and new values in store order.
function access(s, offset, size = 4, value) {
  const i = (s.offsets ?? windowOffsets).indexOf(offset & ~3), shift = (offset & 3) * 8;
  if (![1, 2, 4].includes(size) || !Number.isInteger(offset) || offset % size ||
      i < 0 || offset !== (offset | 0)) throw Error("Invalid reference access");
  const mask = 0xffffffff >>> (32 - 8 * size);
  const old = ((s.memory[i] >>> shift) & mask) >>> 0;
  if (value !== undefined) {
    const next = (value & mask) >>> 0;
    s.writes.push([s.address + offset, size, old, next]);
    s.memory[i] = ((s.memory[i] & ~(mask << shift)) | (next << shift)) >>> 0;
  }
  return old;
}

// The same three-word member pointer test is present in both titles.
const member = {
  setup(s, i) {
    if (i < 4) {
      s.memory.fill(0, 2, 5);
      if (i) s.memory[1 + i] = 0x80000000;
    }
  },
  check(s) {
    s.gpr[5] = access(s, 0);
    s.gpr[3] = (access(s, 0) | access(s, 4)) >>> 0;
    s.gpr[2] = Number(!!(s.gpr[3] | access(s, 8)));
  }
};

function program(game, overlayMode = false) {
  if (!/^[a-z][a-z0-9_]*$/.test(game)) throw Error("Invalid game profile");
  const dir = "../profiles/" + game + "/tests/";
  const main = require(dir + "differential.js")({ access, member });
  return makeProgram(game, main.image, overlayMode ? require(dir + "overlays.js")({ access }) : main);
}

function makeProgram(game, image, { entries, overlays, extraOffsets = [] }) {
  const overlayMode = !!overlays;
  const offsets = windowOffsets.concat(extraOffsets);
  const memoryWords = offsets.length;
  if (new Set(offsets).size !== memoryWords ||
      extraOffsets.some(n => !Number.isInteger(n) || n < 0 || n > 0x10000 || n % 4))
    throw Error("Invalid scratch offsets");
  const ranges = entries.map(({ name, pc, size, overlay }) => [name, pc, size, overlay]);
  if (!entries.length || new Set(entries.map(e => e.name)).size !== entries.length)
    throw Error("Missing or duplicate entry");
  const ends = new Map();
  for (const { pc, size, overlay } of entries) {
    if (overlayMode && !overlays?.[overlay]) throw Error("Missing overlay identity");
    if (![pc, size].every(Number.isInteger) || pc < (ends.get(overlay) ?? 0) || size < 8 || pc % 4 || size % 4)
      throw Error("Invalid or overlapping function range");
    ends.set(overlay, pc + size);
  }
  const id = sha(JSON.stringify([game, image, overlays, ranges, exit, offsets]));
  function cases(seed) {
    let x = seed;
    const next = () => (x = (Math.imul(x, 1664525) + 1013904223) >>> 0);
    const array = n => Array.from({ length: n }, next);
    const vectors = [];
    for (const { name, pc, setup, check, overlay } of entries) {
      for (let i = 0; i < 16; ++i) {
        const s = { pc, hi: next(), lo: next(), fcr31: 0, gpr: array(32), fpr: array(32),
          vfpu: array(128), ctrl: array(16), memory: array(memoryWords), offsets, writes: [] };
        s.gpr[0] = 0;
        s.gpr[31] = exit;
        s.ctrl.splice(0, 3, 0xe4, 0xe4, 0);
        for (const [region, address] of [["ram", 0x08810000], ["vram", 0x04001000]]) {
          const input = structuredClone(s);
          input.address = input.gpr[4] = address;
          if (overlayMode) input.overlay = overlays[overlay].index;
          if (setup) setup(input, i);
          input.writes = []; // Fixture setup precedes execution.
          const expected = structuredClone(input);
          check(expected);
          expected.pc = exit;
          vectors.push({ name, overlay, region, vector: i, input, expected });
        }
      }
    }
    // Execute each vector across the overlays in declaration order, in the
    // same runtime. Grouping all calls to one image would miss stale swaps.
    if (overlayMode) vectors.sort((a, b) => a.vector - b.vector || a.input.address - b.input.address);
    return vectors;
  }
  return { id, image, entries, cases, memoryWords, offsets, overlays };
}
module.exports = { program, makeProgram, writeHeader, access };

function generate(compiler, dir, file, entries, prefix, context) {
  fs.mkdirSync(dir, { recursive: true });
  const seeds = resolve(dir, "entries.txt");
  fs.writeFileSync(seeds, entries.map(e => hex(e.pc)).join("\n") + "\n");
  const ranges = entries.flatMap(e => ["--code-range", hex(e.pc) + ":" + hex(e.pc + e.size)]);
  execFileSync(compiler, [file, "--auto", dir, "0x08804000", "0x02000000",
    "--prefix", prefix, "--seeds", seeds, ...ranges, ...(context ? ["--context", context] : [])],
    { stdio: "inherit" });
  const report = JSON.parse(fs.readFileSync(resolve(dir, "auto_codegen_report.json")));
  if (report.translation_units !== 1) throw Error("Expected a single generated unit");
}

if (require.main === module) {
  const [game, boot, compiler, output, images] = process.argv.slice(2);
  const p = program(game, !!images);
  if (sha(fs.readFileSync(boot)) !== p.image) throw Error("BOOT.BIN does not match " + game);
  const dir = resolve(output);
  if (images) {
    const files = Object.entries(p.overlays).map(([name, spec]) => {
      const file = resolve(images, name + ".elf");
      if (sha(fs.readFileSync(file)) !== spec.sha) throw Error("Unexpected overlay " + name);
      return { name, file };
    });
    for (const { name, file } of files)
      generate(compiler, resolve(dir, name), file, p.entries.filter(e => e.overlay === name), name, boot);
    require("../profiles/" + game + "/tests/overlays.js").table(dir, p.overlays);
  } else {
    generate(compiler, dir, boot, p.entries, "diff");
  }
  writeHeader(dir, p);
}

function writeHeader(dir, p) {
  const metadata = p.overlays ? "constexpr unsigned owners[] = {" +
    p.entries.map(e => p.overlays[e.overlay].index).join(",") + "};\n" : "";
  fs.writeFileSync(resolve(dir, "program.hpp"),
    'constexpr char program_id[] = "' + p.id + '";\n' +
    "constexpr unsigned exit_pc = " + exit + "u;\n" +
    "constexpr int memory_offsets[] = {" + p.offsets.join(",") + "};\n" +
    "constexpr unsigned entries[] = {" + p.entries.map(e => hex(e.pc)).join(",") + "};\n" + metadata);
}
