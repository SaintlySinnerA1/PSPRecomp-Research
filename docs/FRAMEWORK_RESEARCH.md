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

## MHFU MADD reachability

**2026-12-21, research branch at 5a86292.** All 11 candidates are executable.
Three isolated calls cover them all. None ran in the 34 offline scenarios.
Treat signed `MADD` as a framework compatibility improvement. There is no
evidence here of an offline quest or save failure that it would fix.

### Three ways to reproduce the gap

Use the main image from the MHFU profile and its normal generation ranges
and seeds. Load it into fresh guest memory for each test. Register the
generated main functions and the named overlay, if any. Supply scratch
stack and reentrancy storage, including the allocator used by decimal
conversion. Run the compiled guest code with `Runtime::run_nested`.
For isolated overlay calls stop at the return PC before the next guest
operation. The inputs below are synthetic. No network service was used.

| Entry and input | First unsupported PC | Result with private decoder |
| --- | --- | --- |
| Main `0x0880E8F0`, format `1e250` with `%.17g` | `0x0880CA48` | `9.9999999999999992e+249` round-trips to the input. All eight decimal sites ran. |
| `game_task` at `0x09A5F4C0`, flag bit 0 set and count 1 | `0x0880DABC` | Both RNG sites ran. State advanced once and one output byte was written. |
| `download_task` at `0x09A6F3A0`, parse `345` | `0x0880F4F0` | The integer parser returned 345. |

**Controls.** Both builds formatted 42 with `%d` and π with `%.3f`.
Switching π to `%.17g` reached four sites. Formatting 0.1 with `%.17g`
reached two. Clearing the setup flag or using a zero count left the RNG
unchanged. A count of four advanced it four times. Parsing `abc` returned
zero on both builds.

### What the sites do

These are roles inferred from the code and results. All PCs are in main.
The original generator emitted six traps. Each of the five other sites
came after a trap that terminated its generated block.

| Routine | MADD PCs | Independent check |
| --- | --- | --- |
| Decimal quotient `0x08808CF0` | `0x08808E50`, `0x08808E70` | 7,654,321 divided by 1,000,000 gave digit 7 and remainder 654,321. |
| Multiply and add carry `0x0880CA00` | `0x0880CA48`, `0x0880CA60` | Checked both words of `0xFFFFFFFE * 10 + 9`. |
| Multiword multiplication `0x0880CCB8` | `0x0880CDA0`, `0x0880CDB8`, `0x0880CE1C`, `0x0880CE4C` | `0x76543210 * 0x12345678` used both pairs. Zeroing each low half reached the second pair directly. |
| RNG `0x0880DA7C` | `0x0880DABC`, `0x0880DACC` | Compared 16 consecutive state updates and return values with a separate 64-bit calculation. |
| Integer parser `0x0880F404` | `0x0880F4F0` | Checked values and end pointers for `-12345!`, `0x7f` and `2147483647`. |

The direct jump and call scan covered the configured ranges of main
and 298 overlays. `game_task` calls `0x088AB068` at `0x09A5F4F4`, then
`0x088AB068` calls `0x088A9914`, which calls the RNG. For the controlled setup, bit 0 is at
`*[0x08A632C0] + 0xF7A57C` and the count byte at
`*[0x09A0B684] + 3005`. Stop at `0x09A5F4FC` on the enabled path.
Each record gets the low byte of the RNG result with bit 7 set.
`download_task` has 31 direct RNG calls and two calls to parser wrapper
`0x08808BA4`. The tests exercised one of each at `0x09A84724` and
`0x09A6F3C4`, stopping at the call PC plus eight.

There were 259 direct calls or jumps to the formatter. A local scan of
the preceding 20 instructions and the delay slot identified 121 likely
constant format strings. None requested floating-point conversion.
The other 138 arguments and indirect callers remain unresolved.

### Verification and implementation

- The initial 27 runs stopped 17 times on the original build. The
  prototype passed all 27 at both `-O0` and `-O1`. Repeating each run in
  a separate process and adding four formatting inputs gave 21 traps
  and 10 passing controls on the original build. The prototype passed
  all 31 runs, including one repeated multiplication case. Each baseline
  trap matched the first instrumented MADD on the same input.
- The instrumented prototype passed all 34 offline scenarios at their
  requested stops (480,658 presentations). Each logged the unit marker
  and three nearby routine entries. No MADD or entry into any of the
  five routines was logged. Nine scenarios used a private hidden window
  for scripted input. Desktop input and audio were off. Saves were isolated.
- The private auditor left precisely the same 44 `BREAK` sites. The
  original scan reported 55 candidates. Only generated main unit
  0000 changed when regenerating with the prototype.

The framework now decodes SPECIAL function `0x1C` with bits 15–6 zero.
`emit_regular` widens the signed 32-bit operands before multiplication,
adds the product to HI:LO using unsigned 64-bit arithmetic and writes back
both halves. Nonzero rd or shift fields and function `0x1D` remain
unsupported.
See the PPSSPP [opcode table](https://github.com/hrydgard/ppsspp/blob/master/Core/MIPS/MIPSTables.cpp)
and [interpreter](https://github.com/hrydgard/ppsspp/blob/master/Core/MIPS/Interpreter.cpp)
for reference only. No implementation was copied.

The guest routines use LO, so test HI independently. A synthetic
`MADD` followed by `MFHI` and `MFLO` trapped on the original build.
The prototype matched JavaScript BigInt reduced modulo 2^64 on all
294 combinations of the following inputs, including direct register
checks, operand preservation and return PC.

- Left operand in {INT32_MIN, −123456, −1, 0, 1, 2, INT32_MAX}
- Right operand in {INT32_MIN, −3, −1, 0, 1, INT32_MAX}
- HI:LO in {0, 1, 2^32−1, 2^63−1, 2^63, 2^64−1, 0xDEADBEEF12345678}

The permanent `madd` CTest compiles two synthetic guest functions. It
checks those 294 cases once with `MFHI` and `MFLO` readback and again
with `MTHI`, `MTLO` and two accumulations, the second in a return delay
slot. The original generator trapped on the first input. Both default
and production fast-path builds passed all 588 executions. With Node
available in a native test build, build the `madd` target and run
`ctest --test-dir build -R "^madd$" --output-on-failure`.

After regenerating main, the framework matched the prototype on all
31 controlled runs. Only main unit 0000 differed from the baseline.
The standard auditor removed exactly the 11 MADD sites. All 44 MHFU
BREAK guards and all 153 Coded Arms candidates retained their addresses.

## Coded Arms sorting helpers, 2026-12-22

The four remaining non-BREAK decoder candidates are two pairs of
`vsrt4.q` at 0x088690A0, 0x088690A8, 0x088690D8 and 0x088690E0. They
belong to short vector routines at 0x08869098 and 0x088690CC. Both load
four components, do two compare-exchanges, test a component against zero,
select a scale factor and store the result. The second routine limits the
final scaling to three lanes. The names in the local symbol list are
hypotheses. The [VFPU manual](https://pspdev.github.io/vfpu-docs/#vsrt4q)
describes a single sorting pass on the outer and inner pairs. Repeating
that pass on ordinary finite inputs does not by itself find a global maximum.

**Reachability.** The prior function returns through a delay slot ending
immediately before the first routine. The first routine also returns before
the second. Neither range has a label in the local generated units. The
next label is at 0x08869104. The boot and training probes in queue item 8
therefore could not directly observe any of the four instructions.

To check for other entrances, use the framework ELF loader on the local
decrypted executable at its default base. All 76,253 relocations succeeded.
Over the file-backed load segment, check the half-open target interval
[0x08869098, 0x08869104) for the following references.

- Scan every byte offset for a little-endian absolute pointer.
- At word boundaries check direct J/JAL and PC-relative branch targets,
  including likely and coprocessor branches.
- For each candidate LUI check the next 64 instructions for a matching
  base register in ORI or ADDI/ADDIU. This is a heuristic.

No references matched. The same checks on the adjacent 512 bytes on
each side found 10 jumps, 15 branches and five pointer matches in total.
These are detector controls, not a call graph. Two apparent relative
pointers in the raw file were unaligned and neither survived as an
absolute pointer after relocation.

**Decision.** Leave the decoder explicit about this gap. No execution
path was established. Computed targets, runtime data and other images
remain possible. The second helper sets a source prefix. The manual marks
source prefixes unsupported for this operation while the
[PPSSPP interpreter](https://github.com/hrydgard/ppsspp/blob/28d1d9324dd308b129b740177f122b528236e3b4/Core/MIPS/InterpreterVFPU.cpp#L1392)
models prefix effects. Before lowering, obtain a real caller or another
profile that needs it, then check prefixed and in-place cases against a
hardware trace. No reference implementation was copied.

## Where village entry stalls, 2026-12-22

Measured on the research worktree at b7d22a7, before the new house
backs on the game branch. A private DX12 build timed resource creation
from the allocation-info query through placement or commitment. It
counted successful creations, placement, decoded cache bytes, heap space
and evictions at the end of frames with new textures. The temporary
probe stayed out of the renderer. No heap or game setting was changed.

Run `hall` and `village` with isolated saves and one game at a time.
Set `PSPRECOMP_FRAME_TIME_DIAG=1`, clear `PSPRECOMP_SHOT_VBLANKS`,
disable audio, host input and the window, then run each scenario with
`PSPRECOMP_DX12_TEXTURE_HEAPS` set to 1, 0, 0, 1 in that order.
All eight runs passed and reached 7,000 or 11,500 vblanks respectively.
Each picture below sums the indicated vblank and its successor.
Times are local milliseconds, rounded to one decimal place.

| Window and new textures | Creation, heaps | Creation, committed | Picture, heaps | Picture, committed |
| --- | ---: | ---: | ---: | ---: |
| Hall route, village at 3695, 54 | 15.2 / 11.7 | 85.6 / 98.7 | 52.8 / 49.8 | 123.7 / 146.5 |
| Hall at 6091, 31 | 4.3 / 4.6 | 61.1 / 52.4 | 20.5 / 24.2 | 85.9 / 71.9 |
| Village route at 3695, 68 | 13.7 / 15.7 | 105.8 / 99.6 | 66.0 / 73.6 | 154.6 / 143.0 |

Each heap run used one 64 MiB heap. Placement accounted for all
133 hall-route or 128 village-route textures. Peak sampled block usage
was 17.72 or 16.99 MiB respectively. Peak decoded cache size was 17.69
or 16.97 MiB. No evictions or committed fallbacks appeared. At most
44 KiB of sampled free space lay outside the largest free block.
These are allocator and cache figures. They do not measure total VRAM
residency or establish a safe smaller heap for other maps.

**Earlier stall.** With heaps on, the slowest complete village picture
was at 3511–3512 (97.4 and 104.3 ms), before the burst at 3695.
No textures were created in that pair. To isolate the second vblank,
repeat the village input through vblank 3800 with heaps on and
`PSPRECOMP_MHFU_VILLAGE_ARMOUR` set to 1, 0, 0, 1. All four reached
the diagnostic stop. These short controls omit the full scenario's
later assertions, including the requirement for armour to be present.

| Control | Body log entries | Frame at 3511 | Host hooks at 3512 | Frame at 3512 |
| --- | ---: | ---: | ---: | ---: |
| Armour on | 11 / 11 | 47.0 / 50.7 | 40.2 / 44.2 | 40.9 / 45.5 |
| Armour off | 0 / 0 | 56.3 / 50.8 | 0.15 / 0.08 | 0.95 / 0.76 |

The switch covers several operations. Profile first-use asset reads,
model assembly and upload separately before changing the game. The
preceding CPU-heavy vblank still needs its own attribution. Keep the
current heap policy for now and repeat on the latest game build.

### First visible village picture, follow-up on 2026-12-22

This is separate from the armour preload at 3512. Opus checked that
the preload is under black. On cf40d49 (lower lane, before the later
crowd work), the screenshot requested at 3692 is already dimly lit.
Requests at 3696, 3700 and 3706 show increasing brightness. The largest
RGB component in these four captures was 16, 48, 80 and 128 out of 255.
A request is serviced by a later GPU frame, so use the captures to
identify the transition and the timing log to locate the expensive work.

**Protocol.** Run the first 3900 vblanks of the `village` scenario
with its trained save copied to a scratch directory, seed 1, the normal
button script and scenario environment, one game at a time. Disable
window, host input and audio. Enable `PSPRECOMP_FRAME_TIME_DIAG=1`.
Never time a screenshot run. Pick the largest `ge_us` in 3650–3789
and add its `frame_us` to the next vblank's `frame_us`. This found the
same burst at either 3695 or 3697. These are headless CPU timings,
not direct measurements of display latency.

**Unmodified executable.** With `PSPRECOMP_GE_PARALLEL_TEXTURE_DECODE`
set to 1, 0, 0, 1, picture times were 54.2, 44.7, 41.7 and 55.5 ms.
The two serial runs saved about 10–14 ms each on this machine. Neither
met the 33.3 ms budget. Keep the global setting unchanged until other
scenes and hardware have been checked.

**What was tested.** A private prototype in the research build keeps
the existing decoder for small or unresolved textures. For format 5
(T8, one byte per palette index), a resolved source of at least 1024
texels gets a 256-entry RGBA table built once per mip level with the
existing CLUT lookup. Walk 16 source bytes at a time and recompute the
swizzled block offset at each boundary. Compare parallel row decoding
against running the same loop on the caller. This changes no cache keys,
texture lifetimes or in-game data.

The first instrumented build kept timers per thread. The GE worker
creates textures while a different thread finishes the frame, so those
phase totals were invalid. The repeat used shared counters and timed
the decode, allocation and finish steps separately. The table uses only
these repeats with screenshots and pixel verification off. Exclude
runs overlapping another game's log, including one serial control
replaced here. Each measured burst created 68 textures (2,453,504 bytes),
including 516,096 T8 texels out of 613,376 total. Times in ms, rounded.
The phase columns are portions of the picture and do not sum to it.

| Decoder | Parallel policy | Decode | Resource creation | Finish | Picture |
| --- | --- | ---: | ---: | ---: | ---: |
| Current | Default | 15.0 / 15.3 | 14.1 / 11.7 | 4.2 / 4.3 | 57.3 / 56.6 |
| Current | All serial | 6.7 / 5.7 | 12.0 / 10.2 | 3.9 / 2.5 | 47.5 / 39.3 |
| Palette | Default | 11.1 / 11.8 | 19.2 / 12.5 | 4.1 / 3.8 | 59.0 / 51.6 |
| Palette | All serial | 0.9 / 1.3 | 11.6 / 16.0 | 5.6 / 5.5 | 42.1 / 53.8 |
| Palette | Only optimized T8 forced serial | 1.1 / 1.0 | 13.4 / 12.5 | 4.9 / 4.2 | 46.2 / 42.2 |

A third default run after the paired series took 86.0 ms, with 23.3 ms
in decode and 23.0 ms in resource creation. The four uninstrumented
controls above are a separate comparison. In the earlier build with
thread-local timers, whole pictures ranged from 53.3 to 78.4 ms for
the default path and 40.1 to 42.5 ms for the all-serial prototype.
Use the table for attribution. With this few samples and noisy costs
outside the decoder, it cannot predict a fixed frame-time saving.

The default policy dispatched 18 row jobs in this burst. Forcing only
optimized T8 to run on the caller removed all 18. The prototype under
the default policy still spent 10.7–11.4 ms inside the parallel calls,
including work and synchronization. These timings do not isolate thread
wake-up time. The paired results support avoiding those calls for this
workload. They do not establish a universal texture-size threshold.
Resource creation includes placement queries and allocation. Finish
includes staging the uploads and recording and submitting the frame.

**Correctness checks.** The prototype matched the existing sampler
byte for byte in 288 synthetic cases per threading mode (576 total).
These included four CLUT formats, linear and swizzled storage, three
index transforms, six widths including a partial last block, padded
pitch and direct versus checked CLUT access. In separate village runs,
both modes verified 82 eligible T8 decodes, 4,182,016 pixels per run.
The other six T8 decodes stayed on the original path.

Capture separately at 3678, 3686, 3692, 3696, 3700, 3706, 3720 and
3760. The serial prototype matched six of eight stock captures exactly.
The two differences (65 pixels at 3706 and five at 3760) also occurred
in original-decoder controls. A slower per-pixel verification run varied
at 3696 and 3700 too (61 and 60 pixels). Those differences remain
unexplained. The byte checks establish decoder agreement for these
inputs, not deterministic whole-frame output.

**Recommendation.** Leave the armour preload in place. If pursuing
a renderer change, test the per-mip table and a higher parallel cutoff
for resolved T8 on more workloads. Keep the checked fallback and add
permanent swizzle, pitch, CLUT and mip tests before integration. Profile
DX12 texture creation separately before changing heap sizes. With only
optimized T8 forced serial, creating 68 resources still took 12.5–13.4 ms.
The first picture remained over budget. The prototype and per-frame
instrumentation were private experiments. No production change was made.

### Shared T8 decoder and DX12 creation

On 2026-12-22 we repeated the fade-in test with the committed crowd
changes (4dca462). The shared decoder now builds a 256-entry RGBA table
for each eligible T8 level using the existing CLUT lookup. A level needs
at least 1024 texels, a resolved source and a pitch at least as wide as
the image. Otherwise the generic sampler handles it. The table is local
to one decode. Updating a palette at the same address takes effect on
the next decode. The [T8 tests](TESTING.md#indexed-texture-decoding)
exercise both threading modes.

**Threading.** On this PC a private prototype decoded a swizzled
512 × 512 buffer in 0.29–0.32 ms on the calling thread and 4.52–4.68 ms
with the existing worker policy. At 1024 × 1024 the times were
1.98–2.20 and 4.77–4.83 ms. At 2048 × 2048 the workers won, 6.10–6.44 ms
against 8.02–8.83 ms. These were medians of 29 decodes of synthetic
buffers with resolved pointers. The largest pitch exceeds the 11-bit
GE field. It was a scaling test only. We chose 2,097,152 texels as a
provisional worker threshold for the optimized path. Other formats,
the fallback and the global switch retain their existing policies.
The crossover can vary by CPU.

**Game comparison.** Use the same headless protocol as above, now with
both `village_crowd` (seed 5) and `village` (seed 1, original crowd).
Run the pre-change and new executables in old, new, new, old order.
The first old-crowd baseline overlapped another game. We excluded it
and ran a replacement at the end. Times in ms for the picture at the
largest GE burst plus its following vblank, with no private probes.

| Scenario | Before | With T8 table and threshold |
| --- | ---: | ---: |
| `village_crowd` | 60.3 / 59.3 | 50.4 / 50.1 |
| `village` | 52.8 / 51.6 | 51.6 / 48.3 |

The gain was about 9–10 ms with the new crowd in these runs. The older
route has overlapping results. Both still exceed 33.3 ms. These short
samples on one machine do not establish a general frame rate improvement.

**Where creation time goes.** A separate private build timed the calls
inside the 68-texture burst at 3695 or 3697. All three runs decoded
613,376 texels, including 516,096 T8, without a row job. All 68
placements succeeded. Two needed a second alignment query per run.
Times in ms. The allocation total includes the query, block search
and placed resource calls. Descriptor creation is separate.

| Scenario | Decode | Allocation | Query | Block search | CreatePlacedResource | CreateShaderResourceView |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `village_crowd` A | 1.31 | 14.76 | 1.41 | 0.07 | 13.26 | 0.22 |
| `village_crowd` B | 1.26 | 12.69 | 1.47 | 0.07 | 11.14 | 0.22 |
| `village` | 1.35 | 34.46 | 1.32 | 0.09 | 33.04 | 0.18 |

The slower legacy run shows how variable the API cost can be. With
`PSPRECOMP_DX12_TEXTURE_HEAPS=0` in one crowd control, the 68
`CreateCommittedResource` calls took 225.6 ms and the picture took
301.8 ms. Keep placed resources. Searching for free space took under
0.1 ms in every measured placement run. Increasing heap size or
rewriting the search has little scope to improve this burst.

**What could be prepared early.** In two additional runs we logged the
resource dimensions and checked whether the cache already held each
key. Both routes produced the same 68 new keys, all single-level RGBA
textures. There were 40 at 64 × 64, 19 at 128 × 128, seven at 32 × 32
and two at 256 × 256. The packed data had 65 distinct checksums on
the crowd route and 67 on the older route. Deduplicating identical
pixels alone could save at most three creations in those runs.

A useful next experiment is to prepare a small number of empty
64 × 64 and 128 × 128 placed resources during idle frames before the
burst. These two sizes cover 59 of 68 calls. Measure whether that
shifts a hitch to an earlier frame, count unused resources and bound
memory use. Keep the normal allocation path on a miss. Only use
matching descriptors, preserve the upload state and never recycle an
in-flight image, descriptor or heap block. No DX12 change ships here.

**Pixel verification.** In separate runs to 3900, the optimized output
matched the original sampler for every eligible decode on each route,
63 levels (1,007,616 pixels) with the crowd and 70 (1,036,288 pixels)
with the older route. Both routes retained the generic path for twelve
512 × 512 levels with a 480-byte pitch and six 16 × 8 levels. This
pitch guard explains why fewer pixels use the table than in the earlier
prototype. The comparison covers decoded bytes only. The whole-frame
variations above remain unexplained.

### DX12 texture reserve

The DX12 backend prepares at most one unused image after a real frame
with no pending texture uploads and less than 4 ms spent finishing the
frame so far. The time check covers submission and presentation work,
not the full guest frame. It cannot guarantee a frame deadline. The
reserve holds up to 48 images at 64 × 64 and 24 at 128 × 128. With
a maximum block size of 64 KiB this bounds the reserved heap space at
4.5 MiB. No heap is created to fill it.

Only square, single-level RGBA8 uploads of the matching size can take
an image. Each image starts in COPY_DEST. It has never been submitted,
has no descriptor and holds no valid pixels. Taking it transfers the
heap block and resource to the normal upload path, including the
aliasing barrier, copy, transition, descriptor and fence retirement.
Nothing returns from the texture cache to the reserve. A required
allocation that cannot fit drops the unused images, retries and only
then may grow the heaps. Pressure or a failed preparation stops further
preparation for that backend lifetime. A miss still uses normal placed
allocation with committed fallback.

**Method.** Repeat the headless 3900-vblank village protocol above.
Use `PSPRECOMP_DX12_TEXTURE_RESERVE=0` as the same-binary control,
1 to enable and 2 for separate traces. Measure the slower picture at
3695 or 3697 (each includes the next vblank) and also retain the picture
with the highest GE time in 3650–3789. Those can now be different.
Use identical scripts, private saves, no screenshots, no host input
or audio and one game at a time. These are CPU-side timings on one PC.

**Initial series on c952316, 2026-12-22.** Times in ms. The baseline
was built before editing the backend. In order, the crowd runs used
baseline, on, on, off, off, on, on, baseline. The old route used
baseline, on, on, baseline. Both ended with a separate trace.

| Route | Baseline burst | Reserve off | Reserve on |
| --- | ---: | ---: | ---: |
| Crowd | 36.5 / 31.1 | 31.0 / 34.5 | 20.2 / 24.1 / 26.4 / 35.0 |
| Original | 35.6 / 25.1 | — | 25.4 / 35.7 |

On the crowd route the median burst was 25.3 ms with the reserve
and 32.7 ms with it disabled. The largest GE time shifted to 3723 in
one enabled run (23.3 ms picture). The original route showed no clear
gain and a 69.6 ms picture at 3703 in one enabled run. That run had
no trace, so the cause is unknown. Earlier pictures through 3649 had
2–3 misses of 33.3 ms per enabled crowd run against three per disabled
run. The original route had 3–5 against 2–4 in its baseline.

Both traces used 59 prepared images at 3695. By 3900 the crowd run
had prepared 139 and used 67. The old route prepared 146 and used
74. Each retained 72. Total preparation was 7.77 and 9.66 ms across
the runs, with individual maxima of 0.201 and 0.233 ms. The only
measurable preparation picture over budget was 36.9 ms at vblank 13
on the old route. The frame log starts at 2, so the first preparation
has no full picture timing.

**Follow-up on b3ce3d3, 2026-12-23.** The newer crowd and field
build used the same binary with the reserve off, on, on, off and then
two traces per route. One game started during the first enabled crowd
run. We excluded that pair (48.2 ms off, 44.9 ms on) and repeated it
off then on. Compare within pairs because machine load changes between
runs. The burst also had the highest GE time in this window in all
retained runs. Times in ms for the picture including the next vblank.

| Route and pair | Off | On | Saved | At 3703 off / on |
| --- | ---: | ---: | ---: | ---: |
| Crowd, on then off | 48.5 | 35.9 | 12.6 | 24.3 / 26.2 |
| Crowd, replacement | 40.0 | 30.6 | 9.4 | 16.7 / 24.1 |
| Original, off then on | 41.4 | 32.0 | 9.4 | 23.9 / 19.0 |
| Original, on then off | 39.6 | 31.5 | 8.1 | 15.4 / 17.4 |

The 69.6 ms spike at 3703 did not recur. The later picture was slower
with the reserve in three pairs, although all eight samples at 3703
were under budget. Among earlier pictures through 3649, the crowd had
seven over budget per disabled run and eight and seven when enabled.
The original route had six and seven in either mode. This small sample
cannot rule out moving some cost earlier or later.

The four traces each recorded 59 hits at 3695. Individual preparations
took at most 0.721 ms. Total preparation per run was 12.9–14.4 ms,
including 72 images still unused at the stop. Some frames were already
slow despite a short submission. At 11 and 13 in all four traces and
3775 in one, the paired pictures exceeded budget by more than the
measured preparation time. A short submission alone cannot identify
an idle frame. Watch total work and later frames when comparing on
other GPUs. The [offscreen tests](TESTING.md#dx12-texture-reserve)
cover the reserve, pressure cleanup and fallback paths.

### Frame pacing and reserve use

Follow-up on 2026-12-23. Commit c8cd0e8 combines the reserve from
eb7d527 with the ledge work from c2dea31. Use the
[frame pacing analyzer](TESTING.md#frame-pacing-and-texture-reserve-logs)
on the stderr logs. Timings below are host wall time on one PC. Keep
the reserve on and off measurements separate from the more expensive
phase diagnostics. Only use runs without overlapping games for timing
comparisons.

**Longer routes.** We ran the normal scripts with private saves and
reserve trace mode 2. We disabled host input, frame limiting, audio
and the visible window. The village and training runs also had frame,
GE phase and GPU diagnostics and no screenshots. We extended training
to 12,000 vblanks without changing its script. The ledge regression retained its normal
screenshot. Other games ran during parts of village, ledge and
the tail of training. Use these traces for counts and locating spikes.
Exclude overlapping runs from speed comparisons. The last three columns count
images at 64 × 64 / 128 × 128.

| Scenario | Stop | Prepared | Taken | Lowest stock after first fill |
| --- | ---: | ---: | ---: | ---: |
| MHFU village | 11,500 | 120 / 45 | 72 / 21 | 8 / 5 |
| MHFU village_crowd | 9,500 | 134 / 44 | 86 / 20 | 8 / 5 |
| MHFU field_ledge | 14,000 | 133 / 74 | 85 / 50 | 22 / 5 |
| Coded Arms training | 12,000 | 50 / 58 | 2 / 34 | 46 / 0 |

Every run ended with 48 small and 24 larger images at the last event.
Those are the images still available at that point. The minima are
independent per size. Coded Arms took only two small images but
emptied the large bucket at 2395, three
vblanks after taking 15 large images. Its last preparation was at 2497.
The crowd took 59 images at 3695 and last drew from the reserve at
8301. Smaller caps could lose coverage.
The trace counts actual hits. It does not measure unmet demand.

**The 69.6 ms picture.** In the archived log the pair at 3703–3704
took 69,591 µs. It included 46,666 µs of GE work, 3,860 µs of present
time and no recorded file I/O or async visibility wait. GE work
overlaps the host. There was no reserve or phase trace for that run,
so those counters cannot identify the cause. The preceding pair at
3701 was already slow at 34.1 ms. Of 28 uninstrumented or reserve-trace
runs from the two #20 series (including noisy controls), only this
sample exceeded 35 ms at 3703.

In the new original village trace with the reserve off, the picture
at 3703 took 16.1 ms, with 12,423 draws and zero texture uploads.
In the crowd trace it took 27.8 ms, with 14,847 draws, zero uploads,
and one 116 µs preparation. The crowd's GE work included 5.5 ms in
setup, 6.5 ms accumulating draws and 9.8 ms in the remaining list
work. At 3695 that same run had 68 uploads and 59 reserve hits.
The earlier peak around 3512 is a different event under black.
Investigate the repeated draw and list processing if the later
pictures stay slow. More measurements are needed to explain the
original outlier.

**Refill cost.** In the crowd trace, 46 preparations during the 48
two-vblank pictures from 3695 through 3790 took 6.263 ms in total.
The median was 129 µs and the maximum was 250 µs. Eleven pictures
exceeded 33.3 ms. Nine included preparation, but even subtracting its
entire duration would have brought none within budget. In training,
36 refills from 2320 through 2497 took 4.991 ms in total with a median
of 133 µs and a maximum of 227 µs. These are instrumented measurements.
Preparation can overlap host work.

**Private adaptive tests.** We tried two policies in separate test
builds. Neither changes the shared backend.

1. After at least eight hits in a frame, skip the next eight eligible
   preparations unless either size has fewer than four images left.
   Run the original village script to 3900 in two blocks, each ordered
   current / pause / pause / current. Exclude three runs that overlapped
   other games. With phase and reserve logging off, the sums across
   3695–3790 were 788, 1034 and 847 ms with immediate refill and 832
   and 950 ms with the pause. Only one intact pair remained (1034 vs
   832 ms, including 30.6 vs 17.9 ms at 3703). The ranges overlap.
   Separate traces through 4100 showed the pause moved the first refill
   from 3697 to 3713. Both prepared 147 images and used 75. At 3717
   the pause left three small images available versus eight normally.
   Both policies missed two large requests at 2395 and one at 2398
   in Coded Arms. Only the private builds counted these empty buckets.
   Normal allocation handled all three.
2. Start with targets of 36 small and 24 large images. If the first
   eligible request is small, switch to the usual 48 / 24. Otherwise
   use 36 / 27. Both final targets represent 2.25 MiB of pixels before
   allocation alignment. In training through 3200, the same executable
   recorded 36 hits and three misses with fixed targets versus 39 hits
   and zero misses with this policy. Both MHFU routes through 4150
   selected 48 / 24, with 59 hits in the burst at 3697 (original) or
   3695 (crowd) and no empty buckets on request. A large first request
   would have left at most 36 of the 40 small images the village needed.

Keep the current targets and immediate refill. The three extra hits
have no demonstrated timing benefit. More routes would be needed to
trust the first request as a predictor of later demand.

**Coded Arms.** Nonzero GE calls in training from 4500 through
12,000 occurred every three vblanks in both runs. Compare 2,500
complete pictures from 4500 to 11999 using span 3. The natural
50 ms interval and the requested 33.3 ms CPU budget are different
tests. With reserve tracing, median / p99 were 10.1 / 22.0 ms, with
two pictures above 33.3 ms and one above 50 ms. The disabled control
gave 9.4 / 18.5 ms and no overruns. The last traced reserve event
preceded the window. The largest picture in the traced run was
234.4 ms at 5811. GE time was 3.1 ms including 0.33 ms in texture
upload work. The control took 10.3 ms at 5811. These runs do not
isolate the source of the spike or establish a reserve penalty.

**Startup control.** The first traced training run spent 27.234 s in
vblank 47, including 0.604 ms of GE work. The preceding console lines
showed mod initialization. In separate 90-vblank controls use the same
training script, reserve mode 1, frame timing only and the same Lua
probe. Point `PSPRECOMP_MODS_DIR` at scratch copies of the four mod
scripts and change only their local `disabled.txt`. Confirm loaded
names in stderr. Run the three subsets in the order below and then
in reverse. A separate empty-directory control took 10 and 6 ms.

| Loaded subset | Vblank 47 (ms) |
| --- | ---: |
| Everything except `dao_ogre` | 55 / 16 |
| Only `dao_ogre` | 319 / 297 |
| All four | 325 / 347 |

On this installation `profiles/codedarms/mods/dao_ogre/mod.lua` loads a
model and creates an instance as soon as the script runs. This accounts
for most of the repeatable startup delay. The 27-second outlier did not
repeat. The controls cannot establish its full cause. A separate profile
experiment could defer the model until a command needs it, measuring
both startup and first use. The profile and user settings were left intact.

### GE draws and display lists

Measured 2026-12-23 on bd80510, including c2dea31. The village spent
about 90% of GE time inside the renderer. Thousands of tiny strips
reached it even when the final GPU submission was small. Keep DX12
batch merging on. Focus further work on the data prepared per strip.

**Where the time went.** In the crowd picture at 3703–3704, GE time
was 17.722 ms. Setup took 4.035 ms, vertex decode 1.296 ms and
accumulation 5.265 ms. There were no uploads. The host reported
7.124 ms of `list_us`, the residual after subtracting those counters
and the other named phases. A timer around the whole renderer measured
16.006 ms. That leaves 1.716 ms outside the renderer, including command
dispatch, other list work and timing overhead. The other 5.408 ms of
the residual was inside draws. For example, the existing accumulation
timer starts after gathering sparse vertices, building the skin record
and expanding strip indices. Optimizing command dispatch alone cannot
recover the entire residual.

Use the [GE summary](TESTING.md#frame-pacing-and-texture-reserve-logs)
to inspect normal phase logs. For the additional measurements, a private
build timed `render_ge_primitive` from function entry through all returns
with a separate `PhaseTimer`. Sum nanoseconds per vblank before converting
to microseconds. Count the primitive type, vertex count, draw descriptor
cache hits and accepted GPU skin calls at their respective branches.
Read the change in `ge_gpu_backend_report().gpu_batches` once per
vblank and group it with the draw vblank and following presentation.
The ordinary log has only the whole-run batch count in stdout. The
extra counters stayed in the research build.

**Same scripts, different workloads.** Use scratch saves, no screenshots,
no live input, window, audio or limiter. Enable frame, GE phase and GPU
timing. Stop both village scripts at 3850 and training at 4900. Compare
72 pictures of two vblanks from 3701 through 3844 in each village run
and 133 of three from 4500 through 4898 in training. Compute time shares
from sums. Some traces overlapped other games, so these are workload
descriptions only. Diagnostic timers add overhead.

| Route | Renderer calls | Vertices per call | Command words | DX12 batches | Pictures with zero uploads | GE time in renderer |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Village | 862,467 | 4.9 | 3,053,244 | 11,699 | 71 | 90.5% |
| Village crowd | 1,019,843 | 5.0 | 3,989,444 | 12,755 | 72 | 90.1% |
| Coded Arms training | 49,675 | 60.0 | 3,186,588 | 24,943 | 133 | 76.3% |

Training used no GPU skin calls in this interval. Its median picture
spent 1.842 ms on vertex decode. It also illustrates why renderer
calls and logical draws differ. Consecutive triangle lists can fold
before rendering. The two village routes predominantly used indexed
strips. The crowd had 1,009,224 strips and 821,555 calls with at most
six vertices. The descriptor cache already hit 951,876 times.

**Merge control.** At 3703, 14,687 of 14,847 crowd calls were strips.
The skin path expands each strip separately with alternating winding,
then passes triangle lists to the backend. With merging enabled,
14,847 calls produced 183 batches. With
`PSPRECOMP_DX12_BATCH_MERGE=0`, they produced 14,847. Both had 44,729
triangles. Across the window the split run produced 1,019,843 batches
and the original village produced 862,467. The command, draw, vertex
and triangle totals matched their merged controls. Concatenating the
raw strips would introduce triangles between them.

With only frame timing enabled on the normal executable, a crowd run
with merging and a second without gave median wall times of 18.679 and
28.019 ms in that window. Median presentation time went from 1.500 to
9.145 ms and pictures above 33.3 ms went from zero to seven. Exclude
the reverse pair because another game started during its second run.
A single pair gives only a preliminary estimate.

**What repeats.** Compare the length and all bytes of each accepted
skin draw record to the previous accepted record in the same vblank.
These records contain shader inputs including world and bone matrices,
material and lighting. Vertex bytes and indices are separate.

| Route | Accepted records | Exact repeats | Repeated bytes | Different despite same draw revision |
| --- | ---: | ---: | ---: | ---: |
| Village | 861,376 | 799,008 | 170,585,472 | 18,892 |
| Village crowd | 1,018,752 | 929,616 | 211,688,832 | 26,292 |

The draw revision alone is unsafe as a reuse key. In particular,
transform data can change without invalidating the draw descriptor.

**Private reuse experiment.** A second test executable kept the same
rendering path and selected reuse with a switch. On a successful skin
draw remember the record length. For the next draw, fetch the last
record's offset from the previous pair of references in the current
skin buffer. Require a nonempty reference array, matching length,
an in-bounds range and a byte-for-byte match before reusing that
offset. Always append fresh vertex data and references. Leave indices,
stream advancement, strip winding, state checks and batch boundaries
alone. This still builds the record and does not remove draw calls.
The experiment changes the amount of data appended to `skin_data`
and copied into the upload buffer at frame submission.

**Transfer and image checks.** In runs through 3850 with the same
burst at 3695, compare the backend's whole-run `transfer_bytes`.
This cumulative counter measures bytes the host reports transferring.
It cannot establish peak VRAM or physical bus traffic. The reductions matched the omitted record
bytes exactly. Each pair had equal vertex, triangle, draw and batch
totals. Repeating with `PSPRECOMP_GE_ASYNC=0` yielded the same record
counts and bytes omitted.

| Route | Reused / accepted | Transfer bytes off | Transfer bytes on |
| --- | ---: | ---: | ---: |
| Village | 1,328,623 / 1,441,362 | 732,952,128 | 404,343,952 |
| Village crowd | 1,470,723 / 1,612,478 | 832,333,888 | 459,030,688 |

Capture 3696, 3704, 3718, 3800 and 3844 in both modes. The first
pairs differed across most of the image at fade-in. One run per pair
hit the burst at 3697. In a fresh control, capture the neighboring
pictures too. All five shots from the delayed village run matched
the control two vblanks earlier. Use runs with the same burst and
draw counts for direct comparisons.

In those matched asynchronous runs, two of five village images and
four of five crowd images differed. The changed images differed at
6–64 pixels out of 1,175,040. Synchronous comparison still found
differences in four village and two crowd images, up to 69 pixels.
Repeated controls varied around the same two small areas near
(430, 314) and (985, 414), but did not reproduce every difference
at the same vblank. Pixel equivalence remains unverified.

**Timing control.** Run the crowd script through 3850 in the same
private binary in order off, on, on, off. Frame timing only, without
screenshots, phase timers or overlapping games. All four hit the burst
at 3695 and recorded the same draw and batch counts. For the 72
pictures from 3701 through 3844, nearest-rank times in milliseconds
were as follows.

| Pair | Median off / on | p95 off / on | Window total off / on |
| --- | ---: | ---: | ---: |
| Off first | 20.085 / 13.846 | 26.060 / 17.536 | 1440 / 1029 |
| On first | 18.077 / 14.145 | 22.177 / 21.750 | 1293 / 1114 |

All four windows stayed under 33.3 ms per picture. This measures a
steady stretch after the initial uploads. Two pairs on one machine
cannot establish a general speedup or explain a rare stall.

Keep the experiment private for now. Next, replay fixed skin inputs
offscreen and compare the record and vertex bytes each reference
resolves to, including changed matrices, buffer resets, rejected
draws, sparse indices and frame replay. Require identical readback
on those inputs before considering a runtime change. The first ten
game captures alone would have given a misleading result.

### DX12 skin record reuse

Implemented on 2026-12-23 after the [private experiment](#ge-draws-and-display-lists).
The shared backend now stores one copy of a run of identical skin
records. Each vertex still has its own byte offset into the raw PSP
vertex stream. No change to the shader, index expansion, draw order,
batch merging or replay format. Set `PSPRECOMP_DX12_SKIN_REUSE=0`
before startup to restore one copy per draw.

**Lifetime.** The previous record's offset comes from the last pair
of vertex references in the current buffer. Require equal sizes and
a valid range before comparing all encoded bytes. A matching matrix
revision or material alone would be insufficient. Save an offset
across vector growth. Update the length only after a successful
submission and clear it with the frame. A rejected draw rolls back
without changing the previous record. Saved frames contain the
references and data together, and replay does not append new records.

**Fixed input validation.** The [offscreen tests](TESTING.md#dx12-skin-record-reuse)
ran the actual vertex shader with expanded indices, native indices
and a disabled control. They checked the record and vertex bytes
addressed by each reference and compared the full 480 × 272 output.
Cases include a sparse quad, a run of three identical records, a bad
index, a longer record with the same prefix, bone and material changes,
and direct triangles differing at a late light component. Reuse and
independent storage produced identical pixels, also after resetting
the frame and replaying with an identity camera. Intentionally
reversing the expected modes failed both storage checks.

**Rebuilt MHFU.** Use the same executable with reuse at its default,
disabled, then back at default. Run the original village and crowd
scripts to 3850 with private saves, no window, limiter, audio or live
input. Take 15 captures per run, at the even vblanks immediately
before, at and after 3696, 3704, 3718, 3800 and 3844. These are
separate from timing. Draw, triangle and batch counts matched within
each route. The backend reported these whole-run totals.

| Route | Draws | Triangles | Batches | Transfer bytes off | Transfer bytes on |
| --- | ---: | ---: | ---: | ---: | ---: |
| Village | 1,557,554 | 4,902,744 | 40,313 | 732,952,128 | 404,343,952 |
| Village crowd | 1,728,670 | 5,500,591 | 41,471 | 832,333,888 | 459,030,688 |

Both enabled runs agreed on the totals. The roughly 45% reduction
measures cumulative bytes reported by the backend. The live game
is not pixel deterministic. Comparing enabled to disabled changed
6 of 15 village captures and 8 of 15 crowd captures, at most 65 of
1,175,040 pixels, all inside x=421–439 and y=311–319. Comparing enabled
to enabled changed 7 and 5 respectively. The same area varied, plus
a second small area in two crowd shots. The repeat did not reproduce
every difference at the same vblank. The evidence for identical output
with fixed inputs comes from the offscreen tests.

**Timing.** Two crowd pairs ran without captures and with frame timing
only. Exclude the first pair due to other games running. In the second
pair the heavy entry picture began at 3697 with reuse and 3695 without.
Align 72 two-vblank pictures starting six vblanks after each burst.
Median host time was 18.582 ms enabled and 22.609 ms disabled, with
p95 of 24.454 and 33.003 ms. Different entry timing changed the
whole-run draw count. Treat this single aligned pair as preliminary.
It does not measure a speedup during the burst itself.

**Regression.** Built on 4095ea3 including the field tests from
6c69f2f. The two GE configurations passed 28/28 each and both game
configurations passed 19/19 each. Coded Arms passed 2/2. MHFU passed
52/53 initially. All 55 runs reached their targets, with 756,158
presentations and all 119 requested screenshots. Ten scenarios used
a hidden test display. The harness used scratch saves and no live input.

In `field_party` the party killed the Giadrome without the expected
hunter-hit message. The same expectation failed on a separate run
with reuse disabled. With the original settings restored the scenario
passed, with hunter 3 hit at 4581. That event varies across runs.
No scenario or expectation was changed.

## NPC rendering and crowd scaling

**Baseline on 61310dd, recorded 2026-12-24.** Keep the carried weapons.
Four standing villagers added more triangles than all the weapons in
either view. Test the busiest camera before raising the population.
The later Hall expansion and strip joining in 0ef9b56 change the
workload. Repeat on that build before choosing a population limit.

### Work per picture

MHFU, DX12 offscreen at 1440 × 816. Medians over 150 two-vblank
pictures per row. Game draws are logical draws that DX12 can batch.
The population column gives the resident list size and the number
outside the holding position at y = −6000. Neither measures visibility.

| Scene and control | Residents / unparked | Game draws | Triangles | GE vertices | GE commands |
| --- | ---: | ---: | ---: | ---: | ---: |
| Pokke, plan off | 15 / 15 | 8,152 | 22,287 | 38,881 | 25,479 |
| Pokke, weapons off | 31 / 26 | 14,049 | 42,049 | 70,437 | 54,350 |
| Pokke, normal | 31 / 26 | 14,261 | 42,768 | 71,580 | 54,799 |
| Pokke, four extra | 35 / 30 | 16,089 | 49,120 | 81,588 | 63,363 |
| Pokke, eight extra | 39 / 34 | 17,917 | 55,472 | 91,596 | 71,927 |
| Hall, plan off | 8 / 8 | 8,074 | 24,599 | 40,665 | 25,118 |
| Hall, weapons off | 14 / 14 | 11,371 | 36,099 | 58,759 | 38,427 |
| Hall, normal | 14 / 14 | 11,876 | 37,771 | 61,441 | 39,724 |
| Hall, four extra | 18 / 18 | 13,249 | 42,539 | 68,955 | 46,245 |
| Hall, eight extra | 22 / 22 | 14,622 | 47,307 | 76,469 | 52,766 |

Subtracting the normal run picture by picture gave identical draw
and triangle deltas for all 150 comparisons in each control. Each
row of four added 6,352 triangles in Pokke and 4,768 in the Hall.
The Hall crossed the original 20-person list limit without a jump
in the slope. All 1,500 pictures had complete counters and zero
texture uploads. Loading into town is a separate cost.

Turning the plan off removes several systems together. Turning only
weapons off preserved the roster and removed all 13 weapon assignments
in the log. This saved 719 triangles in Pokke and 1,672 in the Hall.
The added people use a standing model. An equipped party, a moving
crowd or a different camera could scale differently.

### Host time and memory

For timing, leave the extra GE and GPU diagnostics off. Of ten runs,
three matched pairs overlapped other games. Exclude both sides of
each affected pair. The two remaining pairs ran eight extra first,
then normal. Each row covers 150 pictures. Times are ms per picture.
The last column gives peak working set and sampled peak private bytes
over the full process run, in MiB.

| View | Wall p50 / p95 / p99 | Over 33.33 ms | GE p50 | Hooks p50 | Approx. CPU | Memory |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pokke normal | 18.31 / 24.04 / 27.24 | 0 | 15.76 | 0.43 | 21.1 | 486 / 726 |
| Pokke +8 | 21.27 / 28.38 / 31.50 | 1 | 18.96 | 0.40 | 24.3 | 487 / 725 |
| Hall normal | 16.62 / 21.58 / 25.14 | 0 | 14.05 | 0.51 | 19.7 | 489 / 728 |
| Hall +8 | 20.57 / 25.99 / 29.96 | 0 | 17.79 | 0.54 | 25.2 | 490 / 728 |

The change tracked GE worker time more closely than hook time.
The worker overlaps other work. Never add those columns to wall time.
One pair per view cannot establish a reliable frame rate or a small
memory difference. No GPU timestamps or VRAM measurements were taken.

A separate PowerShell process sampled the game about every 200 ms.
Record log length alongside TotalProcessorTime and find the last
reported vblank at each byte offset. Divide CPU time between the
first and last samples inside the window by half the elapsed vblanks.
The estimate includes all threads and may exceed wall time. Use the
maximum sampled PeakWorkingSet64 and PrivateMemorySize64 for memory.

### Repeating the comparison

Use the scripts and scratch saves in `profiles/mhfu/test/regress.psd1`.
Disable the window, limiter, audio and live input. Enable
`PSPRECOMP_FRAME_TIME_DIAG=1`. With prefix `PSPRECOMP_MHFU_` set
`VILLAGE=1`, `VILLAGE_LOG=60`, `VILLAGE_LANE=0` and `LIVING_WORLD=0`.
Keep culling at default. Set `VILLAGE_SEED` as follows.

- Pokke uses `village_crowd`, seed 5, no walk. Stop at 4200.
- Hall uses `hall_lively`, seed 1, `PSPRECOMP_WALK_CAMERA=89CBD04` and
  `PSPRECOMP_WALK=4000@10300,11150;9640,10440;b32768;u6500`.
  Require stage066 to stage085. Stop at 7200.

Set `VILLAGE=0` for the plan control or `VILLAGE_ARMS=0` for the
weapons control. For the additions keep both enabled and populate
`VILLAGE_ADD` with four entries per row joined by `|`. Use columns
0 through 3 and row 0 for four people or rows 0 and 1 for eight.

| Scene | Entry | x | z |
| --- | --- | --- | --- |
| Pokke | `1.8/0A@x,-704,z#6C` | 9750 + 140 × column | 10000 + 110 × row |
| Hall | `4>1.8/13@x,4,z#6C` | 4650 + 120 × column | 5550 − 130 × row |

Check the resident lists every 60 vblanks and confirm GE calls only
on the odd vblank in each pair. Enable `PSPRECOMP_GPU_TIMING_DIAG=1`
and `PSPRECOMP_GE_PHASE_DIAG=1` for counts. Omit both diagnostics
and the `--ge` argument for timing.

```text
node tools/test/frame_pacing.js --workload --ge --span 2 --start 3901 --end 4200 pokke.err
node tools/test/frame_pacing.js --workload --ge --span 2 --start 6901 --end 7200 hall.err
```

## Follow-up on 2026-12-22

The [feature/poc comparison](https://github.com/VFansss/hell2k/compare/6c7f0409e4a7121b83943fa39de0f6d75351de18...4d254f3499ed65252de10e967e22373e1a421185)
covered 19 commits and 37 changed files. The most useful changes for our
static recompiler are the tests for resuming execution after a slow path.
This was a source review. We did not run their builds or verify platform
performance claims.

1. **Check the complete result of a delay slot.** Their
   [Wasm execution test](https://github.com/VFansss/hell2k/blob/4d254f3499ed65252de10e967e22373e1a421185/tests/test_jit_wasm.py)
   distinguishes a slow memory access on its own from one in a branch's
   delay slot. The [block builder](https://github.com/VFansss/hell2k/blob/4d254f3499ed65252de10e967e22373e1a421185/src/jit/jit_block.cpp)
   also treats link operations specially. In our AOT path, extend the
   source-order checks in `tests/test_main.cpp` with compiled fixtures.
   Run a taken branch, an untaken likely branch and a linking call with
   a store in the slot. Alternate RAM and VRAM. Check the final PC, link
   register, number of writes and stored value. The untaken likely branch
   must leave the destination untouched. Our AOT memory path does not
   require their interpreter restart convention.
2. **Keep dispatch tied to the loaded image.** Their
   [engine](https://github.com/VFansss/hell2k/blob/4d254f3499ed65252de10e967e22373e1a421185/src/jit/jit_engine.cpp)
   associates cached blocks with an overlay tag. Our overlap tests already
   exercise a replacement at the same PC. For a future dispatch cache,
   repeat A → B → A with identical entry bytes and different later blocks,
   including a transfer to a registered host hook. A stale entry or skipped
   hook must fail the test. Retain the framework's existing range ownership
   and unload checks.
3. **Keep unsupported operations observable.** Their
   [host tests](https://github.com/VFansss/hell2k/blob/4d254f3499ed65252de10e967e22373e1a421185/tests/test_host.cpp)
   exercise an interpreter fallback. For static recompilation, a comparable
   check is to pair a known decoded but rejected control-register access
   with a legal register access. The new [generated scan](COMPATIBILITY_AUDIT.md#generated-traps)
   records the emitted reason even when a decoder-only scan is clean.
   A trap in generated output still needs execution evidence.

The [current licence inventory](https://github.com/VFansss/hell2k/blob/4d254f3499ed65252de10e967e22373e1a421185/THIRD_PARTY_LICENSES.md)
declares AGPL-3.0-only for the project. The linked Wasm test, block
builder and engine individually declare MIT. No code, fixtures or assets
were imported.

## Source use

hell2k [declares AGPL-3.0-only](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/THIRD_PARTY_LICENSES.md)
for the project. The linked format notes, extractor and overlay dispatcher
each carry an MIT identifier. Check the individual file and its notices
before reuse. This review uses independent tests and source references.
No external implementation or game data is included.
