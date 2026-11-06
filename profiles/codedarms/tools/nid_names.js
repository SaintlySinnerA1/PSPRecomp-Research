// Builds a library,nid,name table from PPSSPP's HLE sources (their
// `const HLEFunction <Library>[] = { {0xNID, &Wrap..., "name", ...}, ... }`
// tables) and labels this game's imports with it.
// Usage: node tools/nid_names.js <ppsspp Core/HLE dir> <report_imports.csv> <out.csv>
const fs = require("fs");
const path = require("path");

const [hleDir, importsCsv, outCsv] = process.argv.slice(2);
const names = new Map();
for (const file of fs.readdirSync(hleDir).filter((f) => f.endsWith(".cpp"))) {
  const src = fs.readFileSync(path.join(hleDir, file), "latin1");
  for (const table of src.matchAll(/const HLEFunction (\w+)\[\]\s*=\s*\{([\s\S]*?)\n\};/g)) {
    const library = table[1];
    for (const entry of table[2].matchAll(/\{\s*(0[xX][0-9A-Fa-f]{8})\s*,[^"\n]*?"(\w+)"/g)) {
      names.set(`${library}:${parseInt(entry[1], 16) >>> 0}`, entry[2]);
    }
  }
}

const rows = fs.readFileSync(importsCsv, "utf8").trim().split(/\r?\n/).slice(1);
const out = ["library,nid,name,stub_address"];
let named = 0;
for (const row of rows) {
  const [library, nid, , stub] = row.split(",");
  const name = names.get(`${library}:${parseInt(nid, 16) >>> 0}`) || "";
  if (name) named++;
  out.push([library, nid, name, stub].join(","));
}
fs.writeFileSync(outCsv, out.join("\n") + "\n");
console.log(`PPSSPP table entries: ${names.size}; imports named: ${named}/${rows.length} -> ${outCsv}`);
