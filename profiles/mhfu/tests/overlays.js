// ULUS-10391. The IDs come from the MWo3 headers. Hash the prepared
// images, including their addresses, before generating any fixture code.
"use strict";
module.exports = ({ access }) => {
  const overlays = {
    game_task: { index: 10, region: 0, sha: "55f8996080a0cf2746a4e65d59991f1d78e59491b900a2c52f1b7715579a57d4" },
    lobby_task: { index: 7, region: 0, sha: "3d0daa81e3d0e80d9cfacfaf650f997bf5fd210c10e826b513b275286aab0c09" },
    stage066: { index: 98, region: 3, sha: "cf85ef0c54e83c6804c16bb3f23f887018b5624c9a7ebd6d435a8b7d76b04b1f" },
    stage139: { index: 171, region: 3, sha: "e37b154b627d674f55194784701c9d66abdef93541be44bb3e46e57ec3a3327a" },
    stage210: { index: 242, region: 3, sha: "f35d1b3b45c5535c8240e7540526b8a16726212248afc7b6c8d6e7a2f0f42877" }
  };
  const entries = [
    { overlay: "game_task", name: "clear_flag_8", pc: 0x09a68b70, size: 64,
      setup(s, i) {
        access(s, 0x111c, 4, (s.gpr[6] & ~8) | ((i & 1) << 3));
        access(s, 0x480, 4, (s.gpr[5] & ~512) | ((i & 2) << 8));
      },
      check(s) {
        const r = s.gpr;
        r[6] = access(s, 0x111c);
        r[3] = 1;
        r[5] = Number(!!(r[6] & 8));
        if (!r[5]) return;
        r[3] = 512;
        r[5] = access(s, 0x480) & 512;
        if (!r[5]) {
          r[3] = (r[6] & ~8) >>> 0;
          access(s, 0x111c, 4, r[3]);
        }
      } },
    { overlay: "lobby_task", name: "accept_low_byte", pc: 0x09a62f58, size: 92,
      setup(s, i) {
        s.gpr[5] = [0, 1, 2, 3, 4, 5, 255, 256, 260, 261, 0xffffffff][i] ?? s.gpr[5];
      },
      check(s) {
        s.gpr[3] = s.gpr[5] & 255;
        s.gpr[2] = Number(s.gpr[3] <= 4);
      } },
    // One PC, two different stage data pointers. Resolve the owner anew.
    { overlay: "stage066", name: "stage066_data", pc: 0x09d63360, size: 12,
      check(s) { s.gpr[2] = 0x09d636c0; } },
    { overlay: "stage139", name: "stage139_data", pc: 0x09d63360, size: 12,
      check(s) { s.gpr[2] = 0x09d63630; } },
    { overlay: "game_task", name: "claim_flag_1", pc: 0x09aa8fc8, size: 72,
      setup(s, i) {
        access(s, 0x566, 1, i & 1);
        access(s, 0x68a, 1, (i & 2) ? 1 : 0);
        access(s, 0x111c, 4, (s.gpr[3] & ~1) | ((i >>> 2) & 1));
      },
      check(s) {
        const r = s.gpr;
        r[3] = access(s, 0x566, 1);
        if (!r[3]) { r[2] = 0; return; }
        r[2] = 255;
        if (r[3] === access(s, 0x68a, 1)) return;
        r[3] = access(s, 0x111c);
        if (r[3] & 1) return;
        access(s, 0x111c, 4, r[3] + 1);
        r[2] = 1;
      } },
    { overlay: "stage210", name: "step_halfword", pc: 0x09d64930, size: 44,
      setup(s, i) {
        s.gpr[4] -= 56;
        s.gpr[5] = i % 2 ? 1 : 256;
        access(s, 0, 2, [0, 65535, 181, 65354, 182, 65353][i] ?? s.gpr[3]);
      },
      check(s) {
        s.gpr[3] = (access(s, 0, 2) + ((s.gpr[5] & 255) ? 182 : -182)) >>> 0;
        access(s, 0, 2, s.gpr[3]);
      } }
  ];
  return { entries, overlays, extraOffsets: [0x480, 0x564, 0x688, 0x111c] };
};

// The isolated build uses only the selected registrations. Keep its table
// separate from the profile's existing full overlay table.
module.exports.table = (dir, overlays) => {
  const fs = require("node:fs"), path = require("node:path");
  const table = Object.entries(overlays).map(([name, { index, region }]) =>
    "MHFU_OVERLAY(" + index + ", " + region + ", " + name + ")");
  fs.mkdirSync(path.join(dir, "subset"), { recursive: true });
  fs.writeFileSync(path.join(dir, "subset", "overlay_table.inc"), table.join("\n") + "\n");
};
