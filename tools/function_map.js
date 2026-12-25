// Compare seeded MIPS ranges across images. A seed can also be a basic
// block, so even identical ranges are candidates until tested independently.
"use strict";
const { createHash } = require("node:crypto");
const hex = n => "0x" + n.toString(16).padStart(8, "0");
const digest = bytes => createHash("sha256").update(bytes).digest("hex");
const ret = 0x03e00008;

// Only trim alignment zeros *after* the return delay slot. Reject fragments
// with internal returns, indirect exits or branches leaving the range.
function body(image, pc, limit) {
  const { code, start } = image;
  const at = a => code.readUInt32LE(a - start);
  while (limit - pc >= 12 && at(limit - 4) === 0 && at(limit - 8) !== ret) limit -= 4;
  if (limit - pc < 8 || at(limit - 8) !== ret) return;
  for (let a = pc; a < limit; a += 4) {
    const w = at(a), op = w >>> 26;
    if (a !== limit - 8 && op === 0 && (w & 63) === 8) return;
    if (op === 2) return;
    if (op === 1 || (op >= 4 && op <= 7) || (op >= 20 && op <= 23) ||
        (op >= 16 && op <= 18 && (w >>> 21 & 31) === 8)) {
      const dest = a + 4 + (w << 16 >> 16) * 4;
      if (dest < pc || dest >= limit || a + 4 >= limit) return;
    }
  }
  return code.subarray(pc - start, limit - start);
}

// Preserve literal values, structure offsets and registers. A change of
// referent is evidence to review, never permission to substitute functions.
function signature(image, pc, bytes, exact) {
  const raw = digest(bytes), refs = [];
  if (exact) return { raw, key: raw, refs };
  const shape = Buffer.from(bytes);
  const at = offset => bytes.readUInt32LE(offset);
  const slots = new Map();
  function reference(kind, target, offset) {
    if (!slots.has(target)) slots.set(target, slots.size);
    refs.push({ kind, offset, target: hex(target), slot: slots.get(target) });
  }
  for (let i = 0; i < bytes.length; i += 4) {
    const w = at(i);
    if (w >>> 26 === 3) {
      const target = (((pc + i + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0;
      if (image.seeds.has(target)) {
        reference("call", target, i);
        shape.writeUInt32LE(3 << 26, i);
      }
    }
    if (w >>> 21 !== 0x1e0 || i + 4 >= bytes.length) continue; // lui
    const reg = w >>> 16 & 31;
    // Adjacent pair, or the low half in jr ra's delay slot.
    const j = i + (at(i + 4) === ret ? 8 : 4);
    if (!reg || j >= bytes.length) continue;
    const lo = at(j), op = lo >>> 26;
    if ((op !== 9 && op !== 13) || (lo >>> 21 & 31) !== reg || (lo >>> 16 & 31) !== reg) continue;
    const target = ((w << 16) + (op === 9 ? lo << 16 >> 16 : lo & 65535)) >>> 0;
    if (target < image.start + image.code.length || target >= image.end) continue;
    reference("data", target, i);
    shape.writeUInt16LE(0, i);
    shape.writeUInt16LE(0, j);
  }
  // A real zero and a masked address must not collide. Preserve aliasing
  // (two calls to the same callee versus calls to different callees).
  const layout = refs.map(r => [r.kind, r.offset, r.slot]);
  const key = refs.length ? digest(digest(shape) + JSON.stringify(layout)) : raw;
  return { key, raw, refs };
}

function indexImages(images, { exact = false } = {}) {
  const groups = new Map(), names = new Set();
  const stats = { images: 0, seeds: 0, ranges: 0 };
  for (const image of images) {
    const { name, start, code, end, seeds } = image;
    if (!/^[\w.-]+$/.test(name) || names.has(name) || !Buffer.isBuffer(code) || code.length % 4 ||
        !Number.isInteger(start) || start < 0 || start % 4 || !Number.isInteger(end) ||
        end < start + code.length || end > 0x100000000 || !(seeds instanceof Set))
      throw Error("Invalid or duplicate image " + name);
    names.add(name);
    stats.images++;
    stats.seeds += seeds.size;
    const sorted = [...seeds].sort((a, b) => a - b);
    for (const pc of sorted)
      if (!Number.isInteger(pc) || pc % 4 || pc < start || pc >= start + code.length)
        throw Error("Invalid seed in " + name);
    for (const [i, pc] of sorted.entries()) {
      const bytes = body(image, pc, sorted[i + 1] ?? start + code.length);
      if (!bytes) continue;
      stats.ranges++;
      const { key, raw, refs } = signature(image, pc, bytes, exact);
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push({ image: name, pc: hex(pc), size: bytes.length, raw, refs });
    }
  }
  return { groups, stats };
}

function report(index, { symbols = {}, from, cross = false } = {}) {
  const matches = [], unused = new Set(Object.keys(symbols));
  let found = false;
  for (const [id, members] of index.groups) {
    const counts = new Map(), labels = new Set();
    let selected = false;
    for (const m of members) {
      const key = m.image + ":" + m.pc;
      if (key === from) selected = found = true;
      counts.set(m.image, (counts.get(m.image) || 0) + 1);
      if (unused.delete(key)) labels.add(symbols[key]);
    }
    if (from && !selected) continue;
    if (cross && new Set(members.map(m => m.image.split(".")[0])).size < 2) continue;
    if (counts.size < 2) continue;
    const ambiguous = [...counts.values()].some(n => n > 1) || labels.size > 1;
    const variants = new Set(members.map(m => m.raw)).size;
    const confidence = ambiguous ? "ambiguous" : members[0].size < 24 ? "short" :
      variants === 1 ? "exact" : "relocated";
    const suggest = !ambiguous && labels.size === 1 && confidence !== "short";
    matches.push({ id, images: counts.size, variants, confidence,
      members: members.map(m => {
        const key = m.image + ":" + m.pc;
        return { ...m, symbol: symbols[key], suggestion: !symbols[key] && suggest ? [...labels][0] : undefined,
          alternatives: counts.get(m.image) };
      }) });
  }
  if (from && !found) throw Error("No complete seeded range for " + from);
  return { ...index.stats, families: matches.length, candidates: matches.reduce((n, g) => n + g.members.length, 0),
    ambiguous: matches.filter(g => g.confidence === "ambiguous").length,
    unmappedSymbols: [...unused], matches };
}

module.exports = { indexImages, report, hex, digest };
