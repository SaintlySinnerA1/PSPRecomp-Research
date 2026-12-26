"use strict";
// Controller-only reproductions of the #33 probes. Map numbers describe
// the selected quest. The reporter independently checks the camp and route.
const fs = require("node:fs");
const path = require("node:path");
const { digest } = require("../../../tools/function_map");

function quest(map, cleared, card, camp) {
  return (stop, walk, blocked = false) => ({
    map, save: "save_cleared" + cleared, card, camp, stop, walk, blocked
  });
}
const jungle = quest(6, 11, 12, 110), volcano = quest(5, 36, 1, 161);
const nightJungle = quest(20, 11, 10, 1), nightVolcano = quest(19, 36, 10, 58);
const cases = {
  jungshort: jungle(23000, "x114;x113;x120;x113"),
  walkj: jungle(27000, "x111;x112;x113;x120;x113"),
  walkv: volcano(27000, "x162;x163;x168;x169;x167;x169;x168"),
  voleast: volcano(30000, "x162;x166;x167;x169;x168;x169;x167"),
  volwest: volcano(32000, "x164;x165;x166;x167;x169;x168;x169;x167"),
  volmiddle: volcano(30000, "x162;x166;x163;x168;x169;x168"),
  cliff162: volcano(25500, "x162;g7200,7460;c7200,6000;x163;x168;x169;x168"),
  cliff167: volcano(25500, "x162;x166;x167;9200,12400;c9200,11000;g11500,9000;x169;x167"),
  // The last x token is an intentional request for an absent exit.
  noj: nightJungle(23000, "x2;x3;x4;x120", true),
  nojump: nightVolcano(26000, "x61;x62;x63;x64;x169", true),
  nov: nightVolcano(23000, "x59;x60;x65;x169", true)
};

function select(names) {
  if (!names.length) return Object.keys(cases);
  for (const name of names) if (!Object.hasOwn(cases, name)) throw Error("Unknown case " + name);
  if (new Set(names).size !== names.length) throw Error("Duplicate case");
  return names;
}

function plan(name) {
  const c = cases[name];
  const read = file => fs.readFileSync(path.join(__dirname, file), "utf8").trim();
  const buttons = read("monoblos_buttons.txt").split(";");
  const shift = (c.card - 6) * 80;
  const first = buttons.findIndex(b => b === "7300:0x20");
  const last = buttons.findIndex(b => b === "7780:0x4000");
  const walk = read("monoblos_walk.txt");
  if (first < 0 || last !== first + 5 || !walk.includes("u10480")) throw Error("Unexpected quest script");
  const down = Array.from({ length: c.card - 1 }, (_, i) => (7300 + 80 * i) + ":0x20");
  const tail = buttons.slice(last).map(b => b.replace(/^\d+/, t => Number(t) + shift));
  const input = {
    ...c, buttons: [...buttons.slice(0, first), ...down, ...tail].join(";"),
    script: walk.replace("u10480", "u" + (10480 + shift)) + ";u13000;" + c.walk,
    env: { PSPRECOMP_WALK_CAMERA: "89CBD04", PSPRECOMP_MHFU_LOG_POS: "30", PSPRECOMP_MHFU_HUNTER_HP: "max",
      PSPRECOMP_WINDOW: "0", PSPRECOMP_HOST_INPUT: "0", PSPRECOMP_AUDIO: "0" }
  };
  return { name, ...input, signature: digest(JSON.stringify(input)) };
}

// Fingerprint the input save, including relative names, before the harness
// makes its throwaway copy. No save bytes or absolute paths in the report.
function saveDigest(dir) {
  const files = [];
  function visit(folder) {
    for (const item of fs.readdirSync(folder, { withFileTypes: true })) {
      const file = path.join(folder, item.name);
      if (item.isDirectory()) visit(file);
      else if (item.isFile()) files.push([path.relative(dir, file), digest(fs.readFileSync(file))]);
      else throw Error("Unexpected save entry " + item.name);
    }
  }
  visit(dir);
  if (!files.length) throw Error("Empty regression save");
  return digest(JSON.stringify(files.sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0)));
}

module.exports = { cases, select, plan, saveDigest };
if (require.main === module) {
  const [dir, ...names] = process.argv.slice(2);
  console.log(JSON.stringify(select(names).map(name => {
    const p = plan(name);
    return { ...p, saveHash: saveDigest(path.join(dir, p.save)) };
  })));
}
