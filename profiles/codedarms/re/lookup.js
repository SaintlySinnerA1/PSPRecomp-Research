// Address <-> name lookup against the RE database (re/out) and symbols.txt.
//
//   node re/lookup.js 0x088FBB04 08837F74        what function / global is this?
//   node re/lookup.js FontTask_Update            where is this name?
//   node re/lookup.js --annotate trace.txt       copy of a log with every guest
//                                                address followed by its name
//   ... | node re/lookup.js --annotate -          same, stdin -> stdout
"use strict";
const fs = require("fs");
const path = require("path");
const { loadSymbols } = require("./lib/symbols.js");

const HERE = __dirname;
const OUT = path.join(HERE, "out");
const syms = loadSymbols(path.join(HERE, "symbols.txt"));

const starts = [], ends = [], names = [];
const tsvPath = path.join(OUT, "functions.tsv");
if (!fs.existsSync(tsvPath)) { console.error("re/out/functions.tsv missing -- run: node re/build_db.js"); process.exit(1); }
for (const line of fs.readFileSync(tsvPath, "utf8").trim().split(/\r?\n/).slice(1)) {
  const [s, e, , name] = line.split("\t");
  starts.push(parseInt(s, 16)); ends.push(parseInt(e, 16)); names.push(name);
}
const imports = new Map();
const impPath = path.join(OUT, "imports.tsv");
if (fs.existsSync(impPath)) {
  for (const line of fs.readFileSync(impPath, "utf8").trim().split(/\r?\n/).slice(1)) {
    const [stub, lib, , name] = line.split("\t");
    imports.set(parseInt(stub, 16), `${name} [${lib}]`);
  }
}
const sortedSyms = [...syms.byAddr.values()].sort((a, b) => a.addr - b.addr);

function nameOf(a) {
  a >>>= 0;
  const exact = syms.byAddr.get(a);
  if (exact) return exact.name;
  if (imports.has(a)) return imports.get(a);
  let lo = 0, hi = starts.length - 1, best = -1;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (starts[m] <= a) { best = m; lo = m + 1; } else hi = m - 1; }
  if (best >= 0 && a < ends[best]) {
    const off = a - starts[best];
    // nearest label inside the function
    let lbl = null;
    for (const s of sortedSyms) if (s.kind === "label" && s.addr <= a && s.addr > starts[best]) lbl = s;
    if (lbl) return `${names[best]}+0x${off.toString(16).toUpperCase()} (${lbl.name}+0x${(a - lbl.addr).toString(16).toUpperCase()})`;
    return off ? `${names[best]}+0x${off.toString(16).toUpperCase()}` : names[best];
  }
  const c = syms.containing(a);
  if (c) return `${c.name}+0x${(a - c.addr).toString(16).toUpperCase()}`;
  return null;
}

const args = process.argv.slice(2);
if (args[0] === "--annotate") {
  const src = args[1] && args[1] !== "-" ? fs.readFileSync(args[1], "utf8") : fs.readFileSync(0, "utf8");
  const out = src.replace(/\b(?:0x)?(0[89][0-9A-Fa-f]{6})\b/g, (m, h) => {
    const n = nameOf(parseInt(h, 16));
    return n ? `${m}<${n}>` : m;
  });
  process.stdout.write(out);
} else if (!args.length) {
  console.log("usage: node re/lookup.js <addr|name>... | --annotate <file|->");
} else {
  for (const q of args) {
    if (/^(0x)?[0-9A-Fa-f]{8}$/.test(q)) {
      const a = parseInt(q.replace(/^0x/, ""), 16);
      const n = nameOf(a);
      let file = "";
      let lo = 0, hi = starts.length - 1, best = -1;
      while (lo <= hi) { const m = (lo + hi) >> 1; if (starts[m] <= a) { best = m; lo = m + 1; } else hi = m - 1; }
      if (best >= 0 && a < ends[best]) file = `  re/out/funcs/${starts[best].toString(16).toUpperCase().padStart(8, "0")}.s`;
      console.log(`${q}  ${n || "(unknown)"}${file}`);
    } else {
      const s = syms.byName.get(q);
      const i = names.indexOf(q);
      if (s) console.log(`${q}  0x${s.addr.toString(16).toUpperCase().padStart(8, "0")} ${s.kind}${s.comment ? "  ; " + s.comment : ""}`);
      else if (i >= 0) console.log(`${q}  0x${starts[i].toString(16).toUpperCase().padStart(8, "0")} func`);
      else console.log(`${q}  (not found)`);
    }
  }
}
