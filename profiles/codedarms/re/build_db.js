// Builds the Coded Arms reverse-engineering database: one annotated
// disassembly file per function plus cross-reference tables, all plain text
// so it can be grepped. Names come from symbols.txt (hand-maintained).
//
// Usage: node re/build_db.js [--boot <BOOT.BIN>] [--out <dir>]
// Defaults: ../game/BOOT.BIN relative to this file, output re/out/.
"use strict";
const fs = require("fs");
const path = require("path");
const { loadPrx } = require("./lib/elf.js");
const { decode, GPR, hex, h8 } = require("./lib/disasm.js");
const { loadSymbols } = require("./lib/symbols.js");

const argv = process.argv.slice(2);
const arg = (k, d) => { const i = argv.indexOf(k); return i >= 0 ? argv[i + 1] : d; };
const HERE = __dirname;
const BOOT = arg("--boot", path.join(HERE, "..", "game", "BOOT.BIN"));
const OUT = arg("--out", path.join(HERE, "out"));
const SYMFILE = arg("--symbols", path.join(HERE, "symbols.txt"));
const IMPORTS = arg("--imports", path.join(HERE, "..", "analysis", "imports_named.csv"));

const t0 = Date.now();
const img = loadPrx(BOOT);
const text = img.sec(".text");
const TS = text.runtime, TE = (text.runtime + text.size) >>> 0;
const inText = (a) => a >= TS && a < TE && (a & 3) === 0;
const GP = 0x08a917b0;
const RAM_LO = 0x08800000, RAM_HI = 0x0a000000;
const isRam = (a) => a >= RAM_LO && a < RAM_HI;

// ---------------------------------------------------------------- imports
const imports = new Map(); // stub addr -> {lib, nid, name}
for (const line of fs.readFileSync(IMPORTS, "utf8").trim().split(/\r?\n/).slice(1)) {
  const [lib, nid, name, stub] = line.split(",");
  imports.set(parseInt(stub, 16) >>> 0, { lib, nid, name: name || `${lib}_${nid.slice(2)}` });
}

// ---------------------------------------------------------------- symbols
const syms = loadSymbols(SYMFILE);

// ---------------------------------------------------------------- decode text
const N = text.size / 4;
const D = new Array(N);
for (let i = 0; i < N; i++) { const a = TS + i * 4; D[i] = decode(img.u32(a), a); }
const dec = (a) => D[(a - TS) >>> 2];

// ---------------------------------------------------------------- seeds
const callTargets = new Set();
for (let i = 0; i < N; i++) {
  const d = D[i];
  if (d.kind === "call" && inText(d.target)) callTargets.add(d.target);
}
callTargets.add(img.entry);
// Functions reached only by tail calls: J targets that open a stack frame.
const tailOnly = new Set();
for (let i = 0; i < N; i++) {
  const d = D[i];
  if (d.kind !== "jump" || !inText(d.target) || callTargets.has(d.target)) continue;
  const p = dec(d.target);
  if (p.mn === "addiu" && p.def === 29 && p.uses[0] === 29 && p.addi < 0) tailOnly.add(d.target);
}
for (const t of tailOnly) callTargets.add(t);
for (const s of syms.byAddr.values()) if (s.kind === "func" && inText(s.addr)) callTargets.add(s.addr);
// Module exports (module_start etc.) live in .lib.ent; their entries point into text via R_MIPS_32.
const codePtrs = new Map(); // target -> [sites]
for (const [site, type] of img.relocs) {
  if (type !== 2) continue;
  const v = img.u32(site);
  if (!inText(v)) continue;
  if (!codePtrs.has(v)) codePtrs.set(v, []);
  codePtrs.get(v).push(site);
}

// ---------------------------------------------------------------- flow analysis
const jumpTables = new Map(); // table addr -> {jr, entries:[targets], func}
const jtEntrySites = new Set();

function resolveJumpTable(fstart, jrAddr, reg) {
  const from = Math.max(fstart, jrAddr - 4 * 24);
  const regs = new Map();
  let bound = 0;
  for (let a = from; a < jrAddr; a += 4) {
    const d = dec(a);
    if (d.kind === "branch" || d.kind === "call" || d.kind === "jump") { regs.clear(); continue; }
    if (d.lui !== undefined) { regs.set(d.def, { c: (d.lui << 16) >>> 0 }); continue; }
    if (d.sltiu !== undefined) { bound = d.sltiu; }
    if (d.addi !== undefined) {
      const s = regs.get(d.uses[0]);
      if (s && s.c !== undefined) regs.set(d.def, { c: (s.c + d.addi) >>> 0 });
      else if (s && s.b !== undefined) regs.set(d.def, { b: (s.b + d.addi) >>> 0 });
      else regs.delete(d.def);
      continue;
    }
    if (d.ori !== undefined) {
      const s = regs.get(d.uses[0]);
      if (s && s.c !== undefined) regs.set(d.def, { c: (s.c | d.ori) >>> 0 }); else regs.delete(d.def);
      continue;
    }
    if (d.mn === "addu" && d.uses) {
      const x = regs.get(d.uses[0]), y = regs.get(d.uses[1]);
      const cx = x && (x.c ?? x.b), cy = y && (y.c ?? y.b);
      if (cx !== undefined && cy === undefined) regs.set(d.def, { b: cx });
      else if (cy !== undefined && cx === undefined) regs.set(d.def, { b: cy });
      else regs.delete(d.def);
      continue;
    }
    if (d.mem && !d.mem.store && d.def !== undefined) {
      const s = regs.get(d.mem.base);
      if (s && s.b !== undefined && d.mem.size === 4) regs.set(d.def, { t: (s.b + d.mem.off) >>> 0 });
      else regs.delete(d.def);
      continue;
    }
    if (d.move !== undefined) { const s = regs.get(d.move); if (s) regs.set(d.def, s); else regs.delete(d.def); continue; }
    if (d.def !== undefined) regs.delete(d.def);
  }
  const r = regs.get(reg);
  if (!r || r.t === undefined) return null;
  const table = r.t;
  const entries = [];
  const max = bound > 0 ? bound : 1024;
  for (let k = 0; k < max; k++) {
    const site = table + k * 4;
    if (!img.has(site)) break;
    if (img.relocs.get(site) !== 2) { if (bound > 0) { /* allow non-reloc only when bounded */ } break; }
    const t = img.u32(site);
    if (!inText(t) || t < fstart || t > fstart + 0x40000) break;
    entries.push(t);
  }
  if (!entries.length) return null;
  return { table, entries, bound };
}

const funcs = new Map(); // start -> {start, end, covered:Set?, labels:Set, tailcalls, jts}
const owner = new Int32Array(N).fill(-1); // index of instruction -> function start index (first owner)
let strong = new Set(callTargets);

let stopAtOwned = false;
const nextStrongCache = new Map();
function nextStrong(S) {
  if (nextStrongCache.has(S)) return nextStrongCache.get(S);
  let a = S + 4;
  while (a < TE && !strong.has(a)) a += 4;
  nextStrongCache.set(S, a);
  return a;
}
function explore(S) {
  const visited = new Set();
  const labels = new Set();
  const queue = [S];
  const jts = [];
  const tails = [];
  let unresolvedJr = 0;
  while (queue.length) {
    let a = queue.pop();
    while (true) {
      if (!inText(a) || visited.has(a)) break;
      if (a !== S && strong.has(a)) break; // fell into another function
      if (stopAtOwned && a !== S && owner[(a - TS) >>> 2] !== -1) break;
      visited.add(a);
      const d = dec(a);
      if (d.invalid) break;
      if (d.kind === "branch") {
        visited.add(a + 4);
        const t = d.target;
        if (inText(t) && !(t !== S && strong.has(t))) { labels.add(t); queue.push(t); }
        else if (inText(t)) tails.push(t);
        if (d.uncond) break;
        a += 8; continue;
      }
      if (d.kind === "jump") {
        visited.add(a + 4);
        const t = d.target;
        if ((strong.has(t) && t !== S) || t < S || t >= nextStrong(S)) tails.push(t);
        else if (inText(t)) { labels.add(t); queue.push(t); }
        break;
      }
      if (d.kind === "ret") { visited.add(a + 4); break; }
      if (d.kind === "jr") {
        visited.add(a + 4);
        const jt = resolveJumpTable(S, a, d.reg);
        if (jt) {
          jts.push(Object.assign({ jr: a }, jt));
          for (const t of jt.entries) { labels.add(t); queue.push(t); }
        } else unresolvedJr++;
        break;
      }
      a += 4;
    }
  }
  let end = S;
  for (const a of visited) if (a + 4 > end) end = a + 4;
  return { start: S, end, visited, labels, jts, tails, unresolvedJr };
}

function addFunction(S, source) {
  if (funcs.has(S)) return;
  const f = explore(S);
  f.source = source;
  funcs.set(S, f);
  for (const jt of f.jts) {
    jumpTables.set(jt.table, { jr: jt.jr, entries: jt.entries, func: S });
    for (let k = 0; k < jt.entries.length; k++) jtEntrySites.add(jt.table + k * 4);
  }
  for (const a of f.visited) { const i = (a - TS) >>> 2; if (owner[i] === -1) owner[i] = S; }
}

// Pass 0: find every jump table up front, so switch cases are never mistaken
// for function pointers (the tables are R_MIPS_32 code pointers in .data too).
for (let i = 0; i < N; i++) {
  const d = D[i];
  if (d.kind !== "jr") continue;
  const a = TS + i * 4;
  const jt = resolveJumpTable(Math.max(TS, a - 0x20000), a, d.reg);
  if (jt) for (let k = 0; k < jt.entries.length; k++) jtEntrySites.add(jt.table + k * 4);
}
// Pass 1: called functions.
for (const s of [...callTargets].sort((x, y) => x - y)) addFunction(s, s === img.entry ? "entry" : syms.byAddr.has(s) ? "symbol" : tailOnly.has(s) ? "tailcall" : "call");
// Pass 2: code pointers that are not jump-table cases and not inside a function.
const ptrStarts = [];
for (const [t, sites] of codePtrs) {
  if (funcs.has(t)) continue;
  if (sites.every((s) => jtEntrySites.has(s))) continue;
  if (owner[(t - TS) >>> 2] !== -1) continue;
  ptrStarts.push(t);
}
for (const t of ptrStarts) strong.add(t);
nextStrongCache.clear();
for (const t of ptrStarts.sort((x, y) => x - y)) addFunction(t, "pointer");
// Pass 3: lui/addiu-built code addresses in code (callbacks passed as args), then uncovered gaps.
function codeConstTargets() {
  const out = new Set();
  for (let i = 0; i + 1 < N; i++) {
    const d = D[i];
    if (d.lui === undefined) continue;
    for (let k = 1; k <= 6 && i + k < N; k++) {
      const e = D[i + k];
      if (e.addi !== undefined && e.uses[0] === d.def) {
        const v = ((d.lui << 16) + e.addi) >>> 0;
        if (inText(v) && owner[(v - TS) >>> 2] === -1 && img.relocs.get(TS + (i + k) * 4) === 6) out.add(v);
        break;
      }
      if (e.def === d.def) break;
    }
  }
  return out;
}
for (const t of [...codeConstTargets()].sort((x, y) => x - y)) { strong.add(t); nextStrongCache.clear(); addFunction(t, "address-taken"); }
let gapCount = 0;
stopAtOwned = true;
const deadCode = new Set(); // unreachable fragments inside a function's range
const enclosing = (a) => {
  for (const f of funcs.values()) if (a > f.start && a < f.end) return f;
  return null;
};
for (let round = 0; round < 1000; round++) {
  const starts = [];
  for (let i = 0; i < N; i++) {
    if (owner[i] !== -1) continue;
    if (D[i].mn === "nop") continue;
    const a = TS + i * 4;
    if (deadCode.has(a)) continue;
    if (enclosing(a)) { deadCode.add(a); while (i + 1 < N && owner[i + 1] === -1) { i++; deadCode.add(TS + i * 4); } continue; }
    starts.push(a);
    // skip to next owned instruction
    while (i + 1 < N && owner[i + 1] === -1) i++;
  }
  if (!starts.length) break;
  for (const s of starts) strong.add(s);
  nextStrongCache.clear();
  for (const s of starts) { addFunction(s, "gap"); gapCount++; }
}

// Order and final end (clip at next function start).
const order = [...funcs.keys()].sort((x, y) => x - y);
for (let k = 0; k < order.length; k++) {
  const f = funcs.get(order[k]);
  f.idx = k;
}
const funcAt = (a) => {
  if (!inText(a)) return null;
  const s = owner[(a - TS) >>> 2];
  if (s !== -1) return funcs.get(s);
  // binary search nearest start below
  let lo = 0, hi = order.length - 1, best = -1;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (order[m] <= a) { best = m; lo = m + 1; } else hi = m - 1; }
  return best >= 0 ? funcs.get(order[best]) : null;
};

// ---------------------------------------------------------------- naming
function funcName(s) {
  const sym = syms.byAddr.get(s);
  if (sym) return sym.name;
  return "sub_" + h8(s);
}
const SJIS = new TextDecoder("shift_jis");
const stringCache = new Map();
function stringAt(a) {
  if (stringCache.has(a)) return stringCache.get(a);
  let res = null;
  if (img.has(a, 1) && a < img.fileEnd && !inText(a)) {
    let s = "", ok = true, i = 0, ascii = 0, wide = 0;
    for (; i < 300; i++) {
      const c = img.u8(a + i);
      if (c === 0) break;
      if (c === 10) s += "\\n";
      else if (c === 9) s += "\\t";
      else if (c === 13) s += "\\r";
      else if (c >= 0x20 && c < 0x7f) { s += c === 34 ? '\\"' : c === 92 ? "\\\\" : String.fromCharCode(c); ascii++; }
      else if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xef)) { // Shift-JIS double-byte character
        const c2 = img.u8(a + i + 1);
        if (c2 >= 0x40 && c2 <= 0xfc && c2 !== 0x7f) {
          const ch = SJIS.decode(Buffer.from([c, c2]));
          if (ch === "�") { ok = false; break; }
          s += ch; wide++; i++;
        } else { ok = false; break; }
      } else { ok = false; break; }
    }
    if (ok && i >= 2 && i < 300 && (ascii >= 2 || wide >= 2)) res = s;
  }
  stringCache.set(a, res);
  return res;
}
function dataLabel(a) {
  const sym = syms.byAddr.get(a);
  if (sym) return sym.name;
  const cont = syms.containing(a);
  if (cont) return `${cont.name}+0x${(a - cont.addr).toString(16).toUpperCase()}`;
  return "D_" + h8(a);
}
function codeLabel(a) {
  const f = funcAt(a);
  if (!f) return "sub_" + h8(a);
  if (f.start === a) return funcName(a);
  return `${funcName(f.start)}+0x${(a - f.start).toString(16).toUpperCase()}`;
}
function describeAddr(a) {
  if (inText(a)) return codeLabel(a);
  if (imports.has(a)) return imports.get(a).name;
  const s = stringAt(a);
  const lbl = dataLabel(a);
  return s !== null ? `${lbl} "${s.length > 70 ? s.slice(0, 70) + "..." : s}"` : lbl;
}

// ---------------------------------------------------------------- annotation pass
const callers = new Map(); // callee -> [{from, site}]
const dataXrefs = new Map(); // addr -> {r:Set, w:Set, a:Set}
const stringXrefs = new Map(); // addr -> Set(func)
const importCallers = new Map();
const xref = (a, kind, f) => {
  if (!dataXrefs.has(a)) dataXrefs.set(a, { r: new Set(), w: new Set(), a: new Set() });
  dataXrefs.get(a)[kind].add(f);
};
const addCaller = (callee, from, site) => {
  if (!callers.has(callee)) callers.set(callee, []);
  callers.get(callee).push({ from, site });
};
const f32 = (bits) => { const b = Buffer.alloc(4); b.writeUInt32LE(bits >>> 0); return b.readFloatLE(0); };
const fmtFloat = (v) => {
  if (!isFinite(v)) return String(v);
  const r = Math.fround(v);
  let s = String(Number(r.toPrecision(7)));
  if (!/[.e]/.test(s)) s += ".0";
  return s + "f";
};
const CALLER_SAVED = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31];

const callArgs = new Map(); // callee -> [{site, func, args: Map(reg->value)}]
const annotated = new Map(); // start -> {lines, calls:Set, strings:Set, globals, frame}
for (const S of order) {
  const f = funcs.get(S);
  const regs = new Map(); // reg -> {v, kind:'c'|'lui'}
  const comments = new Map();
  // Registers whose only definitions in this function are one lui (+ one addiu/ori of itself)
  // keep their value across branch labels; everything else is forgotten at a label.
  const defs = new Map();
  const addDef = (r, d) => { if (!defs.has(r)) defs.set(r, []); defs.get(r).push(d); };
  for (const a of f.visited) {
    const d = dec(a);
    if (d.kind === "call" || d.kind === "jalr") for (const r of CALLER_SAVED) addDef(r, null);
    else if (d.def !== undefined && d.def !== 0) addDef(d.def, d);
  }
  const stable = new Set();
  for (const [r, list] of defs) {
    if (list.length === 1 && list[0] && (list[0].lui !== undefined)) stable.add(r);
    else if (list.length === 2 && list.every(Boolean)) {
      const [x, y] = list.slice().sort((p, q) => (p.lui !== undefined ? -1 : 1));
      if (x.lui !== undefined && (y.addi !== undefined || y.ori !== undefined) && y.uses[0] === r) stable.add(r);
    }
  }
  const calls = [];
  const strs = new Set();
  const glob = new Map(); // addr -> Set of 'R'|'W'|'&'
  const note = (a, c) => comments.set(a, comments.has(a) ? comments.get(a) + "; " + c : c);
  const useAddr = (a, kind, at) => {
    const s = stringAt(a);
    if (s !== null && kind === "&") { strs.add(a); if (!stringXrefs.has(a)) stringXrefs.set(a, new Set()); stringXrefs.get(a).add(S); }
    if (!inText(a)) {
      xref(a, kind === "R" ? "r" : kind === "W" ? "w" : "a", S);
      if (!glob.has(a)) glob.set(a, new Set());
      glob.get(a).add(kind);
    } else if (kind === "&") {
      addCaller(funcAt(a)?.start === a ? a : a, S, at); // function pointer taken
    }
  };
  const get = (r) => (r === 28 ? { v: GP } : r === 0 ? { v: 0 } : regs.get(r));
  const argText = (v) => {
    if (v.addr || v.lui) return isRam(v.v) || imports.has(v.v) ? "&" + describeAddr(v.v) : hex(v.v);
    return (v.v | 0) < 0 && (v.v | 0) > -0x10000 ? String(v.v | 0) : hex(v.v);
  };
  const recordCall = (a, target) => {
    const args = [];
    for (const r of [4, 5, 6, 7, 8, 9, 10, 11]) {
      const v = regs.get(r);
      if (v && v.v !== undefined) args.push([r, v]);
    }
    if (args.length) note(a, "args " + args.map(([r, v]) => `${GPR[r]}=${argText(v)}`).join(" "));
    if (target !== null) {
      if (!callArgs.has(target)) callArgs.set(target, []);
      callArgs.get(target).push({ site: a, func: S, args: new Map(args.map(([r, v]) => [r, v.v])) });
    }
  };
  const step = (a) => {
    const d = dec(a);
    if (d.kind === "call") {
      const t = d.target;
      step(a + 4);
      calls.push(t);
      if (imports.has(t)) {
        const im = imports.get(t);
        note(a, `[${im.lib}]`);
        if (!importCallers.has(t)) importCallers.set(t, new Set());
        importCallers.get(t).add(S);
      }
      recordCall(a, t);
      addCaller(t, S, a);
      for (const r of CALLER_SAVED) regs.delete(r);
      return;
    }
    if (d.kind === "jump" && f.tails.includes(d.target)) { note(a, "tail call " + codeLabel(d.target)); addCaller(d.target, S, a); }
    if (d.kind === "jalr") {
      step(a + 4);
      const r = get(d.reg);
      recordCall(a, r && r.v !== undefined && inText(r.v) ? r.v : null);
      if (r && r.v !== undefined && inText(r.v)) { note(a, "-> " + codeLabel(r.v)); addCaller(r.v, S, a); }
      else note(a, "indirect call");
      for (const r2 of CALLER_SAVED) regs.delete(r2);
      return;
    }
    if (d.kind === "jr" ) {
      const jt = f.jts.find((j) => j.jr === a);
      note(a, jt ? `switch: ${jt.entries.length} cases, table ${dataLabel(jt.table)}` : "indirect jump");
    }
    if (d.lui !== undefined) { regs.set(d.def, { v: (d.lui << 16) >>> 0, lui: true }); return; }
    if (d.li !== undefined) { regs.set(d.def, { v: d.li >>> 0, li: true }); return; }
    if (d.addi !== undefined || d.ori !== undefined) {
      const s = get(d.uses[0]);
      if (s && s.v !== undefined && (s.lui || s.addr || d.uses[0] === 28)) {
        const v = d.addi !== undefined ? (s.v + d.addi) >>> 0 : (s.v | d.ori) >>> 0;
        regs.set(d.def, { v, addr: true });
        if (isRam(v) || imports.has(v)) { note(a, "&" + describeAddr(v)); useAddr(v, "&", a); }
        else if (s.lui && d.ori !== undefined) note(a, `= ${hex(v)}`);
        return;
      }
      if (d.def !== undefined) regs.delete(d.def);
      if (d.def === 29 || d.uses[0] === 29) {/* stack */}
      return;
    }
    if (d.mem) {
      const b = get(d.mem.base);
      if (b && b.v !== undefined && (b.lui || b.addr || d.mem.base === 28)) {
        const ea = (b.v + d.mem.off) >>> 0;
        if (isRam(ea)) {
          const kind = d.mem.store ? "W" : "R";
          note(a, `${kind === "W" ? "store" : "load"} ${describeAddr(ea)}`);
          useAddr(ea, kind, a);
          // Loading a pointer from initialised data: if it is a relocated code/data pointer, show it.
          if (!d.mem.store && d.mem.size === 4 && img.relocs.get(ea) === 2) {
            const pv = img.u32(ea);
            note(a, "init value " + describeAddr(pv));
          }
        }
      }
      if (d.def !== undefined) regs.delete(d.def);
      return;
    }
    if (d.mtc1 !== undefined) {
      const s = get(d.mtc1);
      if (s && s.v !== undefined) note(a, fmtFloat(f32(s.v)));
      return;
    }
    if (d.move !== undefined) { const s = get(d.move); if (s) regs.set(d.def, s); else regs.delete(d.def); return; }
    if (d.def !== undefined) regs.delete(d.def);
  };
  for (let a = f.start; a < f.end; a += 4) {
    if (!f.visited.has(a)) continue;
    if (f.labels.has(a)) for (const r of [...regs.keys()]) if (!stable.has(r)) regs.delete(r);
    const d = dec(a);
    step(a);
    if (d.kind === "call" || d.kind === "jalr") a += 4; // delay slot already done
  }
  let frame = 0;
  const d0 = dec(f.start);
  if (d0.mn === "addiu" && d0.def === 29 && d0.addi < 0) frame = -d0.addi;
  annotated.set(S, { comments, calls, strs, glob, frame });
}

// ---------------------------------------------------------------- data code pointers (vtables etc.)
const ptrRuns = []; // runs of code pointers in data
{
  const sites = [...codePtrs.values()].flat().filter((s) => !inText(s) && !jtEntrySites.has(s)).sort((x, y) => x - y);
  let run = [];
  const flush = () => { if (run.length) ptrRuns.push(run); run = []; };
  for (const s of sites) {
    if (run.length && s !== run[run.length - 1] + 4) flush();
    run.push(s);
  }
  flush();
}
// strings pointed to by relocated data words (string tables, menu tables...)
const dataStringRefs = new Map(); // string addr -> [data sites]
for (const [site, type] of img.relocs) {
  if (type !== 2 || inText(site)) continue;
  const v = img.u32(site);
  if (inText(v) || stringAt(v) === null) continue;
  if (!dataStringRefs.has(v)) dataStringRefs.set(v, []);
  dataStringRefs.get(v).push(site);
}
// data pointer -> code: record as address-taken
for (const [t, sites] of codePtrs) {
  for (const s of sites) if (!inText(s) && !jtEntrySites.has(s)) addCaller(t, null, s);
}

// ---------------------------------------------------------------- write output
fs.rmSync(OUT, { recursive: true, force: true });
fs.mkdirSync(path.join(OUT, "funcs"), { recursive: true });

const pad = (s, n) => (s.length >= n ? s + " " : s + " ".repeat(n - s.length));
const refName = (c) => (c.from === null ? `data ${dataLabel(c.site)}` : `${codeLabel(c.site)}`);
const fmtList = (arr, max) => (arr.length > max ? arr.slice(0, max).join(", ") + `, ... (+${arr.length - max} more)` : arr.join(", "));

const tsv = ["addr\tend\tinsns\tname\tsource\tframe\tcallers\tcallees\tfirst_string"];
for (const S of order) {
  const f = funcs.get(S);
  const an = annotated.get(S);
  const name = funcName(S);
  const sym = syms.byAddr.get(S);
  const cl = callers.get(S) || [];
  const callerFuncs = [...new Set(cl.map(refName))];
  const callees = [...new Set(an.calls.map((t) => (imports.has(t) ? imports.get(t).name : codeLabel(t))))];
  const strList = [...an.strs].map((s) => `"${stringAt(s).slice(0, 60)}"`);
  const globs = [...an.glob].filter(([a]) => !stringAt(a)).map(([a, k]) => `${[...k].sort().join("")} ${describeAddr(a)}`);
  const L = [];
  L.push(";" + "=".repeat(78));
  L.push(`; ${name}${sym ? `   (sub_${h8(S)})` : ""}`);
  if (sym && sym.comment) L.push(`; note: ${sym.comment}`);
  L.push(`; range 0x${h8(S)}..0x${h8(f.end)}  ${f.visited.size} insns  frame ${an.frame ? hex(an.frame) : "-"}  found-by ${f.source}`);
  L.push(`; callers (${callerFuncs.length}): ${fmtList(callerFuncs, 40)}`);
  L.push(`; calls (${callees.length}): ${fmtList(callees, 60)}`);
  if (strList.length) L.push(`; strings: ${fmtList(strList, 30)}`);
  if (globs.length) L.push(`; globals: ${fmtList(globs, 50)}`);
  if (f.jts.length) L.push(`; switches: ${f.jts.map((j) => `${dataLabel(j.table)}[${j.entries.length}]`).join(", ")}`);
  if (f.unresolvedJr) L.push(`; unresolved jr: ${f.unresolvedJr}`);
  L.push(";" + "=".repeat(78));
  let prevDelay = false;
  for (let a = S; a < f.end; a += 4) {
    const d = dec(a);
    if (!f.visited.has(a)) {
      // unreachable/padding inside range
      L.push(`${h8(a)}  ${h8(d.w)}  ${d.mn === "nop" ? "nop" : "; (unreached) " + d.mn + " " + d.ops}`);
      prevDelay = false;
      continue;
    }
    if (f.labels.has(a) || (a !== S && syms.byAddr.has(a))) {
      const sl = syms.byAddr.get(a);
      L.push(`.L${h8(a)}:${sl ? "  ; " + sl.name : ""}`);
    }
    let ops = d.ops;
    if (d.kind === "branch" || d.kind === "jump") {
      ops = ops.replace(/0x[0-9A-F]+$/, () => (f.labels.has(d.target) ? ".L" + h8(d.target) : codeLabel(d.target)));
    } else if (d.kind === "call") {
      ops = imports.has(d.target) ? imports.get(d.target).name : codeLabel(d.target);
    }
    const mn = (prevDelay ? " " : "") + d.mn;
    let line = `${h8(a)}  ${h8(d.w)}  ${pad(mn, 9)}${ops}`;
    const c = an.comments.get(a);
    if (c) line = pad(line, 60) + "; " + c;
    L.push(line);
    prevDelay = !!d.delay;
  }
  L.push("");
  fs.writeFileSync(path.join(OUT, "funcs", h8(S) + ".s"), L.join("\n"));
  tsv.push([h8(S), h8(f.end), f.visited.size, name, f.source, an.frame, callerFuncs.length, callees.length,
    strList[0] || ""].join("\t"));
}
fs.writeFileSync(path.join(OUT, "functions.tsv"), tsv.join("\n") + "\n");

// strings.tsv: every string referenced from code, plus its users.
{
  const rows = ["addr\tusers\tstring"];
  const all = new Set([...stringXrefs.keys(), ...dataStringRefs.keys()]);
  for (const a of [...all].sort((x, y) => x - y)) {
    const users = [...(stringXrefs.get(a) || [])].map(funcName);
    for (const site of dataStringRefs.get(a) || []) users.push("data:" + dataLabel(site));
    rows.push([h8(a), users.join(","), stringAt(a)].join("\t"));
  }
  fs.writeFileSync(path.join(OUT, "strings.tsv"), rows.join("\n") + "\n");
}
// globals.tsv: data addresses touched by code with a constant address.
{
  const rows = ["addr\tlabel\treaders\twriters\taddress_taken_by"];
  for (const [a, x] of [...dataXrefs].sort((p, q) => p[0] - q[0])) {
    if (stringAt(a) !== null && x.r.size === 0 && x.w.size === 0) continue;
    const j = (s) => [...s].map(funcName).join(",");
    rows.push([h8(a), dataLabel(a), j(x.r), j(x.w), j(x.a)].join("\t"));
  }
  fs.writeFileSync(path.join(OUT, "globals.tsv"), rows.join("\n") + "\n");
}
// imports.tsv
{
  const rows = ["stub\tlibrary\tnid\tname\tcallers"];
  for (const [a, im] of [...imports].sort((p, q) => p[0] - q[0])) {
    rows.push([h8(a), im.lib, im.nid, im.name, [...(importCallers.get(a) || [])].map(funcName).join(",")].join("\t"));
  }
  fs.writeFileSync(path.join(OUT, "imports.tsv"), rows.join("\n") + "\n");
}
// code_pointer_tables.tsv: runs of code pointers in data (C++ vtables, callback tables, state tables).
{
  const rows = ["table\tcount\tentries"];
  for (const run of ptrRuns) {
    rows.push([dataLabel(run[0]) === "D_" + h8(run[0]) ? h8(run[0]) : `${h8(run[0])} ${dataLabel(run[0])}`, run.length,
      run.map((s) => codeLabel(img.u32(s))).join(",")].join("\t"));
  }
  fs.writeFileSync(path.join(OUT, "code_pointer_tables.tsv"), rows.join("\n") + "\n");
}
// all_strings.tsv: every C string in initialised data (referenced or not).
{
  const rows = ["addr\tstring"];
  const data = img.sec(".data");
  const startA = img.sec(".lib.stub").runtime;
  const endA = data.runtime + data.size;
  for (let a = startA; a < endA; a++) {
    const prev = a > startA ? img.u8(a - 1) : 0;
    if (prev !== 0) continue;
    const s = stringAt(a);
    if (s !== null && s.replace(/\\x[0-9a-f]{2}/g, "").length >= 4) { rows.push(`${h8(a)}\t${s}`); a += s.length; }
  }
  fs.writeFileSync(path.join(OUT, "all_strings.tsv"), rows.join("\n") + "\n");
}
// os_objects.tsv: threads, callbacks, interrupt handlers, and files the game names in code.
{
  const rows = ["kind\tname\tentry\tcreated_in\tsite"];
  const byName = new Map([...imports].map(([a, im]) => [im.name, a]));
  const each = (fname, fn) => { const stub = byName.get(fname); for (const c of callArgs.get(stub) || []) fn(c); };
  const str = (v) => (v !== undefined ? stringAt(v) : null);
  each("sceKernelCreateThread", (c) => rows.push(["thread", str(c.args.get(4)) ?? "?", c.args.has(5) ? codeLabel(c.args.get(5)) : "?", funcName(c.func), h8(c.site)].join("\t")));
  each("sceKernelCreateCallback", (c) => rows.push(["callback", str(c.args.get(4)) ?? "?", c.args.has(5) ? codeLabel(c.args.get(5)) : "?", funcName(c.func), h8(c.site)].join("\t")));
  each("sceKernelRegisterSubIntrHandler", (c) => rows.push(["subintr", `intr=${c.args.get(4) ?? "?"} sub=${c.args.get(5) ?? "?"}`, c.args.has(6) ? codeLabel(c.args.get(6)) : "?", funcName(c.func), h8(c.site)].join("\t")));
  for (const io of ["sceIoOpen", "sceIoOpenAsync", "sceIoGetstat", "sceIoDopen", "sceIoRemove", "sceIoMkdir"]) {
    each(io, (c) => rows.push(["file:" + io, str(c.args.get(4)) ?? "?", "", funcName(c.func), h8(c.site)].join("\t")));
  }
  each("sceKernelCreateSema", (c) => rows.push(["sema", str(c.args.get(4)) ?? "?", "", funcName(c.func), h8(c.site)].join("\t")));
  each("sceKernelCreateEventFlag", (c) => rows.push(["eventflag", str(c.args.get(4)) ?? "?", "", funcName(c.func), h8(c.site)].join("\t")));
  fs.writeFileSync(path.join(OUT, "os_objects.tsv"), rows.join("\n") + "\n");
}
// callgraph.tsv: caller -> callee edges with call site
{
  const rows = ["caller\tsite\tcallee"];
  for (const [callee, list] of callers) for (const c of list) if (c.from !== null) rows.push([funcName(c.from), h8(c.site), codeLabel(callee)].join("\t"));
  fs.writeFileSync(path.join(OUT, "callgraph.tsv"), rows.join("\n") + "\n");
}

const srcCount = {};
for (const f of funcs.values()) srcCount[f.source] = (srcCount[f.source] || 0) + 1;
let covered = 0;
for (let i = 0; i < N; i++) if (owner[i] !== -1) covered++;
const summary = [
  `BOOT.BIN text 0x${h8(TS)}..0x${h8(TE)} (${N} insns)`,
  `functions: ${funcs.size} ${JSON.stringify(srcCount)}`,
  `coverage: ${covered}/${N} instructions (${(covered * 100 / N).toFixed(2)}%), uncovered non-nop: ${D.filter((d, i) => owner[i] === -1 && d.mn !== "nop").length}`,
  `jump tables: ${jumpTables.size}, code-pointer tables in data: ${ptrRuns.length}`,
  `strings referenced: ${stringXrefs.size} from code, ${dataStringRefs.size} from data, globals referenced: ${dataXrefs.size}`,
  `symbols loaded: ${syms.byAddr.size}`,
  `time: ${((Date.now() - t0) / 1000).toFixed(1)} s`,
];
fs.writeFileSync(path.join(OUT, "SUMMARY.txt"), summary.join("\n") + "\n");
console.log(summary.join("\n"));
