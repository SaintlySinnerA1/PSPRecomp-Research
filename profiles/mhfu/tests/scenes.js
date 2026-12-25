"use strict";
// Expected order across regions matters. The previous owner comes from the
// validated history, never from the manager's assertion about itself.
const start = "demo_task demo_sub cont_task lobby_task game_sub stage139 area139 walk0 ";
// Stable samples at spawn, hand-offs and the destination, independent of
// the other run. Keep intermediate movement in the exact comparison.
const village = { 3720: "139 (11088, -4, 12121)" };
const scenes = {
  hall: {
    async: true, stop: 7000, shots: [5700, 6900],
    route: start + "stage066 area66 stage085 area85",
    checkpoints: { ...village, 4800: "66 (2300, -0, 1200)", 6120: "85 (4322, 5, 5698)",
      6960: "85 (4322, 5, 5698)" }
  },
  quest1: {
    async: true, stop: 28000, shots: [13400, 16590, 18270, 20700, 23600, 24800, 25900, 27350, 27900],
    route: start + "walk1 walk2 walk3 walk4 walk5 walk6 walk7 walk8 walk9 walk10 walk11 walk12 " +
      "walk14 walk15 walk16 walk17 walk18 walk20 walk21 walk24 arcade_task area0 game_task " +
      "stage098 area98 walk26 walk28 stage099 area99 walk35 walk36 walk38 walk40 walk41 " +
      "stage098 area98 walk44 walk45 walk46 walk47 walk48 save arcade_task area0 lobby_task stage139 area139",
    checkpoints: { ...village, 9000: "139 (8599, -704, 9690)", 12600: "98 (15000, 1198, 15000)",
      16080: "99 (18000, 50, 12600)", 19440: "98 (13200, 297, 15300)", 21600: "98 (15630, 1300, 15700)",
      27960: "139 (8414, -704, 9748)" }
  }
};

function observe(scene, lines) {
  const plan = scene.route.split(" "), owners = new Map(), stream = [], samples = [], detail = [];
  let next = 0, area, frame = 3600, clock = 0;
  function event(name) {
    if (name !== plan[next]) throw Error("event " + (next + 1) + " expected " + (plan[next] || "end") + ", got " + name);
    next++;
  }
  function time(v) {
    if (+v < clock || +v > scene.stop) throw Error("out-of-order scene time " + v);
    clock = +v;
  }
  for (const line of lines) {
    let m;
    if (line.startsWith("[ovl]")) {
      m = /^\[ovl\] (\w+): (\w+|-) -> (\w+)$/.exec(line);
      if (!m) throw Error("invalid overlay record " + line);
      const [, region, old, name] = m;
      const expected = name.startsWith("stage") ? "stage" : name.split("_").at(-1);
      if (region !== expected || old !== (owners.get(region) || "-")) throw Error("wrong owner " + line);
      event(name);
      owners.set(region, name);
      stream.push(name);
      detail.push(line);
    } else if (line.startsWith("[mhfu] pos")) {
      m = /^\[mhfu\] pos frame (\d+) area (\d+) \((-?\d+, -?\d+, -?\d+)\) camera eye \(-?\d+, -?\d+, -?\d+\) target \(-?\d+, -?\d+, -?\d+\)$/.exec(line);
      if (!m || +m[1] !== frame + 120) throw Error("expected position at " + (frame + 120));
      frame += 120;
      time(frame);
      if (area !== m[2]) {
        area = m[2];
        event("area" + area);
      }
      if (scene.checkpoints[frame] && scene.checkpoints[frame] !== area + " (" + m[3] + ")")
        throw Error("wrong hunter checkpoint at " + frame + ": " + line);
      samples.push([frame, area, ...m[3].split(", ").map(Number)]);
      detail.push(line);
    } else if ((m = /^\[walk\] vblank=(\d+) reached (\d+) /.exec(line))) {
      time(m[1]);
      event("walk" + m[2]);
      detail.push(line);
    } else if ((m = /^\[savedata\] vblank=(\d+) wrote MHP2NDG\.BIN \(1483008 bytes\)$/.exec(line))) {
      time(m[1]);
      event("save");
      detail.push(line);
    }
  }
  if (next !== plan.length) throw Error("missing " + plan[next]);
  if (frame !== scene.stop - scene.stop % 120) throw Error("missing final hunter position");
  return { stream, samples, detail };
}

module.exports = { scenes, observe, image: require("./differential")({}).image };
