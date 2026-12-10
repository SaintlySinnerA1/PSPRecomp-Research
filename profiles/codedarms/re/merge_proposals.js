// Appends proposed names (re/proposals/*.txt, symbols.txt format with
// "; high: ..." / "; medium: ..." comments) to symbols.txt.
//
//   node re/merge_proposals.js re/proposals/runtime.txt            # dry run: report only
//   node re/merge_proposals.js re/proposals/runtime.txt --apply    # append high-confidence lines
//   ... --apply --medium                                             # also medium (comment keeps "medium:")
//
// Caution: the confidence label is the proposer's own rating. Nothing here
// checks that a name matches what the function does (see re/README.md,
// "Naming status").
//
// Never overwrites: an address or name that symbols.txt already has is
// reported as a conflict and skipped.
"use strict";
const fs = require("fs");
const path = require("path");
const { loadSymbols } = require("./lib/symbols.js");

const args = process.argv.slice(2);
const file = args.find((a) => !a.startsWith("--"));
const apply = args.includes("--apply");
const takeMedium = args.includes("--medium");
if (!file) { console.log("usage: node re/merge_proposals.js <proposals.txt> [--apply] [--medium]"); process.exit(1); }

const symPath = path.join(__dirname, "symbols.txt");
const existing = loadSymbols(symPath);
const proposals = loadSymbols(file);

const accepted = [], conflicts = [], skipped = [];
const seenNames = new Set(existing.byName.keys());
for (const p of [...proposals.byAddr.values()].sort((a, b) => a.addr - b.addr)) {
  const level = /^\s*(high|medium)\b/i.exec(p.comment)?.[1]?.toLowerCase() ?? "none";
  const a8 = "0x" + p.addr.toString(16).toUpperCase().padStart(8, "0");
  const have = existing.byAddr.get(p.addr);
  if (have) {
    if (have.name !== p.name) conflicts.push(`${a8}: symbols.txt has ${have.name}, proposal says ${p.name} (${level})`);
    continue;
  }
  if (seenNames.has(p.name)) { conflicts.push(`${a8}: name ${p.name} already used elsewhere`); continue; }
  if (level === "high" || (takeMedium && level === "medium")) {
    seenNames.add(p.name);
    const size = p.size ? "0x" + p.size.toString(16).toUpperCase() : "";
    accepted.push(`${a8}  ${p.kind.padEnd(5)}  ${p.name.padEnd(28)} ${size.padEnd(7)}; ${p.comment}`.replace(/\s+;/, "  ;"));
  } else skipped.push(`${a8} ${p.name} (${level})`);
}

console.log(`${path.basename(file)}: ${proposals.byAddr.size} proposals -> ${accepted.length} to add, ${conflicts.length} conflicts, ${skipped.length} left out (lower confidence)`);
for (const c of conflicts) console.log("  conflict " + c);
if (apply && accepted.length) {
  const header = `\n# ---- merged from proposals/${path.basename(file)} (${new Date().toISOString().slice(0, 10)}) ----\n`;
  fs.appendFileSync(symPath, header + accepted.join("\n") + "\n");
  console.log(`appended ${accepted.length} lines to symbols.txt; now run: node re/build_db.js`);
} else if (!apply) {
  console.log("(dry run; add --apply to write)");
}
