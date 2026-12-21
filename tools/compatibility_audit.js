#!/usr/bin/env node
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { spawnSync } = require("node:child_process");
const { parseArgs } = require("node:util");
const { classify, generatedImports, key } = require("./audit_hle");

const usage = [
  "node tools/compatibility_audit.js --host DIR [--host DIR ...] [--json] [--strict] [--sites]",
  "  --generated DIR                         generated registries (imports only)",
  "  --elf FILE [--range LO:HI ...]           decrypted ELF/PRX",
  "  --jobs FILE [--root DIR]                jobs.tsv with per-image addresses",
  "  --scanner FILE                          path to psp_audit_image for ELF/jobs",
  "Choose one input. Hex ranges are end-exclusive. See docs/COMPATIBILITY_AUDIT.md."
].join("\n");

function jobs(opts) {
  if (opts.elf) return [{ name: path.basename(opts.elf), file: opts.elf, ranges: opts.range || [] }];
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
  const run = spawnSync(scanner, [job.file, ...(sites ? ["--sites"] : []), ...job.ranges], { encoding: "utf8", windowsHide: true });
  if (run.error || run.status !== 0)
    throw Error(job.name + ": " + (run.error?.message || run.stderr.trim() || "image scan failed"));
  const image = { name: job.name, gaps: [] };
  if (sites) image.sites = [];
  for (const row of run.stdout.trimEnd().split(/\r?\n/)) {
    const [tag, a, b, c, d] = row.split("\t");
    switch (tag) {
      case "module": image.module = a === "1"; break;
      case "import":
        if (!/^[\w.-]+$/.test(a) || !/^0x[\da-fA-F]{8}$/.test(b)) throw Error("Invalid library or NID");
        imports.add(key(a, b.slice(2)));
        break;
      case "scan": Object.assign(image, { ranges: a, words: Number(b), syscalls: Number(c) }); break;
      case "site": image.sites.push({ pc: a, mnemonic: b, opcode: Number(c), selector: Number(d) }); break;
      case "gap": image.gaps.push({ mnemonic: a, count: Number(b), first: c }); break;
      default: throw Error("Unexpected scanner output for " + job.name);
    }
  }
  if (!image.words || image.module === undefined) throw Error("Incomplete scan of " + job.name);
  if (sites && image.sites.length !== image.gaps.reduce((n, gap) => n + gap.count, 0))
    throw Error("Site count mismatch for " + job.name + ". Rebuild psp_audit_image.");
  return image;
}

function audit(opts) {
  if (!opts.host?.length || [opts.generated, opts.jobs, opts.elf].filter(Boolean).length !== 1 ||
      (opts.range && !opts.elf) || (opts.root && !opts.jobs) || (opts.generated && (opts.scanner || opts.sites)))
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
    syscalls: images.reduce((n, i) => n + i.syscalls, 0)
  } : null;
  return { counts, imports, instructions, images, warnings };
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
      instructions.gaps + " decoder gaps | " + instructions.syscalls + " syscalls");
    for (const image of images) {
      for (const site of image.sites || [])
        console.log([image.name, site.pc, site.mnemonic, site.selector].join("\t"));
      for (const gap of image.gaps)
        console.log([image.name, gap.mnemonic, gap.count, "first " + gap.first].join("\t"));
    }
  }
  for (const warning of warnings) console.log("Warning: " + warning);
  console.log("Static evidence only. Registrations may be partial. Scanned words may include data.");
}

try {
  const string = { type: "string" }, multiple = { ...string, multiple: true };
  const flag = { type: "boolean" };
  const { values } = parseArgs({ options: {
    generated: string, elf: string, jobs: string, root: string, scanner: string,
    range: multiple, host: multiple, sites: flag, json: flag, strict: flag, help: flag
  } });
  if (values.help) console.log(usage);
  else {
    const report = audit(values);
    if (values.json) console.log(JSON.stringify(report, null, 2));
    else printReport(report);
    if (values.strict && (report.counts.missing || report.counts.unknown || report.counts.stub ||
        report.instructions?.gaps || report.instructions?.syscalls || report.warnings.length))
      process.exitCode = 1;
  }
} catch (error) {
  console.error(error.message);
  process.exitCode = 2;
}
