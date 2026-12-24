// Independent expectations for small synthetic Allegrex functions. No decoder
// or emitted C++ participates in computing the reference state.
"use strict";
const fs = require("node:fs");
const { createHash } = require("node:crypto");
const base = 0x08804000;
const exit = 0x08807000;
const ret = 0x03e00008; // jr ra
const store = 0xacc50000; // sw a1,0(a2)
const functions = [
  ["integer", 0x00, [0x00851021, 0x0085182a, ret, 0x00451026], s => {
    const r = s.gpr;
    r[2] = ((r[4] + r[5]) ^ r[5]) >>> 0;
    r[3] = Number((r[4] | 0) < (r[5] | 0));
  }],
  ["mult", 0x10, [0x00850018, 0x00001012, ret, 0x00001810], s => {
    const product = BigInt(s.gpr[4] | 0) * BigInt(s.gpr[5] | 0);
    s.lo = s.gpr[2] = Number(BigInt.asUintN(32, product));
    s.hi = s.gpr[3] = Number(BigInt.asUintN(32, product >> 32n));
  }],
  // Two stores followed by signed byte and unsigned halfword loads.
  ["subword", 0x20, [0xa0c40001, 0xa4c50002, 0x80c20001, ret, 0x94c30002], s => {
    write(s, 1, 1, s.gpr[4]);
    write(s, 2, 2, s.gpr[5]);
    s.gpr[2] = (s.gpr[4] << 24 >> 24) >>> 0;
    s.gpr[3] = s.gpr[5] & 65535;
  }],
  // beql a0,zero,taken. Annul the store on fallthrough.
  ["likely", 0x40, [0x50800003, store, ret, 0x24020001, ret, 0x24020002], s => {
    if (!s.gpr[4]) write(s, 0, 4, s.gpr[5]);
    s.gpr[2] = s.gpr[4] ? 1 : 2;
  }],
  // beq tests the original register before the delay slot replaces it.
  ["load_slot", 0x60, [0x10800003, 0x8cc40000, ret, 0x24020001, ret, 0x24020002], s => {
    s.gpr[2] = s.gpr[4] ? 1 : 2;
    s.gpr[4] = s.memory[2];
  }],
  // Two writes with the same final value as a single store.
  ["overwrite", 0x80, [0xacc40000, store, ret, 0x8cc20000], s => {
    write(s, 0, 4, s.gpr[4]);
    write(s, 0, 4, s.gpr[5]);
    s.gpr[2] = s.gpr[5];
  }],
  // add.s f2,f0,f1 / mul.s f3,f2,f1 / jr ra / mfc1 v0,f3
  ["float", 0x90, [0x46010080, 0x460110c2, ret, 0x44021800], s => {
    const a = number(s.fpr[0]), b = number(s.fpr[1]);
    s.fpr[2] = bits(a + b);
    s.gpr[2] = s.fpr[3] = bits(number(s.fpr[2]) * b);
  }],
  ["dot", 0xa0, [0x64840c88, ret, 0], s => {
    const v = s.vfpu.map(number);
    s.vfpu[32] = bits(v[48] * v[16] + v[49] * v[17]);
  }],
  ["vsocp_alias", 0xb0, [0xd0450080, ret, 0], s => {
    const a = number(s.vfpu[0]), b = number(s.vfpu[1]);
    s.vfpu.splice(0, 4, ...[1 - a, a, 1 - b, b].map(bits));
    s.ctrl[0] = 0xe4;
  }],
  // jal over a unit boundary, store the new link, return through s0.
  ["call", 0xc0, [0x0c000000 | ((base + 0x100) >>> 2), 0xacdf0000,
    0x02000008, 0x24630001], s => {
    s.gpr[31] = base + 0xc8;
    write(s, 0, 4, s.gpr[31]);
    s.gpr[2] = s.gpr[31];
    s.gpr[3] = (s.gpr[3] + 2) >>> 0;
  }],
  ["callee", 0x100, [0x8cc20000, ret, 0x24630001], s => {
    s.gpr[2] = s.memory[2];
    s.gpr[3] = (s.gpr[3] + 1) >>> 0;
  }]
];

function write(s, offset, size, value) {
  const mask = 0xffffffff >>> (32 - size * 8);
  const shift = offset * 8;
  const old = (s.memory[2] >>> shift & mask) >>> 0;
  const next = (value & mask) >>> 0;
  s.writes.push([s.gpr[6] + offset, size, old, next]);
  s.memory[2] = ((s.memory[2] & ~(mask << shift)) | (next << shift)) >>> 0;
}

const word = Buffer.alloc(4);
function bits(n) { word.writeFloatLE(n); return word.readUInt32LE(); }
function number(n) { word.writeUInt32LE(n); return word.readFloatLE(); }

function cases(seed) {
  const result = [];
  let x = seed;
  const next = () => (x = (Math.imul(x, 1664525) + 1013904223) >>> 0);
  const array = n => Array.from({ length: n }, next);
  const edges = [0, 1, 0xffffffff, 0x80000000, 0x7fffffff, 0x80, 0x7f, 0xffff];
  for (const [name, offset, , reference] of functions) {
    for (let i = 0; i < 16; ++i) {
      const s = { pc: base + offset, hi: next(), lo: next(), fcr31: 0,
        gpr: array(32), fpr: array(32), vfpu: array(128), ctrl: array(16),
        memory: array(8), writes: [] };
      s.gpr[0] = 0;
      s.gpr[4] = edges[i] ?? next();
      s.gpr[5] = edges[7 - i] ?? next();
      s.gpr[16] = s.gpr[31] = exit;
      s.ctrl.splice(0, 3, name === "vsocp_alias" ? 0xf001b : 0xe4, 0xe4, 0);
      // Exact binary fractions isolate arithmetic from host rounding modes.
      s.fpr[0] = bits(i ? i - 8.5 : -0);
      s.fpr[1] = bits(i ? (i - 5) / 4 : -0);
      for (const lane of [0, 1, 16, 17, 48, 49]) s.vfpu[lane] = bits((next() >>> 28) / 16);
      if (name === "load_slot") s.memory[2] = Number(!s.gpr[4]);
      for (const [region, address] of [["ram", 0x08810000], ["vram", 0x04001000]]) {
        s.gpr[6] = address;
        const input = structuredClone(s), expected = structuredClone(s);
        reference(expected);
        expected.pc = exit;
        result.push({ name, region, vector: i, input, expected });
      }
    }
  }
  return result;
}

// Bind the compiled runner to the exact guest program used by the driver.
const id = createHash("sha256").update(JSON.stringify([base, exit,
  functions.map(([name, offset, words]) => [name, offset, words])])).digest("hex");
module.exports = { cases, id, exit };
if (require.main === module) {
  const size = 0x10c, elf = Buffer.alloc(0x80 + size);
  const put = (at, ...values) => values.forEach((v, i) => elf.writeUInt32LE(v, at + i * 4));
  elf.set([0x7f, 69, 76, 70, 1, 1, 1]);
  put(16, 0x00080002, 1, base, 52);
  elf.writeUInt16LE(52, 40);
  elf.writeUInt16LE(32, 42);
  elf.writeUInt16LE(1, 44);
  put(52, 1, 0x80, base, base, size, size, 5, 16);
  const seeds = [];
  let end = 0;
  for (const [, offset, ops] of functions) {
    if (offset < end || offset % 4) throw Error("Overlapping or unaligned entry");
    put(0x80 + offset, ...ops);
    seeds.push("0x" + (base + offset).toString(16));
    end = offset + ops.length * 4;
  }
  fs.writeFileSync("diff.elf", elf);
  fs.writeFileSync("diff.seeds", seeds.join("\n") + "\n");
  fs.writeFileSync("program.hpp", 'constexpr char program_id[] = "' + id + '";\n' +
    'constexpr unsigned exit_pc = ' + exit + 'u;\n');
}
