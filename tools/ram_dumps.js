#!/usr/bin/env node
// Finding a variable in RAM dumps (PSPRECOMP_RAM_DUMP_DIR, docs/DIAGNOSTICS.md): dump while
// something in the game changes, then ask which places changed the same way.
//
//   node tools/ram_dumps.js find <dir> <vblank>=<value> <vblank>=<value> ...
//        every halfword and byte that held these values at these vblanks
//   node tools/ram_dumps.js show <dir> <from> <to> [vblank ...]
//        the words from..to at each vblank; words that are 0 throughout are left out
//
// A cursor moved right, right, down in a grid ten wide:  find dumps 7200=0 7300=1 7400=2 7500=12
// Vblanks not dumped exactly take the next dump after them. Dumps start at 0x08000000.
'use strict';
const fs = require('fs'), path = require('path');
const BASE = 0x08000000, USER = 0x08800000;
const usage = () => { console.error('usage: ram_dumps.js find <dir> <vblank>=<value> ... | show <dir> <from> <to> [vblank ...]'); process.exit(2); };
const [, , what, dir, ...rest] = process.argv;
if (!dir || !['find', 'show'].includes(what)) usage();
const dumps = fs.readdirSync(dir).map((name) => ({ name, at: Number((name.match(/(\d+)\.bin$/) || [])[1]) }))
    .filter((d) => d.at >= 0).sort((a, b) => a.at - b.at);
const dumpAt = (v) => {
    const d = dumps.find((x) => x.at >= Number(v));
    if (!d) { console.error(`no dump at or after vblank ${v} in ${dir}`); process.exit(1); }
    return d;
};
const hex = (v) => '0x' + v.toString(16).padStart(8, '0');

if (what === 'find') {
    const want = rest.map((p) => p.split('=').map(Number));
    if (want.length < 2 || want.some((p) => p.length !== 2 || p.some(Number.isNaN))) usage();
    const read = want.map(([v, value]) => ({ bytes: fs.readFileSync(path.join(dir, dumpAt(v).name)), value }));
    const end = Math.min(...read.map((r) => r.bytes.length));
    const search = (size, get) => {
        const found = [];
        for (let o = USER - BASE; o + size <= end; o += size)
            if (read.every((r) => get(r.bytes, o) === r.value)) found.push(hex(BASE + o));
        console.log(`${size === 2 ? 'halfwords' : 'bytes'}: ${found.length}  ${found.slice(0, 60).join(' ')}${found.length > 60 ? ' ...' : ''}`);
    };
    search(2, (b, o) => b.readUInt16LE(o));
    if (read.every((r) => r.value < 256)) search(1, (b, o) => b[o]);
} else {
    const from = Number(rest[0]), to = Number(rest[1]);
    if (!(from >= BASE && to > from)) usage();
    const chosen = rest.length > 2 ? rest.slice(2).map(dumpAt) : dumps;
    const columns = chosen.map((d) => {
        const file = fs.openSync(path.join(dir, d.name), 'r'), bytes = Buffer.alloc((to - from + 3) & ~3);
        fs.readSync(file, bytes, 0, bytes.length, from - BASE); fs.closeSync(file);
        return bytes;
    });
    console.log('address   ', chosen.map((d) => String(d.at).padStart(8)).join(' '));
    for (let o = 0; o + 4 <= to - from; o += 4) {
        const row = columns.map((c) => c.readUInt32LE(o));
        if (row.some(Boolean)) console.log(hex(from + o), row.map((v) => v.toString(16).padStart(8)).join(' '));
    }
}
