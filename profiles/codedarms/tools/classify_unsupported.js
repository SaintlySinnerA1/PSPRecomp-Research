// Classifies every rt.unsupported() site in the generated code by where it lives:
//   - inside .text: real code; grouped by decoded instruction
//   - module/stub tables or .data: data the analyzer decoded as code (the PSP
//     segment is RWX, so the analyzer treats all of it as executable)
// Usage: node tools/classify_unsupported.js game/BOOT.BIN generated
const fs = require("fs");
const path = require("path");

const [elfPath, genDir] = process.argv.slice(2);
const b = fs.readFileSync(elfPath);
const BASE = 0x08804000;
const u16 = (o) => b.readUInt16LE(o), u32 = (o) => b.readUInt32LE(o);

const shoff = u32(32), shnum = u16(48), shstrndx = u16(50);
const secs = [];
for (let i = 0; i < shnum; i++) {
  const o = shoff + i * 40;
  secs.push({ name: u32(o), addr: u32(o + 12), size: u32(o + 20) });
}
const strOff = u32(shoff + shstrndx * 40 + 16);
const cstr = (o) => { let e = o; while (b[e]) e++; return b.toString("latin1", o, e); };
for (const s of secs) s.n = cstr(strOff + s.name);
const sec = (n) => secs.find((s) => s.n === n);
const text = sec(".text"), data = sec(".data");
const textStart = BASE + text.addr, textEnd = textStart + text.size;
const dataStart = BASE + data.addr;

function describe(w) {
  const op = w >>> 26, rs = (w >>> 21) & 31, fn = w & 63;
  if (op === 0 && fn === 13) return `break ${(w >>> 6) & 0xfffff}`;
  if (op === 0 && fn === 12) return "syscall";
  if (op === 0x34) return `vfpu4 group=${rs} op=${(w >>> 16) & 31}`;
  if (op === 0x11) return `cop1 rs=${rs} funct=${fn}`;
  return `op 0x${op.toString(16)}${op === 0 ? ` funct=${fn}` : ""}`;
}

const counts = { text: 0, tables: 0, data: 0 };
const inText = new Map();
const re = /rt\.unsupported\((0x[0-9A-Fa-f]+)u, (0x[0-9A-Fa-f]+)u, "([^"]*)"/g;
for (const f of fs.readdirSync(genDir).filter((f) => f.endsWith(".cpp"))) {
  const src = fs.readFileSync(path.join(genDir, f), "latin1");
  for (const m of src.matchAll(re)) {
    if (m[3] === "invalid internal function entry") continue; // dispatcher guard, not a site
    const addr = parseInt(m[1], 16) >>> 0, word = parseInt(m[2], 16) >>> 0;
    if (addr >= textStart && addr < textEnd) {
      counts.text++;
      const key = `${describe(word)}  (${m[3]})`;
      if (!inText.has(key)) inText.set(key, []);
      inText.get(key).push(`0x${addr.toString(16)}`);
    } else if (addr < dataStart) counts.tables++;
    else counts.data++;
  }
}

console.log(`inside .text (real code):    ${counts.text}`);
console.log(`module/stub tables (data):   ${counts.tables}`);
console.log(`.data (strings/variables):   ${counts.data}`);
console.log("\nreal-code sites by instruction:");
for (const [k, addrs] of [...inText].sort((a, b) => b[1].length - a[1].length)) {
  console.log(`  ${String(addrs.length).padStart(4)}  ${k}${addrs.length <= 4 ? "  @ " + addrs.join(", ") : ""}`);
}
