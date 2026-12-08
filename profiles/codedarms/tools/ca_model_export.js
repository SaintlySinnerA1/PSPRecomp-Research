// Coded Arms character model -> glTF binary (.glb) with its skeleton, for
// Blender and for mods (model.load). Reads the game's own files at run time;
// nothing of the game is kept in this repository, so write the output
// somewhere outside it.
//
//   node ca_model_export.js [CHAR=PH001_A] [out.glb] [--arc path/to/MAIN.ARC]
//   node ca_model_export.js --list
//
// CHAR: PH001_A..D are the multiplayer player (one per player colour),
// EH001..EH013 (_A/_B/_C) the humanoid enemies; all share one 22-joint
// skeleton. The glTF is in metres (1 m = 8.557 game units), Y up, facing +Z.
//
// Formats (re/proposals; worked out from Human_LoadModel 0x08840F7C,
// Model_DrawCallList 0x0886EBE0, MotionPlayer_BuildMatrices 0x0887BD6C):
//   MAIN.ARC: +0x10 count, +0x14 table of 0x24-byte {name[0x18], sector, size}
//     (sector * 0x800). BPX: +0x18 count, +0x20 table of 0x20-byte
//     {name[0x18], offset, size}.
//   <CHAR>.BPX: BDB.BIN (skeleton), MODEL.BPX/MODEL.BPX/<id>.BPX/<id>.PSPM
//     (mesh), MODEL.BPX/TP.BPX/TEX.PSPIP (textures).
//   BDB: +0x1C joint count, +0x20 hierarchy (6 bytes: s16 parent, child,
//     sibling), +0x30 inverse bind matrices (4x4 float, row vectors).
//   PSPM ("PSM"): +0x36 node count, +0x38 first node; node +0x28 next,
//     +0x2C table size, +0x30 table offset, +0x32 mesh count, +0x3C texture.
//     Mesh: +0 prim (4 = strip), +4 GE vertex type, +8 count, +0x14 vertex
//     bytes, +0x1C tail bytes, +0x20 bone count, +0x24 bones (u32 each);
//     vertices at +0x50 (GE layout: weights, uv, colour, normal, position).
//   PSPI: +8 s16 count, records of 0x18 from +0x10: w +4, h +6, bpp +8,
//     stride +0xC, pixels +0x10, palette +0x14 (RGBA8888). Pixels swizzled
//     in 16-byte x 8-row blocks.

'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const UNITS_PER_METRE = 8.557;
const JOINT_NAMES = [
  'Root', 'Hips', 'RightUpLeg', 'RightLeg', 'RightFoot', 'RightToeBase',
  'LeftUpLeg', 'LeftLeg', 'LeftFoot', 'LeftToeBase', 'Spine', 'Chest',
  'RightShoulder', 'RightArm', 'RightForeArm', 'RightHand', 'Neck', 'Head',
  'LeftShoulder', 'LeftArm', 'LeftForeArm', 'LeftHand',
];

function arg(name, fallback) {
  const i = process.argv.indexOf(name);
  if (i < 0) return fallback;
  const v = process.argv[i + 1];
  process.argv.splice(i, 2);
  return v;
}
const ARC = arg('--arc', 'C:/dev/coded-arms/gameroot/PSP_GAME/USRDIR/Arc/MAIN.ARC');

// --- archives -----------------------------------------------------------------
function readArc(file) {
  const fd = fs.openSync(file, 'r');
  const head = Buffer.alloc(0x1C);
  fs.readSync(fd, head, 0, head.length, 0);
  const count = head.readUInt32LE(0x10), table = head.readUInt32LE(0x14);
  const t = Buffer.alloc(count * 0x24);
  fs.readSync(fd, t, 0, t.length, table);
  const entries = [];
  for (let i = 0; i < count; i++) {
    const o = i * 0x24;
    entries.push({name: t.toString('latin1', o, o + 0x18).split('\0')[0],
                  offset: t.readUInt32LE(o + 0x18) * 0x800, size: t.readUInt32LE(o + 0x1C)});
  }
  return {
    entries,
    get(name) {
      const e = entries.find(x => x.name === name);
      if (!e) throw new Error(`${name} is not in ${file}`);
      const b = Buffer.alloc(e.size);
      fs.readSync(fd, b, 0, e.size, e.offset);
      return b;
    },
  };
}
function bpx(b) {
  const count = b.readUInt32LE(0x18), dir = b.readUInt32LE(0x20), out = [];
  for (let i = 0; i < count; i++) {
    const o = dir + i * 0x20;
    out.push({name: b.toString('latin1', o, o + 0x18).split('\0')[0],
              data: b.subarray(b.readUInt32LE(o + 0x18), b.readUInt32LE(o + 0x18) + b.readUInt32LE(o + 0x1C))});
  }
  return out;
}
function member(b, name) {
  const e = bpx(b).find(x => x.name === name);
  if (!e) throw new Error(`no ${name}`);
  return e.data;
}

// --- skeleton -----------------------------------------------------------------
function parseBdb(b) {
  const n = b.readUInt32LE(0x1C), hier = b.readUInt32LE(0x20), mats = b.readUInt32LE(0x30);
  const joints = [];
  for (let j = 0; j < n; j++) {
    const m = [];
    for (let k = 0; k < 16; k++) m.push(b.readFloatLE(mats + j * 64 + k * 4));
    joints.push({parent: b.readInt16LE(hier + j * 6), inverseBind: m});
  }
  return joints;
}

// --- mesh ---------------------------------------------------------------------
function vertexLayout(vt) {
  const tc = vt & 3, col = (vt >> 2) & 7, nrm = (vt >> 5) & 3, pos = (vt >> 7) & 3, wt = (vt >> 9) & 3;
  const nw = ((vt >> 14) & 7) + 1, size = [0, 1, 2, 4], csize = [0, 0, 0, 0, 2, 2, 2, 4];
  let o = 0, align = 1;
  const at = {};
  const add = (name, n, s) => {
    if (!s) return;
    o = (o + s - 1) & ~(s - 1);
    at[name] = o;
    o += n * s;
    align = Math.max(align, s);
  };
  add('w', wt ? nw : 0, size[wt]);
  add('uv', 2, size[tc]);
  add('col', 1, csize[col]);
  add('n', 3, size[nrm]);
  add('p', 3, size[pos]);
  return {tc, nrm, pos, wt, nw, at, stride: (o + align - 1) & ~(align - 1)};
}
const sread = (b, o, f) => f === 1 ? b.readInt8(o) / 127 : f === 2 ? b.readInt16LE(o) / 32767 : b.readFloatLE(o);
const uread = (b, o, f) => f === 1 ? b[o] / 128 : f === 2 ? b.readUInt16LE(o) / 32768 : b.readFloatLE(o);

function parsePspm(b) {
  if (b.toString('latin1', 0, 3) !== 'PSM') throw new Error('not a PSPM model');
  const nodes = [];
  let p = b.readUInt32LE(0x38);
  for (let n = 0; n < b.readUInt16LE(0x36); n++) {
    const node = {texture: b.readUInt16LE(p + 0x3C), meshes: []};
    let m = p + b.readUInt16LE(p + 0x30) + b.readUInt32LE(p + 0x2C);
    for (let i = 0; i < b.readUInt16LE(p + 0x32); i++) {
      const prim = b.readUInt32LE(m), vt = b.readUInt32LE(m + 4), count = b.readUInt32LE(m + 8);
      const bytes = b.readUInt32LE(m + 0x14), tail = b.readUInt32LE(m + 0x1C), nb = b.readUInt32LE(m + 0x20);
      const bones = [];
      for (let k = 0; k < nb; k++) bones.push(b.readUInt32LE(m + 0x24 + 4 * k));
      const L = vertexLayout(vt), size = [0, 1, 2, 4], verts = [];
      for (let v = 0; v < count; v++) {
        const o = m + 0x50 + v * L.stride, V = {w: []};
        for (let k = 0; L.wt && k < L.nw; k++) V.w.push(uread(b, o + L.at.w + k * size[L.wt], L.wt));
        V.uv = L.tc ? [uread(b, o + L.at.uv, L.tc), uread(b, o + L.at.uv + size[L.tc], L.tc)] : [0, 0];
        V.n = L.nrm ? [0, 1, 2].map(k => sread(b, o + L.at.n + k * size[L.nrm], L.nrm)) : [0, 1, 0];
        V.p = [0, 1, 2].map(k => sread(b, o + L.at.p + k * size[L.pos], L.pos));
        verts.push(V);
      }
      node.meshes.push({prim, bones, verts});
      m += 0x50 + bytes + tail;
    }
    nodes.push(node);
    p += b.readUInt32LE(p + 0x28);
  }
  return nodes;
}

// --- textures -----------------------------------------------------------------
function parsePspi(T) {
  const out = [];
  for (let i = 0; i < T.readInt16LE(8); i++) {
    const r = 0x10 + i * 0x18;
    const w = T.readInt16LE(r + 4), h = T.readInt16LE(r + 6), bpp = T.readInt16LE(r + 8);
    const stride = T.readInt16LE(r + 0xC), pixels = T.readUInt32LE(r + 0x10), palette = T.readUInt32LE(r + 0x14);
    const rowBytes = stride * bpp / 8, blocks = rowBytes / 16;
    const rgba = Buffer.alloc(w * h * 4);
    let translucent = false;
    for (let y = 0; y < h; y++) {
      for (let x = 0; x < w; x++) {
        const bx = (x * bpp / 8) | 0;  // byte column
        const src = pixels + ((((y >> 3) * blocks + (bx >> 4)) * 8 + (y & 7)) * 16) + (bx & 15);
        const idx = bpp === 8 ? T[src] : (x & 1 ? T[src] >> 4 : T[src] & 15);
        T.copy(rgba, (y * w + x) * 4, palette + idx * 4, palette + idx * 4 + 4);
        if (rgba[(y * w + x) * 4 + 3] < 250) translucent = true;
      }
    }
    out.push({w, h, rgba, translucent});
  }
  return out;
}

function png(w, h, rgba) {
  const table = [];
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  const crc = b => { let c = 0xFFFFFFFF; for (const x of b) c = table[(c ^ x) & 255] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type), data]);
    const c = Buffer.alloc(4); c.writeUInt32BE(crc(body));
    return Buffer.concat([len, body, c]);
  };
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) rgba.copy(raw, y * (w * 4 + 1) + 1, y * w * 4, (y + 1) * w * 4);
  const ih = Buffer.alloc(13);
  ih.writeUInt32BE(w, 0); ih.writeUInt32BE(h, 4); ih[8] = 8; ih[9] = 6;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ih),
                        chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

// --- maths (column vectors, column-major 4x4 like glTF) -----------------------
function transpose(m) { const o = []; for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) o.push(m[r * 4 + c]); return o; }
function mul(a, b) {  // column-major a * b
  const o = new Array(16).fill(0);
  for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) for (let k = 0; k < 4; k++) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
  return o;
}
function rigidInverse(m) {  // column-major rotation + translation
  const o = new Array(16).fill(0);
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) o[c * 4 + r] = m[r * 4 + c];
  for (let r = 0; r < 3; r++) o[12 + r] = -(o[r] * m[12] + o[4 + r] * m[13] + o[8 + r] * m[14]);
  o[15] = 1;
  return o;
}
function toQuat(m) {  // rotation part of a column-major matrix -> [x, y, z, w]
  const m00 = m[0], m01 = m[4], m02 = m[8], m10 = m[1], m11 = m[5], m12 = m[9], m20 = m[2], m21 = m[6], m22 = m[10];
  const t = m00 + m11 + m22;
  let q;
  if (t > 0) { const s = Math.sqrt(t + 1) * 2; q = [(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4]; }
  else if (m00 > m11 && m00 > m22) { const s = Math.sqrt(1 + m00 - m11 - m22) * 2; q = [s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s]; }
  else if (m11 > m22) { const s = Math.sqrt(1 + m11 - m00 - m22) * 2; q = [(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s]; }
  else { const s = Math.sqrt(1 + m22 - m00 - m11) * 2; q = [(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s]; }
  const l = Math.hypot(...q);
  return q.map(v => v / l);
}

// --- export -------------------------------------------------------------------
function exportCharacter(arc, name) {
  const root = arc.get(name + '.BPX');
  const joints = parseBdb(member(root, 'BDB.BIN'));
  const modelPak = member(member(root, 'MODEL.BPX'), 'MODEL.BPX');
  let inner = bpx(modelPak)[0].data;
  inner = bpx(inner)[0].data;
  const nodes = parsePspm(inner);
  const textures = parsePspi(bpx(member(member(root, 'MODEL.BPX'), 'TP.BPX'))[0].data);
  const s = 1 / UNITS_PER_METRE;

  // Joints: bind pose from the inverse binds (the BDB's matrices are row
  // vectors, i.e. already column-major for glTF), in metres.
  const inverseBind = joints.map(j => { const m = j.inverseBind.slice(); m[12] *= s; m[13] *= s; m[14] *= s; return m; });
  const world = inverseBind.map(rigidInverse);
  const gltfNodes = joints.map((j, i) => {
    const local = j.parent < 0 ? world[i] : mul(rigidInverse(world[j.parent]), world[i]);
    return {name: JOINT_NAMES[i] || `Joint${i}`, translation: [local[12], local[13], local[14]], rotation: toQuat(local)};
  });
  joints.forEach((j, i) => { if (j.parent >= 0) (gltfNodes[j.parent].children ||= []).push(i); });

  // Geometry: one primitive per texture; strips -> triangles.
  const groups = new Map();
  let triangles = 0;
  for (const node of nodes) {
    const tex = node.texture < textures.length ? node.texture : 0;
    if (!groups.has(tex)) groups.set(tex, {pos: [], nrm: [], uv: [], jnt: [], wgt: [], idx: []});
    const g = groups.get(tex);
    for (const mesh of node.meshes) {
      const base = g.pos.length / 3;
      for (const v of mesh.verts) {
        g.pos.push(v.p[0] * s, v.p[1] * s, v.p[2] * s);
        const l = Math.hypot(...v.n) || 1;
        g.nrm.push(v.n[0] / l, v.n[1] / l, v.n[2] / l);
        g.uv.push(v.uv[0], v.uv[1]);
        const infl = v.w.map((w, k) => [mesh.bones[k] ?? 0, w]).filter(x => x[1] > 0).sort((a, b) => b[1] - a[1]).slice(0, 4);
        if (!infl.length) infl.push([mesh.bones[0] ?? 0, 1]);
        const sum = infl.reduce((a, x) => a + x[1], 0);
        for (let k = 0; k < 4; k++) { g.jnt.push(infl[k] ? infl[k][0] : 0); g.wgt.push(infl[k] ? infl[k][1] / sum : 0); }
      }
      const P = k => mesh.verts[k].p;
      const same = (a, b) => a[0] === b[0] && a[1] === b[1] && a[2] === b[2];
      const strip = mesh.prim === 4;
      const count = mesh.verts.length;
      for (let i = 0; strip ? i + 2 < count : i + 2 < count; i += strip ? 1 : 3) {
        let a = i, b = i + 1, c = i + 2;
        if (strip && (i & 1)) [a, b] = [b, a];
        if (same(P(a), P(b)) || same(P(b), P(c)) || same(P(a), P(c))) continue;
        g.idx.push(base + a, base + b, base + c);
        triangles++;
      }
    }
  }

  // Binary buffer.
  const chunks = [];
  let offset = 0;
  const views = [], accessors = [];
  const addView = (buf, target) => {
    const pad = (4 - (offset % 4)) % 4;
    if (pad) { chunks.push(Buffer.alloc(pad)); offset += pad; }
    views.push({buffer: 0, byteOffset: offset, byteLength: buf.length, ...(target ? {target} : {})});
    chunks.push(buf);
    offset += buf.length;
    return views.length - 1;
  };
  const addAccessor = (array, ctor, componentType, type, target, minmax) => {
    const typed = new ctor(array);
    const acc = {bufferView: addView(Buffer.from(typed.buffer), target), componentType, count: array.length / ({SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16}[type]), type};
    if (minmax) {
      const n = 3, mn = [Infinity, Infinity, Infinity], mx = [-Infinity, -Infinity, -Infinity];
      for (let i = 0; i < array.length; i += n) for (let k = 0; k < n; k++) { mn[k] = Math.min(mn[k], array[i + k]); mx[k] = Math.max(mx[k], array[i + k]); }
      acc.min = mn; acc.max = mx;
    }
    accessors.push(acc);
    return accessors.length - 1;
  };
  const images = [], materials = [], gltfTextures = [], texIndex = new Map();
  const primitives = [];
  for (const [tex, g] of groups) {
    if (!texIndex.has(tex)) {
      const t = textures[tex];
      images.push({name: `${name}_tex${tex}`, mimeType: 'image/png', bufferView: addView(png(t.w, t.h, t.rgba))});
      gltfTextures.push({source: images.length - 1, sampler: 0});
      materials.push({name: `${name}_tex${tex}`, pbrMetallicRoughness: {baseColorTexture: {index: gltfTextures.length - 1}, metallicFactor: 0, roughnessFactor: 0.9},
                      ...(t.translucent ? {alphaMode: 'MASK', alphaCutoff: 0.5} : {}), doubleSided: true});
      texIndex.set(tex, materials.length - 1);
    }
    primitives.push({
      attributes: {
        POSITION: addAccessor(g.pos, Float32Array, 5126, 'VEC3', 34962, true),
        NORMAL: addAccessor(g.nrm, Float32Array, 5126, 'VEC3', 34962),
        TEXCOORD_0: addAccessor(g.uv, Float32Array, 5126, 'VEC2', 34962),
        JOINTS_0: addAccessor(g.jnt, Uint16Array, 5123, 'VEC4', 34962),
        WEIGHTS_0: addAccessor(g.wgt, Float32Array, 5126, 'VEC4', 34962),
      },
      indices: addAccessor(g.idx, Uint32Array, 5125, 'SCALAR', 34963),
      material: texIndex.get(tex),
    });
  }
  const ibm = addAccessor(inverseBind.flat(), Float32Array, 5126, 'MAT4');
  const meshNode = gltfNodes.length;
  gltfNodes.push({name, mesh: 0, skin: 0});
  const rootJoints = joints.map((j, i) => (j.parent < 0 ? i : -1)).filter(i => i >= 0);
  const gltf = {
    asset: {version: '2.0', generator: 'Coded Arms PC port ca_model_export.js'},
    scene: 0,
    scenes: [{name, nodes: [...rootJoints, meshNode]}],
    nodes: gltfNodes,
    meshes: [{name, primitives}],
    skins: [{name: `${name}_skeleton`, joints: joints.map((_, i) => i), inverseBindMatrices: ibm, skeleton: rootJoints[0]}],
    materials, textures: gltfTextures, images,
    samplers: [{magFilter: 9728, minFilter: 9987, wrapS: 10497, wrapT: 10497}],
    accessors, bufferViews: views,
    buffers: [{byteLength: offset}],
  };
  let json = Buffer.from(JSON.stringify(gltf));
  json = Buffer.concat([json, Buffer.alloc((4 - (json.length % 4)) % 4, 0x20)]);
  let bin = Buffer.concat(chunks);
  bin = Buffer.concat([bin, Buffer.alloc((4 - (bin.length % 4)) % 4)]);
  const header = Buffer.alloc(12);
  header.writeUInt32LE(0x46546C67, 0); header.writeUInt32LE(2, 4); header.writeUInt32LE(12 + 8 + json.length + 8 + bin.length, 8);
  const jh = Buffer.alloc(8); jh.writeUInt32LE(json.length, 0); jh.writeUInt32LE(0x4E4F534A, 4);
  const bh = Buffer.alloc(8); bh.writeUInt32LE(bin.length, 0); bh.writeUInt32LE(0x004E4942, 4);
  return {glb: Buffer.concat([header, jh, json, bh, bin]), joints: joints.length,
          vertices: [...groups.values()].reduce((a, g) => a + g.pos.length / 3, 0), triangles, textures: images.length};
}

const arc = readArc(ARC);
if (process.argv.includes('--list')) {
  console.log(arc.entries.map(e => e.name).filter(n => /^(PH|EH)\d+/.test(n)).map(n => n.replace('.BPX', '')).join(' '));
  process.exit(0);
}
const name = (process.argv[2] || 'PH001_A').toUpperCase();
const out = process.argv[3] || `${name}.glb`;
const r = exportCharacter(arc, name);
fs.mkdirSync(path.dirname(path.resolve(out)), {recursive: true});
fs.writeFileSync(out, r.glb);
console.log(`${out}: ${r.joints} joints, ${r.vertices} vertices, ${r.triangles} triangles, ${r.textures} textures`);
