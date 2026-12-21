// Make a disposable, instrumented copy of a single generated image.
// Never edit the input or print game code. See docs/COMPATIBILITY_AUDIT.md.
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const read = file => fs.readFileSync(file, "utf8");

function checkSites(image) {
  if (!image || !image.sites?.length) throw Error("Select an image with gaps from a --sites JSON report");
  const sites = new Map();
  for (const { pc, opcode, selector } of image.sites) {
    if (!/^0x[0-9A-F]{8}$/.test(pc) || sites.has(pc)) throw Error("Invalid or duplicate site");
    sites.set(pc, { opcode, selector, copies: 0 });
  }
  return sites;
}

function mark(text, sites) {
  // Each conditional delay slot keeps its original control flow. The comma
  // expression runs only if the generated unsupported call itself executes.
  let hits = 0;
  text = text.replace(/\brt\.unsupported\((0x[\dA-F]{8})u,\s*(0x[\dA-F]{8})u,/gi,
    (call, address, raw) => {
      const pc = "0x" + address.slice(2).toUpperCase();
      const site = sites.get(pc);
      if (!site) return call;
      const opcode = Number(raw) >>> 26;
      const selector = opcode === 0 ? Number(raw) & 63 : (Number(raw) >>> 16) & 1023;
      if (opcode !== site.opcode || selector !== site.selector)
        throw Error("Scanner and generated opcode differ at " + pc);
      site.copies++;
      hits++;
      return 'std::fprintf(stderr, "[gap-probe] hit ' + pc + '\\n"), ' + call;
    });
  if (!hits) return text;
  // Positive controls: the containing unit and nearby compiled labels can
  // run even when the branch leading to a trap is never taken.
  function once(tag) {
    return '\n    { static const bool seen = (std::fprintf(stderr, "[gap-probe] ' +
      tag + '\\n"), true); (void)seen; }';
  }
  const nearby = new Set();
  for (const pc of sites.keys())
    for (let delta = -32; delta <= 32; delta += 4) nearby.add(Number(pc) + delta);
  text = text.replace(/^L_([\dA-F]{8}):/gmi, (label, hex) =>
    nearby.has(parseInt(hex, 16)) ? label + once("label 0x" + hex) : label);
  const entry = /void (\w+_entry)\([^{};]*\) \{/;
  if (!entry.test(text)) throw Error("Unrecognised generated unit entry");
  return "#include <cstdio>\n" + text.replace(entry, (s, name) => s + once("unit " + name));
}

function prepare(report, name, source, dest) {
  const image = JSON.parse(read(report)).images.find(i => i.name === name);
  const sites = checkSites(image);
  const files = fs.readdirSync(source, { withFileTypes: true })
    .filter(e => e.isFile() && /^generated_(?:unit_\d+\.cpp|registry\.cpp|units\.hpp)$/.test(e.name));
  if (!files.some(f => f.name === "generated_registry.cpp") ||
      !files.some(f => f.name === "generated_units.hpp")) throw Error("Incomplete generated image");
  fs.mkdirSync(dest); // refuse an existing destination, including the input
  for (const { name: file } of files) {
    const input = path.join(source, file), output = path.join(dest, file);
    if (file.startsWith("generated_unit_"))
      fs.writeFileSync(output, mark(read(input), sites), { flag: "wx" });
    else fs.copyFileSync(input, output, fs.constants.COPYFILE_EXCL);
  }
  const emitted = [...sites.values()].filter(s => s.copies).length;
  if (!emitted) throw Error("No matching trap sites. Check the selected image and corpus.");
  fs.writeFileSync(path.join(dest, "gap-sites.json"), JSON.stringify({
    image: name, sites: Object.fromEntries(sites)
  }, null, 2), { flag: "wx" });
  console.log(name + ": " + emitted + " of " + sites.size + " sites have explicit AOT traps");
}

// Only "hit" is positive evidence. A unit or label marker checks that
// the probes are active and can never stand in for a trap.
function summarize(manifest, logs) {
  if (!logs.length) throw Error("Supply at least one stderr log");
  const { image, sites } = manifest;
  const units = new Set(), labels = new Set(), hits = new Set();
  for (const file of logs) {
    const text = read(file);
    if (!text.includes("[gap-probe] unit ")) throw Error("No active probe marker in " + file);
    for (const m of text.matchAll(/\[gap-probe\] (unit|label|hit) (\w+)/g)) {
      const [, kind, value] = m;
      if (kind === "unit") units.add(value);
      else if (kind === "label") labels.add(value);
      else {
        if (!sites[value]?.copies) throw Error("Hit outside selected image manifest in " + file);
        hits.add(value);
      }
    }
  }
  const emitted = Object.values(sites).filter(s => s.copies).length;
  return { image, logs: logs.length, units: units.size, labels: labels.size,
    emitted, withoutTrap: Object.keys(sites).length - emitted, hits: [...hits].sort() };
}

if (require.main === module) {
  try {
    if (process.argv[2] === "--summarize") {
      const report = summarize(JSON.parse(read(process.argv[3])), process.argv.slice(4));
      console.log(JSON.stringify(report, null, 2));
    } else if (process.argv.length !== 6)
      throw Error("Usage: node tools/probe_decoder_gaps.js <report.json> <image> <generated-dir> <new-dir>");
    else prepare(...process.argv.slice(2));
  } catch (e) {
    console.error(e.message);
    process.exitCode = 2;
  }
}
module.exports = { mark, checkSites, prepare, summarize };
