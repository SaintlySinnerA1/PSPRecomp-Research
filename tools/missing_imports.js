// Lists the PSP imports a generated corpus calls that no host source registers.
// Run it before the first boot of a new game, and after adding HLE, instead of
// discovering missing imports one "Missing HLE import" stop at a time.
//
// Usage: node tools/missing_imports.js <generated dir> <host dir> [more host dirs...]
//   <generated dir>  psp_recomp output (scanned recursively for generated_registry.cpp)
//   <host dir>       directories whose .cpp/.hpp/.inc files register HLE
// Names come from configs/nids.csv, src/nid_registry.cpp and any
// MHFU_NID-style tables in the host dirs ("0xNIDu, "name"" pairs), so pass the
// directory holding a profile's name table even when checking another host.
//
// A NID counts as implemented when it appears as a 0x........u literal in a
// host source file. That is deliberately loose (a NID mentioned in a comment
// counts too); the point is a quick worklist, not a proof.
"use strict";
const fs = require("fs"), path = require("path");
const [genDir, ...hostDirs] = process.argv.slice(2);
if (!genDir || hostDirs.length === 0) {
  console.error("usage: node tools/missing_imports.js <generated dir> <host dir> [more host dirs...]");
  process.exit(2);
}
const walk = (d, pred, out = []) => {
  for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    if (e.isDirectory()) walk(p, pred, out); else if (pred(e.name)) out.push(p);
  }
  return out;
};

// Imports: generated registries name them as "Library::0xNID".
const imports = new Map();  // "lib nid" -> {lib, nid}
for (const f of walk(genDir, (n) => n === "generated_registry.cpp")) {
  const text = fs.readFileSync(f, "utf8");
  for (const m of text.matchAll(/"([A-Za-z0-9_]+)::0x([0-9A-Fa-f]{8})"/g))
    imports.set(`${m[1]} ${m[2].toUpperCase()}`, { lib: m[1], nid: m[2].toUpperCase() });
}

// Host NIDs and names.
const hostNids = new Set();
const names = new Map();
const nidsCsv = path.join(__dirname, "..", "configs", "nids.csv");
if (fs.existsSync(nidsCsv))
  for (const m of fs.readFileSync(nidsCsv, "utf8").matchAll(/^[A-Za-z0-9_]+,0x([0-9A-Fa-f]{8}),([A-Za-z_][A-Za-z0-9_]*)/gm))
    names.set(m[1].toUpperCase(), m[2]);
const nameSources = [path.join(__dirname, "..", "src", "nid_registry.cpp")];
for (const d of hostDirs) nameSources.push(...walk(d, (n) => /\.(cpp|hpp|inc|inl|h)$/.test(n)));
for (const f of nameSources) {
  if (!fs.existsSync(f)) continue;
  const text = fs.readFileSync(f, "utf8");
  for (const m of text.matchAll(/0x([0-9A-Fa-f]{8})u?\s*,\s*"([A-Za-z_][A-Za-z0-9_]*)"/g))
    if (!names.has(m[1].toUpperCase())) names.set(m[1].toUpperCase(), m[2]);
  if (f.endsWith("nid_registry.cpp")) continue;  // names only, not implementations
  for (const m of text.matchAll(/0x([0-9A-Fa-f]{8})[uU]/g)) hostNids.add(m[1].toUpperCase());
}

const missing = [...imports.values()].filter((i) => !hostNids.has(i.nid))
  .sort((a, b) => (a.lib + a.nid).localeCompare(b.lib + b.nid));
for (const i of missing) console.log(`${i.lib}\t0x${i.nid}\t${names.get(i.nid) || "?"}`);
console.error(`${imports.size} imports, ${missing.length} without a host registration`);
