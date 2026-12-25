"use strict";
const scenes = { training: { stop: 6500, shots: [1700, 2000, 4600, 6400] } };

// Only the console response counts. An echoed command cannot satisfy a check.
function observe(scene, lines) {
  const prefix = "[console] [probe] ";
  const detail = lines.filter(line => line.startsWith(prefix)).map(line => line.slice(prefix.length));
  const expected = [
    /^in level pos=0\.0,0\.0,0\.0 health=100\.0\/100 time=36\.\d+$/,
    /^enemies after spawn=2$/, /^spawn ok$/, /^console ok$/,
    /^walk from=340\.0,0\.0,721\.5 time=78\.0$/,
    /^walk to=340\.0,0\.0,754\.0 moved=32\.5 units in 22\.0 s$/, /^walk ok$/
  ];
  for (const [i, rule] of expected.entries())
    if (!rule.test(detail[i])) throw Error("training probe " + (i + 1) + " got " + (detail[i] ?? "end"));
  if (detail.length !== expected.length) throw Error("extra training probe");
  return { detail, stream: [], samples: [] };
}

module.exports = { scenes, observe, image: require("./differential")({}).image };
