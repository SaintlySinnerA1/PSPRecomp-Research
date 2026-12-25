#!/usr/bin/env node
// Offline, profile-specific area routing for ULUS-10391. Keep graph identity
// (quest selector, stage) even when two maps share the same stage image.
"use strict";
const { parseArgs } = require("node:util");
const { loadCorpus } = require("../tests/mapped");
const { mainWords, stageInfo } = require("./stage_exits");
const { readMaps } = require("./stage_usage");

function pads(stage, key) {
  let name = "exits", count = stage.exits;
  if (stage.choices.length) {
    const choice = stage.choices.find(c => c.key === key);
    if (!choice) throw Error("Unknown exit selector for stage " + stage.id);
    name = "selector " + key;
    count = choice.count;
  }
  if (!count) return [];
  const bytes = stage.lists.find(l => l.name === name)?.bytes;
  if (bytes?.length !== count * 52) throw Error("Wrong exit list length");
  return Array.from({ length: count }, (_, index) => {
    const off = index * 52, to = bytes.readUInt16LE(off), flag = bytes.readUInt16LE(off + 2);
    const f = i => bytes.readFloatLE(off + i);
    const xyz = i => [f(i), f(i + 4), f(i + 8)];
    const position = xyz(4), radius = f(16), height = f(20), arrival = xyz(36);
    if (!to || to > 266 || flag > 1 || ![...position, ...arrival, radius, height].every(Number.isFinite) ||
        radius <= 0 || height <= 0) throw Error("Invalid exit record");
    return { index, to, flag, position, radius, height, arrival };
  });
}

function search(areas, from) {
  const links = new Map(areas.map(a => [a.id, a.links]));
  if (!links.has(from)) throw Error("Start outside graph");
  const parent = new Map([[from, null]]), queue = [from];
  for (const id of queue) {
    for (const { to } of links.get(id)) {
      if (parent.has(to)) continue;
      parent.set(to, id);
      queue.push(to);
    }
  }
  return parent;
}

function graph(key, ids, stages) {
  const members = new Set(ids), camp = ids[0], excluded = [];
  if (!key || !ids.length || members.size !== ids.length) throw Error("Invalid quest map");
  const areas = ids.map(id => {
    const stage = stages.get(id);
    if (!stage) throw Error("Missing stage " + id);
    const links = new Map();
    for (const pad of pads(stage, key)) {
      const { to } = pad;
      if (pad.flag || !members.has(to)) {
        excluded.push({ from: id, reason: pad.flag ? "flagged" : "outside", ...pad });
        continue;
      }
      if (!links.has(to)) links.set(to, { to, pads: [] });
      links.get(to).pads.push(pad);
    }
    return { id, links: [...links.values()] };
  });
  const reached = search(areas, camp);
  return { key, camp, areas, unreached: ids.filter(id => !reached.has(id)), excluded };
}

// NPCs use only rooms reachable from camp. Remove camp itself before
// searching so routes between two areas cannot cut through it.
function fieldAreas({ areas, camp, unreached }) {
  const omit = new Set([camp, ...unreached]);
  return areas.filter(a => !omit.has(a.id)).map(({ id, links }) =>
    ({ id, links: links.filter(l => !omit.has(l.to)) }));
}

function route(areas, from, to, avoid = []) {
  const blocked = new Set(avoid);
  const active = areas.map(({ id, links }) => ({
    id, links: links.filter(l => !blocked.delete(id + "-" + l.to))
  }));
  if (blocked.size) throw Error("Unknown directed link " + [...blocked].join(", "));
  const parent = search(active, from);
  if (!areas.some(a => a.id === to)) throw Error("Destination outside graph");
  if (!parent.has(to)) return null;
  const ids = [];
  for (let id = to; id !== null; id = parent.get(id)) ids.push(id);
  ids.reverse();
  return { ids, walk: ids.slice(1).map(id => "x" + id).join(";") };
}

function inspect(work, boot) {
  const word = mainWords(boot), images = loadCorpus(work);
  const rows = readMaps(images.find(i => i.name === "game_sub"));
  const stages = new Map();
  for (const image of images.filter(i => i.region === 3)) {
    const stage = stageInfo(image, word);
    stages.set(stage.id, stage);
  }
  if (stages.size !== 267) throw Error("Incomplete stage inventory");
  const maps = [];
  for (const [key, ids] of rows.entries()) if (key && ids.length) maps.push(graph(key, ids, stages));
  const listed = new Set(rows.flat());
  const summary = { maps: maps.length, stages: new Set(rows.slice(1).flat()).size,
    lobby: rows[0], empty: rows.flatMap((ids, i) => ids.length ? [] : [i]),
    unlisted: [...stages.keys()].filter(id => !listed.has(id)).sort((a, b) => a - b),
    areas: 0, reached: 0, links: 0, pads: 0, flagged: 0, outside: [] };
  for (const map of maps) {
    summary.areas += map.areas.length;
    summary.reached += map.areas.length - map.unreached.length;
    for (const area of map.areas) {
      summary.links += area.links.length;
      for (const link of area.links) summary.pads += link.pads.length;
    }
    for (const { from, to, reason } of map.excluded) {
      if (reason === "flagged") summary.flagged++;
      else summary.outside.push({ key: map.key, from, to });
    }
  }
  return { summary, maps };
}

module.exports = { pads, graph, fieldAreas, route, inspect };

if (require.main === module) {
  try {
    const { positionals, values: v } = parseArgs({ allowPositionals: true, options: {
      map: { type: "string" }, from: { type: "string" }, to: { type: "string" },
      avoid: { type: "string", multiple: true }, field: { type: "boolean" }, json: { type: "boolean" }
    } });
    const routing = v.to !== undefined;
    if (positionals.length !== 2 || ((routing || v.field) && v.map === undefined) ||
        ((v.avoid || v.from !== undefined) && !routing) || (v.field && routing && v.from === undefined) ||
        [v.map, v.from, v.to].some(n => n !== undefined && !/^\d+$/.test(n)))
      throw Error("Expected WORK BOOT.BIN [--map N [--field] [[--from ID] --to ID [--avoid A-B]]] [--json]");
    const world = inspect(...positionals);
    let result = v.json ? world : world.summary;
    if (v.map !== undefined) {
      const map = world.maps.find(m => m.key === Number(v.map));
      if (!map) throw Error("Unknown or non-quest map");
      const areas = v.field ? fieldAreas(map) : map.areas;
      if (routing) {
        const from = Number(v.from ?? map.camp), to = Number(v.to);
        const path = route(areas, from, to, v.avoid);
        result = { key: map.key, from, to, path };
        if (!path) process.exitCode = 1;
      } else {
        const links = Object.fromEntries(areas.map(a => [a.id, a.links.map(l => l.to)]));
        result = v.json ? { ...map, areas } : { key: map.key, camp: map.camp, unreached: map.unreached, links };
      }
    }
    console.log(JSON.stringify(result, null, 2));
  } catch (e) { console.error(e.message); process.exitCode = 2; }
}
