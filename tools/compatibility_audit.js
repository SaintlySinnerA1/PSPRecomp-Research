#!/usr/bin/env node
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { spawnSync } = require("node:child_process");
const { parseArgs } = require("node:util");
const { classify, clean, generatedImports, key, walk } = require("./audit_hle");

const usage = [
  "node tools/compatibility_audit.js --host DIR [--host DIR ...] [--json] [--strict] [--sites]",
  "  --generated DIR                         generated registries (imports by default)",
  "  --codegen                               inspect generated traps (--sites implies this for --generated)",
  "  --elf FILE [--segments | --range LO:HI ...]  decrypted ELF/PRX",
  "  --jobs FILE [--root DIR]                jobs.tsv with per-image addresses",
  "  --scanner FILE                          path to psp_audit_image for ELF/jobs",
  "Choose one input. Hex ranges are end-exclusive. See docs/COMPATIBILITY_AUDIT.md."
].join("\n");

function jobs(opts) {
  if (opts.elf) return [{ name: path.basename(opts.elf), file: opts.elf, ranges: opts.segments ? ["--segments"] : opts.range || [] }];
  const lines = fs.readFileSync(opts.jobs, "utf8").split(/\r?\n/).filter(line => line.trim());
  const header = (lines.shift() || "").split("\t");
  if (!lines.length || !["name", "elf", "code_lo", "code_hi"].every(k => header.includes(k)))
    throw Error("Empty or invalid jobs table");
  const names = new Set();
  return lines.map((line, i) => {
    const fields = line.split("\t");
    const get = k => fields[header.indexOf(k)];
    const name = get("name");
    if (!name || names.has(name) || !get("elf") || !get("code_lo") || !get("code_hi"))
      throw Error("Invalid or duplicate job on line " + (i + 2));
    names.add(name);
    const ranges = [get("code_lo") + ":" + get("code_hi")];
    if (get("extra_ranges")) ranges.push(...get("extra_ranges").split(","));
    return { name, file: path.resolve(opts.root || ".", get("elf").replace(/\\/g, "/")), ranges };
  });
}

function scan(scanner, job, imports, sites) {
  const run = spawnSync(scanner, [job.file, ...(sites ? ["--sites"] : []), ...job.ranges], {
    encoding: "utf8", windowsHide: true, maxBuffer: 16 * 1024 * 1024
  });
  if (run.error || run.status !== 0)
    throw Error(job.name + ": " + (run.error?.message || run.stderr.trim() || "image scan failed"));
  const image = { name: job.name, gaps: [] };
  if (sites) image.sites = [];
  for (const row of run.stdout.trimEnd().split(/\r?\n/)) {
    const [tag, a, b, c, d, e] = row.split("\t");
    switch (tag) {
      case "module": image.module = a === "1"; break;
      case "import":
        if (!/^[\w.-]+$/.test(a) || !/^0x[\da-fA-F]{8}$/.test(b)) throw Error("Invalid library or NID");
        imports.add(key(a, b.slice(2)));
        break;
      case "scan": Object.assign(image, { ranges: a, words: Number(b), syscalls: Number(c) }); break;
      case "site":
        if (e !== "0" && e !== "1") throw Error("Missing text classification. Rebuild psp_audit_image.");
        image.sites.push({ pc: a, mnemonic: b, opcode: Number(c), selector: Number(d), likelyText: e === "1" });
        break;
      case "gap": {
        const count = Number(b), likelyText = Number(d);
        if (!Number.isInteger(count) || count < 1 || !Number.isInteger(likelyText) ||
            likelyText < 0 || likelyText > count || !/^0x[\da-fA-F]{8}$/.test(e))
          throw Error("Invalid text count. Rebuild psp_audit_image.");
        image.gaps.push({ mnemonic: a, count, first: c, likelyText,
          review: count - likelyText, firstReview: count === likelyText ? null : e });
        break;
      }
      default: throw Error("Unexpected scanner output for " + job.name);
    }
  }
  if (!image.words || image.module === undefined) throw Error("Incomplete scan of " + job.name);
  if (sites && (image.sites.length !== image.gaps.reduce((n, gap) => n + gap.count, 0) ||
      image.sites.filter(s => s.likelyText).length !== image.gaps.reduce((n, gap) => n + gap.likelyText, 0)))
    throw Error("Site count mismatch for " + job.name + ". Rebuild psp_audit_image.");
  return image;
}

// The generator can reject an otherwise decodable instruction, including
// one in a branch's delay slot. Audit the output independently of the ELF.
function generatedTraps(dir, sites) {
  const images = [];
  const totals = { calls: 0, pcs: 0, guards: 0 };
  const reasons = new Map();
  for (const registry of [...walk(dir, /^generated_registry\.cpp$/)].sort()) {
    const folder = path.dirname(registry);
    const name = path.relative(dir, folder).split(path.sep).join("/") || ".";
    const units = fs.readdirSync(folder, { withFileTypes: true })
      .filter(f => f.isFile() && /^generated_unit_\d+\.cpp$/.test(f.name));
    const table = clean(fs.readFileSync(registry, "utf8"));
    const expected = new Set([...table.matchAll(/\bregister_generated_unit_(\d+)\(runtime\)/g)]
      .map(m => "generated_unit_" + m[1].padStart(4, "0") + ".cpp"));
    const empty = /\bvoid register_\w+\(Runtime &runtime\)\s*\{\s*\}/.test(table);
    const mismatch = units.length !== expected.size || units.some(u => !expected.has(u.name));
    if ((expected.size || empty) ? mismatch : !units.length)
      throw Error("Missing or stale generated units beside " + registry);
    const byPc = new Map();
    let calls = 0, guards = 0;
    for (const unit of units) {
      const file = path.join(folder, unit.name);
      const source = clean(fs.readFileSync(file, "utf8"), /^"[^"()\\\n]+"$/);
      for (const match of source.matchAll(/\brt\.unsupported\s*\(([^;]*)\)\s*;/g)) {
        const args = match[1];
        if (/^ctx\.pc,\s*0u,\s*"invalid internal function entry"$/.test(args)) {
          guards++;
          continue;
        }
        const fixed = /^(0x[\da-f]{8})u,\s*(0x[\da-f]{8})u,\s*"([^"]+)"$/i.exec(args);
        if (!fixed) throw Error("Unrecognized unsupported call in " + file);
        const pc = "0x" + fixed[1].slice(2).toUpperCase();
        const word = "0x" + fixed[2].slice(2).toUpperCase();
        const reason = fixed[3];
        const group = byPc.get(pc) || [];
        if (group.some(s => s.word !== word)) throw Error("Conflicting instructions at " + name + " " + pc);
        let site = group.find(s => s.reason === reason);
        if (!site) {
          site = { pc, word, reason, copies: 0 };
          group.push(site);
          byPc.set(pc, group);
          reasons.set(reason, (reasons.get(reason) || 0) + 1);
        }
        site.copies++;
        calls++;
      }
    }
    const image = { name, units: units.length, calls, pcs: byPc.size, guards };
    if (sites) image.sites = [...byPc.keys()].sort().flatMap(pc => byPc.get(pc));
    images.push(image);
    for (const field of Object.keys(totals)) totals[field] += image[field];
  }
  return { ...totals, reasons: Object.fromEntries([...reasons].sort()), images };
}

function audit(opts) {
  if (!opts.host?.length || [opts.generated, opts.jobs, opts.elf].filter(Boolean).length !== 1 ||
      (opts.range && !opts.elf) || (opts.segments && (!opts.elf || opts.range)) ||
      (opts.root && !opts.jobs) || (opts.generated && opts.scanner) || (opts.codegen && !opts.generated))
    throw Error(usage);
  const ids = opts.generated ? generatedImports(opts.generated) : new Set();
  const images = [];
  const warnings = [];
  if (!opts.generated) {
    const scanner = path.resolve(opts.scanner || "build/psp_audit_image" + (process.platform === "win32" ? ".exe" : ""));
    for (const job of jobs(opts)) images.push(scan(scanner, job, ids, opts.sites));
    if (!images.some(i => i.module)) warnings.push("No PSP module info found. Import coverage is unavailable.");
    if (images.some(i => i.ranges === "segments"))
      warnings.push("Executable segments may include data. Supply explicit code ranges for mixed images.");
  }
  const imports = classify(ids, opts.host);
  const counts = { registered: 0, stub: 0, missing: 0, unknown: 0 };
  for (const item of imports) counts[item.status]++;
  const instructions = images.length ? {
    words: images.reduce((n, i) => n + i.words, 0),
    gaps: images.reduce((n, i) => n + i.gaps.reduce((sum, gap) => sum + gap.count, 0), 0),
    likelyText: images.reduce((n, i) => n + i.gaps.reduce((sum, gap) => sum + gap.likelyText, 0), 0),
    syscalls: images.reduce((n, i) => n + i.syscalls, 0)
  } : null;
  if (instructions) instructions.review = instructions.gaps - instructions.likelyText;
  const report = { counts, imports, instructions, images, warnings };
  if (opts.generated && (opts.codegen || opts.sites)) report.codegen = generatedTraps(opts.generated, opts.sites);
  return report;
}

function printReport(report) {
  const { counts, imports, instructions, images, warnings } = report;
  console.log(imports.length + " distinct imports | " +
    Object.entries(counts).map(([status, n]) => n + " " + status).join(" | "));
  for (const item of imports) {
    if (item.status !== "registered")
      console.log([item.status, item.library, item.nid, item.name || "?", item.source || ""].join("\t"));
  }
  if (instructions) {
    console.log(images.length + " images | " + instructions.words + " words | " +
      instructions.gaps + " decoder candidates | " + instructions.likelyText + " likely text | " +
      instructions.review + " for review | " + instructions.syscalls + " syscalls");
    for (const image of images) {
      for (const site of image.sites || [])
        console.log([image.name, site.pc, site.mnemonic, site.selector, site.likelyText ? "likely text" : "review"].join("\t"));
      for (const gap of image.gaps)
        console.log([image.name, gap.mnemonic, gap.count, "first " + gap.first,
          gap.likelyText + " likely text", gap.review + " for review",
          "first review " + (gap.firstReview || "-")].join("\t"));
    }
  }
  if (report.codegen) {
    const { calls, pcs, guards, reasons, images } = report.codegen;
    console.log(images.length + " images | " + calls + " fixed trap calls | " + pcs + " distinct PCs | " +
      guards + " internal entry guards");
    for (const [reason, count] of Object.entries(reasons)) console.log(count + "\t" + reason);
    for (const image of images) for (const s of image.sites || [])
      console.log([image.name, s.pc, s.word, s.reason, s.copies].join("\t"));
  }
  for (const warning of warnings) console.log("Warning: " + warning);
  console.log("Static evidence only. Registrations may be partial. Scanned words may include data.");
}

try {
  const string = { type: "string" }, multiple = { ...string, multiple: true };
  const flag = { type: "boolean" };
  const { values } = parseArgs({ options: {
    generated: string, codegen: flag, elf: string, jobs: string, root: string, scanner: string,
    range: multiple, segments: flag, host: multiple, sites: flag, json: flag, strict: flag, help: flag
  } });
  if (values.help) console.log(usage);
  else {
    const report = audit(values);
    if (values.json) console.log(JSON.stringify(report, null, 2));
    else printReport(report);
    if (values.strict && (report.counts.missing || report.counts.unknown || report.counts.stub ||
        report.codegen?.pcs || report.instructions?.gaps || report.instructions?.syscalls || report.warnings.length))
      process.exitCode = 1;
  }
} catch (error) {
  console.error(error.message);
  process.exitCode = 2;
}
