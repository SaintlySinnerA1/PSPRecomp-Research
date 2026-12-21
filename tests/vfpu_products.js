// Synthetic PSP functions, one product per entry followed by jr ra and nop.
// The partial product aliases S. The determinant overwrites T's second lane.
"use strict";
const fs = require("node:fs");
const ops = [
  ["partial_product", 0x66848C0C],
  ["determinant",     0x67040CA4],
  ["full_product",    0xF2848C08],
  ["dot_product",     0x64840C88],
];
const base = 0x08804000;
const size = ops.length * 12;
const elf = Buffer.alloc(0x80 + size);
elf.set([0x7f, 69, 76, 70, 1, 1, 1]);
function words(offset, ...values) {
  values.forEach((value, i) => elf.writeUInt32LE(value, offset + i * 4));
}
words(16, 0x00080002, 1, base, 52); // ELF32 MIPS executable
elf.writeUInt16LE(52, 40);
elf.writeUInt16LE(32, 42);
elf.writeUInt16LE(1, 44);
words(52, 1, 0x80, base, base, size, size, 5, 16); // PT_LOAD
let csv = "name,address,size\n";
for (const [i, [name, word]] of ops.entries()) {
  words(0x80 + i * 12, word, 0x03E00008, 0);
  csv += `${name},0x${(base + i * 12).toString(16)},0xC\n`;
}
fs.writeFileSync("products.elf", elf);
fs.writeFileSync("products.csv", csv);
