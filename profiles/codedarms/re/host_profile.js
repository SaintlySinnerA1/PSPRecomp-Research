// Symbolizes the host-side samples written by the guest profiler
// (PSPRECOMP_GUEST_PROFILE + PSPRECOMP_GUEST_PROFILE_FILE=<f> -> <f>.host.txt).
//
//   node re/host_profile.js <profile.host.txt> [CodedArmsNative.exe]
//
// Needs llvm-nm from the toolchain on PATH (source env.sh). Generated guest
// code shows up as recomp_unit_NNNN_entry (one function per unit).
"use strict";
const fs = require("fs");
const path = require("path");
const { execFileSync } = require("child_process");

const samplesFile = process.argv[2];
const exe = process.argv[3] || path.join("C:/dev/coded-arms/build/codedarms/profiles/codedarms/CodedArmsNative.exe");
if (!samplesFile) { console.log("usage: node re/host_profile.js <profile.host.txt> [exe]"); process.exit(1); }

const nm = execFileSync("llvm-nm", ["-n", "--defined-only", "--demangle", exe], { maxBuffer: 1 << 28 }).toString();
const IMAGE_BASE = 0x140000000;
const syms = [];
for (const line of nm.split(/\r?\n/)) {
  const m = /^([0-9a-f]+) ([tT]) (.+)$/.exec(line);
  if (!m) continue;
  syms.push({ rva: parseInt(m[1], 16) - IMAGE_BASE, name: m[3] });
}
syms.sort((a, b) => a.rva - b.rva);
const find = (rva) => {
  let lo = 0, hi = syms.length - 1, best = -1;
  while (lo <= hi) { const mid = (lo + hi) >> 1; if (syms[mid].rva <= rva) { best = mid; lo = mid + 1; } else hi = mid - 1; }
  return best >= 0 ? syms[best].name : "?";
};
const counts = new Map();
let total = 0;
for (const line of fs.readFileSync(samplesFile, "utf8").trim().split(/\r?\n/)) {
  const [hex, n] = line.split(" ");
  const count = Number(n);
  total += count;
  const name = hex === "ffffffff" ? "(outside exe: system/driver DLLs)" : find(parseInt(hex, 16));
  const short = name.replace(/\(anonymous namespace\)::/g, "").replace(/\(.*$/, "").slice(0, 110);
  counts.set(short, (counts.get(short) || 0) + count);
}
const rows = [...counts].sort((a, b) => b[1] - a[1]);
console.log(`${total} host samples`);
for (const [name, n] of rows.slice(0, 45)) console.log(`${(100 * n / total).toFixed(1).padStart(5)}%  ${name}`);
