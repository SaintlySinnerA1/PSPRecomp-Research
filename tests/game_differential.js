// Real leaf functions, synthetic inputs. Keep guest images, source generated
// from them and the linked runners in a private build directory.
"use strict";
const fs = require("node:fs");
const { resolve } = require("node:path");
const { createHash } = require("node:crypto");
const { execFileSync } = require("node:child_process");
const exit = 0x0bff0000;
const memoryWords = 20;
const hex = x => "0x" + x.toString(16);
const sha = data => createHash("sha256").update(data).digest("hex");

// The data pointer is 8 bytes into an 80-byte scratch window. All accesses
// must be naturally aligned. Write records include the value before the store.
function access(s, offset, size = 4, value) {
  const i = (8 + offset) >>> 2, shift = (offset & 3) * 8;
  if (![1, 2, 4].includes(size) || !Number.isInteger(offset) || offset % size ||
      offset < -8 || offset + size > memoryWords * 4 - 8) throw Error("Invalid reference access");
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

function program(game) {
  if (!/^[a-z][a-z0-9_]*$/.test(game)) throw Error("Invalid game profile");
  const { image, entries } = require("../profiles/" + game + "/tests/differential.js")({ access, member });
  const ranges = entries.map(({ name, pc, size }) => [name, pc, size]);
  if (!entries.length || new Set(entries.map(e => e.name)).size !== entries.length)
    throw Error("Missing or duplicate entry");
  let end = 0;
  for (const { pc, size } of entries) {
    if (![pc, size].every(Number.isInteger) || pc < end || size < 8 || pc % 4 || size % 4)
      throw Error("Invalid or overlapping function range");
    end = pc + size;
  }
  const id = sha(JSON.stringify([game, image, ranges, exit, memoryWords]));
  function cases(seed) {
    let x = seed;
    const next = () => (x = (Math.imul(x, 1664525) + 1013904223) >>> 0);
    const array = n => Array.from({ length: n }, next);
    const vectors = [];
    for (const { name, pc, setup, check } of entries) {
      for (let i = 0; i < 16; ++i) {
        const s = { pc, hi: next(), lo: next(), fcr31: 0, gpr: array(32), fpr: array(32),
          vfpu: array(128), ctrl: array(16), memory: array(memoryWords), writes: [] };
        s.gpr[0] = 0;
        s.gpr[31] = exit;
        s.ctrl.splice(0, 3, 0xe4, 0xe4, 0);
        for (const [region, address] of [["ram", 0x08810000], ["vram", 0x04001000]]) {
          const input = structuredClone(s);
          input.address = input.gpr[4] = address;
          if (setup) setup(input, i);
          const expected = structuredClone(input);
          check(expected);
          expected.pc = exit;
          vectors.push({ name, region, vector: i, input, expected });
        }
      }
    }
    return vectors;
  }
  return { id, image, entries, cases, memoryWords };
}
module.exports = { program, access };

if (require.main === module) {
  const [game, boot, compiler, output] = process.argv.slice(2);
  const p = program(game);
  if (sha(fs.readFileSync(boot)) !== p.image) throw Error("BOOT.BIN does not match " + game);
  const dir = resolve(output);
  fs.mkdirSync(dir, { recursive: true });
  const seeds = resolve(dir, "entries.txt");
  fs.writeFileSync(seeds, p.entries.map(e => hex(e.pc)).join("\n") + "\n");
  // Keep these small, disjoint ranges in a single unit. Use the real
  // loader and relocations. The prefix isolates the selected entries.
  const ranges = p.entries.flatMap(e => ["--code-range", hex(e.pc) + ":" + hex(e.pc + e.size)]);
  execFileSync(compiler, [boot, "--auto", dir, "0x08804000", "0x02000000",
    "--prefix", "diff", "--seeds", seeds, ...ranges], { stdio: "inherit" });
  const report = JSON.parse(fs.readFileSync(resolve(dir, "auto_codegen_report.json")));
  if (report.translation_units !== 1) throw Error("Expected a single generated unit");
  fs.writeFileSync(resolve(dir, "program.hpp"),
    'constexpr char program_id[] = "' + p.id + '";\n' +
    "constexpr unsigned exit_pc = " + exit + "u;\n" +
    "constexpr unsigned memory_words = " + memoryWords + "u;\n" +
    "constexpr unsigned entries[] = {" + p.entries.map(e => hex(e.pc)).join(",") + "};\n");
}
