// A moving before-and-after picture out of two pictures of the same place: the
// first stands, a line slides over it to the second, that stands, and back.
// The two words stand under it, so they cover nothing.
//   node tools/test/before_after.js before.png after.png out.webp ["Before" "After" [width]]
// Needs ffmpeg with libwebp. Both pictures must have the same proportions.
'use strict';
const { execFileSync } = require('child_process');
const fs = require('fs');
const [, , before, after, out, left = 'Before', right = 'After', wide = '720'] = process.argv;
if (!out) { console.error('usage: before_after.js before.png after.png out.webp ["Before" "After" [width]]'); process.exit(2); }
const W = Math.round(+wide / 2) * 2, kRate = 15, kStand = 1.6, kSlide = 1.2;
const size = (file) => execFileSync('ffprobe', ['-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', file]).toString().trim().split(',').map(Number);
const [a, b] = [size(before), size(after)];
if (Math.abs(a[0] / a[1] - b[0] / b[1]) > 0.01) { console.error(`not of the same proportions: ${a} and ${b}`); process.exit(1); }
const H = Math.round(W * a[1] / a[0] / 2) * 2, kStrip = Math.round(W / 36) * 2, round = 2 * (kStand + kSlide);
// Where the line is, 0 to W; it starts and ends softly.
const soft = (from) => `(0.5-0.5*cos(PI*(T-${from})/${kSlide}))`;
const line = `${W}*if(lt(T,${kStand}),0,if(lt(T,${kStand + kSlide}),${soft(kStand)},if(lt(T,${2 * kStand + kSlide}),1,1-${soft(2 * kStand + kSlide)})))`;
const font = ['C:/Windows/Fonts/segoeuib.ttf', 'C:/Windows/Fonts/arialbd.ttf', '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'].find((f) => fs.existsSync(f));
if (!font) { console.error('no font for the words'); process.exit(1); }
const words = (text, x) => `drawtext=fontfile='${font.replace(':', '\\:')}':text='${text.replace(/[\\':%]/g, '')}':fontsize=${Math.round(W / 32)}:fontcolor=white:x=${x}:y=h-${kStrip / 2}-th/2`;
const same = `scale=${W}:${H}:flags=lanczos,setsar=1,fps=${kRate},format=gbrp,pad=${W}:${H + kStrip}:0:0:0x202020`;
const blend = ['c0', 'c1', 'c2'].map((c) => `${c}_expr='if(lt(abs(X-(${line})),1.5)*between(${line},1,${W - 1}),255,if(lt(X,${line}),B,A))'`).join(':');
execFileSync('ffmpeg', ['-y', '-v', 'error', '-loop', '1', '-t', String(round), '-i', before, '-loop', '1', '-t', String(round), '-i', after,
  '-filter_complex', `[0]${same},${words(left, 'w-tw-14')}[a];[1]${same},${words(right, '14')}[b];[a][b]blend=${blend},format=yuv420p`,
  '-c:v', 'libwebp_anim', '-quality', '72', '-compression_level', '6', '-loop', '0', out], { stdio: 'inherit' });
console.log(`${out}: ${W}x${H + kStrip}, ${(fs.statSync(out).size / 1024).toFixed(0)} KB`);
