# Framework research from Work Time Fun

On 2026-12-20 we compared PSPRecomp-Research [df9b1e2](https://github.com/SaintlySinnerA1/PSPRecomp-Research/commit/df9b1e28bfad84136991c3b1823ff9c0fe063328)
with [VFansss/hell2k, feature/poc at 6c7f040](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/README.md#L158).
That project credits our NID tables, HLE work and publication checks.
Its port of *Work Time Fun* gives us a second example of MWo3 overlays
and a way to test our decoder without any game files.

## VFPU products verified on 2026-12-21

The [hell2k journal](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/LEARNINGS.md#L109)
reports a problem with `vcrs.t`. We checked that instruction and `vdet.p`
against the [VFPU manual](https://pspdev.github.io/vfpu-docs/) and ran
a standalone probe against our own [decoder](../src/decoder.cpp).

The original probe on df9b1e2 returned `vfpu1` for both. The current
decoder recognises the following synthetic words (zero register fields).
Only the documented widths of the two new operations are accepted.

| Word | Instruction | Current mnemonic | Generic `OpcodeKind::Vfpu` |
|---|---|---|---|
| `0x66808000` | `vcrs.t` (partial cross product) | `vcrs.t` | no |
| `0x67000080` | `vdet.p` (determinant) | `vdet.p` | no |
| `0xF2808000` | `vcrsp.t` (full cross product) | `vcrsp` | no |
| `0x64800080` | `vdot.p` (dot product) | `vdot` | no |

The shared and legacy generators use the existing multiply with S.yzx
and T.zxy for `vcrs.t`. For `vdet.p` they swap the first two T lanes and
invert the second S lane's sign before the dot product. This preserves
source modifiers, destination masking and saturation. See
[codegen_policy.hpp](../include/psprecomp/codegen_policy.hpp).

With Node available at configure time in a native test build, build
`vfpu_products` and run `ctest --test-dir build -C Release -R vfpu_products`.
The [fixture](../tests/vfpu_products.js) generates a small ELF and the
[test](../tests/vfpu_products.cpp) runs the recompiled functions. With
(1, 2, 3) and (4, 5, 6), the partial product is (12, 12, 5) and the
full product is (−3, 6, −3). Using the first two components gives −3 for
the determinant and 14 for the dot product. The fixture also checks
overlapping registers and prefix consumption. Neither instruction was
found in the 300 locally audited game images.

## MWo3 overlay identity and dispatch

[MHFU](../profiles/mhfu/host/mhfu_overlays.cpp) uses the word at offset
`+0x04` as an index and checks the load region. The [Work Time Fun format
notes](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/RPK_FORMAT.md#L30-L36)
call it a version and report 1 across 50 overlays sharing one address.
The [extractor](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/tools/recomp_overlays.py#L165)
reads the field without using it for dispatch. The
[runtime](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/src/host/overlay_dispatch.cpp#L32-L55)
identifies code by a fingerprint.

**MHFU result (2026-12-21).** All 298 files in the local corpus had
distinct indices and agreed with the generated table and region. The
12 task, 2 sub, 17 em and 267 stage images registered 256,784 entries
in total, with one empty image. The highest populated main dispatch
bucket ends at `0x089C4000` (exclusive), below the first overlay at
`0x09A5F300`. The overlay generator's `--prefix` mode registers exact
addresses and skips the main module's fast buckets.

A private link check used the real profile manager and generated
registries. For each header it compared every aligned PC in the region
against an independent runtime registering just that image. Both passes
(forward and reverse) matched across 15,681,216 comparisons. Clearing
all four regions with unknown indices restored the main-only count
of 55,163 each time. This tested registration without executing game code.

**What the controls exposed.** In a private build of the MHFU manager
with synthetic entries, different bytes with the same valid ID retained
the previous functions. An unknown ID cleared them. Skipping overlay
init also kept the old shared PC callable even with a new ID. Only a
miss at a B-only PC triggered the fallback. A second Runtime in the
same process also inherited the resident ID but had no registrations
for it. The profile's resident array is process-global.

**For other ports.** Identify images in the profile at a reliable load
boundary before guest code can run. Validate the region, then match a
verified unique ID or stable code bytes. Clear the whole previous region
on replacement and leave it empty for unknown images. A dispatch miss
alone cannot detect an old function at a reused PC. Prefer disjoint main
and overlay buckets to keep fast dispatch available.

### Reproducing the overlay check

Build the native `overlay_identity` target with Node available at configure
time. Run `ctest --test-dir build -C Release -R '^overlay_'` (adjust
the build directory as needed). The [fixture](../tests/overlay_identity.js)
generates two tiny ELF images with identical headers. The
[test](../tests/overlay_identity.cpp) compares all fixture bytes, swaps
A → B → A, rejects an unknown image with A's shared function intact,
and recovers. Without a swap A stays callable. Registering a replacement
without clearing the region leaves the previous private entry callable.

**Overlapping dispatch buckets.** The required `overlay_overlap` case
runs the fixture with `--overlap`, moving one main bucket from just below
the overlay onto it. Before the fix, exact lookup selected B while a
chained call at `0x09000040` returned A's marker 1. Both layouts now
return B's marker 2 and reject an unknown image.

[Runtime::unregister_range](../src/runtime.cpp) disables every generated
bucket intersecting the removed range, even on a partial overlap. Those
buckets use exact PC lookup for the rest of that runtime. Re-registering
a unit cannot restore a stale direct call. Exact entries outside the
range survive, and neighboring buckets retain fast dispatch. The
[unit test](../tests/test_main.cpp) checks both sides of a bucket
boundary, including a compiled direct call and an indexed chain.

## Texture reuse within a frame

[hell2k reports](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/LEARNINGS.md#L128)
stale pixels after overwriting texture data at the same address. An
independent [offscreen test](../tests/texture_reuse.cpp) reproduced
the symptom in our DX12 renderer with RGBA8888 in both RAM and VRAM.
The test uses the shared GE command register write and primitive renderer.
It reads the software framebuffer or a DX12 snapshot at 480 × 272.

The first two sprites showed the original failure. After overwriting
red with blue and issuing `TEXFLUSH` (`0xCB`), software drew red then
blue. DX12 drew red twice. Rechecking on flush alone failed a longer
sequence because DX12 queued several draws under the same key and
looked up the final image at submission.

| Same address, four sprites in one frame | Software | DX12 after fix |
|---|---|---|
| Rewrite unchanged red, with or without flush | All red | All red |
| Write blue without a flush, draw twice, restore red and flush | Red, blue, blue, red | All red |
| Write blue and flush, draw twice, restore red and flush | Red, blue, blue, red | Red, blue, blue, red |
| Change only four central texels of a 64 × 64 image, same flushes | Red, blue, blue, red | Red, blue, blue, red |

Each flush now triggers validation on the next use of a texture, even
when the command word repeats. The first image keeps its cache key.
Changed versions get separate keys while the original draw is pending.
The sparse RAM edit initially failed because it fell between sampled
lines. Validation now covers the full source. GPU framebuffer feedback
still reads its target directly. The no-flush row records observed cache
reuse, without assuming a particular PSP hardware result.

To run on native Windows with DX12, configure with
`-DPSPRECOMP_TEST_GE=ON`, build the `texture_reuse` target, then run
`ctest --test-dir build -C Release -R "^texture_" --output-on-failure`.
Adjust the build path as needed. The DX12 case fails on software fallback.

**Timing check.** On the MHFU village route with seed 1, vblanks
6000–8199, two pairs run in opposite order averaged 15.28 and 15.91 ms
on the previous build, 15.76 and 15.78 ms with the fix. Other test
instances shared the machine. The direction reversed between pairs.
At vblanks 6500 and 8100 the fraction of differing pixels between
builds (0.20–0.29%) was similar to repeat runs (0.18–0.29%). This
checks one route and does not establish performance on other workloads.

## Source use

hell2k [declares AGPL-3.0-only](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/THIRD_PARTY_LICENSES.md)
for the project. The linked format notes, extractor and overlay dispatcher
each carry an MIT identifier. Check the individual file and its notices
before reuse. This review uses independent tests and source references.
No external implementation or game data is included.
