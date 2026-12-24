// ULUS-10019 main image. See ../re/symbols.txt for the entry points.
"use strict";
module.exports = ({ access, member }) => ({
  image: "3b26c528d9c5171afa3bbf3a8508cc84bd97b4891cd944c8f72a21f02e80ec9e",
  entries: [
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
      } }
  ]
});
