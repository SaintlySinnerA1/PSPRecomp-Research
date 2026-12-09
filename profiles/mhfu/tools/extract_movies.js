// Writes every PSMF movie stored in DATA.BIN to <outdir>/movie_<file id>.PMF.
// The runtime's movie decoder finds a movie by matching the PSMF header the
// game hands to sceMpeg against .PMF files under the game root, so exporting
// them once next to the disc files is all it needs (MHFU never opens a movie
// by name: they live inside the encrypted DATA.BIN).
// Usage: node tools/extract_movies.js <DATA.BIN> <BOOT.BIN> <outdir>
"use strict";
const fs = require("fs"), path = require("path");
const { DataBin } = require("./databin.js");
const [data, boot, outDir] = process.argv.slice(2);
if (!outDir) { console.error("usage: extract_movies.js <DATA.BIN> <BOOT.BIN> <outdir>"); process.exit(2); }
const d = new DataBin(data, boot);
const h = d.header;
const sizes = new Map();
for (let o = 0x6808; o + 8 <= h.length; o += 8) { const id = h.readUInt32LE(o), sz = h.readUInt32LE(o + 4); if (sz) sizes.set(id, sz); }
const PSMF = 0x464d5350; // "PSMF"
fs.mkdirSync(outDir, { recursive: true });
let found = 0;
for (let id = 0; id < 0x6808 / 4 - 1; id++) {
  const sec = h.readUInt32LE(id * 4), next = h.readUInt32LE(id * 4 + 4);
  if (!sec || next <= sec) continue;
  const plain = d.readRaw(sec * 2048, 4).readUInt32LE(0) === PSMF;
  if (!plain && d.readSectorRun(sec, 4).readUInt32LE(0) !== PSMF) continue;
  const head = plain ? d.readRaw(sec * 2048, 2048) : d.readSectorRun(sec, 2048);
  // PSMF header: stream offset @8, stream size @12 (big-endian).
  const total = head.readUInt32BE(8) + head.readUInt32BE(12);
  const n = Math.min(total, sizes.get(id) || (next - sec) * 2048);
  const file = plain ? d.readRaw(sec * 2048, n) : d.readSectorRun(sec, n);
  const name = `movie_${id.toString(16).padStart(4, "0")}.PMF`;
  fs.writeFileSync(path.join(outDir, name), file);
  console.log(`${name}  ${n} bytes  sector ${sec}  ${plain ? "plain" : "encrypted"}`);
  found++;
}
console.log(`${found} movies -> ${outDir}`);
