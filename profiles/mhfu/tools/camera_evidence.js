"use strict";
// The camera scenarios run either on the swapchain (regress.ps1) or
// headless. Accept exactly one complete path for a pinned US v1.01 run.
const fs = require("node:fs");
const path = require("node:path");
const { image } = require("../tests/scenes");

function validate(out, err, expected) {
  const lines = err.split(/\r?\n/);
  const all = [...out.split(/\r?\n/), ...lines];
  function one(prefix) {
    const records = all.filter(l => l.startsWith(prefix));
    if (records.length !== 1) throw Error("Expected one " + prefix + " record");
    return records[0].slice(prefix.length).trim();
  }
  if (one("SHA-256:") !== image || all.some(l =>
    /missing (?:HLE import|AOT)|guest error|native error|lua error|device removed/i.test(l)))
    throw Error("Wrong boot image or runtime fault");
  const stop = Number(/^VBlank diagnostic stop at (\d+)$/.exec(one("Runtime stopped:"))?.[1]);
  const count = /^swapchain=(\d+) software=(\d+) software_after_gpu=0\b/.exec(one("[present-census]"));
  if (!Number.isSafeInteger(stop) || stop < 1 || (expected !== undefined && stop !== expected) ||
      !count || Math.max(+count[1], +count[2]) !== stop || Math.min(+count[1], +count[2]) !== 0)
    throw Error("Unexpected stop or present count");
  if (one("GE backend active:") !== "directx12" || one("GE backend requested:") !== "directx12" ||
      !one("[ge-async-summary]").startsWith("submitted=" + stop + " completed=" + stop + " "))
    throw Error("Expected complete DX12 work");
  return { lines, stop, presentation: +count[1] ? "swapchain" : "headless" };
}

function readRun(dir, tag, expected) {
  if (!/^[\w-]+$/.test(tag)) throw Error("Bad run name");
  const read = ext => fs.readFileSync(path.join(dir, tag + ext), "utf8");
  return { tag, ...validate(read(".out"), read(".err"), expected) };
}

// Reused addresses are meaningful only with the matching resident overlay.
function update(owners, line) {
  if (!line.startsWith("[ovl]")) return;
  const m = /^\[ovl\] (\w+): (-|\w+) -> (\w+)$/.exec(line);
  const patterns = new Map([["stage", /^stage\d{3}$/], ["em", /^em\d{2}$/],
    ["task", /^\w+_task$/], ["sub", /^\w+_sub$/]]);
  if (!m || (owners.get(m[1]) ?? "-") !== m[2] || !patterns.get(m[1])?.test(m[3]))
    throw Error("Broken overlay history " + line);
  owners.set(m[1], m[3]);
}
module.exports = { validate, readRun, update };
