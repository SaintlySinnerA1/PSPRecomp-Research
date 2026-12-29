// The moving before_after.js: two films of one camera path (two runs of one
// script) joined. The first plays, a line slides over it to the second, and,
// if asked, back.
//   node tools/test/before_after_film.js before.mp4 after.mp4 out.mp4 from:to[:back_from:back_to] [start length]
// Times in seconds; start and length cut both films, and from:to, when the line
// moves, counts from that start. Needs ffmpeg with libx264, ffprobe and a font. Both films must have the same size and frame rate.
'use strict';
const { execFileSync } = require('child_process');
const fs = require('fs');
const [, , before, after, out, when = '', start = '0', length] = process.argv;
const t = when.split(':').map(Number);
if (!out || (t.length !== 2 && t.length !== 4) || t.some((v, i) => !Number.isFinite(v) || (i && v <= t[i - 1]))) {
  console.error('usage: before_after_film.js before.mp4 after.mp4 out.mp4 from:to[:back_from:back_to] [start length]'); process.exit(2);
}
const shape = (file) => execFileSync('ffprobe', ['-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=width,height,r_frame_rate', '-of', 'csv=p=0', file]).toString().trim();
if (shape(before) !== shape(after)) { console.error(`not alike: ${shape(before)} and ${shape(after)}`); process.exit(1); }
const [w, h, rate] = shape(before).split(','), W = +w;
// Where the line is, 0 to W; it starts and ends softly.
const soft = (from, to) => `(0.5-0.5*cos(PI*(T-${from})/${(to - from).toFixed(3)}))`;
const back = t.length === 4 ? `if(lt(T,${t[2]}),1,if(lt(T,${t[3]}),1-${soft(t[2], t[3])},0))` : '1';
const line = `${W}*if(lt(T,${t[0]}),0,if(lt(T,${t[1]}),${soft(t[0], t[1])},${back}))`;
const font = ['C:/Windows/Fonts/segoeuib.ttf', 'C:/Windows/Fonts/arialbd.ttf', '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'].find((f) => fs.existsSync(f));
if (!font) { console.error('no font for the words'); process.exit(1); }
const words = (text, x) => `drawtext=fontfile='${font.replace(':', '\\:')}':text='${text}':x=${x}:y=h-${Math.round(+h * 0.08)}:fontsize=${Math.round(W / 42)}:fontcolor=white@0.92:shadowcolor=black@0.8:shadowx=2:shadowy=2`;
const same = `fps=${rate},setpts=PTS-STARTPTS,format=yuv444p`, margin = Math.round(W / 36);
// 4:4:4, so that X means the same in every plane; the line is white (235, 128, 128).
const plane = (k) => `c${k}_expr='if(lt(abs(X-(${line})),${(W / 600).toFixed(2)})*between(${line},1,${W - 1}),${k ? 128 : 235},if(lt(X,${line}),B,A))'`;
const input = (file) => ['-ss', start, ...(length ? ['-t', length] : []), '-i', file];
execFileSync('ffmpeg', ['-y', '-v', 'error', ...input(before), ...input(after),
  '-filter_complex', `[0]${same},${words('Before', `w-tw-${margin}`)}[a];[1]${same},${words('After', margin)}[b];[a][b]blend=${[0, 1, 2].map(plane).join(':')}:shortest=1,format=yuv420p`,
  '-an', '-c:v', 'libx264', '-crf', '14', '-preset', 'fast', out], { stdio: 'inherit' });
console.log(`${out}: ${W}x${h}, ${(fs.statSync(out).size / 1048576).toFixed(1)} MB`);
