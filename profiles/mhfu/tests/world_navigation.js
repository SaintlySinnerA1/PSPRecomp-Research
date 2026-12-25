"use strict";
const assert = require("node:assert/strict");
const { graph, fieldAreas, route, inspect } = require("../tools/world_navigation");

function list(name, destinations) {
  const bytes = Buffer.alloc(destinations.length * 52);
  destinations.forEach((to, i) => {
    const off = i * 52;
    bytes.writeUInt32LE(to, off);
    for (const k of [4, 8, 12, 16, 20, 36, 40, 44]) bytes.writeFloatLE(off + k, off + k);
  });
  return { name, bytes };
}

function stage(id, ...ids) {
  return [id, { id, choices: [], exits: ids.length, lists: [list("exits", ids)] }];
}

const shared = { id: 2, exits: 0, choices: [{ key: 1, count: 1 }, { key: 2, count: 1 }],
  lists: [list("selector 1", [3]), list("selector 2", [1])] };
const stages = new Map([
  stage(1, 2, 2, 4, 0x10005, 6), [2, shared], stage(3, 2), stage(4, 1, 3), stage(5, 2)
]);
const ids = [1, 2, 3, 4, 5], a = graph(1, ids, stages), b = graph(2, ids, stages);
assert.deepEqual(a.unreached, [5]);
assert.deepEqual(a.excluded.map(p => [p.to, p.reason]), [[5, "flagged"], [6, "outside"]]);
assert.equal(a.areas[0].links.length, 2);
const pads = a.areas[0].links[0].pads;
assert.equal(pads.length, 2);
assert.deepEqual(pads[0].position, [4, 8, 12]);
assert.deepEqual(pads[1].arrival, [88, 92, 96]);
assert.deepEqual(route(a.areas, 1, 3), { ids: [1, 2, 3], walk: "x2;x3" });
assert.deepEqual(route(a.areas, 1, 3, ["2-3"]).ids, [1, 4, 3]);
assert.deepEqual(route(a.areas, 3, 2, ["2-3"]).ids, [3, 2]);
assert.equal(route(a.areas, 1, 3, ["2-3", "4-3"]), null);
assert.deepEqual(route(b.areas, 1, 3).ids, [1, 4, 3]);
assert.deepEqual(route(b.areas, 3, 3), { ids: [3], walk: "" });
assert.deepEqual(route(b.areas, 2, 4).ids, [2, 1, 4]);
assert.equal(route(fieldAreas(b), 2, 4), null);
assert.deepEqual(fieldAreas(b).map(area => area.id), [2, 3, 4]);
assert.equal(route(a.areas, 1, 5), null);
assert.deepEqual(route(a.areas, 5, 3).ids, [5, 2, 3]);
assert.throws(() => route(a.areas, 1, 2, ["1-5"]), /Unknown directed/);
assert.throws(() => route(fieldAreas(a), 1, 3), /Start/);
assert.throws(() => route(a.areas, 1, 6), /Destination/);
assert.throws(() => graph(3, ids, stages), /selector/);
assert.throws(() => graph(1, [...ids, 6], stages), /Missing/);
assert.throws(() => graph(1, [...ids, 1], stages), /Invalid/);
shared.lists[0].bytes.writeFloatLE(NaN, 8);
assert.throws(() => graph(1, ids, stages), /record/);
shared.lists[0].bytes = Buffer.alloc(51);
assert.throws(() => graph(1, ids, stages), /length/);

if (process.argv.length > 2) {
  const { summary: s, maps } = inspect(...process.argv.slice(2));
  assert.deepEqual([s.maps, s.stages, s.areas, s.reached, s.links, s.pads, s.flagged],
    [29, 237, 249, 228, 545, 559, 21]);
  assert.deepEqual(s.outside.map(p => [p.key, p.from, p.to]), [[19, 169, 167], [19, 169, 168], [20, 120, 113]]);
  const get = k => maps.find(m => m.key === k);
  for (const [day, night, shared, to] of [[6, 20, 120, 113], [5, 19, 169, 167], [5, 19, 169, 168]]) {
    const d = get(day), n = get(night);
    assert.ok(route(d.areas, d.camp, shared));
    assert.deepEqual(route(d.areas, shared, to).ids, [shared, to]);
    assert.equal(route(n.areas, n.camp, shared), null);
    assert.throws(() => route(n.areas, shared, to), /Destination/);
  }
  assert.deepEqual(route(get(5).areas, 161, 169, ["162-163"]).ids, [161, 162, 166, 167, 169]);
  assert.deepEqual(route(get(14).areas, 128, 127).ids, [128, 127]);
  assert.deepEqual(route(get(15).areas, 128, 127).ids, [128, 125, 127]);
  assert.deepEqual([11, 3].map(k => fieldAreas(get(k)).length), [8, 7]);
  for (const { camp, areas, unreached } of maps) {
    for (const { id, links } of areas) {
      assert.equal(route(areas, camp, id) === null, unreached.includes(id));
      for (const link of links) assert.deepEqual(route(areas, id, link.to).ids, [id, link.to]);
    }
  }
  console.log("World navigation corpus controls passed");
}
