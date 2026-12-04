// Per-frame movement steps from [pos] lines: prints the distribution of
// nonzero horizontal steps and yaw steps.  Usage: node steps.js <err.txt>
const fs = require("fs");
const lines = fs.readFileSync(process.argv[2], "utf8").split(/\r?\n/).filter((l) => l.startsWith("[pos]"));
const rows = lines.map((l) => l.split(" ").slice(1).map(Number));
const steps = [], yaws = [];
for (let i = 1; i < rows.length; i++) {
  const [f0, x0, , z0, y0] = rows[i - 1];
  const [f1, x1, , z1, y1] = rows[i];
  if (((f1 - f0) & 0xffff) !== 1) continue;
  const d = Math.hypot(x1 - x0, z1 - z0);
  if (d > 0.01 && d < 50) steps.push(d);
  let dy = y1 - y0;
  while (dy > Math.PI) dy -= 2 * Math.PI;
  while (dy < -Math.PI) dy += 2 * Math.PI;
  if (Math.abs(dy) > 1e-4) yaws.push(Math.abs(dy));
}
const q = (a, p) => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(p * (s.length - 1))].toFixed(4) : "-"; };
console.log(`frames ${rows.length}; move steps ${steps.length}: median ${q(steps, 0.5)} p90 ${q(steps, 0.9)} max ${q(steps, 1)}`);
console.log(`yaw steps ${yaws.length}: median ${q(yaws, 0.5)} p90 ${q(yaws, 0.9)}`);
