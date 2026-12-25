// Run reviewed getters and exit selectors from the private US v1.01
// corpus. No CLI-supplied matches or inferred symbol names become code.
"use strict";
const { parseArgs } = require("node:util");
const { load } = require("../tools/map_functions");
const { indexImages, report, digest } = require("../../../tools/function_map");
const { makeProgram, writeHeader } = require("../../../tests/game_differential");
const { run, compare } = require("../../../tools/test/differential");

// SHA-256 of sorted [image name, prepared ELF SHA-256] pairs.
const corpus = "1781031a3f62e90d367f00d00f2f909c11f92f2b582c686da372bfe71271ddfa";

function loadCorpus(work) {
  const images = load(work);
  if (digest(JSON.stringify(images.map(i => [i.name, i.sha]).sort())) !== corpus)
    throw Error("Expected the complete prepared ULUS-10391 overlay corpus");
  return images;
}

module.exports = { loadCorpus };

function fixture(work, bootFile) {
  const images = loadCorpus(work);
  const indexed = indexImages(images);
  // This is the known stage066_data entry in overlays.js.
  const group = report(indexed, { from: "stage066:0x09d63360" }).matches[0];
  if (group?.members.length !== 568 || group.images !== 268 || group.variants !== 172)
    throw Error("Unexpected pointer family. Check the mapper and prepared seeds");
  const byName = new Map(images.map(i => [i.name, i]));
  const overlays = {};
  const entries = group.members.map(m => {
    const { index, region, sha, code, start, end } = byName.get(m.image);
    const pc = Number(m.pc), offset = pc - start;
    // Independently decode the value from the original words. Never use the
    // mapper target itself as the expected output. addiu sign-extends.
    if (m.size !== 12 || code.readUInt16LE(offset + 2) !== 0x3c02 ||
        code.readUInt32LE(offset + 4) !== 0x03e00008 || code.readUInt16LE(offset + 10) !== 0x2442)
      throw Error("Unexpected instructions at " + m.image + ":" + m.pc);
    const address = code.readUInt16LE(offset) * 65536 + code.readInt16LE(offset + 8);
    if (address < start + code.length || address >= end || address !== Number(m.refs[0]?.target))
      throw Error("Unexpected data address at " + m.image + ":" + m.pc);
    overlays[m.image] = { index, region, sha };
    return { name: m.image + ":" + m.pc, pc, size: m.size, overlay: m.image,
      check(s) { s.gpr[2] = address; } };
  });
  if (bootFile) {
    const { mainWords, stageInfo } = require("../tools/stage_exits");
    const word = mainWords(bootFile);
    const getters = new Set(entries.map(e => e.overlay + ":" + e.pc));
    const keys = [0, 1, 7, 8, 9, 10, 11, 13, 14, 15, 16, 22, 29, 30, 0x1000e, 0xffffffff];
    for (const image of images.filter(i => i.region === 3)) {
      const { pointer, count, choices, pc } = stageInfo(image, word);
      if (!getters.has(image.name + ":" + pc)) throw Error("Untested stage getter " + image.name);
      if (!choices.length) continue;
      for (const [field, address, size] of [["address", pointer, count - pointer],
        ["count", count, 12 * choices.length + 12]]) {
        entries.push({ name: image.name + ":exit_" + field, pc: address, size, overlay: image.name,
          setup(s, i) { s.gpr[5] = keys[i]; },
          check(s) { s.gpr[2] = choices.find(c => c.key === s.gpr[5])?.[field] ?? 0; } });
      }
    }
    if (entries.length !== 580) throw Error("Expected six exit selector pairs");
    entries.sort((a, b) => a.overlay.localeCompare(b.overlay) || a.pc - b.pc);
  }
  return makeProgram("mhfu", require("./differential")({}).image, { entries, overlays });
}

function verify(p, runner, watched) {
  // Keep each image's cases together. Changing owners for every vector
  // repeatedly walks the large lobby registry. The final control still
  // exercises a wrong owner at a shared PC.
  const vectors = p.cases(29).sort((a, b) => a.input.overlay - b.input.overlay);
  const failures = [];
  // Stay within the differential driver's bounded pipe buffers.
  for (let i = 0; i < vectors.length; i += 1536) {
    const batch = vectors.slice(i, i + 1536);
    const observed = run(runner, batch, watched, p);
    failures.push(...compare(batch, observed, null, watched, p).failures);
  }
  console.log(JSON.stringify({ program: p.id, functions: p.entries.length, images: Object.keys(p.overlays).length,
    cases: vectors.length, watched, differences: failures.length, first: failures[0] }));
  if (failures.length) throw Error("Mapped function mismatch");

  // Same PC, wrong owner. Both are valid entries. Only one should fail.
  const control = ["stage066", "stage139"].map(overlay =>
    vectors.find(v => v.overlay === overlay && v.input.pc === 0x09d63360));
  control[1].input.overlay = control[0].input.overlay;
  const bad = compare(control, run(runner, control, watched, p), null, watched, p).failures;
  if (bad.length !== 1 || bad[0].overlay !== "stage139" || bad[0].candidate.field !== "gpr[2]")
    throw Error("Missed the wrong-owner control");
  console.log("Wrong owner detected at " + bad[0].name);
  if (p.entries.length === 580) {
    const selected = vectors.find(v => v.name.startsWith("stage128:exit_address") && v.input.gpr[5] === 15);
    const other = structuredClone(selected);
    other.input.gpr[5] = other.expected.gpr[5] = 14;
    const diff = compare([other], run(runner, [other], watched, p), null, watched, p).failures;
    if (diff.length !== 1 || diff[0].candidate.field !== "gpr[2]") throw Error("Missed wrong selector");
    console.log("Wrong selector detected at stage128");
  }
}

if (require.main === module) {
  const { values, positionals } = parseArgs({ allowPositionals: true, options: {
    boot: { type: "string" }, header: { type: "string" }, runner: { type: "string" }, watched: { type: "boolean" }
  } });
  if (positionals.length !== 1 || !!values.header === !!values.runner)
    throw Error("Expected WORK [--boot BOOT.BIN] and either --header DIR or --runner EXE [--watched]");
  const p = fixture(positionals[0], values.boot);
  if (values.header) writeHeader(values.header, p);
  else verify(p, values.runner, !!values.watched);
}
