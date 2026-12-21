// Keep the original TSV interface. Use compatibility_audit.js for stub
// classifications, evidence locations, JSON and instruction coverage.
"use strict";
const { classify, generatedImports } = require("./audit_hle");
try {
  const [generated, ...dirs] = process.argv.slice(2);
  if (!dirs.length) throw Error("usage: node tools/missing_imports.js <generated dir> <host dir> [more host dirs...]");
  const imports = classify(generatedImports(generated), dirs);
  const missing = imports.filter(i => i.status === "missing" || i.status === "unknown");
  for (const i of missing) console.log([i.library, i.nid, i.name || "?"].join("\t"));
  console.error(imports.length + " imports, " + missing.length + " without a host registration");
} catch (error) {
  console.error(error.message);
  process.exitCode = 2;
}
