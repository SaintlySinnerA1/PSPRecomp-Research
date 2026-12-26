// Puts what test runs learnt of the monsters' moves into the program, so that
// the hunters know them from the first quest: node moves_to_inc.js moves.txt...
// Several files: the slowest form of a move wins, and all its places are joined.
'use strict';
const fs = require('fs'), path = require('path');
const book = new Map();
for (const file of process.argv.slice(2)) {
  const lines = fs.readFileSync(file, 'utf8').split(/\r?\n/);
  if (lines[0].startsWith('whole-file ')) lines.shift();   // the seal (host/platform/safe_file.cpp)
  if (lines[0] !== 'mhfu-moves 1') throw new Error(`${file}: not a book of moves`);
  for (const line of lines.slice(1).filter(Boolean)) {
    const f = line.split(' ');
    if (f.length === 7) f.splice(6, 0, '0', '0');   // before it held how long the move before lasts
    const now = { least: +f[6], most: +f[7], hits: +f[2], over: +f[3], after: +f[4], seen: +f[5], when: f[8].match(/../g).map((w) => parseInt(w, 16)) };
    const key = `${f[0]} ${f[1]}`, was = book.get(key);
    if (!was) { book.set(key, now); continue; }
    const hits = Math.max(was.hits, now.hits);
    for (const m of [was, now]) {   // to the slower pace
      const by = hits / m.hits;
      if (m.hits < 20 || by > 1.7) continue;
      m.when = m.when.map((w) => Math.min(255, Math.round(w * by)));
      m.over = Math.round(m.over * by);
    }
    const main = now.most && (now.seen > was.seen || !was.most) ? now : was, other = main === now ? was : now;
    const same = other.most && other.after === main.after;
    book.set(key, {
      least: same ? Math.min(main.least, other.least) : main.least, most: same ? Math.max(main.most, other.most) : main.most,
      hits, over: Math.max(was.over, now.over), after: main.after, seen: was.seen + now.seen,
      when: was.when.map((w, i) => (w && now.when[i] ? Math.min(w, now.when[i]) : w || now.when[i])),
    });
  }
}
const number = (key) => key.split(' ').map(Number);
const keys = [...book.keys()].sort((a, b) => number(a)[0] - number(b)[0] || number(a)[1] - number(b)[1]);
const out = ['// Written by profiles/mhfu/tools/moves_to_inc.js from what test runs learnt', '// (kind, motion, hits, over, after, seen, how long the one before lasted, where and when); do not edit.', '"mhfu-moves 1\\n"'];
for (const k of keys) {
  const m = book.get(k);
  out.push(`"${k} ${m.hits} ${m.over} ${m.after} ${m.seen} ${m.least} ${m.most} ${m.when.map((w) => w.toString(16).padStart(2, '0')).join('')}\\n"`);
}
fs.writeFileSync(path.join(__dirname, '../mods/living_world/mhfu_moves.inc'), out.join('\n') + '\n');
console.log(`${keys.length} moves of ${new Set(keys.map((k) => k.split(' ')[0])).size} monsters`);
