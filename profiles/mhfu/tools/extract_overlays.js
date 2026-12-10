// Finds every Metrowerks overlay ("MWo3") in DATA.BIN, decrypts it and writes
// <out>/<name>.bin plus <out>/overlays.tsv (file id, name, load address, sizes).
// Header (0x20 + name): magic, ovl index, load addr, code size?, data size?, bss size, ctors start, ctors end, name...
// Usage: node tools/extract_overlays.js <DATA.BIN> <BOOT.BIN> <outdir>
const fs = require("fs"), path = require("path");
const { DataBin } = require("./databin.js");
const [data, boot, outDir] = process.argv.slice(2);
const d = new DataBin(data, boot);
const h = d.header;
const sizes = new Map();
for (let o = 0x6808; o + 8 <= h.length; o += 8) { const id = h.readUInt32LE(o), sz = h.readUInt32LE(o + 4); if (sz) sizes.set(id, sz); }
fs.mkdirSync(outDir, { recursive: true });
const rows = ["file_id\tname\tovl_index\tload_addr\tfield0C\tfield10\tbss\tctors\tctors_end\tfile_size\tsector"];
let nfiles = 0;
for (let id = 0; id < 0x6808 / 4 - 1; id++) {
  const sec = h.readUInt32LE(id * 4), next = h.readUInt32LE(id * 4 + 4);
  if (!sec || next <= sec) continue;
  nfiles++;
  const head = d.readSectorRun(sec, 16);
  if (head.readUInt32LE(0) !== 0x336f574d) continue;
  const n = sizes.get(id) || (next - sec) * 2048;
  const f = d.readSectorRun(sec, n);
  let e = 0x20; while (f[e]) e++;
  const name = f.toString("latin1", 0x20, e);
  if (!/^[\w.]+$/.test(name)) throw new Error("bad overlay name at file " + id);
  fs.writeFileSync(path.join(outDir, name + ".bin"), f);
  const u = (o) => "0x" + f.readUInt32LE(o).toString(16).padStart(8, "0");
  rows.push([ "0x" + id.toString(16), name, f.readUInt32LE(4), u(8), u(12), u(16), u(20), u(24), u(28), n, sec ].join("\t"));
}
fs.writeFileSync(path.join(outDir, "overlays.tsv"), rows.join("\n") + "\n");
console.log(`files scanned ${nfiles}, overlays ${rows.length - 1} -> ${outDir}`);
