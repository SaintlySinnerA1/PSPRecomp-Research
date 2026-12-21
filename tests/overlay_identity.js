// Two private, synthetic MWo3-style images with the same header and base.
// Each function returns a marker in v0. Only one entry PC is shared.
"use strict";
const fs = require("node:fs");
const { execFileSync } = require("node:child_process");
const base = 0x09000000;
const entry = base + 0x40;
const size = 0x70;
const hex = n => n.toString(16);

for (const [name, marker, offset] of [["alpha", 1, 0x50], ["beta", 2, 0x60]]) {
  const elf = Buffer.alloc(0x80 + size);
  const words = (pos, ...values) => values.forEach((v, i) => elf.writeUInt32LE(v, pos + i * 4));
  elf.set([0x7f, 69, 76, 70, 1, 1, 1]);
  words(16, 0x00080002, 1, entry, 52); // ELF32 MIPS executable
  elf.writeUInt16LE(52, 40);
  elf.writeUInt16LE(32, 42);
  elf.writeUInt16LE(1, 44);
  words(52, 1, 0x80, base, base, size, size, 5, 16);
  words(0x80, 0x336F574D, 1, base);
  // addiu v0, zero, marker / jr ra / nop
  words(0x80 + 0x40, 0x24020000 | marker, 0x03E00008, 0);
  words(0x80 + offset, 0x24020000 | (10 + marker), 0x03E00008, 0);
  fs.writeFileSync(name + ".elf", elf);
  fs.writeFileSync(name + ".seeds", "0x" + hex(base + offset) + "\n");
  execFileSync(process.argv[2], [name + ".elf", "--auto", name, "--prefix", name,
    "--code-range", hex(entry) + ":" + hex(base + size), "--seeds", name + ".seeds"],
    { stdio: "inherit", windowsHide: true });
}
