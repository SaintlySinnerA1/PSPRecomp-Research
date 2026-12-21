// Synthetic Allegrex functions and an independent, arbitrary-precision oracle.
"use strict";
const fs = require("node:fs");
const base = 0x08804000;
const madd = 0x0085001C; // madd a0, a1
const ret = 0x03E00008; // jr ra
const ops = [
  madd, 0x00001010, 0x00001812, ret, 0, // read HI and LO into v0 and v1
  0x00C00011, 0x00E00013, madd, ret, madd, // mthi a2, mtlo a3, two adds
];
const size = ops.length * 4;
const elf = Buffer.alloc(0x80 + size);
const words = (offset, ...values) => values.forEach((v, i) => elf.writeUInt32LE(v, offset + i * 4));
elf.set([0x7f, 69, 76, 70, 1, 1, 1]);
words(16, 0x00080002, 1, base, 52); // ELF32 MIPS executable
elf.writeUInt16LE(52, 40);
elf.writeUInt16LE(32, 42);
elf.writeUInt16LE(1, 44);
words(52, 1, 0x80, base, base, size, size, 5, 16);
words(0x80, ...ops);
fs.writeFileSync("madd.elf", elf);
fs.writeFileSync("madd.csv", "name,address,size\nmadd_read,0x08804000,0x14\nmadd_pair,0x08804014,0x14\n");

const hex = (bits, value) => "0x" + BigInt.asUintN(bits, value).toString(16) + (bits === 32 ? "u" : "ull");
const min = -(1n << 31n), max = (1n << 31n) - 1n;
const vectors = [];
for (const a of [min, -123456n, -1n, 0n, 1n, 2n, max]) {
  for (const b of [min, -3n, -1n, 0n, 1n, max]) {
    for (const acc of [0n, 1n, 0xFFFFFFFFn, (1n << 63n) - 1n, 1n << 63n, -1n, 0xDEADBEEF12345678n]) {
      const results = [acc, acc + a * b, acc + 2n * a * b].map(x => hex(64, x));
      vectors.push("{" + [hex(32, a), hex(32, b), ...results].join(", ") + "},");
    }
  }
}
fs.writeFileSync("madd_vectors.inc", vectors.join("\n") + "\n");
