// Extracts every file from an ISO9660 image (PSP UMD dump) into a directory.
// Usage: node tools/extract_iso.js <image.iso> <outdir>
const fs = require("fs");
const path = require("path");

const [isoPath, outDir] = process.argv.slice(2);
if (!isoPath || !outDir) {
  console.error("usage: node extract_iso.js <image.iso> <outdir>");
  process.exit(1);
}

const SEC = 2048;
const fd = fs.openSync(isoPath, "r");

function read(lba, n) {
  const b = Buffer.alloc(n);
  const got = fs.readSync(fd, b, 0, n, lba * SEC);
  return b.subarray(0, got);
}

function copyOut(lba, size, dest) {
  const out = fs.openSync(dest, "w");
  const chunk = Buffer.alloc(SEC * 1024);
  let pos = lba * SEC, left = size;
  while (left > 0) {
    const got = fs.readSync(fd, chunk, 0, Math.min(chunk.length, left), pos);
    if (got === 0) throw new Error(`short read in ${dest}`);
    fs.writeSync(out, chunk, 0, got);
    pos += got;
    left -= got;
  }
  fs.closeSync(out);
}

function walk(lba, size, rel) {
  const data = read(lba, size);
  let i = 0;
  while (i < data.length) {
    const len = data[i];
    if (len === 0) { i = (Math.floor(i / SEC) + 1) * SEC; continue; }
    const extent = data.readUInt32LE(i + 2);
    const fsize = data.readUInt32LE(i + 10);
    const flags = data[i + 25];
    const nameLen = data[i + 32];
    const raw = data.subarray(i + 33, i + 33 + nameLen);
    i += len;
    if (nameLen === 1 && (raw[0] === 0 || raw[0] === 1)) continue;
    const name = raw.toString("latin1").split(";")[0];
    // Never let a crafted name escape the output directory.
    if (!name || name.includes("/") || name.includes("\\") || name === "." || name === "..") {
      throw new Error(`refusing suspicious entry name: ${JSON.stringify(name)}`);
    }
    const childRel = path.join(rel, name);
    const dest = path.join(outDir, childRel);
    if (flags & 2) {
      fs.mkdirSync(dest, { recursive: true });
      walk(extent, fsize, childRel);
    } else {
      copyOut(extent, fsize, dest);
      console.log(`${String(fsize).padStart(11)}  ${childRel}`);
    }
  }
}

fs.mkdirSync(outDir, { recursive: true });
const pvd = read(16, SEC);
if (pvd.toString("latin1", 1, 6) !== "CD001") throw new Error("not an ISO9660 image");
walk(pvd.readUInt32LE(158), pvd.readUInt32LE(166), "");
