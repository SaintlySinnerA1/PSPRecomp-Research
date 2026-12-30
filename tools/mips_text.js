#!/usr/bin/env node
// A game's own code as text, for questions about it: what is here, who calls it, who uses
// this field. Whole-number instructions only; the rest (floats, vectors) is shown as .word.
//
//   node tools/mips_text.js list  <code.bin> <from> <to>
//   node tools/mips_text.js calls <code.bin> <address>          every jal there
//   node tools/mips_text.js uses  <code.bin> <offset> [...]     loads and stores at that offset, not from the stack
//
// code.bin: an overlay with an "MWo3" header (profiles/mhfu/tools/extract_overlays.js), whose
// load address is read from it, or any image with --base=<address>. Your own game's files:
// they and what this prints of them stay on your computer.
'use strict';
const fs = require('fs');
const baseArg = process.argv.find((a) => a.startsWith('--base='));
const [what, file, ...rest] = process.argv.slice(2).filter((a) => !a.startsWith('--'));
if (!rest.length || !['list', 'calls', 'uses'].includes(what)) { console.error('usage: mips_text.js list <code.bin> <from> <to> | calls <code.bin> <address> | uses <code.bin> <offset> ...'); process.exit(2); }
const code = fs.readFileSync(file);
if (!baseArg && code.toString('latin1', 0, 4) !== 'MWo3') { console.error('no MWo3 header: give --base=<address>'); process.exit(2); }
const base = baseArg ? Number(baseArg.slice(7)) : code.readUInt32LE(8);
const R = 'zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra'.split(' ');
const hex = (v) => '0x' + (v >>> 0).toString(16).padStart(8, '0');
const imm = (v) => (v < 0 ? '-0x' + (-v).toString(16) : '0x' + v.toString(16));
const memory = { 32: 'lb', 33: 'lh', 34: 'lwl', 35: 'lw', 36: 'lbu', 37: 'lhu', 38: 'lwr', 40: 'sb', 41: 'sh', 42: 'swl', 43: 'sw', 46: 'swr', 49: 'lwc1', 57: 'swc1' };
const three = { 10: 'movz', 11: 'movn', 32: 'add', 33: 'addu', 34: 'sub', 35: 'subu', 36: 'and', 37: 'or', 38: 'xor', 39: 'nor', 42: 'slt', 43: 'sltu', 44: 'max', 45: 'min' };
const shifts = { 0: 'sll', 2: 'srl', 3: 'sra' }, shiftsBy = { 4: 'sllv', 6: 'srlv', 7: 'srav' };
const multiply = { 24: 'mult', 25: 'multu', 26: 'div', 27: 'divu', 28: 'madd', 29: 'maddu' };
const signed = { 8: 'addi', 9: 'addiu', 10: 'slti', 11: 'sltiu' }, unsigned = { 12: 'andi', 13: 'ori', 14: 'xori' };
const branch2 = { 4: 'beq', 5: 'bne', 20: 'beql', 21: 'bnel' }, branch1 = { 6: 'blez', 7: 'bgtz', 22: 'blezl', 23: 'bgtzl' };
const regimm = { 0: 'bltz', 1: 'bgez', 2: 'bltzl', 3: 'bgezl', 16: 'bltzal', 17: 'bgezal' };

function text(w, pc) {
    const op = w >>> 26, rs = R[(w >>> 21) & 31], rt = R[(w >>> 16) & 31], rd = R[(w >>> 11) & 31], sa = (w >>> 6) & 31, fn = w & 63;
    const low = w & 0xffff, near = (low << 16) >> 16, to = hex(pc + 4 + near * 4);
    if (w === 0) return 'nop';
    if (op === 0) {
        if (shifts[fn]) return `${fn === 2 && ((w >>> 21) & 31) === 1 ? 'rotr' : shifts[fn]} ${rd}, ${rt}, ${sa}`;
        if (shiftsBy[fn]) return `${fn === 6 && sa === 1 ? 'rotrv' : shiftsBy[fn]} ${rd}, ${rt}, ${rs}`;
        if (three[fn]) return `${three[fn]} ${rd}, ${rs}, ${rt}`;
        if (multiply[fn]) return `${multiply[fn]} ${rs}, ${rt}`;
        if (fn === 8) return `jr ${rs}`;
        if (fn === 9) return `jalr ${rd}, ${rs}`;
        if (fn === 16 || fn === 18) return `${fn === 16 ? 'mfhi' : 'mflo'} ${rd}`;
    }
    if (op === 1 && regimm[(w >>> 16) & 31]) return `${regimm[(w >>> 16) & 31]} ${rs}, ${to}`;
    if (op === 2 || op === 3) return `${op === 2 ? 'j' : 'jal'} ${hex(((pc + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2))}`;
    if (branch2[op]) return `${branch2[op]} ${rs}, ${rt}, ${to}`;
    if (branch1[op]) return `${branch1[op]} ${rs}, ${to}`;
    if (signed[op]) return `${signed[op]} ${rt}, ${rs}, ${imm(near)}`;
    if (unsigned[op]) return `${unsigned[op]} ${rt}, ${rs}, ${imm(low)}`;
    if (op === 15) return `lui ${rt}, ${imm(low)}`;
    if (memory[op]) return `${memory[op]} ${op >= 49 ? 'f' + ((w >>> 16) & 31) : rt}, ${imm(near)}(${rs})`;
    if (op === 31 && fn === 0) return `ext ${rt}, ${rs}, ${sa}, ${((w >>> 11) & 31) + 1}`;
    if (op === 31 && fn === 4) return `ins ${rt}, ${rs}, ${sa}, ${((w >>> 11) & 31) - sa + 1}`;
    if (op === 31 && fn === 32 && (sa === 16 || sa === 24)) return `${sa === 16 ? 'seb' : 'seh'} ${rd}, ${rt}`;
    return `.word ${hex(w)}`;
}
const every = (test) => { const hits = []; for (let o = 0; o + 4 <= code.length; o += 4) if (test(code.readUInt32LE(o))) hits.push(`${hex(base + o)}  ${text(code.readUInt32LE(o), base + o)}`); return hits; };
const print = (title, hits) => { console.log(`${title}: ${hits.length}`); hits.forEach((h) => console.log('  ' + h)); };

if (what === 'list') {
    const from = Number(rest[0]), to = Number(rest[1]);
    if (!(from >= base && to > from && to <= base + code.length)) { console.error(`this file is ${hex(base)}..${hex(base + code.length)}`); process.exit(1); }
    for (let pc = from & ~3; pc < to; pc += 4) console.log(`${hex(pc)}  ${text(code.readUInt32LE(pc - base), pc)}`);
} else if (what === 'calls') {
    const jal = ((3 << 26) | ((Number(rest[0]) >>> 2) & 0x3ffffff)) >>> 0;
    print(`calls of ${hex(Number(rest[0]))}`, every((w) => w === jal));
} else {
    for (const r of rest) print(`+${r}`, every((w) => memory[w >>> 26] && (w & 0xffff) === (Number(r) & 0xffff) && ((w >>> 21) & 31) !== 29));
}
