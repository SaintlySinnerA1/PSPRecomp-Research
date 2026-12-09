// MHFU (ULUS-10391 v1.01) recompilation prep: the main EXEC plus 298 code
// overlays that share four load regions. Writes into <work>:
//   images/<name>.elf      each overlay wrapped as a one-segment EXEC
//   seeds/<name>.txt       entry points found in OTHER images (calls/pointers)
//   jobs.tsv               name, elf, code range, seeds, out dir, prefix
//   overlay_table.inc      { ovl_index, region, "name", &register_overlay_<name> }
// Usage: node prepare_recomp.js <BOOT.BIN> <overlays dir (extract_overlays.js)> <work dir>
"use strict";
const fs = require("fs"), path = require("path");
const [bootPath, ovlDir, work] = process.argv.slice(2);
if (!work) { console.error("usage: node prepare_recomp.js <BOOT.BIN> <overlays dir> <work dir>"); process.exit(1); }

const MAIN = { name: "main", lo: 0x08804000, codeLo: 0x08804000, codeHi: 0x0890DF58,
  // Static constructors live inside .data (0x0890FA18..): code up to the
  // ctor table at 0x089BAB70 that sub_0890C41C walks at startup.
  extra: [[0x089B93D8, 0x089BAB70]] }; // .text only: .sceStub.text (0x0890DF58..) must stay import wrappers, or calls into stubs chain inside the unit and never reach HLE
const REGIONS = [ // [lo, hi) from the table at 0x089CBB90 / overlay sizes
  { id: 0, name: "task", lo: 0x09A5F300, hi: 0x09C19100 },
  { id: 1, name: "sub", lo: 0x09C19100, hi: 0x09D1A280 },
  { id: 2, name: "em", lo: 0x09D1A280, hi: 0x09D63100 },
  { id: 3, name: "stage", lo: 0x09D63100, hi: 0x09D65500 },
];
const OVL_HEADER = 0x40;

// ---- images ----------------------------------------------------------------
const boot = fs.readFileSync(bootPath);
const phoff = boot.readUInt32LE(28);
const mainOff = boot.readUInt32LE(phoff + 4), mainVa = boot.readUInt32LE(phoff + 8), mainFilesz = boot.readUInt32LE(phoff + 16);
if (mainVa !== MAIN.lo) throw new Error("unexpected BOOT.BIN layout (not ULUS-10391 v1.01?)");
const images = [{ ...MAIN, bytes: boot.subarray(mainOff, mainOff + mainFilesz), elf: bootPath }];

const rows = fs.readFileSync(path.join(ovlDir, "overlays.tsv"), "utf8").trim().split(/\r?\n/).slice(1);
fs.mkdirSync(path.join(work, "images"), { recursive: true });
fs.mkdirSync(path.join(work, "seeds"), { recursive: true });
for (const row of rows) {
  const [, file, index, load, codeSize, , bss, ctorsLo, ctorsHi] = row.split("\t");
  const bytes = fs.readFileSync(path.join(ovlDir, file + ".bin"));
  const lo = parseInt(load, 16) >>> 0;
  const region = REGIONS.find((r) => lo >= r.lo && lo < r.hi);
  if (!region || bytes.readUInt32LE(0) !== 0x336f574d) throw new Error("bad overlay " + file);
  const name = file.replace(/\.ovl$/, "").replace(/[^A-Za-z0-9_]/g, "_");
  const codeLo = lo + OVL_HEADER, codeHi = codeLo + (parseInt(codeSize, 16) >>> 0);
  const memsz = bytes.length + (parseInt(bss, 16) >>> 0);
  if (lo + memsz > region.hi) throw new Error(`${file} overflows region ${region.name}`);
  // Minimal ELF32 EXEC: one RWX PT_LOAD at the load address, no sections.
  const elf = Buffer.alloc(0x100 + bytes.length);
  elf.writeUInt32BE(0x7f454c46, 0); elf[4] = 1; elf[5] = 1; elf[6] = 1;
  elf.writeUInt16LE(2, 16); elf.writeUInt16LE(8, 18); elf.writeUInt32LE(1, 20);
  elf.writeUInt32LE(0, 24); elf.writeUInt32LE(52, 28); elf.writeUInt32LE(0, 32);
  elf.writeUInt32LE(0x10a23001, 36); elf.writeUInt16LE(52, 40); elf.writeUInt16LE(32, 42);
  elf.writeUInt16LE(1, 44); elf.writeUInt16LE(40, 46);
  elf.writeUInt32LE(1, 52); elf.writeUInt32LE(0x100, 56); elf.writeUInt32LE(lo, 60); elf.writeUInt32LE(0, 64);
  elf.writeUInt32LE(bytes.length, 68); elf.writeUInt32LE(memsz, 72); elf.writeUInt32LE(7, 76); elf.writeUInt32LE(0x40, 80);
  bytes.copy(elf, 0x100);
  const elfPath = path.join(work, "images", name + ".elf");
  fs.writeFileSync(elfPath, elf);
  // As in the main image, static constructors are compiled into the data
  // just before the ctor table (271 of 298 overlays): code from the lowest
  // ctor target that lies past .text up to the table.
  const c0 = parseInt(ctorsLo, 16) >>> 0, c1 = parseInt(ctorsHi, 16) >>> 0;
  const ctorTargets = [];
  for (let a = c0; a < c1; a += 4) { const w = bytes.readUInt32LE(a - lo); if (w >= codeHi && w < c0) ctorTargets.push(w); }
  const extra = ctorTargets.length ? [[Math.min(...ctorTargets), c0]] : [];
  images.push({ name, file, index: Number(index), region, lo, codeLo, codeHi, extra, bytes, elf: elfPath });
}

// ---- cross-image seeds -----------------------------------------------------
const word = (img, a) => img.bytes.readUInt32LE(a - img.lo);
const inExtra = (img, a) => (img.extra || []).some(([lo, hi]) => a >= lo && a < hi);
const inCode = (img, a) => (a & 3) === 0 && ((a >= img.codeLo && a < img.codeHi) || inExtra(img, a));
// In a shared region an address means different code per overlay; seed an
// overlay only where the target looks like a function start there.
// Unconditional control transfer whose delay slot ends right before `a`:
// jr <reg> (return, or a virtual tail call through t9), j (tail call) or
// b (beq zero, zero).
const endsBlock = (w) => ((w & 0xfc1fffff) >>> 0) === 8 || (w >>> 26) === 2 || (w >>> 16) === 0x1000;
// Skips nop alignment padding; a nop can also be the jump's delay slot.
function looksLikeStart(img, a) {
  if (a === img.codeLo) return true;
  let p = a - 4;
  while (p >= img.codeLo && word(img, p) === 0) p -= 4;
  if (p < img.codeLo) return true;
  if (p !== a - 4 && endsBlock(word(img, p))) return true; // jump; nop delay slot; padding
  return p - 4 >= img.codeLo && endsBlock(word(img, p - 4)); // jump; delay slot; [padding]
}
const seeds = new Map(images.map((img) => [img.name, new Set()]));
const overlaysAt = (a) => images.filter((img) => img.region && inCode(img, a));
let crossCalls = 0, crossPtrs = 0;
function addTarget(src, a, fromCode) {
  if (inCode(images[0], a)) { if (src !== images[0] || inExtra(images[0], a)) { seeds.get("main").add(a); fromCode ? crossCalls++ : crossPtrs++; } return; }
  for (const img of overlaysAt(a)) {
    if (img === src) continue; // the analyzer finds same-image targets itself
    if (img.region !== src.region || src === images[0]) {
      if (looksLikeStart(img, a)) { seeds.get(img.name).add(a); fromCode ? crossCalls++ : crossPtrs++; }
    }
  }
}
for (const img of images) {
  const end = img.lo + (img.bytes.length & ~3);
  for (let a = img.lo; a < end; a += 4) {
    const w = word(img, a);
    if (inCode(img, a)) {
      const op = w >>> 26;
      if (op === 2 || op === 3) addTarget(img, (((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0, true);
    } else if (a >= img.codeHi || img === images[0]) {
      if (w >= 0x08804000 && w < 0x09D65500) addTarget(img, w, false);
    }
  }
}

// Functions whose only callers the analyzer cannot see (computed pointers).
let prologues = 0;
for (const img of images) {
  for (let a = img.codeLo; a < img.codeHi; a += 4) {
    const w = word(img, a);
    // Any instruction right after an unconditional jump + delay slot starts a
    // new block: a stack-frame prologue (addiu sp, sp, -N) or a frameless leaf
    // reached only through a pointer. Seeding dead code costs only size.
    if (w === 0 || !looksLikeStart(img, a)) continue;
    if (!seeds.get(img.name).has(a)) { seeds.get(img.name).add(a); prologues++; }
  }
}
console.log(`prologue seeds: ${prologues}`);

// ---- outputs -----------------------------------------------------------------
const hex = (v) => "0x" + (v >>> 0).toString(16).toUpperCase().padStart(8, "0");
const jobs = ["name\telf\tcode_lo\tcode_hi\tseeds\tout_dir\tprefix\textra_ranges"];
for (const img of images) {
  const seedPath = path.join(work, "seeds", img.name + ".txt");
  fs.writeFileSync(seedPath, [...seeds.get(img.name)].sort((a, b) => a - b).map((a) => hex(a)).join("\n") + "\n");
  const outDir = img.region ? `ovl/${img.name}` : "main";
  jobs.push([img.name, img.elf, hex(img.codeLo), hex(img.codeHi), seedPath, outDir, img.region ? img.name : "-", (img.extra || []).map(([lo, hi]) => hex(lo) + ":" + hex(hi)).join(",")].join("\t"));
}
fs.writeFileSync(path.join(work, "jobs.tsv"), jobs.join("\n") + "\n");
const ovls = images.filter((img) => img.region).sort((a, b) => a.index - b.index);
const inc = ["// Generated by prepare_recomp.js: { overlay index (header +4), region, name, register fn }"];
for (const img of ovls) inc.push(`MHFU_OVERLAY(${img.index}, ${img.region.id}, ${img.name})`);
fs.writeFileSync(path.join(work, "overlay_table.inc"), inc.join("\n") + "\n");
const perRegion = REGIONS.map((r) => `${r.name} ${ovls.filter((o) => o.region === r).length}`).join(", ");
console.log(`images: 1 main + ${ovls.length} overlays (${perRegion})`);
console.log(`cross-image seeds: ${crossCalls} from calls, ${crossPtrs} from data pointers; main gets ${seeds.get("main").size}`);
console.log(`-> ${work}/jobs.tsv, overlay_table.inc`);
