// ULUS-10391 main image. Addresses identify test subjects, not replacements.
// The descriptive labels below describe observed fields, not source names.
"use strict";
module.exports = ({ access, member }) => {
  function bit(clear) {
    return {
      setup(s, i) {
        s.gpr[4] = s.address - 0x508;
        s.gpr[5] = [0, 1, 7, 8, 15, 16, 17, 31, 32, 47, -1, -15, -16, -17, 63, 80][i] >>> 0;
      },
      check(s) {
        const r = s.gpr, n = r[5] | 0;
        const offset = 2 * Math.trunc(n / 16);
        const flag = 1 << (n & 15);
        r[4] += offset;
        r[6] = clear ? 65535 - flag : flag;
        const before = access(s, offset, 2);
        r[3] = clear ? before & r[6] : before | flag;
        access(s, offset, 2, r[3]);
      }
    };
  }
  return {
    image: "3070954e2dc88fd0b0836c0c1dc526531aca4a213b0f18806e324963efb514f4",
    entries: [
      { name: "set_bit", pc: 0x0884fac4, size: 56, ...bit(false) },
      { name: "clear_bit", pc: 0x0884fafc, size: 60, ...bit(true) },
      { name: "copy_byte_fields", pc: 0x08890de8, size: 20,
        setup(s) { s.gpr[4] -= 0x12c; },
        check(s) {
          access(s, 0, 1, s.gpr[5]);
          access(s, 1, 1, s.gpr[6]);
          s.gpr[3] = s.gpr[6] & 255;
          access(s, 0x33, 1, s.gpr[3]);
        } },
      { name: "store_pair", pc: 0x08890dfc, size: 12,
        setup(s) { s.gpr[4] -= 0x120; },
        check(s) {
          access(s, 0, 2, s.gpr[5]);
          access(s, 2, 2, s.gpr[6]);
        } },
      { name: "split_halfword", pc: 0x088affd0, size: 24,
        check(s) {
          s.gpr[3] = access(s, 2, 2);
          access(s, 8, 1, s.gpr[3] >>> 8);
          access(s, 9, 1, s.gpr[3]);
        } },
      { name: "lookup_six", pc: 0x088dcebc, size: 48,
        setup(s, i) {
          s.gpr[5] = [-1, 0, 1, 2, 3, 4, 5, 6, 7, -2, 0x80000000, 0x7fffffff][i] ?? s.gpr[5];
          s.gpr[5] >>>= 0;
        },
        check(s) {
          const index = s.gpr[5];
          s.gpr[2] = index < 6 ? access(s, 12 + 4 * index) : 0;
        } },
      { name: "member_test", pc: 0x0890c4f8, size: 28, ...member }
    ]
  };
};
