// Synthetic ELF with two 256-byte AOT units. Each entry is independent.
"use strict";
const fs = require("node:fs");
const base = 0x08804000;
const size = 0x124;
const elf = Buffer.alloc(0x80 + size);
const words = (offset, ...values) => values.forEach((v, i) => elf.writeUInt32LE(v, offset + 4 * i));
elf.set([0x7f, 69, 76, 70, 1, 1, 1]);
words(16, 0x00080002, 1, base, 52); // ELF32 MIPS executable
elf.writeUInt16LE(52, 40);
elf.writeUInt16LE(32, 42);
elf.writeUInt16LE(1, 44);
words(52, 1, 0x80, base, base, size, size, 5, 16);
const seeds = [];
function entry(offset, ...ops) {
  seeds.push("0x" + (base + offset).toString(16));
  words(0x80 + offset, ...ops);
}

// Each exit sets v0 in the JR delay slot and has a distinct destination.
const fall = [0x02000008, 0x24020001]; // jr s0 / li v0,1
const taken = [0x02200008, 0x24020002]; // jr s1 / li v0,2
const store = 0xacc50000; // sw a1,0(a2)
entry(0x00, 0x10800003, store, ...fall, ...taken); // beq a0,zero
entry(0x20, 0x50800003, store, ...fall, ...taken); // beql a0,zero
entry(0x40, 0x10800003, 0x8cc40000, ...fall, ...taken); // beq / lw a0,0(a2)
entry(0x60, 0x02000008, 0x8cd00000); // jr s0 / lw s0,0(a2)

// Read the stored link at the destination, then count returns in v1.
const jal = offset => 0x0c000000 | ((base + offset) >>> 2);
const storeRa = 0xacdf0000; // sw ra,0(a2)
entry(0x70, jal(0xb0), storeRa, ...fall);
entry(0x80, jal(0x100), storeRa, ...fall);
entry(0x90, 0x01009009, 0xacd20000, ...fall); // jalr s2,t0 / sw s2,0(a2)
entry(0xb0, 0x8cc90000, 0x03e00008, 0x24630001); // lw t1 / jr ra / addiu v1,v1,1
entry(0x100, 0x8cc90000, 0x03e00008, 0x24630001);
entry(0x118, 0x8cc90000, 0x02400008, 0x24630001); // return through s2

// Count down from three. The final untaken branch must still store zero.
entry(0xc0, 0x2484ffff, 0x1c80fffe, 0xacc40000, ...fall); // addiu / bgtz -2 / sw a0

// Branch from the end of the first unit to the second.
entry(0xe0, 0x1480000a, store, ...fall); // bne a0,zero,base+0x10c
entry(0x10c, ...taken);
fs.writeFileSync("branches.elf", elf);
fs.writeFileSync("branches.seeds", seeds.join("\n") + "\n");
