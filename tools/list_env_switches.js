// Lists every PSPRECOMP_* environment switch read by the framework and the
// profiles, with where it is read and the nearest comment above that line.
// Output: TSV (name, first file:line, other files, comment) on stdout.
// Usage: node tools/list_env_switches.js [repo root] > docs/env_switches.tsv
// Regenerate whenever a switch is added; docs/DIAGNOSTICS.md explains the
// important ones in prose.
"use strict";
const fs = require("fs"), path = require("path");
const root = path.resolve(process.argv[2] || path.join(__dirname, ".."));
const dirs = ["src", "include", "host", "tools", "profiles"];
const skip = /[\\/](generated|third_party|build|out|progress|re[\\/]out)([\\/]|$)/;
const files = [];
const walk = (d) => {
  for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    if (skip.test(p)) continue;
    if (e.isDirectory()) walk(p);
    else if (/\.(cpp|hpp|h|inl|inc)$/.test(e.name)) files.push(p);
  }
};
for (const d of dirs) if (fs.existsSync(path.join(root, d))) walk(path.join(root, d));
files.sort();

const found = new Map();  // name -> { first, files:Set, comment }
const re = /"(PSPRECOMP_[A-Z0-9_]+)"/g;
for (const f of files) {
  const lines = fs.readFileSync(f, "utf8").split(/\r?\n/);
  const rel = path.relative(root, f).split(path.sep).join("/");
  lines.forEach((line, i) => {
    for (const m of line.matchAll(re)) {
      const name = m[1];
      let entry = found.get(name);
      if (!entry) {
        // Comment: trailing // on the line, else the // block right above it.
        let comment = "";
        const trail = line.indexOf("//", line.indexOf(m[0]));
        if (trail >= 0) comment = line.slice(trail + 2).trim();
        for (let j = i - 1; !comment && j >= 0 && j >= i - 8; j--) {
          const t = lines[j].trim();
          if (!t.startsWith("//")) break;
          const block = [];
          for (let k = j; k >= 0 && lines[k].trim().startsWith("//"); k--) block.unshift(lines[k].trim().slice(2).trim());
          comment = block.join(" ");
        }
        entry = { first: `${rel}:${i + 1}`, files: new Set(), comment: comment.replace(/\t/g, " ").slice(0, 300) };
        found.set(name, entry);
      }
      entry.files.add(rel);
    }
  });
}
const out = ["name\tfirst_read\tother_files\tnearest_comment"];
for (const name of [...found.keys()].sort()) {
  const e = found.get(name);
  const others = [...e.files].filter((f) => !e.first.startsWith(f + ":"));
  out.push([name, e.first, others.join(" "), e.comment].join("\t"));
}
process.stdout.write(out.join("\n") + "\n");
console.error(`${found.size} switches in ${files.length} files`);
