// symbols.txt reader. Format, one symbol per line:
//   <address> <kind> <name> [size] [; comment]
// kind: func | data | label   (label = a named spot inside a function)
// size is optional (hex or decimal); data symbols with a size also name
// addresses inside them as name+0xOFF.
"use strict";
const fs = require("fs");

function loadSymbols(file) {
  const byAddr = new Map();
  const byName = new Map();
  const sized = [];
  const problems = [];
  if (fs.existsSync(file)) {
    const lines = fs.readFileSync(file, "utf8").split(/\r?\n/);
    lines.forEach((raw, i) => {
      const hash = raw.indexOf("#");
      const line = (hash >= 0 ? raw.slice(0, hash) : raw);
      const semi = line.indexOf(";");
      const body = (semi >= 0 ? line.slice(0, semi) : line).trim();
      const comment = semi >= 0 ? line.slice(semi + 1).trim() : "";
      if (!body) return;
      const parts = body.split(/\s+/);
      if (parts.length < 3 || !/^(0x)?[0-9a-fA-F]{8}$/.test(parts[0]) || !/^(func|data|label)$/.test(parts[1])) {
        problems.push(`${file}:${i + 1}: cannot parse "${raw}"`);
        return;
      }
      const addr = parseInt(parts[0].replace(/^0x/, ""), 16) >>> 0;
      const size = parts[3] ? Number(parts[3]) : 0;
      const s = { addr, kind: parts[1], name: parts[2], size, comment, line: i + 1 };
      if (byAddr.has(addr)) problems.push(`${file}:${i + 1}: duplicate address ${parts[0]} (also line ${byAddr.get(addr).line})`);
      if (byName.has(s.name)) problems.push(`${file}:${i + 1}: duplicate name ${s.name}`);
      byAddr.set(addr, s);
      byName.set(s.name, s);
      if (size > 0 && s.kind === "data") sized.push(s);
    });
  }
  sized.sort((a, b) => a.addr - b.addr);
  for (const p of problems) console.warn("[symbols] " + p);
  return {
    byAddr, byName, problems,
    containing(a) {
      for (const s of sized) if (a > s.addr && a < s.addr + s.size) return s;
      return null;
    },
  };
}

module.exports = { loadSymbols };
