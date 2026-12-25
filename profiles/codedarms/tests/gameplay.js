// Carry the observed scratch memory into the next call. Each call starts
// with fresh register arguments and is also checked against its own oracle.
"use strict";
const assert = require("node:assert/strict");
const { program, access } = require("../../../tests/game_differential.js");
const { run, compare } = require("../../../tools/test/differential.js");
const p = program("codedarms");
const cases = p.cases(25);
function sequence(binary, region, vector) {
  let memory;
  return (name, id) => {
    const v = structuredClone(cases.find(c => c.name === name && c.region === region && c.vector === vector));
    if (memory) v.input.memory = memory;
    if (id !== undefined) v.input.gpr[5] = id;
    v.expected = structuredClone(v.input);
    const s = v.expected;
    p.entries.find(e => e.name === name).check(s);
    s.pc = s.gpr[31];
    const result = run(binary, [v], false, p);
    const report = compare([v], result, undefined, false, p);
    assert.deepEqual(report.failures, []);
    memory = result[0].values.slice(-p.memoryWords);
    return { memory, result: s.gpr[2] }; // Already checked against the actual return register.
  };
}

assert.equal(process.argv.length, 4);
for (const binary of process.argv.slice(2)) {
  const weapon = sequence(binary, "ram", 3);
  function ammo(name, clip, reserve) {
    const state = weapon(name);
    assert.equal(access(state, 14, 2), clip);
    assert.equal(access(state, 40), reserve);
  }
  ammo("Weapon_ConsumeRound", 2, 3);
  ammo("Weapon_ConsumeRound", 1, 2);
  ammo("Weapon_ConsumeRound", 0, 1);
  assert.equal(weapon("Weapon_CanReload").result, 1);
  ammo("Weapon_Reload", 1, 1);
  assert.equal(weapon("Weapon_CanReload").result, 0);
  ammo("Weapon_ConsumeRound", 0, 0);
  ammo("Weapon_ConsumeRound", 0, 0);
  assert.equal(weapon("Weapon_CanReload").result, 0);

  const hits = sequence(binary, "vram", 9);
  const oldest = cases.find(c => c.name === "Actor_HasHitId" && c.region === "vram" && c.vector === 9).input.gpr[5];
  const added = (oldest - 1) >>> 0;
  assert.equal(hits("Actor_HasHitId", oldest).result, 1);
  assert.equal(hits("Actor_HasHitId", added).result, 0);
  hits("Actor_PushHitId", added);
  assert.equal(hits("Actor_HasHitId", added).result, 1);
  assert.equal(hits("Actor_HasHitId", oldest).result, 0);
}
