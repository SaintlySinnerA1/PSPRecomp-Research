#!/usr/bin/env node
// ULUS-10391. Attribute projection calls by the resident image and the
// guest return address. A camera override is logged only once per caller.
"use strict";
const { parseArgs } = require("node:util");
const { loadCorpus } = require("../tests/mapped");
const { readRun, update } = require("./camera_evidence");

const builder = 0x088144b4, mainReturn = 0x088145dc;
const hex = n => "0x" + n.toString(16).toUpperCase().padStart(8, "0");

function inventory(images) {
  const sites = [];
  for (const { name, region, start, code } of images) {
    for (let i = 0; i < code.length; i += 4) {
      // JAL and its delay slot. The guest links to the following instruction.
      if (code.readUInt32LE(i) !== (0x0c000000 | builder >>> 2)) continue;
      const owner = ["task", "sub"][region];
      if (!owner || !name.endsWith("_" + owner) || i < 24 || i + 8 > code.length)
        throw Error("Unexpected projection site in " + name);
      const word = relative => code.readUInt32LE(i + relative);
      // The pinned images either build 50 degrees in v0 then transfer
      // to f12, or move a previously loaded f23 in the delay slot.
      const immediate = word(4) === 0x44826000 ? -20 : word(-4) === 0x44826000 ? -24 : null;
      let source;
      if (immediate !== null && word(immediate) === 0x3c023f5f && word(immediate + 4) === 0x344266f4)
        source = "literal";
      else if (word(4) === 0x4600bb06) source = "f23";
      else throw Error("Unreviewed angle source at " + hex(start + i));
      sites.push({ image: name, owner, call: hex(start + i), ra: hex(start + i + 8), source });
    }
  }
  return sites.sort((a, b) => a.ra.localeCompare(b.ra));
}

function trace(sites, { tag, stop, lines }) {
  const owners = new Map(), resident = new Set(), found = new Map();
  const main = { trace: 0, chain: 0 };
  let total = null, records = 0, chained = 0, frames = 0;
  function record(ra, source, frame) {
    if (ra === hex(mainReturn) && source !== "override") { main[source]++; return; }
    const matches = sites.filter(s => s.ra === ra && owners.get(s.owner) === s.image);
    if (matches.length !== 1) throw Error("Unknown or nonresident projection caller " + ra);
    const site = matches[0];
    let hit = found.get(site);
    if (!hit) {
      hit = { image: site.image, ra, trace: 0, chain: 0, stages: new Set() };
      found.set(site, hit);
    }
    const stage = owners.get("stage");
    if (stage) hit.stages.add(stage);
    if (source === "override") {
      if (hit.override || frame > stop) throw Error("Invalid projection override at " + ra);
      hit.override = { frame, stage, task: owners.get("task") };
    } else hit[source]++;
  }
  // A failed chain attempt can be followed by an ordinary dispatch
  // for the very same call. Never add these as unique executions.
  for (const line of lines) {
    if (line.startsWith("[ovl]")) {
      update(owners, line);
      for (const site of sites) if (owners.get(site.owner) === site.image) resident.add(site.image);
    }
    if (/^\[camera\] vblank=\d+ drawn: camera .* fov \d+\.\d+$/.test(line)) frames++;
    if (/^\[camera\].*a projection of its own/.test(line)) {
      const m = /^\[camera\] vblank (\d+): a projection of its own at (0x[\dA-F]{8})$/.exec(line);
      if (!m) throw Error("Malformed projection override");
      record(m[2], "override", Number(m[1]));
    }
    if (line.startsWith("[trace-pc] " + hex(builder) + " ")) {
      if (total !== null) throw Error("Dispatch after projection count summary");
      const m = / sp=0x[\dA-F]{8} ra=(0x[\dA-F]{8})\b/.exec(line);
      if (!m) throw Error("Missing dispatch return address");
      record(m[1], "trace");
      records++;
    }
    if (line.startsWith("[count-pc] pc=" + hex(builder) + " ")) {
      const count = / hits=(\d+)$/.exec(line);
      if (total !== null) throw Error("Repeated or misplaced count summary");
      if (count) total = Number(count[1]);
      else {
        const m = / hit=(\d+) .* ra=(0x[\dA-F]{8})$/.exec(line);
        if (!m || Number(m[1]) <= chained) throw Error("Invalid chained projection record");
        chained = Number(m[1]);
        record(m[2], "chain");
        records++;
      }
    }
  }
  if (total !== null && (!Number.isSafeInteger(total) || total < records || total < chained))
    throw Error("Inconsistent projection counters");
  if (!frames && !found.size && !records && total === null) throw Error("No projection diagnostics");
  const hits = [...found.values()].map(h => ({ ...h, stages: [...h.stages] }));
  return { tag, stop, resident: [...resident], frames, total, main,
    unattributed: total === null ? null : total - records, hits };
}

function coverage(sites, runs) {
  const results = runs.map(run => trace(sites, run));
  const rows = sites.map(site => {
    const loaded = [], observed = [], overridden = [];
    for (const r of results) {
      if (r.resident.includes(site.image)) loaded.push(r.tag);
      const hit = r.hits.find(h => h.ra === site.ra && h.image === site.image);
      if (hit) observed.push(r.tag);
      if (hit?.override) overridden.push(r.tag);
    }
    return { ...site, loaded, observed, overridden };
  });
  return { candidates: rows.length, observed: rows.filter(r => r.observed.length).length,
    overridden: rows.filter(r => r.overridden.length).length, sites: rows, runs: results };
}

function audit(work, dir, tags) {
  const sites = inventory(loadCorpus(work));
  if (sites.length !== 7) throw Error("Expected seven reviewed overlay sites");
  if (new Set(tags.map(t => t.toLowerCase())).size !== tags.length) throw Error("Duplicate run");
  return coverage(sites, tags.map(tag => readRun(dir, tag)));
}

module.exports = { inventory, trace, coverage, audit };
if (require.main === module) {
  try {
    const { positionals: [work, dir, ...tags], values: v } = parseArgs({ allowPositionals: true,
      options: { "require-all": { type: "boolean" }, "require-site": { type: "string" } } });
    const required = v["require-site"];
    if (!work || (dir && !tags.length) || ((v["require-all"] || required !== undefined) && !dir))
      throw Error("Expected WORK [RUNS TAG ... [--require-all] [--require-site RA]]");
    const result = audit(work, dir, tags);
    if (required !== undefined) {
      const site = result.sites.find(s => s.ra === required);
      if (!site) throw Error("Unknown projection return address " + required);
      if (!site.observed.length) {
        console.error("Missing projection return address " + required);
        process.exitCode = 1;
      }
    }
    console.log(JSON.stringify(result, null, 2));
    if (v["require-all"] && result.observed !== result.candidates) process.exitCode = 1;
  } catch (e) { console.error(e.message); process.exitCode = 2; }
}
