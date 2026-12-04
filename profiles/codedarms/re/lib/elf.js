// Loads a PSP PRX (BOOT.BIN) at its runtime base and applies the PSP
// relocations exactly like src/elf32.cpp does, so every address seen here is
// the address the game uses at run time (0x08804000 base).
"use strict";
const fs = require("fs");

const LOAD_BASE = 0x08804000;
const R_MIPS_32 = 2, R_MIPS_26 = 4, R_MIPS_HI16 = 5, R_MIPS_LO16 = 6;
const SHT_PSP_REL = 0x700000a0;

function loadPrx(file, loadBase = LOAD_BASE) {
  const b = fs.readFileSync(file);
  const u16 = (o) => b.readUInt16LE(o);
  const u32 = (o) => b.readUInt32LE(o);
  const eh = { type: u16(16), entry: u32(24), phoff: u32(28), shoff: u32(32), phentsize: u16(42),
    phnum: u16(44), shentsize: u16(46), shnum: u16(48), shstrndx: u16(50) };

  const segs = [];
  for (let i = 0; i < eh.phnum; i++) {
    const o = eh.phoff + i * eh.phentsize;
    segs.push({ type: u32(o), off: u32(o + 4), vaddr: u32(o + 8), filesz: u32(o + 16), memsz: u32(o + 20) });
  }
  const secs = [];
  for (let i = 0; i < eh.shnum; i++) {
    const o = eh.shoff + i * eh.shentsize;
    secs.push({ nameOff: u32(o), type: u32(o + 4), addr: u32(o + 12), off: u32(o + 16), size: u32(o + 20) });
  }
  const strtab = secs[eh.shstrndx];
  for (const s of secs) {
    let e = strtab.off + s.nameOff;
    while (b[e]) e++;
    s.name = b.toString("latin1", strtab.off + s.nameOff, e);
    s.runtime = (loadBase + s.addr) >>> 0;
  }

  // Image covers the whole first segment including .bss.
  const seg = segs.find((s) => s.type === 1);
  const segBase = (loadBase + seg.vaddr) >>> 0;
  const mem = Buffer.alloc(seg.memsz);
  b.copy(mem, 0, seg.off, seg.off + seg.filesz);
  const segAddrs = segs.map((s) => (loadBase + s.vaddr) >>> 0);

  const relocs = new Map(); // patch address -> type
  for (const sec of secs) {
    if (sec.type !== SHT_PSP_REL) continue;
    const count = sec.size / 8;
    const rels = [];
    for (let i = 0; i < count; i++) rels.push({ offset: u32(sec.off + i * 8), info: u32(sec.off + i * 8 + 4) });
    const orig = rels.map((r) => {
      const pa = (segAddrs[(r.info >>> 8) & 0xff] + r.offset) >>> 0;
      return mem.readUInt32LE(pa - segBase);
    });
    for (let i = 0; i < count; i++) {
      const r = rels[i];
      const type = r.info & 0xf;
      const pa = (segAddrs[(r.info >>> 8) & 0xff] + r.offset) >>> 0;
      const to = segAddrs[(r.info >>> 16) & 0xff];
      let op = orig[i];
      if (type === R_MIPS_32) op = (op + to) >>> 0;
      else if (type === R_MIPS_26) op = ((op & 0xfc000000) | (((op & 0x03ffffff) + (to >>> 2)) & 0x03ffffff)) >>> 0;
      else if (type === R_MIPS_HI16) {
        const id = r.info >>> 8;
        let done = false;
        for (let j = i + 1; j < count; j++) {
          const t = rels[j].info & 0xf;
          if (t === R_MIPS_HI16) continue;
          if (t !== R_MIPS_LO16 || rels[j].info >>> 8 !== id) continue;
          const low = (orig[j] << 16) >> 16;
          let value = (((op & 0xffff) << 16) + low + to) >>> 0;
          const sl = (value << 16) >> 16;
          const hi = ((value - sl) >>> 16) & 0xffff;
          op = ((op & 0xffff0000) | hi) >>> 0;
          done = true;
          break;
        }
        if (!done) continue;
      } else if (type === R_MIPS_LO16) op = ((op & 0xffff0000) | ((op + to) & 0xffff)) >>> 0;
      else continue;
      mem.writeUInt32LE(op, pa - segBase);
      relocs.set(pa, type);
    }
  }

  const img = {
    base: segBase, end: (segBase + seg.memsz) >>> 0, fileEnd: (segBase + seg.filesz) >>> 0,
    mem, relocs, sections: secs, entry: (loadBase + eh.entry) >>> 0,
    sec: (n) => secs.find((s) => s.name === n),
    has: (a, n = 4) => a >= segBase && a + n <= segBase + seg.memsz,
    u32: (a) => mem.readUInt32LE(a - segBase),
    u16: (a) => mem.readUInt16LE(a - segBase),
    u8: (a) => mem[a - segBase],
    cstr(a, max = 256) {
      if (!img.has(a, 1)) return null;
      let e = a - segBase;
      const lim = Math.min(mem.length, e + max);
      while (e < lim && mem[e]) e++;
      return mem.toString("latin1", a - segBase, e);
    },
  };
  return img;
}

module.exports = { loadPrx, LOAD_BASE, R_MIPS_32, R_MIPS_26, R_MIPS_HI16, R_MIPS_LO16 };
