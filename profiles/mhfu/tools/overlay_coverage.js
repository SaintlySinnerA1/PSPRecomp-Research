// Overlay coverage sweep: which code in each image did codegen NOT emit, and
// does any of it look like a function that could be reached at run time?
//
//   node profiles/mhfu/tools/overlay_coverage.js <mhfu work root> [--list name]
//
// Reads work/jobs.tsv (from prepare_recomp.js), each image's ELF and
// generated/<out_dir>/covered_ranges.txt. For every gap between covered
// ranges inside the image's code range it counts the words that are not zero
// and not `nop`, and flags gaps that start with a stack-frame prologue
// (addiu sp, sp, -N): those are functions nothing seeded. A run-time call into
// one ends in "No function at 0x...". Prints one line per image with gaps,
// worst first, and totals. --list <name> prints that image's gaps.
// Reads game files; prints only addresses and counts.
"use strict";
const fs = require("fs");
const path = require("path");

const root = path.resolve(process.argv[2] || "C:/dev/mhfu");
const listName = process.argv.indexOf("--list") > 0 ? process.argv[process.argv.indexOf("--list") + 1] : null;
const hex = (v) => "0x" + (v >>> 0).toString(16).toUpperCase().padStart(8, "0");

// Instructions with a delay slot (MIPS + Allegrex VFPU branches).
function isBranch(w) {
  const op = w >>> 26, rs = (w >>> 21) & 31, fn = w & 63;
  if (op === 0) return fn === 8 || fn === 9; // jr, jalr
  if (op === 1) return true;                 // bltz/bgez(al)(l)
  if (op >= 2 && op <= 7) return true;       // j, jal, beq, bne, blez, bgtz
  if (op >= 0x14 && op <= 0x17) return true; // the "likely" forms
  if ((op === 0x11 || op === 0x12) && rs === 8) return true; // bc1x, bvf/bvt
  return false;
}

function loadElf(file) {
  const b = fs.readFileSync(file);
  if (b.readUInt32BE(0) !== 0x7f454c46) throw new Error("not an ELF: " + file);
  const phoff = b.readUInt32LE(0x1c), phentsize = b.readUInt16LE(0x2a), phnum = b.readUInt16LE(0x2c);
  const segs = [];
  for (let i = 0; i < phnum; i++) {
    const o = phoff + i * phentsize;
    if (b.readUInt32LE(o) !== 1) continue; // PT_LOAD
    segs.push({ off: b.readUInt32LE(o + 4), vaddr: b.readUInt32LE(o + 8), filesz: b.readUInt32LE(o + 16) });
  }
  return (addr) => {
    for (const s of segs) {
      // PSP PRX images use vaddr 0; the main image is absolute.
      const base = s.vaddr;
      if (addr >= base && addr + 4 <= base + s.filesz) return b.readUInt32LE(s.off + addr - base);
    }
    return null;
  };
}

const jobs = fs.readFileSync(path.join(root, "work", "jobs.tsv"), "utf8").trim().split(/\r?\n/).slice(1)
  .map((l) => l.split("\t")).map(([name, elf, lo, hi, , out]) => ({ name, elf, lo: parseInt(lo, 16), hi: parseInt(hi, 16), out }));

let tot = { images: 0, gapWords: 0, live: 0, prologues: 0 };
const rows = [];
for (const j of jobs) {
  const cov = path.join(root, "generated", j.out.replace(/\\/g, "/"), "covered_ranges.txt");
  if (!fs.existsSync(cov)) { rows.push({ name: j.name, missing: true }); continue; }
  let read = loadElf(path.join(root, j.elf.replace(/\\/g, "/")));
  // Overlay ELFs written by prepare_recomp may be linked at 0; detect by probing.
  if (read(j.lo) === null) {
    const r0 = read;
    read = (a) => r0(a - j.lo);
  }
  const ranges = fs.readFileSync(cov, "utf8").trim().split(/\r?\n/).map((l) => l.trim().split(/\s+/).map((x) => parseInt(x, 16)))
    .filter(([a, b]) => b > j.lo && a < j.hi).sort((x, y) => x[0] - y[0]);
  const gaps = [];
  let at = j.lo;
  for (const [a, b] of ranges) { if (a > at) gaps.push([at, a]); at = Math.max(at, b); }
  if (at < j.hi) gaps.push([at, j.hi]);
  // covered_ranges.txt leaves out delay slots (they are emitted with their
  // branch), so a gap that starts right after a covered branch loses that word.
  for (const g of gaps) {
    const prev = read(g[0] - 4);
    if (g[0] > j.lo && prev !== null && isBranch(prev)) g[0] += 4;
  }
  for (let i = gaps.length - 1; i >= 0; i--) if (gaps[i][0] >= gaps[i][1]) gaps.splice(i, 1);
  let gapWords = 0, live = 0, prologues = 0;
  const detail = [];
  for (const [a, b] of gaps) {
    let n = 0;
    for (let p = a; p < b; p += 4) { const w = read(p); if (w !== null && w !== 0) n++; }
    gapWords += (b - a) / 4;
    live += n;
    const first = read(a);
    const isPrologue = first !== null && (first >>> 16) === 0x27bd && (first & 0x8000) !== 0;
    if (isPrologue) prologues++;
    if (n) detail.push(`${hex(a)}-${hex(b)} words=${(b - a) / 4} live=${n}${isPrologue ? " PROLOGUE" : ""}`);
  }
  tot.images++; tot.gapWords += gapWords; tot.live += live; tot.prologues += prologues;
  rows.push({ name: j.name, live, prologues, gaps: detail.length });
  if (listName === j.name) console.log(detail.join("\n"));
}
if (!listName) {
  rows.filter((r) => r.missing).forEach((r) => console.log(`${r.name}: no covered_ranges.txt`));
  rows.filter((r) => !r.missing && r.live).sort((x, y) => y.prologues - x.prologues || y.live - x.live)
    .forEach((r) => console.log(`${r.name}\tlive=${r.live}\tgaps=${r.gaps}\tprologues=${r.prologues}`));
  console.log(`images ${tot.images}, uncovered non-zero words ${tot.live}, unseeded prologues ${tot.prologues}`);
}
