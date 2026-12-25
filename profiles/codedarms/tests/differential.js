// ULUS-10019 main image. See ../re/symbols.txt for the entry points.
"use strict";
module.exports = ({ access, member }) => {
  // One compact layout represents the weapon, a parameter record and
  // an optional reserve counter. Offsets are relative to the scratch data.
  function weapon(s, i) {
    const [clip, reserve, capacity, infinite = 0, id = 3] = [
      [0, 0, 8], [0, 12, 8], [1, 1, 8], [3, 4, 8], [3, 3, 8],
      [5, 2, 8], [8, 20, 8], [9, 20, 8], [2, null, 8], [0, null, 8],
      [4, 7, 8, 1], [4, 7, 8, 0, 15], [-1, 4, 8], [1, 0, 8],
      [1, 32768, 32767], [1, 8, 0]
    ][i];
    s.gpr[4] -= 0x44;
    access(s, 0, 4, s.address + 34 - 0x5e);
    access(s, 4, 4, reserve === null ? 0 : s.address + 40);
    access(s, 12, 2, id);
    access(s, 14, 2, clip);
    access(s, 20, 1, infinite);
    access(s, 34, 2, capacity);
    if (reserve !== null) access(s, 40, 4, reserve);
  }

  function hits(s, i) {
    s.gpr[4] -= 0x160;
    const id = i === 11 ? 0 : i === 12 ? 0xffffffff : s.gpr[5];
    s.gpr[5] = id;
    for (let j = 0; j < 10; ++j) {
      const match = i === j || (i === 13 && (j === 2 || j === 8));
      access(s, j * 4, 4, match ? id : id + j + 1);
    }
  }

  const signedHalf = (s, offset) => access(s, offset, 2) << 16 >> 16;

  const entries = [
    { name: "__ptmf_test", pc: 0x0881a7e0, size: 28, ...member },
    { name: "Grid3_ElemPtr", pc: 0x08835ba4, size: 44,
      setup(s, i) {
        if (i < 8) {
          s.gpr[5] = i;
          s.gpr[6] = i + 1;
          s.gpr[7] = 16;
          s.gpr[9] = 8;
        }
      },
      check(s) {
        const r = s.gpr;
        const index = BigInt.asIntN(32, BigInt(r[6]) + BigInt(r[5]) * BigInt(r[9]));
        const delta = index * BigInt(r[7] | 0);
        s.hi = Number(BigInt.asUintN(32, delta >> 32n));
        s.lo = Number(BigInt.asUintN(32, delta));
        r[2] = (r[4] + s.lo) >>> 0;
      } },
    { name: "Weapon_ConsumeRound", pc: 0x0884a0c4, size: 76, setup: weapon,
      check(s) {
        const r = s.gpr, clip = signedHalf(s, 14);
        r[5] = clip >>> 0;
        if (clip <= 0) return;
        r[3] = clip - 1;
        access(s, 14, 2, r[3]);
        if (access(s, 20, 1)) return;
        r[4] = access(s, 4);
        if (r[4]) {
          r[3] = (access(s, 40) - 1) >>> 0;
          access(s, 40, 4, r[3]);
        }
      } },
    { name: "Weapon_Reload", pc: 0x0884a144, size: 84, setup: weapon,
      check(s) {
        const r = s.gpr, capacity = signedHalf(s, 34);
        r[3] = capacity >>> 0;
        access(s, 14, 2, capacity);
        if (!access(s, 4)) return;
        r[5] = access(s, 40);
        r[1] = Number((r[5] | 0) < capacity);
        if (r[1]) access(s, 14, 2, r[5]);
      } },
    { name: "Weapon_CanReload", pc: 0x0884a198, size: 68, setup: weapon,
      check(s) {
        const r = s.gpr;
        r[3] = signedHalf(s, 12) >>> 0;
        if (r[3] === 15) { r[2] = 0; return; }
        if (!access(s, 4)) { r[2] = 1; return; }
        const clip = signedHalf(s, 14);
        r[3] = clip >>> 0;
        r[1] = Number(clip < (access(s, 40) | 0));
        r[2] = Number(r[1] && clip < signedHalf(s, 34));
      } },
    { name: "Vec4_Set", pc: 0x0884b87c, size: 20,
      setup(s, i) {
        if (!i) s.fpr.splice(12, 4, 0, 0x80000000, 0x3f800000, 0x7fc01234);
      },
      check(s) {
        for (let i = 0; i < 4; ++i) access(s, i * 4, 4, s.fpr[12 + i]);
      } },
    { name: "Quat_SetIdentity", pc: 0x0884b890, size: 24,
      check(s) {
        s.gpr[3] = 0x3f800000;
        for (let i = 0; i < 4; ++i) access(s, i * 4, 4, i === 3 ? s.gpr[3] : 0);
      } },
    { name: "Mtx44_Identity", pc: 0x0884b8a8, size: 24,
      check(s) {
        for (let i = 0; i < 16; ++i) {
          s.vfpu[i] = i % 5 ? 0 : 0x3f800000;
          access(s, i * 4, 4, s.vfpu[i]);
        }
      } },
    { name: "MotionCtl_Play", pc: 0x088884c0, size: 32,
      check(s) {
        access(s, 0, 4, 0);
        access(s, 28, 1, 0);
        const previous = access(s, 20, 2);
        s.gpr[3] = (previous << 16 >> 16) >>> 0;
        access(s, 22, 2, previous);
        access(s, 20, 2, s.gpr[5]);
        access(s, 25, 1, 0);
        access(s, 26, 1, 0);
      } },
    { name: "Actor_HasHitId", pc: 0x088eef2c, size: 48, setup: hits,
      check(s) {
        const found = s.memory.slice(2, 12).indexOf(s.gpr[5]);
        s.gpr[2] = Number(found !== -1);
        s.gpr[3] = found < 0 ? 10 : found;
        s.gpr[4] += 4 * s.gpr[3];
      } },
    { name: "Actor_PushHitId", pc: 0x088eef5c, size: 52, setup: hits,
      check(s) {
        const previous = s.memory.slice(2, 12);
        for (let i = 9; i > 0; --i) access(s, i * 4, 4, previous[i - 1]);
        access(s, 0, 4, s.gpr[5]);
        s.gpr[3] = previous[0];
        s.gpr[6] = s.gpr[4];
        s.gpr[7] = 0;
      } }
  ];
  return { image: "3b26c528d9c5171afa3bbf3a8508cc84bd97b4891cd944c8f72a21f02e80ec9e", entries };
};
