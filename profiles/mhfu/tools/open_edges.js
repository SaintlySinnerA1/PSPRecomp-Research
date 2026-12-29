// Where in Pokke Village one can walk up to a drop with nothing there to hold on to.
//
//   node profiles/mhfu/tools/open_edges.js <hits.txt> <drawn.txt> [map.ppm]
//
// hits.txt:  PSPRECOMP_MHFU_VILLAGE_WALL_DUMP=<file> (the floor and the walls one meets)
// drawn.txt: PSPRECOMP_MHFU_LANE_DUMP=<file>         (all that is drawn, the game's and ours)
// Both from one run of the village. DROP=130 (how deep counts) and ROOM=30 (half a
// hunter's width, so that nobody slips through a gap in the walls) can be set.
//
// It walks over the floor from the plaza and from the lane, a step of 25 at a time.
// Wherever that ends it looks up to 240 further on: is the ground there gone, and is
// anything drawn between knee and shoulder on the way? What is left is printed by place.
'use strict';
const fs = require('fs');
const [, , hitsFile, drawnFile, mapFile] = process.argv;
if (!drawnFile) { console.error('usage: open_edges.js <hits.txt> <drawn.txt> [map.ppm]'); process.exit(2); }
const DROP = Number(process.env.DROP || 130), ROOM = Number(process.env.ROOM || 30);
const STEP = 25, CLIMB = 45, X0 = 5000, Z0 = 5000, W = Math.ceil((20500 - X0) / STEP), N = Math.ceil((16500 - Z0) / STEP);
const BUCKET = 200, NONE = -1e9;

const lines = (file) => fs.readFileSync(file, 'utf8').split('\n').filter(Boolean).map((l) => l.split(' '));
const floor = [], walls = [];
for (const l of lines(hitsFile)) {   // kind, flags, then x z y three times
    const v = l.slice(2).map(Number);
    (l[0] === 'f' ? floor : walls).push([[v[0], v[2], v[1]], [v[3], v[5], v[4]], [v[6], v[8], v[7]]]);
}
const drawn = lines(drawnFile).map((l) => { const v = l.slice(1).map(Number); return [v.slice(0, 3), v.slice(3, 6), v.slice(6, 9)]; });

function buckets(triangles) {
    const all = new Map(), cell = (v, o) => Math.floor((v - o) / BUCKET);
    for (const t of triangles) {
        const xs = t.map((p) => p[0]), zs = t.map((p) => p[2]);
        if (Math.max(...xs) - Math.min(...xs) > 6000 || Math.max(...zs) - Math.min(...zs) > 6000) continue;   // the country and the sky
        for (let a = cell(Math.min(...xs), X0); a <= cell(Math.max(...xs), X0); a++)
            for (let b = cell(Math.min(...zs), Z0); b <= cell(Math.max(...zs), Z0); b++) {
                const key = b * 4096 + a;
                if (!all.has(key)) all.set(key, []);
                all.get(key).push(t);
            }
    }
    return (x, z) => all.get(cell(z, Z0) * 4096 + cell(x, X0)) || [];
}
const floorAt = buckets(floor), wallsAt = buckets(walls), drawnAt = buckets(drawn);

// The highest of them at a place that is no higher than `limit`.
function height(at, x, z, limit) {
    let y = NONE;
    for (const [a, b, c] of at(x, z)) {
        const d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (Math.abs(d) < 1) continue;
        const u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d, v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        if (u < -1e-4 || v < -1e-4 || u + v > 1.0001) continue;
        const h = u * a[1] + v * b[1] + (1 - u - v) * c[1];
        if (h <= limit && h > y) y = h;
    }
    return y;
}
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]], dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
// Whether anything is between two points.
function between(at, p, q) {
    const d = sub(q, p), length = Math.hypot(d[0], d[2]), seen = new Set();
    for (let s = 0; s <= length + BUCKET; s += BUCKET / 2) {
        const f = Math.min(1, s / length);
        for (const t of at(p[0] + d[0] * f, p[2] + d[2] * f)) {
            if (seen.has(t)) continue;
            seen.add(t);
            const e1 = sub(t[1], t[0]), e2 = sub(t[2], t[0]), h = cross(d, e2), a = dot(e1, h);
            if (Math.abs(a) < 1e-3) continue;
            const g = sub(p, t[0]), u = dot(g, h) / a, r = cross(g, e1), v = dot(d, r) / a, w = dot(e2, r) / a;
            if (u >= 0 && u <= 1 && v >= 0 && u + v <= 1 && w >= 0 && w <= 1) return true;
        }
    }
    return false;
}
const tight = (x, y, z) => [[1, 0], [0, 1], [0.7, 0.7], [0.7, -0.7]].some(([a, b]) => between(wallsAt, [x - a * ROOM, y + 50, z - b * ROOM], [x + a * ROOM, y + 50, z + b * ROOM]));

const ground = new Float32Array(W * N).fill(NONE), queue = [], ends = [];
const middle = (i, o) => o + (i + 0.5) * STEP;
for (const [x, z] of [[10330, 9900], [14500, 10400]]) {   // the plaza, the lane
    const i = Math.floor((x - X0) / STEP), j = Math.floor((z - Z0) / STEP), y = height(floorAt, middle(i, X0), middle(j, Z0), 1e8);
    if (y > NONE) { ground[j * W + i] = y; queue.push(j * W + i); }
}
while (queue.length > 0) {
    const k = queue.pop(), i = k % W, j = (k - i) / W, x = middle(i, X0), z = middle(j, Z0), y = ground[k];
    for (const [a, b] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
        if (i + a < 0 || j + b < 0 || i + a >= W || j + b >= N) continue;
        const nx = x + a * STEP, nz = z + b * STEP, ny = height(floorAt, nx, nz, y + CLIMB), next = k + a + b * W;
        if (ny === NONE || Math.abs(ny - y) >= CLIMB || between(wallsAt, [x, y + 50, z], [nx, ny + 50, nz]) || tight(nx, ny, nz)) { ends.push([x, y, z, a, b]); continue; }
        if (ground[next] === NONE) { ground[next] = ny; queue.push(next); }
    }
}

const open = [];
for (const [x, y, z, a, b] of ends) {
    let drop = 0, far = 0;
    for (far = 40; far <= 240; far += 20) {
        const g = height(drawnAt, x + a * far, z + b * far, y + 60);
        drop = g === NONE ? 999 : y - g;
        if (drop > DROP) break;
    }
    if (drop <= DROP) continue;
    const held = [28, 45, 58, 70, 90].some((up) => [-14, 0, 14].some((side) => between(drawnAt, [x - a * 30 + b * side, y + up, z - b * 30 + a * side], [x + a * (far + 50) + b * side, y + up, z + b * (far + 50) + a * side])));
    if (!held) open.push({ x, y, z, drop });
}
const places = [], left = new Set(open);
while (left.size > 0) {
    const place = [], next = [left.values().next().value];
    left.delete(next[0]);
    while (next.length > 0) {
        const o = next.pop();
        place.push(o);
        for (const p of left) if (Math.hypot(p.x - o.x, p.z - o.z) < 80 && Math.abs(p.y - o.y) < 120) { left.delete(p); next.push(p); }
    }
    places.push(place);
}
console.log(`${ends.length} edges of where one can walk, ${open.length} with a drop of more than ${DROP} and no rail`);
const span = (place, key) => `${Math.round(Math.min(...place.map((o) => o[key])))}..${Math.round(Math.max(...place.map((o) => o[key])))}`;
for (const place of places.sort((a, b) => b.length - a.length))
    if (place.length >= 4) console.log(`${String(place.length * STEP).padStart(5)} long  x ${span(place, 'x')}  z ${span(place, 'z')}  y ${span(place, 'y')}  drop ${span(place, 'drop')}`);

if (mapFile) {   // from above: walked grey, its edges green, open ones red
    const pixels = Buffer.alloc(W * N * 3, 20);
    const dot3 = (x, z, r, g, b, wide) => {
        const i = Math.floor((x - X0) / STEP), j = Math.floor((z - Z0) / STEP);
        for (let a = -wide; a <= wide; a++) for (let c = -wide; c <= wide; c++) pixels.set([r, g, b], Math.max(0, Math.min(W * N - 1, (j + c) * W + i + a)) * 3);
    };
    ground.forEach((y, k) => { if (y > NONE) pixels.fill(110, k * 3, k * 3 + 3); });
    for (const [x, , z] of ends) dot3(x, z, 60, 140, 60, 0);
    for (const { x, z } of open) dot3(x, z, 255, 40, 40, 1);
    fs.writeFileSync(mapFile, Buffer.concat([Buffer.from(`P6\n${W} ${N}\n255\n`), pixels]));
}
