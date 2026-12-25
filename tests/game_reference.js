// Check the profile reference data without requiring a disc or a game build.
"use strict";
const assert = require("node:assert/strict");
const { program, access } = require("./game_differential.js");
const { compare, words } = require("../tools/test/differential.js");

assert.throws(() => program("../mhfu"), /profile/);
assert.throws(() => access({}, -10, 2), /access/);
assert.throws(() => access({}, 1, 2), /access/);
assert.throws(() => access({}, 72, 4), /access/);

const ids = new Set();
for (const [game, count, overlays] of [["mhfu", 7], ["codedarms", 11], ["mhfu", 6, true]]) {
  const p = program(game, overlays);
  assert.match(p.image, /^[a-f0-9]{64}$/);
  assert(!ids.has(p.id));
  ids.add(p.id);
  const vectors = p.cases(25);
  assert.equal(vectors.length, count * 32);
  assert.deepEqual(vectors, p.cases(25));
  const seen = new Set();
  for (const { input, expected, region, vector } of vectors) {
    seen.add([input.overlay, input.pc, region, vector].join("/"));
    assert.equal(input.address, region === "ram" ? 0x08810000 : 0x04001000);
    assert.equal(expected.pc, input.gpr[31]);
    assert.equal(input.writes.length, 0);
    words(input, p);
    words(expected, p);
    // Independently replay reference writes as bytes, including old values
    // and the two guard words on either side of a matrix-sized output.
    const bytes = Buffer.alloc(4 * p.memoryWords);
    input.memory.forEach((v, i) => bytes.writeUInt32LE(v, i * 4));
    for (const [address, size, old, value] of expected.writes) {
      const offset = address - input.address;
      const index = p.offsets.indexOf(offset & ~3);
      assert(index >= 0);
      const at = index * 4 + (offset & 3);
      assert.equal(bytes.readUIntLE(at, size), old);
      bytes.writeUIntLE(value, at, size);
    }
    expected.memory.forEach((v, i) => assert.equal(bytes.readUInt32LE(i * 4), v));
  }
  assert.equal(seen.size, vectors.length);
  const expected = vectors[0].expected;
  const values = words(expected, p);
  values[values.length - 1] = (values.at(-1) ^ 1) >>> 0;
  const r = compare([vectors[0]], [{ values, writes: [] }], undefined, false, p);
  assert.equal(r.failures[0].candidate.field, "memory[" + (p.memoryWords - 1) + "]");
}
