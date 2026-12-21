// Host samples by source line, with inlining: where the PC host's own time goes.
//
//   node tools/host_lines.js <profile.host.txt> <game exe> [function filter] [--callers]
//
// With --callers (and a filter): who called the matching samples, from
// <f>.stacks.txt (the first two exe return addresses above each sample).
//
// Samples come from the guest profiler (PSPRECOMP_GUEST_PROFILE=<seconds>
// with PSPRECOMP_GUEST_PROFILE_FILE=<f> writes <f>.host.txt). Build the host
// with -DPSPRECOMP_HOST_LINE_TABLES=ON so the exe has line tables (only the
// host files recompile; the code generated is the same). Needs llvm-symbolizer
// from the toolchain on PATH. Prints three tables: the innermost (inlined)
// function, the call site in the outermost real function, and the line.
// Generated guest code has no line tables and shows as "??".
// The guest profiler slows guest calls, so compare shares, not absolutes.
const fs = require('fs'); const { execFileSync } = require('child_process');
const args = process.argv.slice(2).filter(a => a !== '--callers');
const wantCallers = process.argv.includes('--callers');
const [file, exe, filter] = args;
const rows = fs.readFileSync(file, 'utf8').trim().split('\n').map(l => l.split(' ')).map(([r, c]) => [parseInt(r, 16), +c]);
const total = rows.reduce((s, r) => s + r[1], 0);
const inExe = rows.filter(r => r[0] !== 0xFFFFFFFF);
const input = inExe.map(r => '0x' + (0x140000000 + r[0]).toString(16)).join('\n') + '\n';
const out = execFileSync('llvm-symbolizer', ['--obj=' + exe, '--inlines', '--demangle', '--functions=short'], { input, maxBuffer: 1 << 28 }).toString();
const blocks = out.split(/\r?\n\r?\n/);
const byLine = new Map(), byFunc = new Map(), byOuter = new Map();
inExe.forEach((r, i) => {
  const b = (blocks[i] || '').trim().split(/\r?\n/);
  // pairs: function, file:line:col (innermost first)
  const frames = []; for (let k = 0; k + 1 < b.length; k += 2) frames.push([b[k], b[k + 1].replace(/^.*[\\/]/, '').replace(/:\d+$/, '')]);
  if (!frames.length) return;
  const inner = frames[0], outer = frames[frames.length - 1];
  if (filter && !frames.some(f => f[0].includes(filter))) return;
  const key = inner[1] + '  ' + inner[0] + (frames.length > 1 ? '  <- ' + frames.slice(1, 3).map(f => f[0] + '@' + f[1]).join(' <- ') : '');
  byLine.set(key, (byLine.get(key) || 0) + r[1]);
  byFunc.set(inner[0], (byFunc.get(inner[0]) || 0) + r[1]);
  // the frame just inside the outermost (what the outer function was doing)
  const k2 = frames.length > 1 ? frames[frames.length - 2][0] + ' @ ' + outer[1] : outer[0] + ' @ ' + outer[1];
  byOuter.set(k2, (byOuter.get(k2) || 0) + r[1]);
});
const show = (m, n, title) => { console.log('== ' + title); [...m].sort((a, b) => b[1] - a[1]).slice(0, n).forEach(([k, c]) => console.log((100 * c / total).toFixed(1).padStart(5) + '%  ' + k)); };
console.log(total, 'samples,', (100 * (total - inExe.reduce((s, r) => s + r[1], 0)) / total).toFixed(1) + '% outside the exe');
show(byFunc, 25, 'innermost function');
show(byOuter, 30, 'call site in the outer function');
show(byLine, 40, 'line');

// <f>.outside.txt (same profile): time in system and driver DLLs, by module
// and by the exe code that called into them.
const outsideFile = file.replace(/\.host\.txt$/, '.outside.txt');
if (outsideFile !== file && fs.existsSync(outsideFile)) {
  const lines = fs.readFileSync(outsideFile, 'utf8').trim().split(/\r?\n/).map(l => l.split(' '));
  const mods = lines.filter(l => l[0] === 'module').map(l => [l[1], +l[2]]);
  const callers = lines.filter(l => l[0] === 'caller' && l[1] !== 'ffffffff').map(l => [parseInt(l[1], 16), +l[2]]);
  const unknown = lines.filter(l => l[0] === 'caller' && l[1] === 'ffffffff').reduce((s, l) => s + +l[2], 0);
  show(new Map(mods), 15, 'outside the exe, by module');
  const sym = execFileSync('llvm-symbolizer', ['--obj=' + exe, '--demangle', '--functions=short'],
    { input: callers.map(c => '0x' + (0x140000000 + c[0] - 1).toString(16)).join('\n') + '\n', maxBuffer: 1 << 28 }).toString().split(/\r?\n\r?\n/);
  const byCaller = new Map();
  callers.forEach((c, i) => { const b = (sym[i] || '').trim().split(/\r?\n/); const k = (b[0] || '?') + ' @ ' + (b[1] || '').replace(/^.*[\\/]/, '').replace(/:\d+$/, ''); byCaller.set(k, (byCaller.get(k) || 0) + c[1]); });
  if (unknown) byCaller.set('(no exe caller found)', unknown);
  show(byCaller, 25, 'outside the exe, by the exe code that called');
}

// --callers: the samples that match the filter, by their two callers.
const stacksFile = file.replace(/\.host\.txt$/, '.stacks.txt');
if (wantCallers && filter && fs.existsSync(stacksFile)) {
  const rowsS = fs.readFileSync(stacksFile, 'utf8').trim().split(/\r?\n/).map(l => l.split(' ')).map(([a, b, c, n]) => [parseInt(a, 16), parseInt(b, 16), parseInt(c, 16), +n]);
  const addrs = [...new Set(rowsS.flatMap(r => [r[0], r[1], r[2]]).filter(a => a !== 0xFFFFFFFF))];
  const symOut = execFileSync('llvm-symbolizer', ['--obj=' + exe, '--inlines', '--demangle', '--functions=short'],
    { input: addrs.map(a => '0x' + (0x140000000 + a).toString(16)).join('\n') + '\n', maxBuffer: 1 << 28 }).toString().split(/\r?\n\r?\n/);
  const chain = new Map();
  addrs.forEach((a, i) => { const b = (symOut[i] || '').trim().split(/\r?\n/); const f = []; for (let k = 0; k + 1 < b.length; k += 2) f.push(b[k] + '@' + b[k + 1].replace(/^.*[\\/]/, '').replace(/:\d+$/, '')); chain.set(a, f); });
  const name = a => a === 0xFFFFFFFF ? '?' : (chain.get(a) || ['?']).slice(0, 3).join(' <- ');
  const by = new Map();
  for (const [rip, c1, c2, n] of rowsS) {
    if (rip === 0xFFFFFFFF || !(chain.get(rip) || []).some(f => f.includes(filter))) continue;
    const k = name(c1) + '\n         <- ' + name(c2);
    by.set(k, (by.get(k) || 0) + n);
  }
  show(by, 20, 'callers of samples matching ' + filter);
}
