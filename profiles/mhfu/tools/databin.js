// MHFU (ULUS-10391) DATA.BIN reader, re-implemented from the game's own code:
//   sub_0884EC3C  seed:   k0 = seed & 0xFFFF || 0x7F8D, k1 = seed >>> 16 || 0x2345
//   sub_0884ECAC  next:   k0 = k0*0x7F8D % 0xFFF1, k1 = k1*0x2345 % 0xFFD9, key = k1<<16 | k0
//   sub_0884EA1C  decrypt each word: bytes through table D_0899A138, then ^= next()
// Header: first 0x6808 bytes (seed 0) then 0x1968 more bytes (same stream).
// Files are seeded with their start sector (byte offset >> 11).
"use strict";
const fs = require("fs");

const BOOT_TABLE_VA = 0x0899A138;

function loadSubstTable(bootPath) {
  const b = fs.readFileSync(bootPath);
  // fixed EXEC: one PT_LOAD at vaddr 0x08804000
  const phoff = b.readUInt32LE(28);
  const off = b.readUInt32LE(phoff + 4), vaddr = b.readUInt32LE(phoff + 8);
  return b.subarray(BOOT_TABLE_VA - vaddr + off, BOOT_TABLE_VA - vaddr + off + 256);
}

class Cipher {
  constructor(table, seed) { this.t = table; this.k0 = seed & 0xffff || 0x7f8d; this.k1 = seed >>> 16 || 0x2345; }
  next() {
    this.k0 = (this.k0 * 0x7f8d) % 0xfff1;
    this.k1 = (this.k1 * 0x2345) % 0xffd9;
    return ((this.k1 << 16) + this.k0) >>> 0;
  }
  decrypt(buf) { // in place, whole words
    const t = this.t;
    for (let i = 0; i + 4 <= buf.length; i += 4) {
      buf[i] = t[buf[i]]; buf[i + 1] = t[buf[i + 1]]; buf[i + 2] = t[buf[i + 2]]; buf[i + 3] = t[buf[i + 3]];
      buf.writeUInt32LE((buf.readUInt32LE(i) ^ this.next()) >>> 0, i);
    }
    return buf;
  }
}

class DataBin {
  constructor(dataPath, bootPath) {
    this.fd = fs.openSync(dataPath, "r");
    this.size = fs.fstatSync(this.fd).size;
    this.table = loadSubstTable(bootPath);
    const hdr = this.readRaw(0, 0x6808 + 0x1968);
    new Cipher(this.table, 0).decrypt(hdr);
    this.header = hdr;
  }
  readRaw(pos, n) { const b = Buffer.alloc(n); fs.readSync(this.fd, b, 0, n, pos); return b; }
  // Decrypt n bytes starting at a sector boundary.
  readSectorRun(sector, n) {
    const buf = this.readRaw(sector * 2048, (n + 3) & ~3);
    return new Cipher(this.table, sector).decrypt(buf).subarray(0, n);
  }
}

module.exports = { DataBin, Cipher, loadSubstTable };

if (require.main === module) {
  const [data, boot] = process.argv.slice(2);
  const d = new DataBin(data, boot);
  const h = d.header;
  const words = [];
  for (let i = 0; i < 48; i++) words.push(h.readUInt32LE(i * 4).toString(16).padStart(8, "0"));
  console.log("header words:", words.join(" "));
  const w2 = [];
  for (let i = 0; i < 24; i++) w2.push(h.readUInt32LE(0x6808 + i * 4).toString(16).padStart(8, "0"));
  console.log("part2 words:", w2.join(" "));
  console.log("DATA.BIN sectors:", d.size / 2048);
}
