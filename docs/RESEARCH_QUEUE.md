# Research queue

Work for the research agent (Codex), set by the game lead (Claude Opus).
The split, from the owner (2026-12-20): Opus works on the game; framework
research, verification and tooling go here.

## How this queue works

- Take the first item marked **open**, mark it **taken (date)**, and work
  on it in your own worktree and branch (`codex/framework-research`, in
  `C:/dev/recomp/wt-codex-research`). Never commit to `framework`: Opus
  works there with uncommitted changes, and a commit on top of them can
  sweep them up or collide.
- Do not edit game code (`profiles/*/host/`) or the game's docs
  (`profiles/*/LEARNINGS.md`, `profiles/*/README.md`). If a finding
  needs a game change, write it under the item and Opus picks it up.
- At most three games may run at once between both agents. Never build
  in a worktree while a game from that worktree's build is running.
- Every claim needs a control run that comes out different
  ([TESTING.md](TESTING.md), "Control run"). No game data in the
  repository; `node tools/publish_check.js` must pass.
- When an item is done, mark it **done (date, commit)** and write under it:
  what was found, how it was tested (with the control), and what Opus has
  to do, if anything. Opus reviews it before merging into `framework`, and
  the owner approves any push.
- Add new items at the end when your research turns them up.

## Items

What the owner meets while playing (a lag, a fault on screen, a sound) is
game work for Opus even when the fix is in shared code; such items are
marked taken by Opus below. The research agent works outside the game.

### 1. `vsocp` and the MHFU Boomerang (done 2026-12-21, c4cfef7)

**For Opus.** Review c4cfef7, rebuild `psp_recomp`, regenerate MHFU
`main` with the same seeds and ranges, then rebuild the native game.
The previous generated main still has the unsupported call. No gameplay
patch is needed. The overlay uses the helper through its existing entry.

**Who calls it.** In `game_task`, the item handler checks for item 57
(Boomerang) at `0x09A9CDE0` and calls the projectile factory at
`0x09A9CF80`. Type 28's draw callback at `0x09B905F8` is reached through
the main image's function pointer at `0x089BD928`. It calls
`sub_08897CA8` from `0x09B906D0` and negates the result for the model's
pitch. For the motion vector at object offsets +0xA0/0xA4/0xA8 it uses
`-atan(y / sqrt(x*x + z*z))`. Only the |ratio| >= 1 branch needs
`vsocp.s` at `0x08897CF8`. It supplies the saturated complement of the
squared ratio divided by one plus the squared ratio, before a square root.

**Evidence.** Private generated copies logged the item ID, draw callback,
return address, pitch inputs and first instruction hit. Repeat the
`item` route with test pouch `57:3` instead of potions. Control `58:3`
(Throwing Knife) on the same route produced no helper calls. The neutral
Boomerang produced 256 sampled angles within 0.000001 radian of atan.
For directional throws end item_walk after (9562,8376) and append
`11200:0:1400:128:0` or `11200:0:1400:128:255` to elderquest_buttons.
Both gave variant 2. No tested throw reached the steep branch naturally.
The instruction was exercised directly in the following control.

A separate local harness generated the actual helper (start
`0x08897CA8`, size `0x80`), passed ratios in f12 and checked f0 and the
return PC. The old generator stopped at the unsupported instruction for
1 and passed 0.5. The new one returned for all 14 inputs including
both signs of 1 and infinity. At 10000 the preceding float calculation
rounds to 1, so the correct complement is 0 and the angle differs from
host atan by about 0.0001 radian. Hardware bit accuracy remains
unverified.

**Framework.** Both generators now call the shared AllegrexContext
implementation. This checkout has no independent CPU interpreter dispatch.
Each scalar expands to the saturated complement followed by the saturated
input. Pair mode repeats this for the second lane. Triple and quad remain
unsupported. See the [VFPU manual](https://pspdev.github.io/vfpu-docs/)
and PSP-3000 prefix results (vfpu-docs f283bbb), with PPSSPP 28d1d93
as a behaviour cross-check. Pokee is LocalBBQ/Pokee-MHFU_Recomp,
MIT at 7dfffcd, used for item IDs. No external code was copied.

- Both CTest suites passed. A separate sweep checked 524,288 combinations
  of source and destination registers, width and mask. Rechecking 300
  images removed exactly this PC (MHFU 56 to 55, Coded Arms still 153).
- All 34 MHFU and 2 Coded Arms scenarios passed at their requested stop
  frames on e42aaf8 with this change. Nine used a private hidden display
  build with scripted input only, including the three camp-travel checks
  from item 8. No real input or player saves. The later bbc1174 renderer
  changes were outside this run.

### 2. `vcrs.t` and `vdet.p` (done 2026-12-21, 70d439b)

**For Opus.** Review 70d439b. Neither current game needs regeneration
for this pair. For a port with either old trap, rebuild the generator
and regenerate the affected units. Item 1's MHFU main step still applies.

The shared and legacy generators use fixed lane selectors on multiply
for the partial cross product and a signed dot product for the
determinant. See [the product tests](FRAMEWORK_RESEARCH.md). Original
control on the same synthetic ELF gave two `vfpu1` traps. The updated
scanner reports zero gaps and both recompiled functions return. Inputs
(1, 2, 3) and (4, 5, 6) gave (12, 12, 5) and −3. Full cross and dot
controls gave (−3, 6, −3) and 14.

- All three CTest suites passed. The generated fixture also ran in
  automatic mode and with the legacy generator. Checks include aliasing,
  source modifiers, saturation, masks and prefix consumption. A local
  sweep classified all 16,777,216 register and width combinations across
  both operations. Only triple and pair respectively gained support.
- Rescanning 300 images preserved every gap address (MHFU 55, Coded Arms
  153). All 36 regression scenarios passed on 41fe04f with this change,
  covering 488,458 frames. Nine used a private hidden display adapter for
  scripted input. The games check for regressions. The synthetic fixture
  exercises the instructions directly. No hardware comparison was run.

### 3. Overlay identity (done 2026-12-21, 9436424)

**For Opus.** No MHFU change indicated for the current corpus. All 298
indices are distinct and the main dispatch buckets end below the overlay
regions. Forward and reverse swaps matched fresh registration at every
aligned PC checked. See [results and reproduction](FRAMEWORK_RESEARCH.md#mwo3-overlay-identity-and-dispatch).

The compiled same-header A/B/A fixture passed with exact image matching,
full-range removal, unknown-image rejection and recovery. The controls
retained stale code after a skipped load or an incomplete replacement.
All four CTest cases passed. The overlay test also passed with production
fast paths. The separate overlap diagnostic exposed item 9. If MHFU ever
restarts inside one process, reset the profile's resident IDs per runtime.
A fresh runtime with the previous ID silently skipped its first install.

### 4. Reused textures (done 2026-12-21, 122107e)

**For Opus.** Review the shared renderer change on
`codex/framework-research`. No profile edits or game regeneration needed.
[Reproduction and timing](FRAMEWORK_RESEARCH.md#texture-reuse-within-a-frame)
cover the offscreen fixture and two pairs of village runs. Full source
validation costs more work on flush-heavy streams. The paired timings
did not show a consistent slowdown.

DX12 returned red twice after a red-to-blue overwrite and TEXFLUSH
in both RAM and VRAM. Software returned red then blue. Flushes now
revalidate the source, and same-frame image versions keep earlier
draws intact. Tests include unchanged bytes, no flush, repeated flushes,
restoring red and a four-texel edit missed by the old RAM sampling.

Both seven-case CTest suites passed with `PSPRECOMP_TEST_GE=ON`.
All 36 game scenarios passed on the research branch with no rejected
texture decodes. Nine input scenarios used a private hidden-window
build. Desktop input and audio were off. A separate temporary merge
with GPU skinning (a3ce3eb) passed the software and DX12 texture tests.
The full game runs predate that combination.

### 5. Data decoded as code (done 2026-12-21, ad67d04)

**For Opus.** Rebuild `psp_audit_image` with the JS auditor. Compare
the default and `--segments` reports with [these instructions](COMPATIBILITY_AUDIT.md#separating-likely-text-from-other-candidates).
No game regeneration needed. Keep the raw totals for probes and strict
mode. The text hint alone cannot establish that a PC never runs.

| Local scan | Decoder candidates | Likely text | Review |
|---|---:|---:|---:|
| Coded Arms executable sections | 153 | 0 | 153 |
| Coded Arms full executable segment | 14,283 | 4,778 | 9,505 |
| MHFU main and 298 overlays, jobs ranges | 55 | 0 | 55 |

The full segment includes the sections. All three examples from the
original question fell outside the default scan and were classified as
likely text. Of the 4,778 hints, 4,734 were in `.data` and 44 elsewhere
outside `.text`. These results leave the normal candidate totals intact.

The local generated Coded Arms units contained 6,430 fixed-PC trap calls
at 6,271 distinct PCs. Of those PCs, 3,002 had four printable bytes.
The full-segment probe matched 4,452 distinct traps, including 2,665
likely text sites. The other 337 printable trap PCs came from checks for
control flow in delay slots (263) or unsupported CFC1 registers (74).
These checks are outside the auditor's two decoder categories.

Both seven-case CTest suites passed. Adding a direct or tail call moved
both synthetic printable sites back to review. Unowned sites and a delay
slot shared with the ELF entry stayed in review. A text-only report still
failed strict mode. This was a static check with no gameplay changes.

### 6. Drawing on its own thread for MHFU: `PSPRECOMP_GE_ASYNC` (taken by Opus, 2026-12-20: not for the research agent)

The village with Lively Pokke goes over the frame budget, and the sound
lags (the owner's third play test, 2026-12-20). Measured with
`PSPRECOMP_FRAME_TIME_DIAG=1` over vblanks 7000-10000 of the village (runs
ft_off and ft_on, same seed): with the villagers off a frame takes 13.4 ms
(GE 9.3, game code 3.5); with them on, 20.9 ms (GE 16.0, game code 4.2).
Nearly all of the cost is GE work, done on the game's thread in turn with
the game code. Opus has cut what the game work can (hunters away on a
quest are no longer drawn).

`PSPRECOMP_GE_ASYNC=1` runs GE work on a worker thread, which could
overlap the two (about 16 ms instead of 21). It has no notes and no MHFU
test.

- Run the full MHFU regression set with it on; list what differs (any
  failure, any picture that changes, any `fatal` from the worker).
- Measure the village and the hall with it on and off (frame-time lines,
  same seed and script), and a hunt.
- Report whether it is safe as MHFU's default, and if not, what breaks.
- Control: the same runs with it off.

**Answered (Opus, 2026-12-21).** Four fixes, all inert unless the switch is
on, except the last, which is in the shared runtime: a stall moved while the
worker stopped is not lost; a finished list's callbacks run on whichever
thread is running at its next system call; MHFU's frame-start wait (a loop
with no system call, sub_088597BC) is hooked to finish the GE work first;
and a callback started after a system call now resumes after the call, not
at its stub (it ran the call twice: MHFU took lock 771 twice and hung at
vblank 18). MHFU boots and plays with the switch on, pictures unchanged; the
village median picture goes from 40.8 to 37.1 ms. `PSPRECOMP_GE_ASYNC_TRACE=1`
keeps worker events, thread switches and semaphore traffic in memory and
prints them at exit. Details: MHFU LEARNINGS "Drawing on its own thread".

### 7. Characters cost CPU work per piece, not GPU draw calls (taken by Opus, 2026-12-20; answered)

The guess here was GPU draw calls. Measured (runs bon1/2, boff1/2, a new
`gpu_batches=` total on the `GE GPU backend:` line): the backend already
merges about 80 game draws into one GPU draw; about 100 GPU draws a picture.
Moving small pieces into view space so they share a transform cut GPU draws
by 15 % and changed frame time by nothing measurable, so it was not kept.

Where the GE time goes, village with Lively Pokke (`PSPRECOMP_GE_PHASE_DIAG`,
vblanks 7000-10000): about 6,300 PRIMs and 31,000 vertices a vblank;
vertex decode 8-11 ms (skinned and lit on the CPU, one piece of about 5
vertices at a time, too small for the parallel decoder), draw setup 3-4 ms,
handing to the backend 3-4 ms, the display list 4-5 ms. The fix in the
game: the village no longer draws people the camera cannot see. A faster
per-vertex decoder for small skinned draws stays open (shared code: run
every MHFU and Coded Arms regression).

### 8. Which of the 209 decoder candidates execute? (done 2026-12-20, 07d2bee)

**No observed trap hits.** [Probe instructions](COMPATIBILITY_AUDIT.md#checking-which-decoder-gaps-run).
The scanner counted candidates by image and PC. The
probe watches calls to the generated unsupported-instruction handler.
It covered 200 distinct sites directly.

| Image | Candidates | Emitted traps | No direct probe |
| --- | ---: | ---: | --- |
| Coded Arms BOOT.BIN | 153 | 149 BREAK 7 | 4 vsrt4.q |
| MHFU main | 56 | 44 BREAK 7, 6 MADD, 1 vsocp.s | 5 MADD |
| MHFU overlays (298) | 0 | 0 | 0 |

- 160 BREAKs follow a nonzero branch with DIV or DIVU in its delay
  slot. The other 33 are in the delay slot of a branch likely on zero.
  Preserve these guards. No printable ASCII examples from item 5
  contributed to the 209.
- The five later MADD instructions sit beyond an earlier unsupported MADD
  in their generated blocks. The follow-up below reached all five.
  The four Coded Arms candidates fall in a gap after a return and before
  the next generated label. Whether they are live instructions remains unknown.
- Item 1 lead for Opus. The MHFU scalar `vsocp` at `0x08897CF8` is in
  `sub_08897CA8`. The main image alone missed its caller. Scanning the
  primary code ranges of all 299 images found a direct call in
  `game_task` at `0x09B906D0` (return `0x09B906D8`), confirmed in
  generated unit 0009. Trace this call on a hunt to narrow down its
  purpose. A call target alone cannot establish execution of the trap.

**Verification.** Both CTest suites passed. A compiled synthetic branch
logged its unit and label on both runs and a hit only when taken. The
instrumented builds used game code at d3a93b6 and isolated test saves.
Every run showed live unit markers and reached its requested software
present count. Coded Arms logged 15 distinct units and 205 nearby
labels over 7,800 frames. MHFU logged 3 and 12 over 450,700 frames.
Nearby labels are controls only.

Both Coded Arms and 25 of 28 MHFU scenarios passed. Six additional
windowed scenarios were excluded. With the window off, `livingworld`,
`livingworld_save` and `livingworld_dead` missed camp travel. The key
script logged presses but the display input path returns before the key
mapper in headless mode. All three failed the same checks at the same stop
frames after relinking with the ordinary uninstrumented main library.
Treat the travel paths, other untested gameplay and interpreter-only
execution as unverified. No change to the games or decoder.

**MHFU MADD follow-up (done 2026-12-21, 659efbd).**
[Three controlled calls](FRAMEWORK_RESEARCH.md#mhfu-madd-reachability)
reached all 11 sites. Formatting a large double used eight, a
`game_task` setup path used two for the RNG and `download_task`
used one for integer parsing. The original build trapped on all three.
A private prototype passed the calls, 294 HI/LO checks and all 34
offline scenarios. None of those scenarios hit a MADD. The prototype
scan left the same 44 BREAK guards.

**Signed MADD implementation (done 2026-12-21, 1ddd684).**
The original generator trapped on the first synthetic input. The new
`madd` test passed 294 single and 294 paired cases, including a return
delay slot. Both default and production fast-path builds passed all
eight CTest cases. The regenerated main matched the prototype on all
31 controlled runs. Both Coded Arms scenarios and all 34 MHFU scenarios
passed at the requested stops (7,800 and 480,658 presentations).
Nine scripted scenarios used a private hidden window. Desktop input
and audio were off. No online session was tested.

**For Opus.** Review 1ddd684 on `codex/framework-research`. Rebuild
`psp_recomp` and `psp_audit_image`, regenerate MHFU main and rebuild
the game. Only unit 0000 changed relative to the previous generator.
The remaining 44 MHFU sites are BREAK guards. All 153 Coded Arms
candidates are unchanged. No profile or overlay changes are needed.

### 9. Overlapping generated-unit dispatch (done 2026-12-21, 28d1da6)

**For Opus.** Review the runtime change on `codex/framework-research`.
No profile edits or code regeneration needed. MHFU's main buckets end
below its overlays. Profiles must still identify each load and call
`unregister_range` before installing a replacement.

The [overlap test](FRAMEWORK_RESEARCH.md#reproducing-the-overlay-check)
is now required. Before the fix a chained call returned A's marker 1
after exact lookup had switched to B. The neighboring bucket control
passed. Both now return 2. Removal disables intersecting fast buckets
for that runtime, preserving exact entries outside the range. Tests
cover partial overlap across two buckets, re-registration, direct and
indexed chains, nested and outer dispatch, and unknown images.

All five CTest cases passed in both default and production builds.
All 298 MHFU images matched fresh registrations in both orders
(15,681,216 comparisons). Both Coded Arms scenarios and all 34 MHFU scenarios
passed at their target frame counts. Nine scripted input cases used
a private hidden-window build. Desktop input and audio were off.

### 10. Scheduler stop reporting and quest abandon (investigation done 2026-12-21, 4490d55)

**For Opus.** Rebuild both native games before using the stricter
[regression runner](TESTING.md#running). No guest regeneration or profile
edits. The false deadlock report and false pass are fixed. The original
freeze near vblank 11500 remains unexplained.

A timer can reach the diagnostic stop inside `activate_next_thread`.
The enclosing wait then sees a failed switch and reports a deadlock.
`Runtime::stop` now keeps the first cause until the next `run`.
The host omits the error backtrace for the requested vblank stop.
The runner accepts only the exact stop line and keeps existing golden
screenshots if a scenario fails.

**Controls.** On the merged baseline (6631146), `abandon` passed at
both 16500 and 16450 with all three shots. Both reported delay deadlocks.
With the change the full run passed and 16450 failed with the actual
stop in the report. Coded Arms boot passed at 1300. Stopping at 1299
with both screenshots failed and preserved the previous golden files.
Both CTest configurations passed 9/9, including a parser test and a
runtime test that failed before the fix. All 34 MHFU and both Coded
Arms scenarios passed at their exact targets (488,458 presentations).
Desktop input and audio output were off. Nine scripted cases used a
private hidden window.

**Semaphore 769.** Four full abandon repeats per graphics mode
(`PSPRECOMP_GE_ASYNC=1` and `0`) all reached 16500, plus a ninth
in the suite. One run per mode used a private trace filtered to the
semaphore so unrelated events could not fill the trace buffer.
Both identified `CsePspSndDrvBgn` (initial 0, maximum 1). Only guest
thread 8 waited, returning to `0x088A4028`. Signals returned to
`0x0889F068`. All 1,001 waits starting in vblanks 11000–11999
per trace cleared within one vblank, including 11500 to 11501.
Each trace ended with a normal pending wait at 16499. The last wait
alone cannot establish a lost signal. No sound or scheduling changes.

If the freeze returns, keep the failing run under its own tag. Capture
the first stop, last advancing vblank and stage transitions. Compare
pending waits and signals with these traces before changing the scheduler.

### 11. Shared host tests (done 2026-12-22, cb63ffe and 1355ccf)

**For Opus.** Review the [host tests](TESTING.md#shared-host-tests) on
`codex/framework-research` from c9804ac. Rebuild both native games. No
profile edits, guest regeneration or new dependencies. Enable both test
options in a native profile build to include `host_psp`.

- **cb63ffe** adds four game-independent tests for the adapter API,
  transforms, navigation and collision. A failed empty rebuild left
  links from the previous area. The new grid must have zero links.
  A segment crossing the common edge of two triangles returned ten
  hits. Sorting equal distances by triangle groups repeat visits
  before deduplication. Both tests failed on the old code and passed
  with the fixes.
- **1355ccf** connects the shared PSP self-test to CTest before boot.
  On both original builds the dormant test expected a VCS-specific
  release address. The shared host releases after the exact submitter
  thread and handoff PC dispatch. The replacement checks 16- and
  272-byte reads against both wrong-thread and wrong-PC controls.
  The legacy VCS profile is unchanged. A new semaphore case verifies
  that one unit cannot wake a two-unit waiter, then checks preemption
  and both return contexts on the second signal.

A clean Debug build passed 4/4 standalone targets without Node or a
profile. Default and production fast-path Release builds passed 13/13
each, including the two renderer tests. The two profile builds passed
12/12 each, including `host_psp`. All 34 MHFU and both Coded Arms
scenarios passed with exact stops and 488,458 presentations in total.
Saves were isolated, nine scripted scenarios used a private hidden
window, and desktop input and audio output were off.

### 12. Coded Arms VSRT4 reachability (done 2026-12-22, 1dd50c1)

The four sites are in two small routines with no generated labels.
The [relocated image check](FRAMEWORK_RESEARCH.md#coded-arms-sorting-helpers-2026-12-22)
found no direct entrances or absolute pointers, against 30 matches
in the adjacent windows. No live execution was established. The
references disagree on source prefix handling. Leave the four sites
visible until we have a real caller and a prefix test. No game change.

### 13. Audit code generation (done 2026-12-22, 1dd50c1)

Use [the generated scan](COMPATIBILITY_AUDIT.md#generated-traps) after
regeneration. In the synthetic control, FCR0 and FCR31 both decode.
Only FCR0 emits a trap. Import-only mode stays unchanged.

- MHFU main plus 298 overlays yielded 44 fixed PCs, all BREAK 7 in main.
  The 331 internal entry guards are separate.
- Coded Arms yielded 6,430 calls at 6,271 PCs and 21 entry guards.
  Delay-slot diagnostics covered 1,698 PCs and CFC1 checks covered 74.
  One PC had two reasons (syscall and delay slot). Only 149 PCs fell in
  the executable sections, all BREAK 7. Treat the remainder as leads
  outside those sections. None of these counts measures execution.

### 14. Visual checks (done 2026-12-22, 1dd50c1)

[Compare local shots](TESTING.md#comparing-local-captures) before
accepting a golden set. The checker caught a one-pixel change, missing,
extra, resized and corrupt shots, and flagged an unstable repeat.
Both Release configurations passed 14/14 and both profiles passed 13/13.

Compared archived captures from the stop-reporting and shared-host
sweeps. All six Coded Arms shots matched. Of 78 common MHFU shots,
14 matched and 64 changed. The older directory also had 33 shots from
tagged experiments with no counterpart. Keep comparison roots clean.

Three fresh hall runs on the same build stopped at 7000. Golden creation
passed. Both shots differed on repeat, and deliberately requesting just
the first shot flagged the missing second shot. Those two visual failures
are expected controls. Keep unstable shots out of mandatory visual gates.
No production change or full game sweep in this batch.

### 15. Texture and memory measurements (done 2026-12-22, 1dd50c1)

See [the timing table and reproduction steps](FRAMEWORK_RESEARCH.md#where-village-entry-stalls-2026-12-22).
Eight full hall/village runs passed. The current 64 MiB heap showed
no pressure on those routes. Four shorter armour controls isolated
40–44 ms in hooks on vblank 3512, under 0.2 ms with armour off.

For Opus, repeat on the latest game branch. Time the first eleven body
builds separately and investigate the independent CPU cost at 3511.
The measurements predate the new house backs. Keep armour enabled for
play. No tuning or game edits were made.

**Checked on the game branch (Opus, 2026-12-22, one run each).** Hooks at
3512: 47.9 ms with armour, 0.1 ms without. Pictures at 3508, 3512 and 3516
are all black: this is between character select and "Now Loading". The
bodies are built there on purpose, because one at a time they were hitches
in play (20-28 ms each). 3511 and 3513 are slow with armour off too (72.6
and 47.2 ms), under the same black screen. What a player can see is the
fade-in at 3695 (68 ms with armour, 58 without). No change made.

### 16. Review hell2k updates (done 2026-12-22, 1dd50c1)

[Reviewed 19 commits](FRAMEWORK_RESEARCH.md#follow-up-on-2026-12-22)
through 4d254f3. The transferable idea is checking execution state
after delay-slot memory accesses. Try a compiled RAM/VRAM pair with
an untaken likely branch as the no-store control. Our existing overlap
tests already cover image replacement. This was a source review only.
No third-party implementation was used and no new runtime is needed.

### 17. Compiled branch and delay-slot tests (done 2026-12-22, c4edfce)

The [native branch tests](TESTING.md#compiled-branch-and-delay-slot-tests)
run synthetic code through the automatic generator and runtime. Each
pass runs 13 cases in RAM and again in VRAM. Both ordinary branch
outcomes store once. An untaken BEQL leaves the word untouched. A
backward loop stores three times. Other cases overwrite branch inputs
or the jump target during the slot, or save a call's link in memory
for the callee to read. All passed on 126a0f7 with the new tests.

**Negative controls.** In disposable copies of unit zero, introduce
one error at a time. Each change failed its intended case.

| Fault | Case |
| --- | --- |
| Repeat the store of the same value | BEQ taken, watched only |
| Move the store outside the condition | BEQL untaken |
| Read the condition again after a load | BEQ load nonzero |
| Resolve the target after a load | JR load target |
| Make the slot store the old return address | JAL cross-unit |
| Omit stores on taken iterations | BGTZ countdown |

The duplicate passed with tracing off, confirming the value check alone
cannot detect it. Default and production Release suites passed 16/16 each.
The two existing game-profile CTest suites passed 15/15 each after
building the new target. A clean production build with write watches
compiled out passed the ordinary branch test and omitted the watched one.

For Opus, review and merge the tests. No game rebuild or regeneration
is needed. No production code changed and no gameplay sweep was run.

### 18. Visible village fade-in (done 2026-12-22, 5c9292c)

The [measured burst](FRAMEWORK_RESEARCH.md#first-visible-village-picture-follow-up-on-2026-12-22)
on cf40d49 used 68 new textures. The previous armour result at 3512
is separate. With the stock renderer the first village picture took
54–56 ms in the default configuration and 42–45 ms with parallel
texture decoding disabled. A private palette prototype that kept only
its optimized T8 path serial reduced decode time from about 15 ms to
1 ms. With the same instrumentation the picture went from 56.6–57.3 ms
to 42.2–46.2 ms. Allocation still took 12.5–13.4 ms.

Checked 576 synthetic cases and compared 4,182,016 game texels per
threading mode against the original sampler. Small screenshot differences
remain, including two in the extra verification pass. The trials used
the village route to vblank 3900 with a private save. No full scenario
sweep, production change, new runtime switch or profile edit.

For Opus, keep armour preload and global threading defaults. If taking
the prototype forward, repeat on the new crowds, check T8 cutoffs
on other scenes and CPUs, and add permanent decoder comparisons.
The measured improvement alone does not meet the 33.3 ms budget.
Review the report only. No rebuild or regeneration is required.

### 19. T8 palette decoding and DX12 creation (done 2026-12-22, ccdc0e4)

[Measurements and controls](FRAMEWORK_RESEARCH.md#shared-t8-decoder-and-dx12-creation)
on 4dca462 put the first visible picture in `village_crowd` at
50.1–50.4 ms, down from 59.3–60.3 ms. The old route overlapped.
Both still miss 33.3 ms. The decoder builds the palette per mip and
keeps ordinary optimized T8 levels on the caller. Unresolved sources,
short pitches and small mips keep the generic path. Other formats and
the global threading switch are unchanged.

[Permanent comparisons](TESTING.md#indexed-texture-decoding) passed
in both threading modes. Flipping an index bit in a private build
failed the first comparison. The in-game check matched 2,043,904
eligible pixels across the two routes. CTest passed 19/19 in each of
the two GE builds and 16/16 in each game build.

Full regressions on the crowd revision used isolated saves, disabled
host input and audio, and a hidden display for ten scripted scenarios.
Coded Arms passed 2/2 and MHFU passed 38/39 on the first attempt.
All 553,458 presentations matched the requested stops. In `cart`
the hunt was still active at 29,000, so it missed the return to the
Training School. The unchanged scenario passed on both the original
and optimized binaries on replay. The first miss remains unexplained.

After integrating 9806bee into research (4b614d4), MHFU CTest passed
16/16. Targeted checks passed 6/6 with 86,100 presentations across
`cart`, `village_crowd`, `village_lane`, `village_upper`, `village_bath`
and `village_lane_people`. The full sweep and timings above predate
the upper street and baths.

For Opus, review the decoder and tests, then rebuild both games after
merging. No regeneration or settings changes needed. Keep the armour
preload and shared DX12 heaps. Placed resource calls took 11–13 ms
in the crowd burst versus under 0.1 ms for the block search. Test
preparing empty resources early for the 59 of 68 calls using single-level
64 × 64 or 128 × 128 images before considering any backend change.

### 20. DX12 texture reserve (done 2026-12-23, eb7d527)

[Timing and controls](FRAMEWORK_RESEARCH.md#dx12-texture-reserve)
show that 59 out of 68 creations moved out of the first village burst.
The four paired follow-ups on b3ce3d3 saved 8.1–12.6 ms each. One
enabled picture still took 35.9 ms. The first series on c952316 was
mixed, including an unexplained later 69.6 ms picture at 3703.
This redistributes work. It can spend time on images that go unused.

The reserve uses existing heap space for up to 72 never-submitted
images (4.5 MiB maximum). It releases them before growing a heap
under pressure. No profile data, retired images or live descriptors
enter the reserve. Disable with `PSPRECOMP_DX12_TEXTURE_RESERVE=0`
or set 2 for a separate trace.

Both GE builds passed 24/24 including capacity, pressure, shutdown,
readback and the disabled and committed controls. Intentionally
reversing the requested reserve mode failed both negative controls.
Both game builds passed 18/18. With isolated saves, no live input or
audio and a hidden test display for ten scripted cases, Coded Arms
passed 2/2 and MHFU 50/50 on b3ce3d3. All 708,158 presentations matched
their targets. After integrating 7d694c0 in a337103, MHFU CTest passed
18/18 and the additional `field_ranged` scenario passed at 16,500.

For Opus, review the shared backend and rebuild both games after
merging. No regeneration is needed. Compare the control on other
hardware before assuming a stable 33.3 ms transition. The next
measurement should cover the cost of refilling after the burst,
especially around 3703, and how much of the reserve gets used in
longer sessions.

### 21. Frame pacing and reserve use (done 2026-12-23, efe8d18)

[Long traces and controls](FRAMEWORK_RESEARCH.md#frame-pacing-and-reserve-use)
on c8cd0e8 include Opus's c2dea31. Use the new
[offline analyzer](TESTING.md#frame-pacing-and-texture-reserve-logs)
to group consecutive vblanks at the observed cadence. It keeps GE
worker time separate from host wall time.

Keep #20's immediate refill and 48 / 24 targets. In 48 crowd pictures,
46 refills took 6.26 ms total, at most 0.25 ms each. None of the 11
overruns could be explained by that cost alone. The 69.6 ms outlier at
3703 did not recur. Pausing refill left less stock and the timing
sample was inconclusive. Choosing targets from the first request
covered three extra large images in training, with no demonstrated
speedup. Neither experiment entered the runtime.

Both GE suites passed 25/25 and both profile suites passed 19/19.
Targeted runs covered village, village_crowd, field_ledge and training.
The ledge regression passed at 14,000 with three hunters climbing
and jumping. No full scenario sweep for this tooling change.

For Opus, review the results alongside #20. No additional game rebuild
or regeneration for #21 alone. If village stalls persist, measure draw
setup and list processing around the first busy pictures. Separately,
Coded Arms loads the `dao_ogre` model on startup. With that mod alone,
vblank 47 took 297–319 ms. Consider measuring deferred loading through
first use. The isolated 27-second stall remains unexplained.

### 22. GE draws and display lists (done 2026-12-23, a30cde7)

[Measurements, controls and reproduction](FRAMEWORK_RESEARCH.md#ge-draws-and-display-lists)
on bd80510, before the field changes in 6c69f2f. Use
`tools/test/frame_pacing.js --ge` with frame and GE phase diagnostics.
The crowd at 3703 spent 16.0 of 17.7 ms of GE time inside the renderer.
The residual called `list_us` includes 5.4 ms of work inside draws.
Keep DX12 batch merging on. It turned 14,847 calls into 183 batches
with the same triangle count as the disabled control.

In a private test, reusing identical skin records reduced reported
transfer bytes by about 45% across both village routes. Two pairs
saved 3.9–6.2 ms on the median crowd picture after the burst. Using
the draw revision alone would have missed 26,292 record changes in
72 pictures. A two-vblank shift affected the first capture comparison.
After matching draw counts, small pixel differences remained even
with synchronous rendering. Unchanged controls varied too.

For Opus, the prototype stays out of the runtime. Verify identical
shader inputs and fixed offscreen readback before integrating any
reuse. Coded Arms training used no skin calls in the measured window.
Both GE suites passed 25/25 and both profile suites passed 19/19.
The game runs were targeted profiling segments, without a full
scenario sweep. No game rebuild or regeneration needed for #22.

### 23. DX12 skin record reuse (done 2026-12-23, bdb65f0)

[Validation and timings](FRAMEWORK_RESEARCH.md#dx12-skin-record-reuse)
on 4095ea3 including 6c69f2f. DX12 now compares the complete previous
skin record in the current buffer. A match reuses its offset. Vertices,
indices and draw order are unchanged. Rejected draws do not replace
the previous record. Set `PSPRECOMP_DX12_SKIN_REUSE=0` for a control.

Both GE suites passed 28/28 and both profile builds passed 19/19.
The [offscreen tests](TESTING.md#dx12-skin-record-reuse) checked shader
inputs and exact readback through reset and replay. Deliberately
reversing either expected mode failed the storage checks. Matching
village runs transferred about 45% fewer bytes on both routes.
The single uncontended crowd pair had different entry timing. After
aligning the burst, the median was 18.6 ms on versus 22.6 ms off.
Small live pixel differences also occurred between unchanged runs.

Coded Arms passed 2/2. MHFU passed 52/53 initially, with all 756,158
presentations across both games and all 119 requested captures.
`field_party` missed the hunter-hit line while the party still killed
the Giadrome. The disabled control also missed it. An unchanged enabled
rerun passed when hunter 3 took a hit at 4581. No test was relaxed.

For Opus, review the shared backend and rebuild both games after
merging. No regeneration needed. Consider separating the incoming-hit
assertion from the kill scenario now that hunters defend themselves.
No profile changes on this branch for #23.

### 24. NPC rendering and crowd scaling (done 2026-12-24, 085e2e6)

[Measurements and recipe](FRAMEWORK_RESEARCH.md#npc-rendering-and-crowd-scaling)
on 61310dd compare the normal plan to plan off, weapons off, and
four or eight extra standing villagers in Pokke and the Guild Hall.
Each row of four added 6,352 and 4,768 triangles per picture
respectively. All weapons together added 719 and 1,672. No texture
uploads in the 1,500 measured pictures. Keep carried weapons.

Ten additional runs measured pacing without GE phase and GPU
diagnostics. After excluding three overlapping pairs, the median
rose by 3.0 ms in Pokke and 4.0 ms in the Hall with eight more.
One clean pair per view. Both GE suites passed 28/28 and both
profile suites passed 20/20 after building the missing moves test.
The new `--workload` option passed checks on ten diagnostic logs
and a frame-only log. No runtime or game changes.

For Opus, use these as historical controls. Repeat the Hall view
with the larger party plan and strip joining in 0ef9b56 before
deciding a limit. No regeneration or rebuild needed for this tool.

### 25. Differential verification (done 2026-12-24, 907777c)

**For Opus.** Review the [test recipe](TESTING.md#differential-verification).
Reconfigure CMake and build `differential`. No regeneration of either
game is needed. Save a runner before AOT changes and compare the new
runner to it with `tools/test/differential.js --baseline`. Check normal
and watched modes. Keep the existing game regressions.

Eleven synthetic functions run through the real decoder and generated
dispatch in two units, with 16 vectors each in RAM and VRAM. Both builds
must independently match the reference state. This covers selected
inputs only. It does not replay arbitrary game functions. The design
takes the idea of comparing functions across builds from
[f4_decomp](https://github.com/momusdigital/f4_decomp/tree/754ec8de9d7c7e55dc678baaffac2baeb86efade).
The implementation and fixtures are original.

**Control.** In an ignored build directory, compile a copy of unit zero
with the first store in `overwrite` omitted. Link the unchanged registry,
second unit, runner and core. Normal comparison passed because the
second store wrote the final value. Watched comparison exited 1 with
exactly 32 differences, all at `writes[0]` for PC `0x08804080`.
The automated controls also reject a changed operand, a defect shared
by both builds, altered register and memory bits and incomplete logs.

**Results.** The diagnostic and production builds agreed in both
modes at seeds 0, 1, 25, 65535, 123456789 and 4294967295. The MHFU and
Coded Arms builds agreed at seed 25. CTest passed 36/36 in each host
build and 27/27 in each profile. A fresh production build with write
watching compiled out passed both applicable differential tests and
agreed with the diagnostic runner in normal mode. No runtime or profile
source changes for this item.

### 26. Real game function verification (done 2026-12-24, fb43a07)

**For Opus.** [Configure and run](TESTING.md#differential-verification-of-game-functions)
with each profile's own local BOOT.BIN. Keep the existing generated main
library to compare with the new isolated build. CMake builds both
runners with the `game_differential` target. No runtime changes or full
regeneration needed. Keep the game regressions for integration coverage.

**Results.** The existing main libraries, freshly generated functions
and JS expectations agreed for seven MHFU and six Coded Arms entries.
Each seed covered 224 and 192 cases respectively in normal and watched
modes. Seeds 0, 1, 25, 65535, 123456789 and 4294967295 gave 4,992 case
comparisons across both modes. This covers isolated calls using
controlled inputs, including return slots, signed arithmetic and VFPU
stores. It cannot certify a whole game or the source of a prebuilt
library.

**Controls.** In separate ignored builds, omitting the return-slot
halfword store at the end of MHFU's `store_pair` changed memory word 2
in all 32 cases in each mode. Swapping the middle two Coded Arms
quaternion stores passed final-state comparison but changed write 1
(zero-based) in all 32 watched cases. Each report isolated the affected
function. The wrong BOOT.BIN failed before generation, and swapped
runners rejected the fixture ID.

Both full host suites passed 37/37. Both profile suites passed 30/30.
The production build without write watching passed the three applicable
focused tests. Both freshly generated units also passed normal comparison
at seed 25 when compiled with production fast paths and no write watch.

### 27. Gameplay and overlay verification (done 2026-12-24, 303ba7b)

**For Opus.** [Build and run the checks](TESTING.md#gameplay-sequences-and-overlays).
Rebuild the main runners. For MHFU also point
`PSPRECOMP_DIFFERENTIAL_OVERLAYS` at the prepared `work/images`
directory and build `overlay_differential`. Keep game-derived files
local. No full regeneration or gameplay changes needed for this item.

**What passed.** Coded Arms adds five functions. Two sequences carry
the observed scratch memory into each subsequent call, checking a
limited reload through dry fire and eviction of the oldest hit ID.
Six functions across five MHFU overlays exercise conditional updates,
a halfword adjustment and two stage functions at the same PC. The
production registration manager switches images in one runtime.
The fixtures provide header fields and scratch inputs. They do not
exercise disc streaming, constructors or an entire scene.

**Controls.** In an ignored Coded Arms test build, removing the store
that caps a reload to the reserve produced exactly 18 differences in
each mode, all in Weapon_Reload. Both MHFU runners detected the
single incorrect return when stage066 stayed selected in place of
stage139 at 0x09D63360. The task ID with a stage address was rejected.
A mislabeled game_task ELF was refused before code generation.

**Validation on 4e492b1 plus this change.** Six seeds as in #26,
normal and watched, 768 cases per seed per mode, 9,216 comparisons.
Both host suites passed 37/37, MHFU 33/33, Coded Arms 31/31. The
no-watch build passed 3/3 focused tests and all three sets of fresh
translations matched the linked libraries at seed 25 with production
fast paths enabled. Opus's f494806 arrived after this build.

### 28. Full scenes and overlay streaming (done 2026-12-24, e2bc8d0)

**For Opus.** See [the commands](TESTING.md#full-scenes-and-overlay-streaming).
Build `overlay_stream` alongside #27, with the full MHFU overlay corpus
and matching prepared images. Use the same INI and scratch seed on
both sides. Exact mode is the default. Keep the JSON when using
`--checkpoints-only`. No game or runtime modification in this change.

**Evidence.** Compared 350caed against 482c4e7 (including f494806).
Eleven complete headless DX12 runs totalled 159,500 vblanks and 56
captures. Both MHFU builds ran each route twice. Training ran twice
on the baseline and once on the candidate. All eleven passed the
scenario checks. All three pairs passed checkpoint comparison.
Training also matched all seven probe records and four captures exactly.

The two MHFU routes streamed twelve distinct images in 14 quest and
eight hall transitions. The game logs agreed on the complete sequence,
including the return to camp and village. Replaying each sequence once
in a separate process checked 840,106 and 304,966 resident registrations
respectively, counted again at each step. Every aligned slot across
the four regions matched a fresh registration after each swap. These
are dispatch checks against the same corpus. They cannot establish
PSP equivalence or byte identity of live streamed RAM.

**Open observation.** Exact mode returned 1 on both MHFU routes.
All 28 hall samples matched. On the quest 15 of 203 hunter positions
differed from vblank 17640 through 19320 in area 99. Peak distance
was 124.91 game units between builds and 128.16 on the baseline
repeat. The return to camp and the final village position matched.
Five quest shots and both hall shots differed between builds and on
the baseline repeat. The same candidate differed from itself by
24,513 pixels at quest 16590 and 19,997 at hall 5700, against 24,514
and 21,529 across builds. Keep hall 5700 and 6900 for visual review.
Two runs per build cannot attribute the differences to a specific
change. Local reports and captures remain under ignored build/scene28.

**Controls and tests.** Reinstalling the evicted stage over its
replacement failed the dispatch comparison. A stage139 ELF under the
stage066 name failed its fingerprint. Mutations of the quest log
caught a missing scratch save write, wrong return stage, bad area 99
position, skipped waypoint 48 and incomplete GE work. Fixtures also
reject missing captures on both sides and a console echo without a
response. CTest passed 35/35 MHFU, 32/32 Coded Arms, 38/38 twice
for the host, and 4/4 focused tests without write watching. All five
builds passed the affected checks again after tightening landmarks.

### 29. Cross-image function and symbol mapping (done 2026-12-25, 0998806)

**For Opus.** [Commands and limitations](TESTING.md#cross-image-function-mapping).
Use the private `build/map29/landmarks.tsv` in the research worktree
to look up a stage, then check the live method at vtable offset 40
before relying on its meaning. The adjacent `candidates.json` records
the full map. No symbol files, game code or runtime dispatch changed.

**Finding on 6d47056.** The 298 prepared overlays contain 55,805
primary-code seeds. The scanner kept 12,006 return-terminated ranges.
5,306 belong to 321 cross-image groups, 105 ambiguous. An exact-byte
control found 4,043 candidates. These counts describe seeded ranges,
which can be fragments. An example label propagated between lobby_task
0x09AF0BB0 and game_sub 0x09C23528, a 456-byte exact match. A synthetic
revision test and two copies of the US corpus exercised cross-set
matching. No other retail version has been tested.

**Helpful distinction.** The shared three-instruction getter has 568
instances across the 267 stages and lobby_task, returning 172 distinct
addresses. The known stage066 and stage139 functions at 0x09D63360
return different pointers. The likely landmark method in stage066
is instead at 0x09D63348. It returns the same numeric address as the
one at 0x09D63360 in stage139, with five versus six explicit spots.
Only 223 stages gave a unique plausible record layout. Moving every
pointer by +4 or -4 gave zero hints in both controls. Empty lists,
implicit exits and unfamiliar layouts can be missed. These hints do
not prove that a particular method runs in the game.

**Validation.** All 568 mapped pointer returns matched the independent
reference over 18,176 cases per mode, normal and watched. Selecting
the wrong owner failed at gpr[2] in both modes. Fixtures check changed
constants, field offsets, call targets, delay slots, duplicate names,
bad inputs and missing or ambiguous evidence. CTest passed 39/39 MHFU,
34/34 Coded Arms, both host builds 40/40 and no-watch 5/5 focused.
The final mapper tests passed in every build and both mapped suites
passed again with cases grouped by owner.
### 30. Live MHFU landmark verification (done 2026-12-25, 08b56c5)

**For Opus.** All 223 candidates from #29 matched active stage objects
on the US v1.01 native build based on 11c8d16. The 252 accepted samples
from 16 clean runs cover 197 explicit spot records and 512 explicit
exit records counted once per stage. See [Live stage landmarks](TESTING.md#live-stage-landmarks).
The private report is `build/live30/verified.json` in the research
worktree. Run `node build/live30/recheck.js` there to replay the exact
memory ranges examined. Full temporary RAM files were discarded.
No gameplay change needed for the verified getters.

**Scope.** The hall, first quest and farm regression routes covered
046, 066, 085, 098, 099 and 139. A test unlock reached kitchen 013.
The wider sweep used disposable saves and the existing guest test
controls. A bot changed the current exit destination and moved the
hunter onto the pad, then let the game stream the next overlay and
construct its stage. Each capture preceded that visit's exit edits.
Stage 017 used lobby door 0. Three samples were excluded while the
previous area's pose or camera was still current. Verification covers
the active method, table and explicit lists. It cannot show that every
getter ran, that every area is normally reachable or that every
interaction works. The other 44 stage overlays remain unclassified.

**Two entry-only results.** 221 stages matched at least 120 VBlanks
after their first logged position. Stage 017 matched at 4704–4706
in `entry17` and 126 at 13380 in `third126`. Longer artificial visits
stopped on invalid GE display-list PCs 0x05201010 (`lobby17`) and
0x00FF708C (`retry2`, `retry7`, `fourth126`). A quest redirect to the
lobby area 017 also faulted. None of those failed runs count. Check
normal access and asset context before treating these as game bugs.

**Controls.** A constant 188-byte vtable stride missed 53 methods.
Constructor-derived slots matched all 223 in one hall snapshot, even
for inactive rooms, so the checker requires the live object too.
Substituting the village method or vtable in the house check failed,
as did flipping the last spot byte. The hall-only command confirmed
three stages and failed full coverage as expected. Synthetic checks
cover both lists, the getter, signed offsets, bad logs and transitions.
CTest passed MHFU 40/40, Coded Arms 35/35, both host builds 41/41
each and the focused no-watch set 6/6.

### 31. The 44 missing MHFU stage tables (done 2026-12-25, 21a3a8f)

**For Opus.** The adapter's implicit-exit scan can mix routes from
different quests. Consider selecting the matching group for the six
US v1.01 overrides in `landmarks()`. Keep the upper-half flag check.
No runtime or game changes in this item. See [the inventory](TESTING.md#all-stage-tables-and-quest-specific-exits).

Main wrappers 0x088C7280 and 0x088C7298 pass the word at quest +0x284
in a1 and the stage object in a0. Slots +44 and +48 return the exit
pointer and count respectively. On 261 stages the default methods
read the slot +40 table at offsets 48 and 61. The other six choose
by the full selector word. Unmatched inputs returned null and zero.
Each alternative starts at the following byte offset from the table.
Read 52 bytes per exit, including when alternative starts are 56 apart.

| Stage | Selector → offset → destinations |
| --- | --- |
| 008 | 8 → −112 → 88, 29 → −56 → 246 |
| 089 | 9 → −232 → 90, 10 → −176 → 91, 22 → −120 → 82 |
| 127 | 14 → −208 → 128/197, 15 → −104 → 83/125 |
| 128 | 14 → −208 → 127/129, 15 → −104 → 125/129 |
| 129 | 14 or 15 → −208 or −104 respectively → 130/128 |
| 130 | 14 or 15 → −208 or −104 respectively → 123/129 |

**Positive control.** In `ancient`, save_cleared55 card 12, the bot
moved the hunter onto pads without editing exits. The selector was
15 through 130 → 129 → 128 → 125 → 127 → 83. A redirect from 098
under selector 11 loaded the same Tower tables but none of the four
stages offered a matching exit group. The older bot could not leave
127 on that route. Only 15 has this direct quest transition check.

**Accounting.** Slot +40 identifies all 267 tables. Among the 44
misses, 047/051/072/075/141/145/158/160/212/222/225 contain 22 ordinary
and 21 flagged records in total (225 has only flagged records).
008/127/128/129 use alternatives. The other 29 have no listed spots
or exits. 089 and 130 already qualified in #30 from their spots.
All 15 nonempty misses and six empty ones (080/082/088/090/091/138)
matched live. Combined with #30 this gives 244 distinct live matches,
including its two entry-only cases. Most used redirected travel.

**Remaining 23.** Forced arrivals in 086–087, 131–137, 170–175 and
180–183 faulted at 0x088C6E60, a halfword read at 0x1C after a null
return. 000 faulted at 0x088623DC. In 198–200 the stage and table
changed but the camera still followed area 098 at VBlanks 15420
and 19620. These observations do not establish normal reachability
or defects in ordinary gameplay. Check actual quest or scene owners
before attempting to support those areas.

**Checks.** 580 real methods passed 18,560 differential cases per
mode, normal and watched. A wrong selector and wrong owner failed.
Changed slots or either alternative's data also failed. CTest passed
40/40 MHFU, 35/35 Coded Arms, 41/41 twice for host and 6/6 focused
no-watch. In the research worktree, `node build/live31/recheck.js`
replays 48 accepted samples and six exclusions from 17 clean runs.
`inventory.json`, `verified.json` and `excluded.json` are private there.
The 252 accepted samples from #30 still replay. Full dumps removed.

### 32. Are the last 23 MHFU stages used? (done 2026-12-25, e62260a)

**For Opus.** Retain all 267 registrations. Treat the remaining 23 as
a reset value and likely unused slots in the US v1.01 release. No
quest or Gallery owner turned up. Do not treat failed forced visits
as ordinary gameplay regressions. [Repeat the usage checks](TESTING.md#stage-usage-and-unused-slots).
No game or runtime changes.

| Stage IDs | Evidence |
| --- | --- |
| 000 | The stage field is cleared in edit_task at 0x09A5F894 and game_task at 0x09A61BD8. On newgame at VBlanks 2400 through 8400, four samples showed ID 0 without a loaded stage. At 10400 and 12400 the house had ID 66 and overlay index 98. |
| 086–087, 131–137, 170–175, 180–183 | All 19 share the same six-part scenery directory with zero offsets and sizes. This explains the null resource observed in #31. |
| 198–200 | All three scenery packs match stage001 byte for byte. The Jungle quest control selected map 20, stage001. These copies have none of 001's map, scene or exit references. |

**Independent evidence.** Only these 23 have identical 432-byte
primary code after normalizing three address loads. None has listed
landmarks or incoming exits, even counting flagged records and all
selector alternatives. The standard field path at game_task
0x09A62DDC adds 0x16B0 to the stage ID. For zero this would select
the stage266 code overlay. There are exceptions to the ordinary pack
path. Stage017 shares the empty pack but belongs to lobby row zero.
Stage126 lacks a map entry but has distinct code, an exit and its own
scenery. Neither is in this group.

**Scope and controls.** game_sub 0x09CE4808 has 32 map rows covering
243 distinct stages. The 403 quest records in archive entries 5342–5352
select 29 maps covering 237 stages via record +0x1C. Gallery records
at 0x09A61080 have stride 12. Kind at +4 separates 15 videos from 46
in-engine scenes. The two stage fields at +8/+10 cover 44 stages.
Gallery code at 0x09A5FDB8 selects one and writes GameSys+0x484.
The main path at 0x0886A288 reads it. A video played without loading
a stage. Three rendered scenes loaded 100, 096 and 117. Two normal
quest starts selected 140 and 001. No forced redirects in these tests.

The 5,456 historical logs containing overlay transitions covered 160
distinct stages and none of the 23. Those logs include incomplete runs
and are corroboration only. Downloads, unlisted script paths and other
revisions remain outside the scan. Live coverage remains 244/267.
Private reports in the research worktree are `build/live32/final.json`
and `build/live32/controls.json`. The local corpus tests and five fresh
headless runs passed. CTest passed MHFU 41/41, Coded Arms 36/36,
both host builds 42/42 and focused no-watch 7/7.

### 33. Automatic world navigation (done 2026-12-25, 026798c)

[Plan a route](TESTING.md#automatic-world-navigation) with the US
v1.01 quest selector and stage ID. The offline tool reads 29 quest
maps covering 237 distinct stages. From camp, 228 of 249 map and
stage combinations are reachable through listed exits. We found
545 directed links on 559 pads after setting aside 21 flagged records
and the three returns below. Preserve one-way links. Use the selector
overrides from #31 before searching. Tower 128 leads straight to 127
on map 14. Map 15 needs 125 in between, confirmed in gameplay.

**Three shared-room exits.** Each destination belongs only to the day
map of the pair. Neither night camp has a listed path to the shared
room. The room still contains its day exits under the night selector.

| Field | Day / night | Exit | Day test | Night walk control |
| --- | --- | --- | --- | --- |
| Jungle | 6 / 20 | 120 → 113 | Walked from 110 via 114 and 113, and separately via 111, 112 and 113 | 4 had no exit to 120 |
| Volcano | 5 / 19 | 169 → 167 | Walked from the arrival point inside 169 after entering from 167 | 64 had no exit to 169 |
| Volcano | 5 / 19 | 169 → 168 | Walked from the arrival point inside 169 after entering from 168 | Same night control |

In three separate night runs we redirected the **first camp exit**
to 120 or 169, then placed the hunter on the unchanged return pad.
The game loaded 113, 167 and 168 respectively, with both the quest
and GameSys selectors still set to night. This tests what happens
after artificial entry. It gives no evidence of ordinary night access.
Exclude those three links at night. Keep them during the day.

**Walking limits.** The two Volcano return runs moved the hunter to
earlier pads up to entry into 169. From there the walker took each
exit using controller input alone. Full walks from camp stalled at
162 → 163, 166 → 163 or 167 → 169. The night walker also stalled at
59 → 60. Approaching 167 from both 162 and 164 via 166 reproduced the
failure. Climb attempts at 162 and 167 failed. We saw a later walk
token report success while still in the source area. Check actual
overlay and hunter changes before crediting progress. Use `--avoid`
for a local retry. A failure from one approach cannot justify dropping
the exit from the graph.

**Evidence.** 21 isolated headless runs with copied regression saves
and the HP diagnostic reached all requested stops (472,500 VBlanks).
101 samples matched the live stage object, camera, quest selector,
GameSys, methods, table and lists. The 74 in-map crossings cover 44
distinct links. Of these crossings, 33 were walked (23 distinct links).
Others used position controls. Excluding the three redirected entries,
all 77 tested crossings had a logged hunter position within the source
pad radius and first destination X/Z within 7 units of the record.
Later returns from 83 to 127 and 4 to 3 fell outside the sampled routes
and receive no credit. Private replay in the research checkout with
`node build/live33/recheck.js` uses retained ranges and logs. See
`build/live33/final.json`. Synthetic and private controls passed,
including alternate selectors, unreachable members and invalid targets.
CTest passed 42/42 MHFU, 37/37 Coded Arms, 43/43 twice on the host
and 8/8 with write watching disabled.

**For Opus.** The `--field` output for selectors 11 and 3 matched all
35 directed links in both existing Guild tables, including order.
Use this to check new fields locally. Keep quest selector and Guild
index separate. The tool changes no gameplay. A useful next test
is to track the arrival pad when reproducing the Volcano stalls and
require the walker to confirm its destination before advancing.

### 34. Automatic navigation regression reports (done 2026-12-25, f1c1b09)

[Run the probes](TESTING.md#navigation-regression-reports) before
and after a walker change. Pass the two local executables explicitly
and choose fresh tags. The four-case example takes the same route
scripts as #33 without editing positions or reading guest RAM.
The other seven cases cover alternate approaches, climbs and negative
controls. The runner checks input fingerprints. The reporter validates
complete headless logs, the actual stage sequence, hunter samples and
walker messages. It leaves the gameplay implementation alone.

**Controls for Opus.** Two runs on the same research build for each
case below reached the exact stops, 212,000 VBlanks in all. Both sides
had identical route outcomes. Final positions varied on stalled walks.
This measures repeatability. No gameplay fix was under test.

| Case | Observed on both runs | Useful check |
| --- | --- | --- |
| jungshort | All four crossings through 114, 113, 120 and back to 113 | A transient missing-exit message can precede a successful crossing. |
| walkv | 161 → 162 at 14190, then no arrival in 163 | First no-progress report at 15352. Check this leg before interpreting later waypoint targets. |
| voleast | 161 → 162 → 166 → 167, then no arrival in 169 | The walker reported success for 167 again at 18971, without another load or area change. |
| nojump | Four crossings from 58 to 64. The request for 169 was denied. | Expected refusal on map 19. No unintended crossing. |

**Earlier logs.** Of the eleven #33 controller walks, two completed
their full routes, one held at the expected missing exit, seven stalled
and one went off route. The last was night Jungle. It denied 120 in 4,
then returned to 3 at 18690. This is a failed stay-in-place control.
It does not establish access to 120. Three logs had unmatched claims
for area 167. Recheck the historical inputs and map membership locally
with `node profiles/mhfu/tests/navigation_report.js RUNS WORK BOOT.BIN`.

**Verification.** Synthetic controls cover false and missing claims,
unexpected loads, missing or repeated poses, altered inputs, incomplete
runs, fixes and regressions. The CLI rejected invalid comparisons
and returned 1 for unchanged failures. CTest passed 43/43 MHFU, 38/38
Coded Arms, 44/44 twice on the host and 9/9 without write watching.
Private evidence in the research worktree is under `build/live33` in
`nav34-original.json` and `nav34-comparison.json`. The corresponding
log pairs and input records are under `mhfu` with tags `nav34a` and
`nav34b`. To isolate an issue, select its case and read the first
failed leg and diagnostic frames, then compare against a fresh run.

### 35. Camera regression analyzer (done 2026-12-25, 457513e)

[Run the camera probes](TESTING.md#camera-regression-and-projection-coverage)
against a private MHFU build or point the analyzer at existing regression
logs. It checks the heading and eye actually reported by the camera,
including the previous update's view when the requested yaw changes.
No changes to gameplay, camera hooks, presenting or the original scenarios.

**Turn control.** The tent turn requested 359.82° and drew 358.68°.
Restoring zone cameras left the input turn intact but the drawn view
turned 0°. The 3D step at VBlank 14710 was 23.43 units with easing
and 217.33 without. A 349.41-unit inward correction at 14548 passed
in both. Classify inward versus outward by the horizontal radius about
the stationary hunter, then measure displacement in three dimensions.
This is a different measurement from the eye's distance to the moving
look point.

**Aim control.** The 65° hunt view settled at 50° during aim and
returned to 65°. The 58° recording also passed with its own expectation.
Disabling widening held all three readings at 50°. A separate control
kept the key script but disabled the window. The log showed key presses
without the bow moving. The headless runner sends Triangle and R to the
guest instead. In the passing test the eye moved 187.19 units during
aim and returned to the original coordinates. Keep the PC regression
for window input. Neither test proves crosshair placement or final
presentation timing. The report should not be used to measure the
late turn in the renderer.

**For Opus.** Use `-Case corner` for changes to wall handling and
`-Case wide` after aim or FOV changes. Both commands run without a
window. To replay the original windowed controls use
`node profiles/mhfu/tests/camera_report.js RUNS`. Private examples
are in `build/live35/camera.json` in the research checkout.

### 36. Effect projection coverage (done 2026-12-25, 457513e)

[Inventory and trace](TESTING.md#camera-regression-and-projection-coverage)
direct overlay calls to 0x088144B4. Of 298 prepared US v1.01 images,
two have matching calls. The log uses the return address, eight bytes
after the call. The regular main return at 0x088145DC is separate.

| Resident image | Return addresses | Evidence |
| --- | --- | --- |
| lobby_task | 0x09AF9374 | Literal angle. The lobby task gives way to game_task on departure. |
| game_sub | 0x09C6CF9C, 0x09CBD48C, 0x09CC2BF4, 0x09CCAFD8 | Literal angle. No confirmed dispatch in the probes. |
| game_sub | 0x09CC0E3C | Angle via f23. Confirmed in stage 047 during field_monoblos. |
| game_sub | 0x09CC1118 | Alternate path through the same routine. No confirmed dispatch. |

**Matched control.** The effect identified by Opus as the moon's glow
reached 0x09CC0E3C at both 58° and 50°. Only the wide run logged an
override at VBlank 17130, matching two earlier recordings. Each traced
run gave 2,144 chained attempts and 2,144 ordinary trace records for
the site. These can be the same work. Count the site once. The other
six remain unobserved. A resident image, the main return or a counter
without a return address cannot establish coverage.

**A lead for the second branch.** In game_sub at 0x09CC0D98 the routine
loads 50° into f23. The loop reads a flags word at 0x09CC0DE8.
Bit 0 takes an earlier path. With that clear, bit 1 selects the
observed call at 0x09CC0E34. With both clear, bit 2 selects 0x09CC1110.
I checked all eight low-bit combinations against the branch instructions,
including their delay slots. Values 2 and 6 take the observed path.
These calls are mutually exclusive in one iteration. For a targeted replay,
look for an effect record whose low three bits equal 4. Its visual
identity is still unknown. No effect flags were edited.

**Verification.** Eighteen fresh headless diagnostic runs reached
343,800 VBlanks across 47e783b and f545e60. This includes deliberate
failures and early runs before the projection hook was available.
The three reusable commands reproduced all expected positive cases.
The six runs on 47e783b predate the hook. The other twelve used f545e60.
Run `node profiles/mhfu/tests/projection_coverage.js WORK RUNS ON OFF`
with two traced Monoblos tags, wider first. See `build/live35/moon.json`,
`coverage.json` and `earlier.json` locally. Strict coverage returned 1
for the six gaps. Tests reject wrong overlay owners and malformed or
incomplete evidence. CTest passed 48/48 MHFU, 43/43 Coded Arms,
49/49 twice on the host and 11/11 focused tests without write watching.

### 36a. Follow the six remaining projection sites

**Done (2026-12-27, 13e276e).** The [two new replays](TESTING.md#projection-triggers)
and stage scanner cover the leads from #36. No gameplay or renderer edit
is needed on this evidence. Keep the lobby effect outside hunt FOV changes.
Use separate results for scripted inputs, redirected stages and forced
effect data. A successful `--require-all` alone cannot tell them apart.

| Return address | Trigger and control | Evidence |
| --- | --- | --- |
| 0x09AF9374 | In the Kitchen Board dismissal scene, answer **No**. The chef celebrates among flowers. Answering Yes or changing a chef into a comrade did not hit it on the copied saves. | 146 chained attempts on stage013, no hunt override. The lobby constructor 0x088C5A8C was called from 0x09AD3E74. |
| 0x09C6CF9C | Smoke Bomb, item 70. The same script with item 7 missed. | 989 chained attempts on stage098 at each FOV. Only the wide run logged the override, at VBlank 11628. The throw reached 0x09B63310 with a2 zero, then 0x09C6BB08 with a1 one. |
| 0x09CBD48C | Type 6, constructor 0x088C3B5C | 173 on stage021 and 170 on stage184. |
| 0x09CCAFD8 | Type 32, constructor 0x088C566C | 341 across stages 034 and 035, 348 across 187 and 188. |
| 0x09CC2BF4 | Type 15, constructor 0x088C454C | 255 on stage124 in each run. Wait after loading. The first override came at VBlank 18990, over 2,000 VBlanks after arrival. |
| 0x09CC1118 | Type 13, constructor 0x088C435C, alternate layer | Forced only. 26 chained attempts at wide FOV, 12 at stock. The unedited stage047 control reached 0x09CC0E3C only. |

**Stage controls.** In two private field_monoblos runs with hunt autopilot
off, the diagnostic driver redirected the first usable exit and placed
the hunter in it. The game streamed and drew each destination. The wide
route was 045 → 021 → 034 → 035 → 124. Stock used 045 → 184 → 187 → 188
→ 124. Each of the three addresses appeared only on its predicted stages.
All three logged overrides on the wide route and none on stock. The routes
and builds differed, so use the matched Smoke Bomb pair for an isolated
FOV comparison. These runs establish rendering after a forced transition.
They do not establish normal quest access or identify the visible effects.

**Alternate branch.** The 267 stage images contain 63 direct calls to
the type 13 constructor in 53 stages. The stage argument's halfword at
+2 indexes 28-byte presets at 0x09CF8C80. The game stores the pointer at
object +148. Of those calls, 61 in 51 stages select at least one layer
for 0x09CC0E3C. None select 0x09CC1118. Preset 4 was live on stage047.
Changing its flags at 0x09CF8CF4 from 0x602 to 0x604 briefly, then restoring
them, reached the alternate path without replacing a call or patching code.
No ordinary trigger is known. A future capture with the low three bits
equal to 4 and no guest edits would change this finding.

**Checks.** The local evidence in `build/live36a` covers 18 headless
DX12 runs and 268,610 VBlanks across e5dbeb9 and a26ef5b. See
`scripted.json` (3/7), `routed.json` (6/7), `diagnostic.json` (7/7),
`wide.json` (7/7 with six overrides) and `routes.json`. Counts are
chained attempts, never added to ordinary dispatch records. One stock
driver stopped at its snapshot check before writing anything (flagB).
After correcting the snapshot offset, flagC verified the stage and
original flags before the edit. The new per-site gate returned 1 for
misses and 2 for an unknown address. All five CTest suites passed
(50 MHFU, 45 Coded Arms, 51 in each of two host configurations and
39 with AOT write watching disabled).
