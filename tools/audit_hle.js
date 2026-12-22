// Static evidence only. Runtime::invoke_import looks up the library first,
// then the NID. A symbol name alone never supplies a handler.
"use strict";
const fs = require("node:fs");
const path = require("node:path");

function* walk(dir, matches) {
  for (const item of fs.readdirSync(dir, { withFileTypes: true })) {
    const file = path.join(dir, item.name);
    if (item.isDirectory()) yield* walk(file, matches);
    else if (item.isFile() && matches.test(item.name)) yield file;
  }
}

function key(lib, nid) {
  return lib + "::0x" + nid.toUpperCase().padStart(8, "0");
}

// Keep simple string arguments. Mask comments, character literals and strings
// containing example code. Preserve line breaks for diagnostic locations.
function clean(text, keep = /^"[\w.:-]+"$/) {
  return text.replace(/R"([^()\s\\]{0,16})\([\s\S]*?\)\1"|"(?:\\[\s\S]|[^"\\])*"|'(?:\\.|[^'\\\n])*'|\/\/[^\n]*|\/\*[\s\S]*?\*\//g,
    s => keep.test(s) ? s : s.replace(/[^\n]/g, " "));
}

function generatedImports(dir) {
  const imports = new Set();
  let count = 0;
  for (const file of walk(dir, /^generated_registry\.cpp$/)) {
    count++;
    const text = clean(fs.readFileSync(file, "utf8"));
    for (const m of text.matchAll(/\bregister_function\s*\([^;]*?,\s*"([\w.-]+)::0x([\da-fA-F]{8})"\s*\)/g))
      imports.add(key(m[1], m[2]));
  }
  if (!count || !imports.size) throw Error("No generated registry imports found in " + dir);
  return imports;
}

function readHost(dirs) {
  const names = new Map(), handlers = new Map();
  const root = path.join(__dirname, "..");
  for (const m of fs.readFileSync(path.join(root, "configs/nids.csv"), "utf8")
    .matchAll(/^([\w.-]+),0x([\da-fA-F]{8}),(\w+)/gm)) names.set(key(m[1], m[2]), m[3]);

  function readNames(text) {
    for (const m of text.matchAll(/\b(?:add|\w+_NID)\s*\(\s*"([\w.-]+)"\s*,\s*0x([\da-fA-F]{1,8})[uU]?\s*,\s*"(\w+)"/g))
      names.set(key(m[1], m[2]), m[3]);
  }
  readNames(clean(fs.readFileSync(path.join(root, "src/nid_registry.cpp"), "utf8")));
  for (const dir of dirs) {
    let files = 0;
    for (const file of walk(dir, /\.(?:cpp|cc|hpp|h|inc|inl)$/)) {
      files++;
      const text = clean(fs.readFileSync(file, "utf8"));
      readNames(text);
      const lines = [0];
      for (let i = 0; i < text.length; i++) if (text[i] === "\n") lines.push(i + 1);
      function record(lib, nid, offset, stub = false) {
        const id = key(lib, nid);
        // Keep a concrete binding in preference to an offline fallback.
        if (stub && handlers.has(id)) return;
        let line = 1, end = lines.length;
        while (line < end) {
          const mid = Math.floor((line + end) / 2);
          if (lines[mid] <= offset) line = mid + 1;
          else end = mid;
        }
        handlers.set(id, { status: stub ? "stub" : "registered",
          source: path.relative(root, file).split(path.sep).join("/") + ":" + line });
      }
      // Ordinary calls and compact range-for lists of NIDs.
      for (const m of text.matchAll(/(?:\.|->)register_hle\s*\(\s*"([\w.-]+)"\s*,\s*0x([\da-fA-F]{1,8})[uU]?\s*,/g))
        record(m[1], m[2], m.index);
      for (const m of text.matchAll(/\bfor\s*\([^(){}:]*?(?:std::)?\w+\s+(\w+)\s*:\s*\{([^{}]+)\}\s*\)\s*\{?\s*\w+(?:\.|->)register_hle\s*\(\s*"([\w.-]+)"\s*,\s*\1\s*,/g)) {
        for (const entry of m[2].split(",")) {
          const nid = /^\s*0x([\da-fA-F]{1,8})[uU]?\s*$/.exec(entry);
          if (nid) record(m[3], nid[1], m.index);
        }
      }
      // A named {library,nid} array counts only with a matching registration
      // loop. kUnavailable* and kStub* explicitly denote fallback tables.
      for (const m of text.matchAll(/\bfor\s*\([^(){}]*?\b(\w+)\s*:\s*(\w+)\s*\)\s*\{?\s*\w+(?:\.|->)register_hle\s*\(\s*\1\.library\s*,\s*\1\.nid\s*,/g)) {
        const table = new RegExp("\\b" + m[2] + "\\s*\\[\\s*\\]\\s*=\\s*\\{([^;]*)\\}\\s*;").exec(text);
        if (!table) continue;
        for (const row of table[1].matchAll(/\{\s*"([\w.-]+)"\s*,\s*0x([\da-fA-F]{1,8})[uU]?\s*\}/g))
          record(row[1], row[2], m.index, /^k(?:Unavailable|Stub)/.test(m[2]));
      }
    }
    if (!files) throw Error("No host sources in " + dir);
  }
  return { names, handlers };
}

function classify(imports, dirs) {
  const { names, handlers } = readHost(dirs);
  return [...new Set(imports)].sort().map(id => {
    const [library, nid] = id.split("::");
    const name = names.get(id) || null;
    return { library, nid, name, ...(handlers.get(id) || { status: name ? "missing" : "unknown" }) };
  });
}

module.exports = { classify, clean, generatedImports, key, walk };
