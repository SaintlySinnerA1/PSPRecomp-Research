// shrink_png.js <in.png> <out.png> [factor=3]
// Box-downscale an 8-bit RGB/RGBA PNG (as written by ppm2png.js) by an
// integer factor. Used for docs/evidence screenshots: 1440x816 -> 480x272,
// the PSP's own resolution.
"use strict";
const fs = require("fs"), zlib = require("zlib");
const [, , input, output, f = "3"] = process.argv;
const k = parseInt(f, 10);
const b = fs.readFileSync(input);
let w = 0, h = 0, type = 0, idat = [];
for (let p = 8; p < b.length;) {
    const len = b.readUInt32BE(p), t = b.toString("latin1", p + 4, p + 8), d = b.subarray(p + 8, p + 8 + len);
    if (t === "IHDR") { w = d.readUInt32BE(0); h = d.readUInt32BE(4); type = d[9]; if (d[8] !== 8 || d[12] !== 0) throw new Error("8-bit non-interlaced only"); }
    if (t === "IDAT") idat.push(d);
    p += 12 + len;
}
const bpp = type === 6 ? 4 : type === 2 ? 3 : 0;
if (!bpp) throw new Error("RGB or RGBA only");
const raw = zlib.inflateSync(Buffer.concat(idat)), stride = w * bpp, px = Buffer.alloc(stride * h);
for (let y = 0; y < h; y++) {           // undo PNG row filters
    const ft = raw[y * (stride + 1)], src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    for (let x = 0; x < stride; x++) {
        const a = x >= bpp ? px[y * stride + x - bpp] : 0, up = y ? px[(y - 1) * stride + x] : 0;
        const c = x >= bpp && y ? px[(y - 1) * stride + x - bpp] : 0;
        let v = src[x];
        if (ft === 1) v += a; else if (ft === 2) v += up; else if (ft === 3) v += (a + up) >> 1;
        else if (ft === 4) { const pa = Math.abs(up - c), pb = Math.abs(a - c), pc = Math.abs(a + up - 2 * c); v += pa <= pb && pa <= pc ? a : pb <= pc ? up : c; }
        px[y * stride + x] = v & 255;
    }
}
const W = Math.floor(w / k), H = Math.floor(h / k), out = Buffer.alloc((W * 3 + 1) * H);
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) for (let ch = 0; ch < 3; ch++) {
    let s = 0;
    for (let dy = 0; dy < k; dy++) for (let dx = 0; dx < k; dx++) s += px[(y * k + dy) * stride + (x * k + dx) * bpp + ch];
    out[y * (W * 3 + 1) + 1 + x * 3 + ch] = Math.round(s / (k * k));
}
const crcT = new Int32Array(256).map((_, n) => { let c = n; for (let i = 0; i < 8; i++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = (d) => { let c = -1; for (const x of d) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; };
const chunk = (t, d) => { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]); const c = Buffer.alloc(4); c.writeUInt32BE(crc(td)); return Buffer.concat([l, td, c]); };
const ih = Buffer.alloc(13); ih.writeUInt32BE(W, 0); ih.writeUInt32BE(H, 4); ih[8] = 8; ih[9] = 2;
fs.writeFileSync(output, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", ih),
    chunk("IDAT", zlib.deflateSync(out, { level: 9 })), chunk("IEND", Buffer.alloc(0))]));
console.log(`${output}: ${W}x${H}, ${fs.statSync(output).size} bytes`);
