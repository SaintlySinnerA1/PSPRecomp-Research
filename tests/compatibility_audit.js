// Integration tests with synthetic PSP metadata only. Run through CTest.
"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { spawnSync } = require("node:child_process");

const scanner = process.argv[2];
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "PSP audit "));
const cli = "compatibility_audit.js";
const host = ["--host", "host"];
const generated = [...host, "--generated", "gen"];
const elf = [...host, "--scanner", scanner, "--elf", "test.elf"];
function write(name, content) { fs.writeFileSync(path.join(tmp, name), content); }
function run(args, status = 0, tool = cli) {
  const result = spawnSync(process.execPath, [path.resolve(__dirname, "../tools", tool), ...args],
    { encoding: "utf8", cwd: tmp, windowsHide: true });
  if (result.error) throw result.error;
  assert.equal(result.status, status, args.join(" ") + "\n" + result.stderr + result.stdout);
  return result.stdout.trim();
}
function json(args, status) { return JSON.parse(run([...args, "--json"], status)); }

// A single PT_LOAD with code, PSP module info, one import and some non-code
// words. The loader must follow the actual section/segment addresses.
function fixture() {
  const b = Buffer.alloc(0x300), base = 0x08804000;
  function half(offset, value) { b.writeUInt16LE(value, offset); }
  function words(offset, ...values) {
    values.forEach((v, i) => b.writeUInt32LE(v, offset + 4 * i));
  }
  b.set([0x7f, 69, 76, 70, 1, 1, 1]);
  half(16, 2); half(18, 8);
  words(20, 1, base, 52, 0x200);
  [52, 32, 1, 40, 4, 3].forEach((v, i) => half(40 + 2 * i, v));
  words(52, 1, 0x100, base, base, 0x100, 0x120, 7, 4);
  // Invalid widths still produce probe sites. The corresponding valid
  // instructions and two other products are checked separately below.
  words(0x100, 0x66830182, 0x67008000, 0xF2808000, 0x64800080, 12, 0xCC000000, 0x66800000);
  words(0x130 + 44, base + 0x70, base + 0x84);
  words(0x170, base + 0x88, 0, 0x10005, base + 0x90, base + 0xa0);
  b.write("Demo\0", 0x188);
  words(0x190, 0x11223344);
  const names = "\0.text\0.sceModuleInfo\0.shstrtab\0";
  b.write(names, 0x2b0);
  words(0x200 + 40, 1, 1, 6, base, 0x100, 24);
  words(0x200 + 80, names.indexOf(".sceModuleInfo"), 1, 2, base + 0x30, 0x130, 52);
  words(0x200 + 120, names.indexOf(".shstrtab"), 3, 0, 0, 0x2b0, names.length);
  return b;
}

try {
  for (const dir of ["host", "gen", "gen/nested", "empty"]) fs.mkdirSync(path.join(tmp, dir));
  const ids = ["Demo::0x11223344", "Other::0x11223344", "Demo::0xabababab", "Demo::0x00ABCDEF",
    "Demo::0x00000002", "Demo::0x00000003", "Demo::0x00000004", "Demo::0x00000005"];
  function registry(entries) {
    return entries.map(id => 'runtime.register_function(0u, &f, "' + id + '");').join("\n");
  }
  write("gen/generated_registry.cpp", registry(ids));
  write("gen/nested/generated_registry.cpp", registry(ids.slice(0, 1)));
  write("host/names.inc", [
    'PROFILE_NID("Other", 0x11223344u, "OtherHandler")',
    'PROFILE_NID("Demo", 0x00ABCDEFu, "Offline")',
    'PROFILE_NID("Demo", 0xABABABABu, "NameOnly")'
  ].join("\n"));
  const source = [
    'runtime.register_hle("Demo", 0x11223344U, fn);',
    '// runtime.register_hle("Other", 0x11223344u, fn);',
    '/* runtime.register_hle("Demo", 0xABABABABu, fn); */',
    'const char *example = R"doc(runtime.register_hle("Demo", 0x5u, fn))doc";',
    'for (const std::uint32_t nid : {0x2u, 0x3U}) // two bindings',
    '  runtime.register_hle("Demo", nid, fn);',
    'Entry kUnavailableServices[] = { {"Demo", 0xABCDEFu}, };',
    'Entry kUnused[] = { {"Demo", 0x4u}, };'
  ].join("\n");
  const registration = '\nfor (const auto &row : kUnavailableServices)\n' +
    '  runtime.register_hle(row.library, row.nid, unavailable);';
  write("host/test.cpp", source + registration);
  const first = json([...generated, "--strict"], 1);
  assert.deepEqual(first.counts, { registered: 3, stub: 1, missing: 2, unknown: 2 });
  assert.equal(first.instructions, null);
  assert.equal(first.imports.find(i => i.library === "Other").name, "OtherHandler");
  assert.deepEqual(json(generated), first);
  assert.equal(run(["gen", "host"], 0, "missing_imports.js").split(/\r?\n/).length, 4);
  write("host/test.cpp", source);
  assert.deepEqual(json(generated).counts, { registered: 3, stub: 0, missing: 3, unknown: 2 });
  write("gen/generated_registry.cpp", registry(ids.slice(0, 1)));
  assert.equal(json([...generated, "--strict"]).counts.registered, 1);
  run([...host, "--generated", "empty"], 2);
  run([...generated, "--elf", "test.elf"], 2);

  assert.match(run(["--help"]), /--generated/);
  assert.match(run(generated), /1 registered/);
  run(["--generated", "gen", "--host", "empty"], 2);
  run([...generated, "--range", "1:2"], 2);
  // A pointer in data seeds a function with printable gaps in its body
  // and its delay slot. A direct caller, even a tail call, vetoes the hint.
  const text = fixture();
  const base = 0x08804000, target = base + 0x10;
  const word = 0x62626262, ret = 0x03e00008;
  text.fill(0, 0x100, 0x130);
  text.writeUInt32LE(0x20, 0x200 + 40 + 20); // extend .text through the delay slot
  text.writeUInt32LE(ret, 0x108);
  text.writeUInt32LE(word, 0x110);
  text.writeUInt32LE(ret, 0x118);
  text.writeUInt32LE(word, 0x11c);
  text.writeUInt32LE(target, 0x120); // outside .text
  write("test.elf", text);
  const onlyText = json([...elf, "--sites", "--strict"], 1);
  assert.deepEqual(onlyText.instructions, { words: 8, gaps: 2, syscalls: 0, likelyText: 2, review: 0 });
  assert.deepEqual(onlyText.images[0].sites.map(s => s.likelyText), [true, true]);
  assert.equal(onlyText.images[0].gaps[0].likelyText, 2);
  assert.equal(onlyText.images[0].gaps[0].review, 0);
  assert.equal(onlyText.images[0].gaps[0].firstReview, null);
  assert.match(run(elf), /2 likely text \| 0 for review/);
  for (const op of [2, 3]) { // J or JAL
    const called = Buffer.from(text);
    called.writeUInt32LE((op << 26) | (target >>> 2), 0x100);
    write("test.elf", called);
    const result = json([...elf, "--sites"]);
    assert.deepEqual(result.images[0].sites.map(s => s.likelyText), [false, false]);
    assert.equal(result.instructions.review, 2);
  }
  // The ELF entry branches into a block also reached from the uncalled seed.
  // The shared delay slot must remain visible to reviewers.
  const shared = Buffer.from(text);
  shared.writeUInt32LE(0x10000005, 0x100); // BEQ zero, zero, base + 0x18
  write("test.elf", shared);
  assert.deepEqual(json([...elf, "--sites"]).images[0].sites.map(s => s.likelyText), [true, false]);
  const mixed = Buffer.from(text);
  mixed.writeUInt32LE(0x627e207f, 0x114); // DEL is not printable
  write("test.elf", mixed);
  assert.equal(json(elf).images[0].gaps[0].firstReview, "0x08804014");
  mixed.writeUInt32LE(word, 0x100); // ELF entry
  mixed.writeUInt32LE(word, 0x124); // inside PT_LOAD, outside .text
  write("test.elf", mixed);
  const split = json([...elf, "--sites"]);
  assert.deepEqual(split.images[0].sites.map(s => s.likelyText), [false, true, false, true]);
  assert.equal(split.instructions.review, 2);
  const whole = json([...elf, "--segments", "--sites"]);
  assert.equal(whole.images[0].ranges, "segments");
  assert.equal(whole.instructions.words, 64);
  assert.ok(whole.images[0].sites.some(s => s.pc === "0x08804024"));
  assert.equal(whole.instructions.gaps, whole.instructions.review + whole.instructions.likelyText);
  assert.ok(whole.warnings.some(s => s.includes("segments")));
  run([...elf, "--segments", "--range", "08804000:08804020"], 2);
  run([...generated, "--segments"], 2);
  text.writeUInt32LE(0, 0x120); // remove the only seed, leaving no known owner
  write("test.elf", text);
  assert.deepEqual(json([...elf, "--sites"]).images[0].sites.map(s => s.likelyText), [false, false]);

  const products = fixture();
  products.writeUInt32LE(0x66838102, 0x100); // vcrs.t with nonzero registers
  products.writeUInt32LE(0x67000080, 0x104); // vdet.p
  write("test.elf", products);
  assert.equal(json([...elf, "--range", "08804000:08804010", "--strict"]).instructions.gaps, 0);
  write("test.elf", fixture());
  const image = json([...elf, "--strict"], 1);
  assert.equal(image.counts.registered, 1);
  assert.deepEqual(image.instructions, { words: 6, gaps: 3, syscalls: 1, likelyText: 0, review: 3 });
  assert.equal(image.images[0].ranges, "sections");
  assert.deepEqual(image.images[0].gaps.map(g => g.mnemonic).sort(), ["unknown/op51", "vfpu1/op25"]);
  const detailed = json([...elf, "--sites"]);
  assert.deepEqual(detailed.instructions, image.instructions);
  const sites = detailed.images[0].sites;
  assert.equal(sites.length, 3);
  assert.equal(sites[0].pc, "0x08804000");
  assert.equal(sites[0].opcode, 0x19);
  assert.equal(sites[0].selector, (0x66830182 >>> 16) & 1023);
  const tool = "probe_decoder_gaps.js";
  write("report.json", JSON.stringify(detailed));
  write("gen/generated_units.hpp", "");
  const unit = 'void synthetic_entry() {\nL_08804000:\n' +
    '    if (condition) rt.unsupported(0x08804000u, 0x66830182u, "test");\n}\n';
  write("gen/generated_unit_0000.cpp", unit);
  const prep = ["report.json", "test.elf", "gen", "probe"];
  run(prep, 0, tool);
  run(prep, 2, tool);
  const read = name => fs.readFileSync(path.join(tmp, name), "utf8");
  assert.equal(read("gen/generated_unit_0000.cpp"), unit);
  const marked = read("probe/generated_unit_0000.cpp");
  assert.match(marked, /if \(condition\) std::fprintf.*hit 0x08804000.*\), rt\.unsupported/);
  assert.match(marked, /label 0x08804000/);
  assert.match(marked, /unit synthetic_entry/);
  const summary = ["--summarize", "probe/gap-sites.json", "log.err"];
  write("log.err", "");
  run(summary, 2, tool);
  const active = "[gap-probe] unit synthetic_entry\n[gap-probe] label 0x08804000\n";
  write("log.err", active);
  const cold = JSON.parse(run(summary, 0, tool));
  assert.equal(cold.withoutTrap, 2);
  assert.deepEqual(cold.hits, []);
  write("log.err", active + "[gap-probe] hit 0x08804000\n");
  assert.deepEqual(JSON.parse(run(summary, 0, tool)).hits, ["0x08804000"]);
  write("log.err", active + "[gap-probe] hit 0x08804004\n");
  run(summary, 2, tool);
  write("gen/generated_unit_0000.cpp", unit.replace("0x66830182", "0x67008000"));
  run([...prep.slice(0, 3), "wrong"], 2, tool);
  run([...generated, "--sites"], 2); // nested registry without units
  run([...elf, "--codegen"], 2);
  write("gen/nested/generated_registry.cpp", "void register_overlay_blank(Runtime &runtime) {\n}");
  assert.equal(json([...generated, "--codegen"]).codegen.images[1].units, 0);
  write("gen/nested/generated_registry.cpp", "register_generated_unit_3(runtime);");
  run([...generated, "--codegen"], 2);
  write("gen/nested/generated_registry.cpp", registry(ids.slice(0, 1)));
  const guard = 'if (!entry) rt.unsupported(ctx.pc, 0u, "invalid internal function entry");';
  const slot = 'rt.unsupported(0x08804000u, 0x08000000u, "control flow in delay slot");';
  const cop = 'rt.unsupported(0x08804004u, 0x44420000u, "unsupported CFC1 control register");';
  write("gen/generated_unit_0000.cpp", guard + "\n// " + slot + "\n/* " + cop + " */");
  write("gen/nested/generated_unit_0000.cpp", guard);
  assert.deepEqual(json([...generated, "--codegen", "--strict"]).codegen.reasons, {});
  write("gen/generated_unit_0001.cpp", slot + "\n" + cop + "\n" + slot.replace("0x", "0X"));
  write("gen/nested/generated_unit_0001.cpp", unit.replace('"test"', '"special? not lowered yet"'));
  const traps = json([...generated, "--sites", "--strict"], 1).codegen;
  assert.deepEqual([traps.calls, traps.pcs, traps.guards], [4, 3, 2]);
  assert.equal(traps.reasons["control flow in delay slot"], 1);
  assert.equal(traps.images[0].sites[0].copies, 2);
  assert.equal(traps.images[1].name, "nested");
  assert.match(run([...generated, "--codegen"]), /unsupported CFC1/);
  assert.equal(json([...generated, "--strict"]).codegen, undefined);
  write("gen/generated_unit_0002.cpp", unit);
  run([...generated, "--codegen"], 2); // conflicting words within the same image
  write("gen/generated_unit_0002.cpp", "rt.unsupported(x, y, z);");
  run([...generated, "--codegen"], 2);
  const range = ["--range", "08804008:08804010"];
  assert.equal(json([...elf, ...range, "--strict"]).instructions.gaps, 0);
  for (const bad of ["08804000:08804005", "1:5", "08804100:08804104", "0:0", "z:1", "1"])
    run([...elf, "--range", bad], 2);
  run([...elf, ...range, ...range], 2);
  const header = "name\telf\tcode_lo\tcode_hi\textra_ranges\n";
  const job = "main\ttest.elf\t0x08804000\t0x08804008\t0x08804018:0x0880401C\n";
  const jobs = [...host, "--scanner", scanner, "--jobs", "jobs.tsv"];
  write("jobs.tsv", header + job + job.replace("main", "overlay"));
  run([...jobs, "--segments"], 2);
  const batch = json(jobs);
  assert.equal(batch.images.length, 2);
  assert.equal(batch.imports.length, 1);
  assert.equal(batch.instructions.gaps, 6);
  assert.equal(batch.images[0].gaps.find(g => g.mnemonic === "vfpu1/op25").first, "0x08804000");
  write("jobs.tsv", header + job + job);
  run(jobs, 2);
  // A PRX uses relative section and segment addresses. The fixture's
  // in-memory import pointers are already at the default PSP load base.
  const prx = fixture();
  prx.writeUInt16LE(0xffa0, 16);
  for (const off of [24, 60, 64, 0x200 + 40 + 12]) prx.writeUInt32LE(0, off);
  prx.writeUInt32LE(0x30, 0x200 + 80 + 12);
  write("test.elf", prx);
  assert.deepEqual(json(elf), image);
  const stripped = fixture();
  stripped.writeUInt16LE(0, 48);
  write("test.elf", stripped);
  const fallback = json([...elf, "--strict"], 1);
  assert.equal(fallback.images[0].ranges, "segments");
  assert.equal(fallback.warnings.length, 2);
  // The decoder accepts both control registers. Only FCR31 has a lowering.
  for (const rd of [0, 31]) {
    const code = fixture();
    code.fill(0, 0x100, 0x118);
    code.writeUInt32LE(0x44420000 | (rd << 11), 0x100); // cfc1 v0, rd
    code.writeUInt32LE(0x03E00008, 0x104); // jr ra
    write("test.elf", code);
    assert.equal(json(elf).instructions.gaps, 0);
    const dir = "generated_" + rd;
    const result = spawnSync(process.argv[3], ["test.elf", "--auto", dir, "--code-range", "08804000:0880400C"],
      { cwd: tmp, encoding: "utf8", windowsHide: true });
    if (result.error) throw result.error;
    assert.equal(result.status, 0, result.stderr);
    const report = json([...host, "--generated", dir, "--sites", "--strict"], rd === 31 ? 0 : 1);
    assert.equal(report.codegen.pcs, rd === 31 ? 0 : 1);
    if (!rd) assert.equal(report.codegen.images[0].sites[0].reason, "unsupported CFC1 control register");
  }
  write("test.elf", Buffer.from("~PSP"));
  run(elf, 2);
  write("test.elf", Buffer.alloc(10));
  run(elf, 2);
  console.log("Compatibility auditor checks passed.");
} finally {
  fs.rmSync(tmp, { recursive: true, force: true });
}
