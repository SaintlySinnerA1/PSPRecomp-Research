// The lighting look on pictures that exist already, without a build: a sheet of original | strength 1 | strength 2.
//   node tools/test/look_sheet.js <out.jpg or .png> <row>=<picture> [<row>=<picture> ...] [--width N] [--strengths 0,1,2]
//   node tools/test/look_sheet.js --check <picture>     strength 0 must give the picture back, byte for byte
// It is the formula of the pass in the renderer, in the same order. Two things differ from the game: it also
// tints the HUD, which is in the picture already, and its glow is as wide as the game's only in pictures
// 816 lines high (InternalScale 3). Needs ffmpeg on the path.
'use strict';
const { spawnSync } = require('child_process');
const NAMES = ['light', 'shadow', 'contrast', 'pivot', 'colour', 'glow', 'from', 'warm', 'corners'];
// Percent; the pivot, the brightness the glow starts from and how much red counts as bright as numbers. The same as in mhfu_lighting_rules.cpp.
const LOOKS = {
  pokke: [5, -7, 8, 0.65, 8, 4, 0.85, 0, 10], house: [6, 2, 6, 0.35, 3, 40, 0.75, 0, 10], hall: [8, 3, 8, 0.35, 5, 60, 0.75, 0, 12],
  snowy: [2, -7, 8, 0.60, 6, 4, 0.85, 0, 10], peak: [-1, -4, 5, 0.70, 0, 3, 0.85, 0, 8], snowcave: [-4, -6, 6, 0.30, 0, 25, 0.8, 0, 10],
  desert: [8, 2, 10, 0.40, 5, 15, 0.85, 0, 8], jungle: [4, -2, 8, 0.40, 8, 15, 0.85, 0, 8], swamp: [0, -3, 8, 0.45, -4, 15, 0.85, 0, 8],
  volcano: [8, 3, 8, 0.30, 5, 60, 0.65, 0.6, 8], forest: [5, -2, 8, 0.40, 7, 15, 0.85, 0, 8], night: [-3, -4, 3, 0.15, 0, 30, 0.8, 0, 4],
  cave: [-2, -4, 5, 0.30, 0, 25, 0.8, 0, 10], other: [0, -2, 6, 0.40, 2, 10, 0.85, 0, 6], sunset: [16, -9, 8, 0.65, 12, 8, 0.85, 0, 11],
};
function ff(args, input) {
  const r = spawnSync('ffmpeg', ['-v', 'error', ...args], { input, maxBuffer: 1 << 30 });
  if (r.status !== 0) throw new Error('ffmpeg: ' + (r.error || r.stderr));
  return r.stdout;
}
function read(file) {
  const p = spawnSync('ffprobe', ['-v', 'error', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', file]);
  const [w, h] = String(p.stdout).trim().split(',').map(Number);
  if (!w || !h) throw new Error('not a picture: ' + file);
  return { w, h, d: ff(['-i', file, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']) };
}
const lum = (r, g, b) => 0.2126 * r + 0.7152 * g + 0.0722 * b;
const step = (a, b, x) => { const t = Math.min(1, Math.max(0, (x - a) / (b - a))); return t * t * (3 - 2 * t); };
const clamp = x => Math.min(1, Math.max(0, x));
// A quarter of the size, what is over `from`, blurred across and down.
function glowOf({ w, h, d }, from, warm) {
  const W = w >> 2, H = h >> 2; let g = new Float32Array(W * H * 3);
  for (let y = 0; y < H; ++y) for (let x = 0; x < W; ++x) {
    const s = [0, 0, 0];
    for (let j = 0; j < 4; ++j) for (let i = 0; i < 4; ++i) for (let c = 0; c < 3; ++c) s[c] += d[((y * 4 + j) * w + x * 4 + i) * 3 + c] / 4080;
    const k = clamp((Math.max(...s) + warm * Math.max(0, s[0] - s[2]) - from) / (1 - from));
    for (let c = 0; c < 3; ++c) g[(y * W + x) * 3 + c] = s[c] * k;
  }
  const R = 14, f = []; let sum = 0;
  for (let i = -R; i <= R; ++i) { const v = Math.exp(-i * i / 85); f.push(v); sum += v; }
  for (const across of [true, false]) {
    const o = new Float32Array(g.length);
    for (let y = 0; y < H; ++y) for (let x = 0; x < W; ++x) for (let i = -R; i <= R; ++i) {
      const X = across ? Math.min(W - 1, Math.max(0, x + i)) : x, Y = across ? y : Math.min(H - 1, Math.max(0, y + i));
      for (let c = 0; c < 3; ++c) o[(y * W + x) * 3 + c] += g[(Y * W + X) * 3 + c] * f[i + R] / sum;
    }
    g = o;
  }
  return { W, H, g };
}
const DITHER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];
function light(pic, row, s) {
  if (s === 0) return Buffer.from(pic.d);   // "neutral": untouched, no dither
  const v = Object.fromEntries(NAMES.map((n, i) => [n, ['pivot', 'from', 'warm'].includes(n) ? row[i] : row[i] * s / 100]));
  v.glow = Math.min(1, v.glow);
  const { w, h, d } = pic, out = Buffer.alloc(d.length), gl = glowOf(pic, v.from, v.warm);
  for (let y = 0; y < h; ++y) for (let x = 0; x < w; ++x) {
    const at = (y * w + x) * 3;
    let c = [d[at] / 255, d[at + 1] / 255, d[at + 2] / 255];
    const l = lum(...c), t = (v.shadow + (v.light - v.shadow) * step(0.15, 0.85, l)) * (1 - 0.8 * step(0.80, 1, l));   // white stays white: snow
    c = [c[0] * (1 + t), c[1], c[2] * (1 - t)];
    const k = l / Math.max(1e-5, lum(...c)); c = c.map(q => clamp(q * k));
    c = c.map(q => clamp(q + 4 * v.contrast * q * (1 - q) * (q - v.pivot)));
    const m = lum(...c); c = c.map(q => clamp(m + (q - m) * (1 + v.colour)));
    const gx = Math.min(gl.W - 1.001, Math.max(0, (x - 1.5) / 4)), gy = Math.min(gl.H - 1.001, Math.max(0, (y - 1.5) / 4));
    const X = gx | 0, Y = gy | 0, a = gx - X, b = gy - Y;
    const nx = x / w * 2 - 1, ny = y / h * 2 - 1, edge = 1 - v.corners * step(0.55, 1, Math.sqrt((nx * nx + ny * ny) / 2));
    const n = ((DITHER[(y & 3) * 4 + (x & 3)] + 0.5) / 16 - 0.5) * 0.5;
    for (let i = 0; i < 3; ++i) {
      const q = (Yy, Xx) => gl.g[(Yy * gl.W + Xx) * 3 + i];
      const g = (q(Y, X) * (1 - a) + q(Y, X + 1) * a) * (1 - b) + (q(Y + 1, X) * (1 - a) + q(Y + 1, X + 1) * a) * b;
      const z = (c[i] + v.glow * g * (1 - c[i])) * edge;
      out[at + i] = Math.min(255, Math.max(0, Math.round(z * 255 + n)));
    }
  }
  return out;
}
const args = process.argv.slice(2);
if (args[0] === '--check') {
  const p = read(args[1]), same = light(p, LOOKS.pokke, 0).equals(p.d), other = light(p, LOOKS.pokke, 1).equals(p.d);
  console.log(`strength 0: ${same ? 'the same' : 'DIFFERENT'}; strength 1: ${other ? 'THE SAME' : 'different'}`);
  process.exit(same && !other ? 0 : 1);
}
const opt = n => { const i = args.indexOf(n); return i < 0 ? null : args.splice(i, 2)[1]; };
const width = Number(opt('--width') || 720), strengths = (opt('--strengths') || '0,1,2').split(',').map(Number);
const out = args.shift(), rows = args.map(a => { const i = a.indexOf('='); return [a.slice(0, i), a.slice(i + 1)]; });
if (!out || !rows.length || rows.some(([r]) => !LOOKS[r])) { console.error('usage: see the top of the file; rows: ' + Object.keys(LOOKS).join(' ')); process.exit(2); }
const strips = [];
let W = 0, H = 0;
for (const [r, file] of rows) {
  const pic = read(file), hh = Math.round(width * pic.h / pic.w / 2) * 2, cells = [];
  for (const s of strengths) {
    const lit = light(pic, LOOKS[r], s);
    let sum = 0, over = 0; for (let i = 0; i < lit.length; ++i) { sum += Math.abs(lit[i] - pic.d[i]); over += lit[i] >= 250; }
    console.log(`${r} x${s}: mean difference ${(sum / lit.length).toFixed(1)} of 255, ${(100 * over / lit.length).toFixed(1)}% at white`);
    cells.push(ff(['-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', `${pic.w}x${pic.h}`, '-i', '-', '-vf', `scale=${width}:${hh}`, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], lit));
  }
  const strip = Buffer.alloc(width * strengths.length * hh * 3);
  for (let y = 0; y < hh; ++y) cells.forEach((c, i) => c.copy(strip, (y * strengths.length + i) * width * 3, y * width * 3, (y + 1) * width * 3));
  strips.push(strip); W = width * strengths.length; H += hh;
}
ff(['-y', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', `${W}x${H}`, '-i', '-', '-q:v', '2', out], Buffer.concat(strips));
