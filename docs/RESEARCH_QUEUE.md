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

### 1. `vsocp`: the one real VFPU instruction MHFU's code reaches unsupported (open)

MHFU's generated code has exactly one VFPU instruction that falls back to
`rt.unsupported`: `0xD0456041` at `0x08897CF8`, in a maths helper
(`generated_unit_0004.cpp`, after `vrsq`, `vmul`, `vasin` and `vcmp`; it
looks like part of an arcsine or arccosine routine). By its fields (op
0x34, group 2, operation 5) it is `vsocp`. Our decoder knows `vocp`
(operation 4), `vsgn` (10) and `vfad`/`vavg` (6, 7) in that group, but
not `vsocp`. No play test or regression has reached it yet (the game
would stop with an unsupported-instruction error), but any quest that
calls the routine would.

- Decode it, lower it in the code generator and the interpreter, and test
  its result with known inputs against the VFPU reference
  (`C:/dev/refs/sources/vfpu-docs`, GPL: learn the behaviour, never copy
  code; see [REFERENCES.md](REFERENCES.md)). Note the prefix rules
  (`prefix_compat.txt`: `vsocp.p` uses the swizzle to replicate its
  input).
- Control: the same test word before the change goes to the unsupported
  path.
- Find which MHFU function holds `0x08897CF8` and what calls it, so Opus
  knows what in the game uses it.
- `C:/dev/refs/pokee` has a decoder with `Vsocp`. Its origin is not in
  `C:/dev/refs/PROVENANCE.tsv`: find out where it comes from and under
  what licence before reading it for more than the encoding.

### 2. `vcrs.t` and `vdet.p` (open)

From [FRAMEWORK_RESEARCH.md](FRAMEWORK_RESEARCH.md): both decode to the
generic `vfpu1`. Neither game reaches them (no `rt.unsupported` for
either in MHFU's or Coded Arms' generated code, 2026-12-20), so this is
for other games. Use the test values in that note.

### 3. Overlay identity (open)

The open question in [FRAMEWORK_RESEARCH.md](FRAMEWORK_RESEARCH.md): a
synthetic A/B/A swap at one address, plus an unknown image, to show that
no stale registrations survive a swap.

### 4. Reused textures (open)

The texture flush test in [FRAMEWORK_RESEARCH.md](FRAMEWORK_RESEARCH.md)
(red, then blue at the same address, with and without `TEXFLUSH`, software
and DX12).

### 5. Data decoded as code (open)

Most of Coded Arms' `rt.unsupported` entries are text in data read as
instructions (ASCII words such as `0x6E756F53` "Soun", `0x63736964`
"disc", `0x67756C50` "Plug"). They never run, but they hide real gaps in
counts like the auditor's. Teach the auditor (or the analysis) to set
apart words that are printable ASCII inside a function body with no
caller, and report the real ones separately.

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
- The five later MADD instructions sit beyond an earlier unsupported MADD in their
  generated blocks. Check them again after implementing MADD. The four
  Coded Arms candidates fall in a gap after a return and before the next
  generated label. Whether they are live instructions remains unknown.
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
