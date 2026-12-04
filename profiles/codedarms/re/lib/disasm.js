// Allegrex (PSP MIPS32 + VFPU) disassembler producing readable text plus the
// structured facts the database builder needs (branch targets, memory
// accesses, register defs). Syntax follows PPSSPP's disassembler loosely.
"use strict";

const GPR = ["zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
  "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"];
const FPR = (i) => "f" + i;
const hex = (v) => "0x" + (v >>> 0).toString(16).toUpperCase();
const shex = (v) => (v < 0 ? "-0x" + (-v).toString(16).toUpperCase() : "0x" + v.toString(16).toUpperCase());
const h8 = (v) => (v >>> 0).toString(16).toUpperCase().padStart(8, "0");

// ---- VFPU register naming (PPSSPP GetVectorNotation / GetMatrixNotation) ----
const VSZ = ["s", "p", "t", "q"];
function vsize(w) { return ((w >>> 7) & 1) | ((w >>> 14) & 2); } // 0 single,1 pair,2 triple,3 quad
function vreg(reg, sz) {
  const mtx = (reg >>> 2) & 7, col = reg & 3;
  let row = 0, transpose = (reg >>> 5) & 1, c;
  switch (sz) {
    case 0: transpose = 0; c = "S"; row = (reg >>> 5) & 3; break;
    case 1: c = "C"; row = (reg >>> 5) & 2; break;
    case 2: c = "C"; row = (reg >>> 6) & 1; break;
    default: c = "C"; row = (reg >>> 5) & 2; break;
  }
  if (transpose && c === "C") c = "R";
  return transpose ? `${c}${mtx}${row}${col}` : `${c}${mtx}${col}${row}`;
}
function mreg(reg, sz) {
  const mtx = (reg >>> 2) & 7, col = reg & 3;
  let row;
  if (sz === 1) row = (reg >>> 5) & 2;
  else if (sz === 2) row = (reg >>> 6) & 1;
  else row = (reg >>> 5) & 2;
  const c = (reg >>> 5) & 1 ? "E" : "M";
  return `${c}${mtx}${col}${row}`;
}
const VCMP = ["fl", "eq", "lt", "le", "tr", "ne", "ge", "gt", "ez", "en", "ei", "es", "nz", "nn", "ni", "ns"];
const VCST = ["(undef)", "MaxFloat", "Sqrt(2)", "Sqrt(1/2)", "2/Sqrt(PI)", "2/PI", "1/PI", "PI/4", "PI/2", "PI", "e",
  "Log2(e)", "Log10(e)", "Ln(2)", "Ln(10)", "2*PI", "PI/6", "Log10(2)", "Log2(10)", "Sqrt(3)/2"];
const VFPU4_UN = { 0: "vmov", 1: "vabs", 2: "vneg", 3: "vidt", 4: "vsat0", 5: "vsat1", 6: "vzero", 7: "vone",
  16: "vrcp", 17: "vrsq", 18: "vsin", 19: "vcos", 20: "vexp2", 21: "vlog2", 22: "vsqrt", 23: "vasin",
  24: "vnrcp", 26: "vnsin", 28: "vrexp2" };
const VFPU7_UN = { 0: "vrnds", 1: "vrndi", 2: "vrndf1", 3: "vrndf2", 18: "vf2h", 19: "vh2f", 22: "vsbz", 23: "vlgb",
  24: "vuc2i", 25: "vc2i", 26: "vus2i", 27: "vs2i", 28: "vi2uc", 29: "vi2c", 30: "vi2us", 31: "vi2s" };
const VFPU9_UN = { 0: "vsrt1", 1: "vsrt2", 2: "vbfy1", 3: "vbfy2", 4: "vocp", 5: "vsocp", 6: "vfad", 7: "vavg",
  8: "vsrt3", 9: "vsrt4", 10: "vsgn", 16: "vmfvc", 17: "vmtvc", 25: "vt4444", 26: "vt5551", 27: "vt5650" };
const FPU_S = { 0: "add.s", 1: "sub.s", 2: "mul.s", 3: "div.s", 4: "sqrt.s", 5: "abs.s", 6: "mov.s", 7: "neg.s",
  12: "round.w.s", 13: "trunc.w.s", 14: "ceil.w.s", 15: "floor.w.s", 36: "cvt.w.s" };
const FCOND = ["f", "un", "eq", "ueq", "olt", "ult", "ole", "ule", "sf", "ngle", "seq", "ngl", "lt", "nge", "le", "ngt"];
const SPECIAL = { 0x08: "jr", 0x09: "jalr", 0x0a: "movz", 0x0b: "movn", 0x0c: "syscall", 0x0d: "break", 0x0f: "sync",
  0x10: "mfhi", 0x11: "mthi", 0x12: "mflo", 0x13: "mtlo", 0x16: "clz", 0x17: "clo", 0x18: "mult", 0x19: "multu",
  0x1a: "div", 0x1b: "divu", 0x1c: "madd", 0x1d: "maddu", 0x20: "add", 0x21: "addu", 0x22: "sub", 0x23: "subu",
  0x24: "and", 0x25: "or", 0x26: "xor", 0x27: "nor", 0x2a: "slt", 0x2b: "sltu", 0x2c: "max", 0x2d: "min",
  0x2e: "msub", 0x2f: "msubu" };
const LOADSTORE = { 0x20: ["lb", 1, 0], 0x21: ["lh", 2, 0], 0x22: ["lwl", 4, 0], 0x23: ["lw", 4, 0], 0x24: ["lbu", 1, 0],
  0x25: ["lhu", 2, 0], 0x26: ["lwr", 4, 0], 0x28: ["sb", 1, 1], 0x29: ["sh", 2, 1], 0x2a: ["swl", 4, 1],
  0x2b: ["sw", 4, 1], 0x2e: ["swr", 4, 1], 0x30: ["ll", 4, 0], 0x38: ["sc", 4, 1] };

// Returns { mn, ops, ... facts }. Facts:
//  target: branch/jump destination; kind: 'branch'|'jump'|'call'|'jr'|'jalr'|'ret'
//  likely, uncond, delay (has delay slot)
//  mem: { base, off, size, store, fp } for loads/stores
//  def: gpr written (number) ; uses: [gpr]
function decode(w, pc) {
  w >>>= 0;
  const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, rd = (w >>> 11) & 31, sa = (w >>> 6) & 31;
  const fn = w & 63, imm = (w << 16) >> 16, uimm = w & 0xffff;
  const btarget = (pc + 4 + imm * 4) >>> 0;
  const R = GPR;
  const d = { w, mn: "", ops: "" };
  const set = (mn, ops, extra) => { d.mn = mn; d.ops = ops; if (extra) Object.assign(d, extra); return d; };
  const br = (mn, ops, extra) => set(mn, ops ? ops + ", " + hex(btarget) : hex(btarget),
    Object.assign({ kind: "branch", target: btarget, delay: true }, extra));

  switch (op) {
    case 0: {
      if (w === 0) return set("nop", "");
      if (fn === 0) return set("sll", `${R[rd]}, ${R[rt]}, ${sa}`, { def: rd, uses: [rt] });
      if (fn === 2) return set(rs === 1 ? "rotr" : "srl", `${R[rd]}, ${R[rt]}, ${sa}`, { def: rd, uses: [rt] });
      if (fn === 3) return set("sra", `${R[rd]}, ${R[rt]}, ${sa}`, { def: rd, uses: [rt] });
      if (fn === 4) return set("sllv", `${R[rd]}, ${R[rt]}, ${R[rs]}`, { def: rd, uses: [rt, rs] });
      if (fn === 6) return set(sa === 1 ? "rotrv" : "srlv", `${R[rd]}, ${R[rt]}, ${R[rs]}`, { def: rd, uses: [rt, rs] });
      if (fn === 7) return set("srav", `${R[rd]}, ${R[rt]}, ${R[rs]}`, { def: rd, uses: [rt, rs] });
      const mn = SPECIAL[fn];
      if (!mn) break;
      switch (fn) {
        case 0x08: return set("jr", R[rs], { kind: rs === 31 ? "ret" : "jr", reg: rs, delay: true, uncond: true });
        case 0x09: return set("jalr", rd === 31 ? R[rs] : `${R[rd]}, ${R[rs]}`, { kind: "jalr", reg: rs, delay: true, def: rd });
        case 0x0c: return set("syscall", hex((w >>> 6) & 0xfffff), { kind: "syscall" });
        case 0x0d: return set("break", String((w >>> 6) & 0xfffff), { kind: "break" });
        case 0x0f: return set("sync", "");
        case 0x10: case 0x12: return set(mn, R[rd], { def: rd });
        case 0x11: case 0x13: return set(mn, R[rs], { uses: [rs] });
        case 0x16: case 0x17: return set(mn, `${R[rd]}, ${R[rs]}`, { def: rd, uses: [rs] });
        case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x2e: case 0x2f:
          return set(mn, `${R[rs]}, ${R[rt]}`, { uses: [rs, rt] });
        default:
          if (fn === 0x21 && rt === 0) return set("move", `${R[rd]}, ${R[rs]}`, { def: rd, uses: [rs], move: rs });
          if (fn === 0x25 && rt === 0) return set("move", `${R[rd]}, ${R[rs]}`, { def: rd, uses: [rs], move: rs });
          if (fn === 0x21 && rs === 0) return set("move", `${R[rd]}, ${R[rt]}`, { def: rd, uses: [rt], move: rt });
          if (fn === 0x23 && rs === 0) return set("negu", `${R[rd]}, ${R[rt]}`, { def: rd, uses: [rt] });
          return set(mn, `${R[rd]}, ${R[rs]}, ${R[rt]}`, { def: rd, uses: [rs, rt], alu: fn });
      }
    }
    case 1: {
      const names = { 0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl", 16: "bltzal", 17: "bgezal", 18: "bltzall", 19: "bgezall" };
      const mn = names[rt];
      if (!mn) break;
      if (rt === 17 && rs === 0) return set("bal", hex(btarget), { kind: "call", target: btarget, delay: true });
      return br(mn, R[rs], { likely: rt === 2 || rt === 3 || rt === 18 || rt === 19, uses: [rs] });
    }
    case 2: case 3: {
      const t = ((pc + 4) & 0xf0000000 | ((w & 0x03ffffff) << 2)) >>> 0;
      return set(op === 2 ? "j" : "jal", hex(t), { kind: op === 2 ? "jump" : "call", target: t, delay: true, uncond: op === 2 });
    }
    case 4: case 5: case 20: case 21: {
      const likely = op >= 20, eq = op === 4 || op === 20;
      if (eq && rs === 0 && rt === 0 && !likely) return br("b", "", { uncond: true });
      if (rt === 0) return br((eq ? "beqz" : "bnez") + (likely ? "l" : ""), R[rs], { likely, uses: [rs] });
      return br((eq ? "beq" : "bne") + (likely ? "l" : ""), `${R[rs]}, ${R[rt]}`, { likely, uses: [rs, rt] });
    }
    case 6: case 7: case 22: case 23: {
      const likely = op >= 22;
      return br((op & 1 ? "bgtz" : "blez") + (likely ? "l" : ""), R[rs], { likely, uses: [rs] });
    }
    case 8: case 9:
      if (rs === 0) return set("li", `${R[rt]}, ${shex(imm)}`, { def: rt, li: imm });
      return set(op === 8 ? "addi" : "addiu", `${R[rt]}, ${R[rs]}, ${shex(imm)}`, { def: rt, uses: [rs], addi: imm });
    case 10: return set("slti", `${R[rt]}, ${R[rs]}, ${shex(imm)}`, { def: rt, uses: [rs] });
    case 11: return set("sltiu", `${R[rt]}, ${R[rs]}, ${shex(imm)}`, { def: rt, uses: [rs], sltiu: imm });
    case 12: return set("andi", `${R[rt]}, ${R[rs]}, ${hex(uimm)}`, { def: rt, uses: [rs] });
    case 13:
      if (rs === 0) return set("li", `${R[rt]}, ${hex(uimm)}`, { def: rt, li: uimm });
      return set("ori", `${R[rt]}, ${R[rs]}, ${hex(uimm)}`, { def: rt, uses: [rs], ori: uimm });
    case 14: return set("xori", `${R[rt]}, ${R[rs]}, ${hex(uimm)}`, { def: rt, uses: [rs] });
    case 15: return set("lui", `${R[rt]}, ${hex(uimm)}`, { def: rt, lui: uimm });
    case 16: {
      if (rs === 0) return set("mfc0", `${R[rt]}, $${rd}`, { def: rt });
      if (rs === 4) return set("mtc0", `${R[rt]}, $${rd}`);
      break;
    }
    case 17: { // COP1
      const fs = rd, ft = rt, fd = sa;
      if (rs === 0) return set("mfc1", `${R[rt]}, ${FPR(fs)}`, { def: rt });
      if (rs === 2) return set("cfc1", `${R[rt]}, $${fs}`, { def: rt });
      if (rs === 4) return set("mtc1", `${R[rt]}, ${FPR(fs)}`, { uses: [rt], mtc1: rt });
      if (rs === 6) return set("ctc1", `${R[rt]}, $${fs}`, { uses: [rt] });
      if (rs === 8) {
        const mn = ["bc1f", "bc1t", "bc1fl", "bc1tl"][rt & 3];
        return br(mn, "", { likely: (rt & 2) !== 0 });
      }
      if (rs === 16) {
        if (fn >= 48) return set("c." + FCOND[fn & 15] + ".s", `${FPR(fs)}, ${FPR(ft)}`);
        const mn = FPU_S[fn];
        if (!mn) break;
        if (fn <= 3) return set(mn, `${FPR(fd)}, ${FPR(fs)}, ${FPR(ft)}`);
        return set(mn, `${FPR(fd)}, ${FPR(fs)}`);
      }
      if (rs === 20 && fn === 32) return set("cvt.s.w", `${FPR(fd)}, ${FPR(fs)}`);
      break;
    }
    case 18: { // COP2 (VFPU transfer / branch)
      if (rs === 3) {
        const v = w & 0xff;
        return v < 128 ? set("mfv", `${R[rt]}, ${vreg(v, 0)}`, { def: rt }) : set("mfvc", `${R[rt]}, $${hex(v)}`, { def: rt });
      }
      if (rs === 7) {
        const v = w & 0xff;
        return v < 128 ? set("mtv", `${R[rt]}, ${vreg(v, 0)}`, { uses: [rt] }) : set("mtvc", `${R[rt]}, $${hex(v)}`, { uses: [rt] });
      }
      if (rs === 8) {
        const mn = ["bvf", "bvt", "bvfl", "bvtl"][rt & 3];
        return br(mn, String((rt >>> 2) & 7), { likely: (rt & 2) !== 0 });
      }
      break;
    }
    case 24: { // VFPU0
      const mn = { 0: "vadd", 1: "vsub", 2: "vsbn", 7: "vdiv" }[(w >>> 23) & 7];
      if (!mn) break;
      const sz = vsize(w);
      return set(`${mn}.${VSZ[sz]}`, `${vreg(w & 0x7f, sz)}, ${vreg((w >>> 8) & 0x7f, sz)}, ${vreg((w >>> 16) & 0x7f, sz)}`, { vfpu: true });
    }
    case 25: { // VFPU1
      const sub = (w >>> 23) & 7;
      const mn = { 0: "vmul", 1: "vdot", 2: "vscl", 4: "vhdp", 5: "vcrs", 6: "vdet" }[sub];
      if (!mn) break;
      const sz = vsize(w);
      const dsz = sub === 1 || sub === 4 || sub === 6 ? 0 : sz;
      const tsz = sub === 2 ? 0 : sz;
      return set(`${mn}.${VSZ[sz]}`, `${vreg(w & 0x7f, dsz)}, ${vreg((w >>> 8) & 0x7f, sz)}, ${vreg((w >>> 16) & 0x7f, tsz)}`, { vfpu: true });
    }
    case 27: { // VFPU3
      const sub = (w >>> 23) & 7;
      const sz = vsize(w);
      if (sub === 0) return set(`vcmp.${VSZ[sz]}`, `${VCMP[w & 15]}, ${vreg((w >>> 8) & 0x7f, sz)}, ${vreg((w >>> 16) & 0x7f, sz)}`, { vfpu: true });
      const mn = { 2: "vmin", 3: "vmax", 5: "vscmp", 6: "vsge", 7: "vslt" }[sub];
      if (!mn) break;
      return set(`${mn}.${VSZ[sz]}`, `${vreg(w & 0x7f, sz)}, ${vreg((w >>> 8) & 0x7f, sz)}, ${vreg((w >>> 16) & 0x7f, sz)}`, { vfpu: true });
    }
    case 28: break; // SPECIAL2 (unused by games)
    case 31: { // SPECIAL3
      if (fn === 0) return set("ext", `${R[rt]}, ${R[rs]}, ${sa}, ${rd + 1}`, { def: rt, uses: [rs] });
      if (fn === 4) return set("ins", `${R[rt]}, ${R[rs]}, ${sa}, ${rd - sa + 1}`, { def: rt, uses: [rs, rt] });
      if (fn === 32) {
        const mn = { 2: "wsbh", 3: "wsbw", 16: "seb", 20: "bitrev", 24: "seh" }[sa];
        if (mn) return set(mn, `${R[rd]}, ${R[rt]}`, { def: rd, uses: [rt] });
      }
      break;
    }
    case 49: case 57: // lwc1 / swc1
      return set(op === 49 ? "lwc1" : "swc1", `${FPR(rt)}, ${shex(imm)}(${R[rs]})`,
        { mem: { base: rs, off: imm, size: 4, store: op === 57, fp: true }, uses: [rs] });
    case 50: case 58: { // lv.s / sv.s
      const v = ((w >>> 16) & 31) | ((w & 3) << 5);
      const off = imm & ~3;
      return set(op === 50 ? "lv.s" : "sv.s", `${vreg(v, 0)}, ${shex(off)}(${R[rs]})`,
        { mem: { base: rs, off, size: 4, store: op === 58, fp: true }, uses: [rs], vfpu: true });
    }
    case 53: case 61: { // lvl.q/lvr.q, svl.q/svr.q
      const v = ((w >>> 16) & 31) | ((w & 1) << 5);
      const off = imm & ~3;
      const mn = op === 53 ? ((w & 2) ? "lvr.q" : "lvl.q") : ((w & 2) ? "svr.q" : "svl.q");
      return set(mn, `${vreg(v, 3)}, ${shex(off)}(${R[rs]})`, { mem: { base: rs, off, size: 16, store: op === 61, fp: true }, uses: [rs], vfpu: true });
    }
    case 54: case 62: { // lv.q / sv.q
      const v = ((w >>> 16) & 31) | ((w & 1) << 5);
      const off = imm & ~3;
      const wb = op === 62 && (w & 2) ? ", wb" : "";
      return set(op === 54 ? "lv.q" : "sv.q", `${vreg(v, 3)}, ${shex(off)}(${R[rs]})${wb}`,
        { mem: { base: rs, off, size: 16, store: op === 62, fp: true }, uses: [rs], vfpu: true });
    }
    case 52: { // VFPU4 jump table
      const sz = vsize(w);
      const vd = w & 0x7f, vs = (w >>> 8) & 0x7f;
      const j = (w >>> 21) & 31;
      const sub = (w >>> 16) & 31;
      const un = (tbl) => {
        const mn = tbl[sub];
        if (!mn) return null;
        if (mn === "vidt" || mn === "vzero" || mn === "vone") return set(`${mn}.${VSZ[sz]}`, vreg(vd, sz), { vfpu: true });
        return set(`${mn}.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}`, { vfpu: true });
      };
      if (j === 0) { const r = un(VFPU4_UN); if (r) return r; break; }
      if (j === 1) {
        if (sub <= 3) {
          const mn = VFPU7_UN[sub];
          return sub === 0 ? set(`${mn}.${VSZ[sz]}`, vreg(vs, 0), { vfpu: true }) : set(`${mn}.${VSZ[sz]}`, vreg(vd, sz), { vfpu: true });
        }
        const r = un(VFPU7_UN); if (r) return r; break;
      }
      if (j === 2) {
        if (sub === 16) return set("vmfvc", `${vreg(vd, 0)}, $${hex(vs + 128)}`, { vfpu: true });
        if (sub === 17) return set("vmtvc", `$${hex(vd + 128)}, ${vreg(vs, 0)}`, { vfpu: true });
        const r = un(VFPU9_UN); if (r) return r; break;
      }
      if (j === 3) return set(`vcst.${VSZ[sz]}`, `${vreg(vd, sz)}, ${VCST[sub] || sub}`, { vfpu: true });
      if (j >= 16 && j <= 19) {
        const mn = ["vf2in", "vf2iz", "vf2iu", "vf2id"][j - 16];
        return set(`${mn}.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}, ${sub}`, { vfpu: true });
      }
      if (j === 20) return set(`vi2f.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}, 1/2^${sub}`, { vfpu: true });
      if (j === 21) {
        const tf = (w >>> 19) & 3, imm3 = (w >>> 16) & 7;
        if (tf > 1) break;
        return set(`${tf ? "vcmovf" : "vcmovt"}.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}, ${imm3}`, { vfpu: true });
      }
      if (j >= 24) return set(`vwbn.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}, ${(w >>> 16) & 0xff}`, { vfpu: true });
      break;
    }
    case 55: { // VFPU5: prefixes, viim, vfim
      const sub = (w >>> 23) & 7;
      if (sub < 6) return set(["vpfxs", "vpfxs", "vpfxt", "vpfxt", "vpfxd", "vpfxd"][sub], hex(w & 0xfffff), { vfpu: true });
      const vt = (w >>> 16) & 0x7f;
      if (sub === 6) return set("viim.s", `${vreg(vt, 0)}, ${imm}`, { vfpu: true });
      // vfim: half-float immediate
      const h = uimm, s = h >>> 15, e = (h >>> 10) & 31, m = h & 1023;
      let f = e === 0 ? m / 1024 * 2 ** -14 : e === 31 ? (m ? NaN : Infinity) : (1 + m / 1024) * 2 ** (e - 15);
      if (s) f = -f;
      return set("vfim.s", `${vreg(vt, 0)}, ${f}`, { vfpu: true });
    }
    case 60: { // VFPU6
      const sub = (w >>> 23) & 7;
      const sz = vsize(w);
      const vd = w & 0x7f, vs = (w >>> 8) & 0x7f, vt = (w >>> 16) & 0x7f;
      if (sub === 0) return set(`vmmul.${VSZ[sz]}`, `${mreg(vd, sz)}, ${mreg(vs, sz)}, ${mreg(vt, sz)}`, { vfpu: true });
      if (sub >= 1 && sub <= 3) {
        const n = sub + 1;
        const mn = sz + 1 === n ? `vtfm${n}` : `vhtfm${n}`;
        return set(`${mn}.${VSZ[sz]}`, `${vreg(vd, sz)}, ${mreg(vs, n - 1)}, ${vreg(vt, sz)}`, { vfpu: true });
      }
      if (sub === 4) return set(`vmscl.${VSZ[sz]}`, `${mreg(vd, sz)}, ${mreg(vs, sz)}, ${vreg(vt, 0)}`, { vfpu: true });
      if (sub === 5) return set(sz === 3 ? "vqmul.q" : `vcrsp.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, sz)}, ${vreg(vt, sz)}`, { vfpu: true });
      if (sub === 7) {
        const k = (w >>> 21) & 3;
        if (k === 0) {
          const mn = { 0: "vmmov", 3: "vmidt", 6: "vmzero", 7: "vmone" }[(w >>> 16) & 15];
          if (!mn) break;
          return set(`${mn}.${VSZ[sz]}`, mn === "vmmov" ? `${mreg(vd, sz)}, ${mreg(vs, sz)}` : mreg(vd, sz), { vfpu: true });
        }
        if (k === 1) {
          const imm5 = (w >>> 16) & 31;
          return set(`vrot.${VSZ[sz]}`, `${vreg(vd, sz)}, ${vreg(vs, 0)}, [${rotSpec(imm5, sz)}]`, { vfpu: true });
        }
      }
      break;
    }
    case 63: {
      if (w === 0xffff0000) return set("vnop", "", { vfpu: true });
      if (w === 0xffff0320) return set("vsync", "", { vfpu: true });
      if (w === 0xffff040d) return set("vflush", "", { vfpu: true });
      break;
    }
    case 47: return set("cache", `${hex(rt)}, ${shex(imm)}(${R[rs]})`, { uses: [rs] });
    default: {
      const ls = LOADSTORE[op];
      if (ls) {
        const [mn, size, store] = ls;
        return set(mn, `${R[rt]}, ${shex(imm)}(${R[rs]})`,
          { mem: { base: rs, off: imm, size, store: !!store }, uses: store ? [rs, rt] : [rs], def: store ? undefined : rt });
      }
    }
  }
  return set(".word", hex(w), { invalid: true });
}

function rotSpec(imm, sz) {
  const n = sz + 1;
  const sinIdx = (imm >>> 2) & 3, cosIdx = imm & 3, negSin = (imm & 16) !== 0;
  const out = [];
  for (let i = 0; i < n; i++) out.push(sinIdx === cosIdx ? (negSin ? "-s" : "s") : "0");
  if (sinIdx !== cosIdx) out[sinIdx] = negSin ? "-s" : "s";
  if (cosIdx < n) out[cosIdx] = "c";
  return out.join(",");
}

module.exports = { decode, GPR, hex, h8, shex };
