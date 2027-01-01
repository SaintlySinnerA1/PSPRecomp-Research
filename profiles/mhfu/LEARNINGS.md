# MHFU: what we learned, in order

A running journal of porting Monster Hunter Freedom Unite (ULUS-10391 v1.01). [README.md](README.md) holds the game's facts as they stand today. This file holds **how we got them**: what we tried, what turned out to be true, and how we found out. Read it to pick the work back up, or to see how a problem like yours was cracked.

Lessons that apply to any game also go in [docs/PORTING_PLAYBOOK.md](../../docs/PORTING_PLAYBOOK.md), and choices in [docs/DECISIONS.md](../../docs/DECISIONS.md).

**Adding to it:** append a dated entry at the end, before the "Open questions / next" section, which you should keep current. Say what you tried, what you learned (including wrong turns, briefly), and where it lives in the code. Quote error messages verbatim.

---

## 2026-12-09: Starting point

- **Disc.** ULUS-10391 `DISC_VERSION` 1.01. Its SHA-1 matches the USA hash listed by mhfu-decomp, so the dump is good.
- **Other ports existed already.** Four projects were found, with their licenses (see README → References).
  - Pokee-MHFU_Recomp (MIT, same PSPRecomp base, USA v1.01 only) already plays whole hunts.
  - None of them has a scripting API.
  - Decision: build on our own stack, because the point is the Coded Arms mod platform, and use the others as references.
- **Asking "can we reuse their compiled output?"** No: generated code is specific to one generator and one runtime. What transfers is *knowledge*: their notes on HLE behaviour, error codes and addresses. That's why this file exists.

## 2026-12-09: Reading the disc

- **BOOT.BIN is not encrypted.** It's a plain fixed-address ELF EXEC at 0x08804000 with no relocations, built by the same Metrowerks compiler as Coded Arms, so our RE tooling worked after a small change (`lib/elf.js`: EXEC means load base 0). `psp_analyze` found 4,028 functions.
- **The ELF declares 298 overlay sections of size 0.** That was the first sign the real code is elsewhere: in `DATA.BIN`.
  - The region table at 0x089CBB90 gave four load regions (task, sub, em, stage).
  - The regions lie inside BOOT.BIN's own BSS.
- **DATA.BIN cipher.** We found it by reading the game's own reader, not by guessing: `sub_0884EC3C` (seed), `sub_0884ECAC` (next key), `sub_0884EA1C` (decrypt).
  - A byte-substitution table, then XOR with two LCGs.
  - Each file is seeded with its start sector.
  - Reimplemented in `tools/databin.js`; `tools/extract_overlays.js` pulls out all 298 overlays (header "MWo3").
  - **Unsolved:** files 0..2 don't decode with the sector seed.
- **How the game reads the archive.** The `fakeRofsLoader` thread takes the archive's base sector from `sceIoGetstat` `st_private[0]` and reads raw sector ranges `disc0:/sce_lbn0x…_size0x…`. Some archive files are Sony PRXs.

## 2026-12-09: Teaching PSPRecomp about overlays

The framework assumed a single module, so we added (commit e5f467c):

- `AnalysisOptions` with code ranges and extra seeds.
- `psp_recomp --code-range / --seeds / --context / --prefix`, which generates each overlay as its own corpus (`recomp_unit_<ovl>_NNNN`, `register_overlay_<name>()`).
- `Runtime::unregister_range` and a missing-function hook.

Results:

- `prepare_recomp.js` wraps each overlay as an ELF and seeds it with entry points found in *other* images. Overlays call straight into main and into each other: `game_task` has 6,657 calls into main.
- Everything is generated in about 30 s (184 MB of C++).
- Coverage: 4 uncovered instructions in main, 5,341 of 1.18 M in overlays. (Corrected 2026-12-10: those were not real gaps; see "Overlay coverage sweep".)

The host side is `host/mhfu_overlays.cpp`. It hooks overlay init (0x0890DEBC) and swaps the region's registrations by header index (+4). Dispatch misses trigger the same check as a fallback.

## 2026-12-09: First boots

Each of these stopped the game once; all are now in the playbook.

1. **"All PSP threads completed" at pc 0.** `.sceStub.text` was inside the code range, so stub calls chained inside the unit and never reached HLE. Main's range now ends at 0x0890DF58.
2. **`No function at 0x089B93D8`.** Metrowerks put static-constructor code in `.data`. It's added as an extra range, and the same pattern held for 271 overlays (`No function at 0x09C1B780` was the overlay version).
3. **`--prefix must be a C identifier`.** Bash collapsed an empty TSV column; fixed with a "-" placeholder.
4. **`sceKernelLoadModuleByID` rejected fd 4.** It was a virtual-disc handle; now accepted.
5. **Nested-wait error inside an interrupt.** `ChangeThreadVTimer` calls `ChangeThreadPriority` from inside the timer interrupt; rescheduling is now deferred while `host_call_depth > 0`.
6. **No frame pacing.** MHFU never calls `sceDisplayWaitVblank*`. It is paced by a vblank sub-interrupt (int 30) and two VTimers, so the host now times those itself.

## 2026-12-09: Naming every import, text and name entry

- **All 272 imports named** from PPSSPP's HLE tables (read-only checkout; names are facts, code not copied). `host/mhfu_nid_names.inc` holds names the core registry lacked, and `configs/nids.csv` now has everything.
- **sceLibFont** came out as the first big missing piece. It is drawn from Windows GDI Arial (`host/mhfu_font.cpp`).
  - Wrong turn: reporting the font's own `tmMaxCharWidth` spread menu text wide.
  - The game spaces by max width, so we report the widest printable ASCII glyph instead.
- **OSK (hunter name):** auto-accepts `MHFU_OSK_TEXT` (default "Hunter").
- **WLAN:** character creation reads the MAC address (hunter ID), so `sceWlanGetEtherAddr` returns a fixed, locally administered MAC and the switch reads "off".
- Result: language select → Capcom/Dolby logos → title → Game Menu → Character Creation with the 3D hunter.

## 2026-12-09: Learning from another port (Pokee-MHFU_Recomp)

We cloned it read-only (MIT) and had a subagent mine its host notes. Useful facts:

- SIZES returns "no data" (0x801103C7) when there is no save.
- Memory-stick devctls (0x02015804 / 0x02415821 register a callback, notify 1); power callback 0x1084; `sceUmdGetDriveStat` 0x32.
- Dialog lifecycle INIT→VISIBLE→QUIT→FINISHED→NONE.
- Data Install details and a few addresses (listed as unverified in the README).

It boots the unmodified game with no boot-path patches, which told us every hang so far was ours to fix in HLE, not a game quirk to patch around.

## 2026-12-09: The save loop ("Memory Stick Duo™ found.")

**Symptom:** after "Save this character? Yes", the game showed "Memory Stick Duo™ found." and went back to the menu, every time.

How we cracked it:

1. **First fix (needed but not enough).** SIZES answered "OK" for a save that didn't exist. It now reads names from msData and returns 0x801103C7.
2. **Finding the decision point.** The message-dialog HLE log was extended to print the caller (`ra`, `sp+0xC`). That led to the dialog wrapper `sub_088BFEF8`, then to the save state machine `sub_088BA870`.
3. **Reading the state machine.** If the load result was 0x80110307 (flag +0x9AC) **and** +0x978 == 0, it shows message 0x3D ("Memory Stick Duo™ found.") and aborts.
4. **Who sets +0x978?** Callback `MSSample` (`sub_088C0200`), registered through devctl `fatms0:` 0x02415821.
5. **Callback diagnostics** (`PSPRECOMP_CALLBACK_DIAG`) showed "notify" but never "deliver". The owner thread sleeps in `sceKernelSleepThreadCB`, and only our vblank `*CB` wait ran callbacks: Coded Arms never needed more.

**Fix:** every `*CB` wait delivers a pending callback, then re-enters the wait (`with_callbacks`).

## 2026-12-09: The save path `<>`

**Symptom:** `filesystem error: in create_directories: The filename, directory name, or volume label syntax is incorrect. ["…\ULUS10391<>"]`, and the run died on the SAVE call.

**Cause:** MHFU's `saveName` is `"<>"`, the PSP placeholder for "no suffix", and `<` and `>` are illegal on Windows.

**Fix:** `"<>"` maps to empty and all Windows-illegal characters are stripped. A failed directory creation now returns an error to the game instead of throwing.

**Result:** the first save is written: `ULUS10391/MHP2NDG.BIN` (1.48 MB), `ICON0.PNG`, `PIC1.PNG`.

## 2026-12-09: All missing imports at once

**What happened:** after the save, `Missing HLE import ThreadManForUser::sceKernelGetThreadCurrentPriority` stopped the run.

**What changed:** instead of fixing imports one crash at a time, we listed every import with no host registration. That became `tools/missing_imports.js`.

**What it found:**
- 1 real gap, `sceKernelGetThreadExitStatus`.
- 61 network imports, which now return 0x80410001 ("not available").

## 2026-12-09: Black screen after "Welcome to the world of Monster Hunter"

**Symptom:** black screen, no crash, game alive.

Investigation, step by step:

1. **Stall dump** (`PSPRECOMP_EVENT_DIAG` + `_STOP_POLLS`). `readThread` was polling the event flag "movie manager" and `videoThread` was waiting on it. Both threads were created by the `demo_sub` overlay.
2. **Disassembling `demo_sub`.** We wrote a small overlay disassembler (overlay file + load address → `decode()` from `re/lib/disasm.js`) and mapped stub addresses to NIDs through `generated_registry.cpp`. That showed:
   - the movie state machine at 0x09C1A480, with its jump table at 0x09C1B700;
   - the playing state sets bit 0x100 once per frame;
   - `videoThread` waits for 0x100, calls `sceMpegGetAvcAu`, then `sceMpegAvcDecode` with frame width 0.
3. **Wrong turn.** Frame width 0 looked like the bug, but the host already treats 0 as "default width".
4. **`PSPRECOMP_MPEG_DIAG`** showed AUs read but zero decoded frames, and `source=""`. The decoder finds a movie by matching its PSMF header against `.PMF` files, and MHFU's movies live inside `DATA.BIN`.

**Fix:** `tools/extract_movies.js`. All 17 movies turned out to be *unencrypted* PSMF in the archive. The intro is `movie_0030.PMF`: 5,115,904 bytes, exactly the size the game reported.

**Result:** the intro plays through (Tigrex cinematic). Then `edit_task → lobby_task`, `demo_sub → game_sub`, and stages `stage066` and `stage139` load, and the opening scene runs in the village hut with dialogue.

---

## 2026-12-09: Fast screenshots from DX12 runs

**Problem:** frame dumps only work on the software backend, about 10x slower than DX12. Scripting through menus blind wastes whole runs.

**Fix:** `PSPRECOMP_SHOT_DIR` + `PSPRECOMP_SHOT_VBLANKS` / `PSPRECOMP_SHOT_EVERY` request a snapshot from the DX12 backend (the API the Coded Arms click navigator already used) and write `shot_<vblank>.ppm`. A 15,000-vblank run with 30 shots takes under 5 minutes. Movies (CPU frames) are not in these shots.

The runner `tools/mhrun.ps1` wraps a test: fresh or copied save, button script, shots, a contact sheet (`montage_<name>.png`) and the interesting log lines.

## 2026-12-09: Free control in the village, and saving at the bed

Cross through the opening dialogue (~vblank 10,000–15,500) leaves the hunter in their house in control. **The village action button is □, not ○ or ✕**: the bed's ":Save Game Data" prompt only answers □ (two runs were lost pressing ○ and ✕). The save works through the game's own Yes/No and "Saving..." screens.

That save is kept as a starting point (`runs/save_village`): Continue → character select → village takes ~2,500 vblanks, so a village test is ~80 s instead of 5 minutes.

## 2026-12-09: Is the pad reaching the game? (yes)

The hunter didn't move or react in the first field test. `PSPRECOMP_CTRL_DIAG` (new) logged every `sceCtrlReadBufferPositive` read: the game reads one sample every other vblank (ra 0x08868F6C), with the scripted buttons and stick. Input was fine; the wrong button (above) and no stick in the script were the problem. `PSPRECOMP_CTRL_SCRIPT` entries now take a stick: `vblank:buttons:frames:lx:ly`.

## 2026-12-09: Finding the hunter (it was the camera)

RAM dumps every 50 vblanks (standing, walking, stopped), then a search for floats that change only while walking, found five copies of the position in one block. Pointers into the block led to **0x089CBD04 → the active camera**: +0x00 FOV (30.0), +0x04 far plane (65000), +0x08 aspect (480/272), **+0x20 eye, +0x30 look-at target = the hunter**. The same pointer and layout work in the village and on a hunt.

In the village the camera keeps a fixed offset from the hunter (eye = target + (266.6, 195, 377.7)), so "stick up" always walks along (−0.58, −0.82). The D-pad does not turn it.

Wrong turns: projecting a screen point onto the ground to place an NPC was off by hundreds of units (the projection has a vertical offset and the ground is not flat); solving FOV from two views gave nonsense. What worked:
- **Skeleton search:** bone vectors (x, y, z, 1.0) repeat at a 0x250 stride, one cluster per character, so one RAM dump lists every NPC's position.
- **The stage overlay's zone table** (village, 0x09D6351C, entries of x, y, z, radius, type, id): house door (10270, 11420) r300, Training School sign (8314, 9748) r300, talk points (type 6) such as the Elder at (10509, 8533). On a hunt the same table holds tutorial triggers.
- **An autopilot** (`PSPRECOMP_WALK` + `PSPRECOMP_WALK_CAMERA`) that turns a world direction into the camera-relative stick every vblank. It reached the Elder after the "invisible wall" turned out to be the hunter bumping into her.

## 2026-12-09: Village Elder → Training School → first quest

- **Elder** (□ next to her; ~15 ✕ through her talk) sends you to the Training School.
- **Training School:** the signpost at (8400, 9700) shows "□ : Go to … Training School", which loads `arcade_task`. Beginner Train → Hunter Info (9 pages, Right to turn, ○ back) → Basic Practice → "Would you like to begin training?" (Left + ✕ for YES).
- **Quest:** `arcade_task → game_task`, `stage139 → stage098` (Snowy Mountains), tutorial pages (○ to exit). The base camp renders with the full HUD.
- **On the hunt ○ is the action button:** it opens the Supply Box. ✕ takes each item; a Map, a Mini Whetstone and two more. Start opens the quest menu (Items, Combine, Quest Info, Gestures, Advice, Pause; □ zooms the map).

Whole route from the title, scripted: `runs/supply_taken.txt` (buttons) + `runs/route_school.txt` (walk), about 14,700 vblanks.

**Open bug:** with the Map taken, the minimap shows only the player arrow and the camp icon, not the area shapes. No unsupported-feature counter fires.

---

## 2026-12-09: MHFU moves onto the shared host

This profile's 90-odd copied host files are gone; MHFU builds the shared
`host/` with `host/mhfu_adapter.cpp` (docs/FRAMEWORK.md). The adapter installs
the overlay manager before the shared HLE (`install_early`) and MHFU's imports
after it (`install`), the same order `main.cpp` used. It also answers player
position and camera from the camera block at [0x089CBD04], so shared tools can
ask for them.

Fixed on the way: the plain window title said "Coded Arms", and the Lua
`call` and stack-trace checks used Coded Arms' code range. Hooks stay limited
to the main module (`hook_range`, to 0x08A40000).

Test scripts moved into the repo: `test/regress.psd1` (new game → village;
the first quest from the village save) with its button scripts and routes.
`tools/mhrun.ps1` is replaced by the shared `tools/test/run_game.ps1`.

**Tested after the move:** `newgame` and `quest1` pass on the shared host; "Objective cleared!" is on screen at vblank 20,700 as before. Run time 216 s vs 214 s for the pre-merge build (new game scenario).

## 2026-12-10: The first quest, start to reward screen

Correcting the record: until now this journal had no entry for finishing the
hunt, and the README claimed "start to finish", which was more than was
checked.

- **What `quest1` proves** (`test/regress.psd1`): from the village save,
  Training School → Basic Practice → camp → area 1 → kill and carve a Popo →
  back to camp → deliver. "Objective cleared!" is on screen at vblank 20,700.
- **What happens next** (run `questend1`, to vblank 29,000): the hunter waits
  in camp, then at ~22,800 the **reward screen** opens: "Take reward / Send to
  Item Box / End" and "Time Remaining" counting down from 100. ✕ on "Take
  reward" opens the reward box (3–4 items). The overlay log shows
  `stage098 → stage099 → stage098` and no move back to the village task.
- **Bug: the reward screen's background is noise** (coloured static with a
  band at the top), where the PSP shows a picture. Not investigated yet;
  likely an image the GPU path never wrote back to guest memory, or a
  texture read in the wrong format.
- **The rest of the ending works** (run `questend2`, then `quest1`
  extended): Down, Down, ✕ on "End" → **Quest Results** (~23,600: "Quest
  Cleared, Basic Training - Basics", reward 150z) → **"Would you like to
  save?"** Yes → saving → back at the **Training School** ("You're back,
  huh?"), overlay `game_task → arcade_task`. A training quest returns to the
  Training School, not the village. `quest1` now covers all of this (Stop
  26,000; 439 s) and passes.
- Wrong turn worth recording: from a contact-sheet thumbnail I first read the
  save prompt as "Would you like to leave?", and the trimmed test then
  failed because its last ✕ (the "Yes") was missing. Full-size screenshots
  settled it.
- **Data Install support:** savedata modes FILES (12) and GETSIZE (22) now
  fill in their results (file lists with sizes and dates; free, needed and
  overwrite space) instead of returning success with nothing filled in.
  Layouts from pspsdk `psputility_savedata.h`, result codes from PPSSPP's
  observed behaviour (docs/REFERENCES.md); our own code. Both games'
  regressions pass with it; Data Install itself is not tested yet.

## 2026-12-10: The reward screen's background, and the black dialog dimmer

Two bugs, one cause at the end.

- **The noise was an unhandled GE block transfer.** At vblank ~20,512 the
  game copies the displayed framebuffer (16-bit 5551, stride 512) into RAM
  at 0x0948B650 with GE command 0xEA, then draws that RAM as a 512×512
  texture behind the reward menus. We ignored 0xEA, so the texture was
  whatever was in RAM. Now `vcs_profile.cpp` decodes the transfer registers
  (0xB2–0xB5 addresses and strides, 0xEB/0xEC positions, 0xEE size) and
  copies row by row. Found with a texture watch (`PSPRECOMP_GE_TEX_WATCH`),
  which showed the reward draw sampling an address nothing wrote.
- **The DX12 backend never writes guest VRAM**, so a plain copy reads
  zeros. When the source is a framebuffer, the copy is deferred: the backend
  is asked for a snapshot of that render target
  (`ge_gpu_backend_request_snapshot_of`), and when it arrives (usually 1–2
  vblanks later) it is downscaled to 480×272, packed to the framebuffer's
  16-bit format, written into guest VRAM, and the block copy repeated.
  `PSPRECOMP_GE_TRANSFER_READBACK=0` turns this off.
- **The snapshot was still black**, and so was the scene behind every NPC
  dialog (the software backend shows it dimmed). Bisected with a new
  switch, `PSPRECOMP_GE_SKIP_PCS`: skipping two untextured full-screen
  draws (vertex colour black, alpha 0xA0) brought the scene back. Cause:
  the shared DX12 pixel shader rounded alpha to the framebuffer format
  *before* blending (5551 → 0 or 1, 5650 → 1), so a 63% black overlay
  became 100%. The PSP blends with the fragment's full alpha; only the
  stored value is narrowed. Fixed in `QuantizeFramebuffer`
  (`ge_gpu_backend_dx12.cpp`), which affects every game on the DX12 path.
  Now dialogs dim the scene and the reward screen shows the camp, matching
  the software backend.
- **Test determinism:** the scripted walk sometimes froze at the same
  spot. The frame limiter advances virtual time when the host falls behind,
  so a busy host changed the game's timing. `run_game.ps1` now sets
  `PSPRECOMP_FRAME_LIMIT=0` (no limiter): runs are repeatable and ~30%
  faster.
- **Speed check** after "MHFU lags": `PSPRECOMP_REALTIME_SPEED_DIAG=1` on a
  clean run gave median 100% speed, minimum 96.7%. The lag was two game
  instances running at once.
- Traps: `-ShotEvery 1` from boot writes ~3 MB per frame (21 GB before I
  stopped it), so use `-ShotAt` lists. Only one snapshot can be pending at
  a time, so a transfer readback and a screenshot on the same frame
  collide; the screenshot is skipped. Heavy per-draw logging slows the host
  enough to change walk outcomes; `PSPRECOMP_GE_TEX_WATCH_FROM` starts it late.
- `PSPRECOMP_DMAC_DIAG` (MHFU, sceDmacMemcpy ≥ 64 KB) ruled out DMA: the
  only large copies are at boot.
- Side effect: the same alpha fix brought back the **minimap area shapes**
  on a hunt (they were translucent too).

## 2026-12-10: Overlay coverage sweep

`tools/overlay_coverage.js <work root>` compares every image's code range
(from `work/jobs.tsv`) with codegen's `covered_ranges.txt` and reads the
words in each gap. Result: **every non-zero word in all 299 images (main
plus 298 overlays, 1.45 M words) is generated.** The gaps are all harmless:
259,757 one-word gaps are branch delay slots (emitted with their branch but
not listed in the ranges), 5,651 two-word gaps are a delay slot plus a zero
alignment word, and 297 sixteen-word gaps are overlay headers. The
"5,341 uncovered instructions" figure from 2026-12-09 was measured without
the delay-slot rule and should not be quoted. The sweep can't see an
indirect jump into the middle of a function that isn't a registered entry;
only playing the content finds that.

## 2026-12-10: "No sound" was the test runner, not the game

A WAV capture (`PSPRECOMP_AUDIO_WAV`) of a scripted village walk was 57 s of
zeros. I took that for a real bug and followed the sound path through the
game. That path is worth keeping, because it is now mapped:

- **Game side.** Play-sound is 0x08883988(soundobj = [0x08A62EAC], bank,
  id, ...) (address from Pokee, MIT). It sends 64-byte commands to the
  Capcom Sound Engine's queue at 0x09A0B6FC (head +4, count +8, capacity +C,
  buffer +10; type = word − 0x10000000, 14 handlers in a table at
  0x08932008).
- **Driver.** `CsePspSndDrvThread` runs a tick function (0x0889F9C4) about
  once a frame. It owns 32 voice slots at 0x09A0E50C (0x2C bytes each;
  pending-work bits at +0xC: 0x4000 set voice + key on, 0x8000 key off,
  0x4 volume, 0x400 pitch, 0x800 and 0x8000 others).
  `CsePspSasRendThread` (0x088A356C) applies those bits (0x088A43C0 →
  0x088A4408), then mixes through small wrappers (0x088973F8 key on,
  0x08897524 set voice, 0x088972A0 core) that check SAS is ready
  ([0x08A8B30C]).
- **The game's printf** is 0x0880D9EC. The driver only prints its version
  banner ("Capcom Sound Engine for [PSP] Ver1.8"), so nothing errs. New
  switch `PSPRECOMP_GAME_PRINT=1` (`mhfu_hle.cpp`) hooks it natively and
  prints every message as `[game-print]`.
- **Where the sound went.** With `PSPRECOMP_SAS_DIAG`, key-ons appear once
  the walk starts (VAG voices, looping); a run with no input never triggers
  a sound. `[audio] output` (now with `vol=` and `peak=`) showed 11,779 of
  17,200 buffers non-silent at full volume. The host mixer then dropped
  them: it places each buffer on the game's clock, and with
  `PSPRECOMP_FRAME_LIMIT=0` (the test runner's default since this morning)
  the game runs ~30× real time, so every buffer lands beyond the ring and
  counts as `overrun_frames`. With `PSPRECOMP_FRAME_LIMIT=1` the same walk
  records 100 s of audio, around −20 dB RMS, silent only while loading.
  `run_game.ps1` now says so.
- Tools added on the way: `PSPRECOMP_COUNT_PC_ARGS=N` prints a0..t1 and ra
  for the first N hits of each `PSPRECOMP_COUNT_PC` address. Note that
  `COUNT_PC` only sees calls *between* generated units: a call inside one
  unit is a C++ goto. That made 0x088838B0 look unreached at first.
- Wrong turn: I suspected the recompiler of running a likely-branch's
  delay slot (which overwrites the compared register) on the not-taken path.
  The generated C++ for 0x088A4428 is correct.

## 2026-12-10: The intro movie, and screenshots of it

`newgame` with `PSPRECOMP_MPEG_DIAG` decodes all 1,890 frames of
`movie_0030.PMF` (64.7 s) into two RAM framebuffers (0x09518000 and
0x095A0000, 8888, stride 512). The DX12 backend sees no draws, and after 4
empty frames it hands the window to the CPU path, which shows those buffers.
Screenshots came from the GPU snapshot only, so none were saved during the
movie. A RAM dump decoded with the scratch `decode_fb` script showed a
correct frame. Now `run_shot_schedule` falls back to the displayed guest
framebuffer when no GPU frame arrives within 8 vblanks, and `newgame` keeps
two movie shots (6,800 the title logo, 8,200 a Tigrex).

## 2026-12-10: Hunter and monster HP (combat test switches)

- **Monster HP:** RAM dumps every 20 vblanks while `quest1` kills the Popo,
  then a search for small int16s that only fall and end at 0. Runs are not
  exactly repeatable (the kill landed 40 vblanks apart), so only a value
  that fell in both runs counted: 38 → 18 → 1 → 0 and 38 → 13 → 0.
  `PSPRECOMP_WATCH_WRITE` showed the overlay setting it to 38 and lowering
  it on each hit. The init code walks a 20-entry list at
  `[0x09C122B0]+0x1220` (main code reads that pointer 29 times, so it is
  not overlay-specific); the Popo is entry 4, so **HP = int16 +0x2E4**.
  Entries 0–4 are the five Popos (kind 0x46); entry 5 (kind 29, 4,000 HP)
  is not on screen, likely a big-monster slot.
- **Hunter HP:** main global `0x08A62D7C` points at the object whose
  position matches the camera target. Of its 100-valued int16s, +0x45C is a
  frame counter (code adds 2 each frame), +0x460 and the copy at 0x09A05242
  change nothing on screen, **+0x45E is max HP** (setting it to 30 shrinks
  the bar's frame) and **+0x324 is HP** (30 → green to 30, the rest red).
  Found by forcing each candidate to 30 and screenshotting the HUD.
- **Switches** (`mhfu_adapter.cpp` `on_vblank`):
  `PSPRECOMP_MHFU_HUNTER_HP=max|N` and `PSPRECOMP_MHFU_MONSTER_HP=N`, with
  guards (max HP 50–200; a monster must start with a method-table pointer).
  With `MONSTER_HP=1` the Popo dies on the first hit. `quest1` with both
  on still reaches camp, but its fixed-time carve presses land during the
  kill dialog, so the quest never clears. Scripts that react to events
  (the autopilot) are the next step, not more fixed timings.
- Not yet checked: god mode under real damage (nothing in Basic Practice
  hits back) and whether big monsters use the same list.

## 2026-12-10: The hunt autopilot

The combat switches only help if a script can still finish the fight, and
fixed-time scripts can't: a kill lands at a different vblank each run
(runs are not exactly repeatable). So the harness got an event-driven
autopilot, `PSPRECOMP_HUNT` (shared, in `vcs_profile.cpp`), fed by a new
adapter query `actors()` (`GameAdapter` version 2: id, kind, position, HP,
carves left). It walks to the nearest live monster, taps attack in range,
then sheathes and carves until the body is carved out.

What it took to get carving right (each was a wrong turn first):
- **Camera target is not the hunter.** The look-at point drifts away while
  the hunter stands still (it "walked" 1,500 units in a straight line with
  no stick input). `player_position()` now reads the hunter object's +0x80.
- **Monster +0x5D0 is not a position.** It holds still, then jumps to the
  hunter's exact position: likely "where it was last hit". +0x40 is live.
- **○ with a weapon drawn attacks** (the scripted `quest1` presses □ to
  sheathe first), so the autopilot taps `_SHEATHE` once after the kill
  dialog.
- **Running at the body overshoots it.** A "face the body" nudge was a full
  stick run past it. Carving from where the hunter stood to attack works.
- **Carved out:** the body can stay in the list. Byte +0x54F went 1 → 0 on
  the carve (3 → 2 → 1 in the scripted run), then the slot was reused.

Result (run `hunt17`, Basic Practice): two Popos killed and carved out
with no button script after the walk to area 1. The other three were not
reachable (not loaded in this area).

## 2026-12-10: Options, and Data Install needs PARAM.SFO

- **Options** (Game Menu, Down ×2): Language, Sound, BGM/FX level, Quick
  Continue, Background Loading, Data Install, Default Settings. Right
  toggles a value; ○ asks "Save Game Settings?" (Yes is the default), then
  "overwrite?", and saves (savedata mode 1, result 0).
- **Data Install** (Game Menu, Down ×4; three ✕ pages, then Left + ✕ on
  "Install the Install Data?"): MAKEDATASECURE (mode 13) then 183
  WRITEDATA calls (mode 18) into `ULUS10391DAT`, 605 MB, done before vblank
  20,000 at test speed. It ends with "Data Install option has been set to
  ON".
- **Bug: the option would not turn ON afterwards.** Right on "DATA INSTALL"
  lists the folder (FILES, mode 12) and stayed OFF. The game asks for up
  to 3 system files and we returned 0: our MAKEDATA wrote only the data
  file, and no save ever wrote PARAM.SFO. Copying the icons in (2 of 3)
  was not enough; a placeholder PARAM.SFO (3 of 3) turned it ON. Fix in
  the shared host: MAKEDATA and the normal saves now write the icons the
  game supplies and a real PARAM.SFO (PSF 1.1 from the game's sfoParam
  block). Every save folder now has one, as on a PSP.
- **Still open:** after "Save Game Settings" (the game loads the save,
  then writes it), Options shows DATA INSTALL OFF again, and a fresh boot
  opens no installed file (`PSPRECOMP_IO_DIAG`). Not chased further: on
  PC the install only shortens UMD loads.

## 2026-12-10: Gallery

- Game Menu, Down ×1, ✕: three entries (01 Opening, 02 MHF2 Opening, 03
  Promotion Video). ✕ plays, ○ stops and returns. All three play through
  our MPEG path with no new HLE calls. Script: `200:0x4000;700:0x8;
  1100:0x4000;1500:0x8;1800:0x40;1950:0x4000;2200:0x40;2300:0x4000`.

## 2026-12-10: Village zones, the general store, the Item Box, 11 weapons

- **Zone table, read from a RAM dump in the village:** 0x09D6351C holds
  records of 24 bytes (x, y, z, radius, type, id). Talk points (type 6)
  follow it: Elder (10509, 8533), (9640, 10440), (8800, 10170) and
  (12280, 11450). Four r300 zones at the stalls: (10815, 9075),
  (10950, 9160), (11120, 9260) and (11365, 9415). Inside the house the
  same address holds the house's table: (2448, 1180) r150,
  (1790, 965) r150, (2340, 640) r100, (2100, 1300) r80 = Item Box, and
  (1900, 816) r100.
- **General store:** walk `4000@10300,11150;11120,9260` (it stops at the
  counter), then ✕. Six ✕ go through the greeting to Buy / Sell / Buy
  (to Box), then ✕ opens the Buy list (Herb 20z, Potion 66z ...).
- **House and Item Box:** the walk to (9640, 10440) stops at the house
  door, and □ enters. Then walk to (2100, 1300) and press □ for "Open
  Item Box": Put In Item, Take Out Item, Combine, Change Equipment,
  Arrange, Sell. Change Equipment: ✕ on a weapon, then ✕ to confirm
  (bowguns and the bow also ask to unequip the armor; ✕). ○ ×3 closes.
- **Starter equipment box:** row 1 has Bone Kris (worn), Bone Blade, Bone,
  Longhorn, Bone Gunlance, Bone Scythe, Bone Club, Ivory Horn, Shooter's
  Barrel and Bone Shooter; row 2 has Hunter's Bow I and five Mafumofu
  pieces. Each was equipped in its own run and drawn on the hunter's
  back, with no guest errors.
- **Smithy:** the stall zone (11365, 9415) is the Equipment Shop (the
  first two zones are the same general store). Walk there, ✕, then ✕
  every 200 vblanks: the first-visit talk ends near vblank 10,500 with
  Weaponcraft / Armorcraft / Decorations, then the weapon groups and
  "Create which weapon?" (Buster Sword 500z, Bone Blade, Iron Katana,
  Bone). The finished-weapons shop is a Felyne elsewhere.

## 2026-12-10: Elder quests, and the missing ★

- **The Elder's quests wait for Beginner Training.** From `save_village`
  she only says "go to the Training School". quest1's run ends with the
  game's own save, so its savedata is a post-training start point (kept
  as `runs/save_trained`; a trader with a big pack now stands in the
  village). From there the quest1 walk and button opening reach her, and
  ✕ every 150 vblanks gives "You got 1500z!" and the quest-level list.
- **Bug: the list read "LV" with no stars.** The software renderer
  showed boxes where the stars go, and DX12 showed nothing. Two causes:
  1. Our sceLibFont draws glyphs from Arial, which has no ★ (U+2605), so
     GDI returned its missing-glyph box. Glyphs Arial lacks now come from
     Segoe UI Symbol (`PSPRECOMP_FONT_DIAG=1` logs them and where each
     glyph is written).
  2. The game writes glyphs into a 4-bit 256×256 atlas in VRAM
     (0x040CC000, 32 KiB). The DX12 texture cache checks larger textures
     by sampling 16 spots of 64 bytes, which missed the new glyph at
     (1, 149), so the atlas from before the ★ stayed cached. VRAM
     textures are now hashed whole (shared renderer, `ge_renderer.cpp`);
     VRAM is only 2 MiB, and regression times did not change.

## 2026-12-10: First Elder quest, Snowy Mountains camp

- **Taking a quest:** after the level list, ✕ on LV★ shows the first quest
  (01/05 "Mountain Herb Picking", Gathering, 300z, 50 min, Snowy
  Mountains (Day)), ✕ ✕ accepts. Stop pressing ✕ there: one more talks to
  the Elder again and cancels the contract.
- **Departing:** walk to the village zone (9562, 8376) r500 near the Elder
  and press □ ("Depart on a Quest"). `lobby_task → game_task`, stage
  `stage098` (the same overlay name as the training map), "Time limit:
  50 min.", full HUD and minimap. The hunter starts at (15000, 15000).
- **Camp exit (found later the same day with the navmesh):** the west arm,
  (13036, 15303) → (13236, 13583). Area 1 is `stage099`; the hunter
  arrives at (18000, 12600) and a first-visit intro (~1,000 vblanks)
  plays before control returns. New regression `elderquest` covers
  everything up to the camp.

## 2026-12-10: Collision mesh and navmesh

- **Format:** contiguous arrays of 56-byte triangles: u32 flags, v0, v1,
  v2 (floats x y z), unit normal, d = −(n·v0). Each array sits right
  after a pointer grid whose cell lists end in 0xFFFFFFFF. No fixed
  pointer to it is known, so `MhfuAdapter::collision_mesh` scans RAM for
  runs of ≥40 valid records and picks the largest with floor under the
  hunter.
- **Flags are surface types,** not a collide bit: camp uses 0x1xxxx,
  area 1 mostly 0x100 / 0x10300 / 0x10500 / 0x8003xxxx. Two exact values
  are whole-area planes: 0x500 over the camp (left out) and 0x2, the
  area-1 lake surface at y −50. The hunter stops where the ground dips
  under it, so it is passed on as water and the grid blocks ground lower
  than water + 25.
- **Old meshes stay in RAM:** the camp mesh (0x094696D4, 503) is still
  intact in area 1, and area 1 has a second, smaller array (0x09750C34,
  558, flags 0x10200..0x10801) that is NOT the full ground: planning on it
  walked into a wall. The full area-1 mesh is 0x09476350 (1055). After any
  overlay swap the adapter rescans for 20 calls before trusting its cache.
- **Planner (`host/nav/nav_grid.*`, game-agnostic):** layered 40-unit
  grid, walls block layers they cross, drops and agent radius erode, A*
  plus string pulling. `gX,Z` in `PSPRECOMP_WALK` follows a route; an
  area change ends that waypoint ("left the area"); replans wait out an
  area intro (`PSPRECOMP_NAV_AREA_GRACE`, 1200 vblanks); after a stall
  the replan routes around characters nearby (a Popo stood in the way).
  Tested: camp → area 1 → (12000, 9000) → (17500, 12600), all by route.
- **Field hunt:** the hunt autopilot now chases its target by route when
  the game has a world mesh (straight at it if there is no route). In
  area 1 it killed and carved a Popo (kind 70, as in training); the rest
  of the herd fled out of the area. `elderquest` now ends with that kill.

## 2026-12-10: Test money and gear

- **Zenny** is the u32 at GameSys + 0x696F0 (GameSys = *0x089CC558; Pokee).
- **Worn equipment** is six 12-byte slots (u8 used, u8 kind, u16 id, 8
  bytes of decorations): weapon, legs, head, chest, arms, waist. The saved
  hunter's copy is GameSys + 0x4C0 (the name is at + 0x4A0); the hunter
  record at GameSys + 0x60 is refreshed from it about a second later, so
  writing only the record is undone. The live hunter in a quest has its own
  copy (0x090B3A68 in Snowy Mountains), built from the saved one at load.
  Writes before the save has loaded are lost too: wait for a live hunter.
- **Data:** weapon records 24 bytes from 0x0895A0EC (u16 model, rarity at
  +2, price u32 at +4, raw attack u16 at +10); armor 40 bytes (rarity +1,
  price +4, defense u8 +8) from legs 0x08973958, head 0x08963378, chest
  0x08967798, arms 0x0896B938, waist 0x0896F970 (decoded from the lookup
  0x0885C83C); gunner weapons 28 bytes from 0x08960CBC. Names: text block
  0x089CC560, tables 3 (blademaster), 5 (gunner), 7/9/11/13/15 (head, chest,
  arms, waist, legs).
- `PSPRECOMP_MHFU_GEAR=best` puts on the Shining Wyvern Blade (the
  strongest of the 90 Sword and Shields) and White Fatalis Z (defense 104 a
  piece, the most); a Popo dies in 870 vblanks instead of 2,550.
  `PSPRECOMP_MHFU_ZENNY=500000` holds 500,000z in the village.

## 2026-12-10: Gathering, area exits, and where the navmesh stops

**Gather points.** The object at 0x08A62D9C holds the area table (+96) and
a bias (+80). Stage ids come from 0x09CE4808 + byte(GameSys+0x6AF10)*8
(count, ids pointer); the hunter's stage is the u16 at
*(*0x089CBD04+2692)+0x29A (camp 98; Snowy Mountains is 98, 92-97, 99,
100, 6). Each point record is 24 bytes until x = -1: x y z radius floats,
u16 id, u16 uses left (it counts down per gather), u16 kind (0 plant,
3 mining, 4 bug; confirmed 2026-12-15), 0xFF none. The gather button is circle (0x2000) for plants; mining and bugs use the tool with square, see 2026-12-15. The
high halfword we first read as "the id changing" is the uses-left count.
In area 1 (stage 99) gathering gave Herb, Sap Plant and Huskberry.

**Exits.** The loaded stage object is *(*(0x09A4F1A0)); its method at
vtable+40 is `lui v0; jr ra; addiu v0`, which returns the area's table
(found via Pokee, MIT). +16 the spot list (24-byte spots, type u16 at +2,
x y z radius), +62 its count; +48 the exit list (52-byte exits: +0 the
destination stage, x y z radius, +20 height, +36 arrival x y z, +48
facing), +61 its count. A walk step `xN` walks into the exit to area N.

**The area's collision.** *(0x09D19A94) points 8 bytes into the current
area's "HITS" block (40 x 40 cells of 501 -- corrected 2026-12-19, see "A bigger Pokke" -- the cell table, the mesh
pointer at +0x24). Old areas' meshes stay in RAM, so scanning RAM picked
stale ones after an area change; the adapter now reads this pointer and
only scans when it is missing. Waypoints wait two seconds after an area
id change (`area_settled()`), because the lists load after the id; and
a route whose start is off the new mesh waits instead of failing for 300
vblanks after the mesh changes (the hunter still has the old area's
coordinates for a moment).

**Test pouch.** `PSPRECOMP_MHFU_POUCH="173:10"` puts items in the pouch
(GameSys+0x6AEA6, 24 x u16 id, u16 count) once the hunter is live. Item
ids are text table 1 indexes: 93 Huskberry, 163 Herb, 168 Sap Plant,
173 Mountain Herbs.

**Where routes stop.** Triangles with no surface group (flags & 0xFF0000
== 0) are the scenery shell (9700-unit fans in area 95) and cliff faces;
they are now `Bounds` (never floor; steep ones still block). Keeping the
small ones as floor let the hunt regression route off the map edge, so
all of them are scenery (`kBoundsEdge` 0). Snowy Mountains is built from raised
ledges: groups 0x8002 at y 200 and 0x8003 at y 500 in area 1, which hold
gather point 0x1a and the exit to stage 92. Their sides have no wall
triangles at all. Walking into a 200-unit ledge does not climb it, and
pressing circle, cross or triangle there does nothing (play test,
`climb2`); walking into the slanted cliff below the y 500 ledge does not
climb either. So the planner has optional ledge links (`Settings::climb`
/ `drop`; drops are on for MHFU, climbs off) and the areas behind a climb
stay unreachable for now. Area 2 (stage 95) is an open meadow whose exits
and points also sit up slopes or ledges the planner cannot reach. How the
game connects them (ivy, a specific ledge height, an action) is open.

**The offline probe.** `profiles/mhfu/tools/nav_probe.cpp` builds the
same grid from a RAM dump and plans one route, printing why it fails and
how far along the straight line the start's region reaches. Use it to tune
navigation in seconds instead of a five-minute run.

**The roamer.** `PSPRECOMP_GATHER` picks the nearest wanted point,
routes to it, taps until it is used up or gives nothing, then (with
`_ROAM=N`) takes the exit to the least-visited area, remembering exits it
could not reach, and (with `_HOME=area`) walks back over the exits it has
seen. Tested: camp, area 1, area 2, back to camp.

## 2026-12-10: First Elder quest cleared (delivery)

- **Camp spots** (spot list type, Snowy Mountains camp): 0x18 at
  (14450, 16250) is the blue supply box (circle opens "Please select an
  item"), 0x1E at (15630, 15700) is the tent bed (the hunter walks in and
  sleeps), 0x21 at (15000, 15850) is the red delivery box.
- **Delivering:** stand next to the red box is not enough; walk into it
  (facing it) and press circle. With 10 Mountain Herbs in the pouch the
  game shows "Account Item Delivery" (Mountain Herbs, 50z x 5, reward
  250z / 250 pts), then QUEST CLEARED (~vblank 16500 in the test), then the
  reward screen with "Take reward / Send to Item Box / End" and its
  countdown. All herbs leave the pouch (10 -> 0).
- **The pouch resets on quest load,** so `PSPRECOMP_MHFU_POUCH` applies
  again after every overlay change, and logs the game's own changes to
  those items ("[mhfu] pouch: item 173 10 -> 0"), quiet for 600 frames
  after a load.
- New walk step `b<mask>` taps buttons (6 vblanks down, 24 up). New
  regression `deliver`.

## 2026-12-10: Abandoning a quest, and the 《》 brackets

- **Abandon:** in a quest, Start opens "Menu 1/2" (Items, Combine, Quest
  Info, Gestures, Advice, Pause); right gives 2/2 (Status, Equipment
  Detail, Reference, Options, Abandon Quest). Abandon Quest asks
  "《Abandon Quest》 ... Is this OK? Yes ・ [No]" (No is the default);
  Yes shows the QUEST RETURN banner, then "Would you like to save?", then
  the village (`game_task -> lobby_task`, `stage098 -> stage139`).
  Regression `abandon`.
- **Missing glyphs:** the dialog title is `~C05《Abandon Quest》~C00`
  (UTF-8 e3 80 8a / e3 80 8b) and the separator is U+30FB. Our sceLibFont
  (GDI Arial, then Segoe UI Symbol) had none of them and drew boxes. The
  fallback is now a chain: Segoe UI Symbol, Yu Gothic UI, MS Gothic,
  Microsoft YaHei, the first font with the glyph wins
  (`PSPRECOMP_FONT_DIAG=1` names it per glyph).

## 2026-12-10: Time-up failure, and why faints can't be forced

- **Quest timer:** time left is a u32 in frames (30/s) counting down, kept
  twice: `*(0x08A62D9C)+0x10` and `*(0x089CBD0C)+0x558`. Found by diffing
  two RAM dumps 600 vblanks apart (both dropped by exactly 300).
  `PSPRECOMP_MHFU_QUEST_TIME=20` caps both in a quest (never in the
  village, stage 139).
- **Time up:** QUEST FAILED banner, then two score pages (reward 0z, then
  Guild Points), each closed with cross, then "Would you like to save?",
  then the village. On that prompt the d-pad did not move the highlight
  from Yes in our test (right at 15400); cross on Yes works. Regression
  `timeup`.
- **Carting 3x is still untested.** `PSPRECOMP_MHFU_HUNTER_HP=0` faints
  the hunter once (carted to camp, reward -100z). Writing 0 again later,
  once or held for 120 frames, standing or running, never faints again:
  the faint seems to be triggered by the damage code, not by reading HP.
  A real repeat faint needs a monster hit (with HUNTER_HP=1).

## 2026-12-10: First big monster (Giadrome), and monsters change areas

- **Where:** Training School, Beginner Train, Basic Practice page 7/7
  "Basic Training - Hunting: Hunt the Giadrome" (Snowy Mountains, day).
  On the course page right/left turn pages; ✕ shows "Would you like to
  begin training? YES [NO]", Left + ✕ starts. A "Fighting Large
  Monsters" tutorial (7 pages, ○ Exit) opens in camp. The other pages:
  Basics (Raw Meat), BBQ, Gathering (Honey), Combining (Potion),
  Fishing (Sushifish), Transport (Carnivore Egg).
- **Monster area:** byte +0x29A of a monster object is the stage it is in
  (`area_id` numbering: Popos in area 1 read 99). The Giadrome (kind 77,
  HP 240 by our field) moves between stages 97, 96 and 100 and its
  position is in that area's frame, so the hunt autopilot chased a ghost.
  `host::Actor` now has `area` (adapter v6) and the hunt follows a target
  in another area through the exits.
- **Why it still can't reach it:** every way to 96/100 goes up the
  Snowy Mountains ledges and slopes. In area 2 the exit to 96 is at
  y 3590 with no collision triangles under most of the way, and the
  hunter stops on the grassy hill below it. Open question (same as the
  ledges above): how the game gets the hunter up there.
- **Test switch:** `PSPRECOMP_MHFU_SUMMON=77` writes the hunter's area into
  that monster's area byte and puts it 800 units from the hunter. The game
  takes it: the Giadrome appears, fights (ice spit snowmans the hunter),
  and with god mode dies at vblank 30085 to the starter Sword and Shield; "Quest
  completed!" and the reward menu (Take reward, Send to Item Box, End)
  follow. Its HP field also goes back up at times (22 to 73). Regression
  `bigmonster`.

## 2026-12-10: Using an item, and why area 2 stays shut

- **Item bar:** with Potions in the pouch (test pouch, id 7) the bar at
  the bottom right shows "Potion" and the count. L+○ moves along the bar,
  □ (weapon sheathed) drinks it: green aura, count down by one. Regression
  `item`. Item names are text table 1: 7 Potion, 8 Mega Potion, 13 Power
  Juice, 21 Cool Drink, 22 Hot Drink, 35 Gunpowder.
- **Area 1 ledge 0x8002:** seen in play it is a rock wall taller than the
  hunter, so not climbing it is right. It (with the exit to 92) and the
  upper ring (0x8003) are a separate piece of floor, probably entered
  from above.
- **Area 2:** the high plateau with the exit to 96 (y ~3500, groups 6, a,
  9, 8006, 800a: these carry flag 0x100, the rest 0x300) has no walkable
  connection to the meadow even with every group-less triangle as floor
  and a floor slope limit of 0.35. HITS has only 104 steep triangles and
  none flagged differently, so whatever lets the hunter up (ivy, a
  scripted climb) is not in this mesh. Open.

## 2026-12-10: Buying, the Item Box, forging

- **Buying:** at the general store counter, 9 presses get through the
  first-visit talk (any button advances it) to Buy / Sell / Buy (to Box).
  Buy → Herb → "How many will you buy? 01" → "That will be 20z. OK?
  [Yes]": the money goes 257z → 237z and the Herb is in the pouch.
  Items you cannot afford are greyed. Regression `buy`
  (`PSPRECOMP_MHFU_LOG_ZENNY=1` logs "[mhfu] zenny: 257 -> 237").
- **Item Box:** 1000 slots of (u16 id, u16 count) at GameSys + 0x3428,
  ending where the saved pouch copy starts (+0x43C8; the live pouch is
  +0x6AEA6). Found by buying a Herb "to Box" (slot 0).
  `PSPRECOMP_MHFU_BOX=id:count,...` fills it (the save load overwrites it
  once, then it is applied again). Material ids (text table 1): 202 Iron
  Ore, 203 Earth Crystal, 204 Machalite Ore, 289 Mystery Bone, 290 Unknown
  Skull, 292 Bone, 298 Wyvern Fang, 340 Giaprey Scale, 382 Kut-Ku Scale.
- **Forging:** the Smithy, ✕ every 200 vblanks: Weaponcraft → Great
  Swd/Long Swd → "Create which weapon?" Buster Sword 500z → "Creating
  this requires the raw materials ... plus 500z. OK? [Yes]" → a before /
  after attack panel (Bone Kris 98, Buster Sword 288) → "Equip this item
  now? [Yes]". Each Buster Sword takes 3 Iron Ore (box 20 → 17 → 14 →
  11 over three). Regression `craft`.

## 2026-12-10: The house, Select Destination, training courses, Combine

- **House:** inside (stage066) the door shows "□: Exit, △: Select
  Destination". The list is Home, four locked "??????" entries and
  Training School: the Farm, Kitchen and Guild Hall wait for story
  progress (save_trained is just after Beginner Training). The bed is "□:
  Save Game Data", the shelf "□: Open Bookshelf". The village zone table
  (0x09D6351C, type in the high half) also lists type-2 doors at
  (9562, 8376), (10840, 12340), (10270, 11420) and a type-8 zone at the
  bridge (12283, 11787); (10840, 12340) shows no prompt yet.
- **Training courses:** all of Basic Practice 2-6 (BBQ, Gathering,
  Combining, Fishing, Transport) start and load the Snowy Mountains camp
  in training gear (right ×(n-1), ✕, Left, ✕, then ○ through the intro).
- **Combine:** Start → down → Combine → ✕ Material A (Herb), down + ✕
  Material B (Blue Mushroom) → Combine: "Success: Potion", success rate
  95%. Regression `combine` (ids 163 Herb, 177 Blue Mushroom, 43 Raw
  Meat, 48 Well-Done Steak, 161 Honey, 230 Sushifish, 878 Carnivore Egg).
- **Stray □ presses:** elderquest_buttons.txt presses □ five times at the
  gate (11900-12500); the last ones land in the quest and use the
  selected item, so a test pouch loses a few items before the walk
  starts. Harmless for the current tests.

## 2026-12-10: Blademaster weapons in a fight

- Training quests hand out their own gear, so `PSPRECOMP_MHFU_GEAR` has no
  effect there (a first sweep "passed" with the training Sword and Shield
  every time). On the Elder quest it works.
- Elder quest, camp → area 1 (`x99`), hunt one Popo with △, god mode,
  `GEAR=5:<id>` (text table 3 ids: 3 Buster Sword, 28 Bone Blade, 48 Bone,
  99 Bone Club, 178 Bone Kris, 246 Bone Scythe, 512 Longhorn, 522 Bone
  Gunlance, 581 Ivory Horn). Kills by vblank: Bone Kris 17869, Bone 16881,
  Bone Club 16905, Bone Scythe 16973, Longhorn 17007, Bone Gunlance 18001,
  Ivory Horn 17285. Each draws its own HUD (Long Sword spirit gauge,
  Gunlance shells, Hunting Horn notes). The Bone Blade (Great Sword)
  had no kill by 19000: its slow draw attacks miss Popos that walk off.
- Gunners (text table 5 ids: 1 Shooter's Barrel, 70 Bone Shooter, 116
  Hunter's Bow I; `GEAR=6:<id>`): the bow kills a Popo with △ (vblank
  18421; "No Coating" shows). The bowguns need ammo in the pouch (96
  Normal S Lv1 shows as "Normal S Lv1 ∞", 97 Lv2, 99 Pierce Lv1, 102
  Pellet Lv1); with it they draw and run at the Popo but no shot lands
  with the hunt's △ taps: the facing nudge every 24 vblanks probably
  keeps them from standing still to fire. An autopilot limit; bowgun
  shooting is untested.

## 2026-12-10: Carting out three times

- With `PSPRECOMP_MHFU_HUNTER_HP=1` (held every frame) any monster hit
  drops HP to 0 and the game's own faint follows, every time (writing 0
  ourselves fainted only once). On the Giadrome course (summoned): the
  hunter is carted to camp twice (the summon then pulls the Giadrome
  from area 1 to camp), the third faint ends the quest: Quest Failed,
  "Basic Training - Hunting", reward 0z, then the score pages, save, and
  back to the Training School. Regression `cart`.

## 2026-12-10: A cleared quest, and the Guild Hall opens

- After QUEST CLEARED (delivery) the "Account Item Delivery" menu offers
  Take reward / Send to Item Box (item by item) / End. End asks "Sell
  remaining items?" (default No; Left + ✕ = Yes). Then the Quest Score
  pages (reward 300z, Guild points), "Would you like to save?" Yes, and
  the village (game_task -> lobby_task). Zenny 257 -> 2478 overall.
- GameSys bytes that changed: +0x444A 00 -> 80 (a quest-clear bit), the
  quest names at +0x428 / +0x67DF2, counters near +0x67D88. Setting all of
  +0x4428..0x445F to ff by hand (`PSPRECOMP_MHFU_POKE`, new) changes
  nothing in Select Destination: the unlocks live elsewhere.
- Loading that save (`runs/save_cleared1`): the house door's Select
  Destination now lists Offline and Online Gathering Hall. Offline loads
  stage085, the Guild Manager welcomes the hunter. Regression `hall`.
  Farm and Kitchen ("??????") are still locked.

## 2026-12-10: More Elder quests, hunt roaming, and the climbing wall

- After the first clear the Elder asks for a level (LV★ to LV★★★★★★,
  ????); ○ on "What level" opens the LV★ list: 5 quests, paged with
  right. ✕ picks one, ✕ on [Yes], ✕ through "When you're ready to set
  off..." (presses at 7700, 8100, 8500, 8900, 9300 from save_cleared1);
  a further ✕ talks to her again (✕ also talks), and extra ✕ during the
  Yes/No ran into "Giving up?".
- Cleared by delivery with a test pouch: 2 "An Anteka in the Snow" (3
  Anteka Antlers, item 329) and 4 "Sinking Feeling" (Popo Tongues, item
  304; it goes to the night map: stage107, same camp layout). Saves in
  runs/save_cleared2 and save_cleared3. Neither unlocks the Farm or the
  Kitchen.
- Quest 3 "Hunt the Carnivore!" (slay 5 Giaprey) is not done: kind 69 is
  the Anteka (not Giaprey), kind 70 the Popo. The Giaprey seem to be in
  areas past climbable walls: area 1's exit to 92 at (13972, 4804) and
  area 2's exits to 94 (6780, 6209) and 96 (14460, 5849) have no walkable
  route in the navmesh. A kind 5 (hp 160) stands on area 2's plateau;
  moving it next to the hunter (`SUMMON` now also pulls same-area
  monsters further than 3000 units) does not stick: it is back at once.
  Straight walks in the field: two causes. The hunter cannot move for
  ~1000 vblanks after entering area 1 (wait with `u` first; the hunt's
  early "no progress" skips are the same thing), and the walker measured
  progress from the camera target, which stays at the area's spawn point
  in MHFU fields. It now uses the adapter's player position when there is
  one (`PSPRECOMP_WALK_DEBUG=1` logs position, camera and stick every 30
  vblanks).
- Area 1 → 92: nav_probe on a RAM dump finds a route only with a 300-unit
  climb (floor_ny 0.2): from y≈200 near (15357, 7683) up to y≈500 near
  (15117, 7243). Walking it, the hunter runs into a sheer rock face and
  stays there: not a ledge the game climbs. The way to 92 is elsewhere
  (ivy, if MHFU's climbable surfaces are not in the HITS triangles).
- `PSPRECOMP_HUNT_ROAM=1`: small monsters exist only in the hunter's
  area, so when the area has none left and more kills are wanted the
  hunt goes to the least-visited neighbouring area. Returning to area 2
  respawns its Anteka (kills 4 and 5 there).

## 2026-12-10: Climbing ledges and ivy (the way up in area 2)

- **The wall mesh.** Besides the floor array the adapter uses (HITS, mostly
  flat triangles), each area keeps a second array of the same 56-byte
  triangles, nearly all vertical: area 2 (day) has it at 0x094687DC, 1135
  triangles (1014 steep), found by scanning a RAM dump for runs of valid
  triangles. Its flags group the walls: 0 (most), 0x1010000, 0x1030000,
  0x2050000 (rock faces), 0x100000 (rock mounds), and two tiny groups that
  are **ivy**: 0xA00/0xA01 faces with 0x80000000 side caps. Area 2 has two
  strips: B at z = 9750, x 6750..7000, y 850..1450 (faces +z) and A at
  x = 8500, z 8250..8500, y 1400..3450 (faces -x).
- **Floor flags with the high bit** (0x80010300, 0x80060100, 0x800A0100)
  are the exit pads (to 99 at y -300, 94 at y 1500, 96 at y 3500).
- **Ledges.** The terraces under strip B step up about 200 units at a
  time (y 0, 220, 410, 580, 630, 850; floor groups 0x20300, 0x40300).
  Pushing the stick into a ledge only runs in place, for any time. What
  climbs: stand still, then ○ with the stick toward the ledge (○ while
  running does nothing). The hunter pulls up (y 0 → 220 in ~30
  vblanks). On ivy the same start grabs the vines; holding the stick
  toward the wall then climbs about one unit a vblank, and the hunter
  steps off at the top (y 850 → 1452 in ~600 vblanks; strip A y 1500 →
  3452). A grab sometimes misses: retry.
- **Walker `cX,Z`** (new): stand 30 vblanks, ○ (`PSPRECOMP_WALK_CLIMB`)
  plus stick toward X,Z, keep steering while the hunter rises, finish 60
  vblanks after the last rise; up to 4 tries. Logs "[walk] ... climbed
  toward N (...) after K tries, now at x,y,z".
- Route from area 1 into area 2 and up (runs/area2_plateau_walk.txt):
  `g7300,10700;6996,10522;c6950,10480;6834,10348;c6650,10450;6680,10430;
  c6583,10225;6600,10230;c6583,10108;6600,10100;c6750,9880;c6800,9880;
  6875,9800;c6875,9600;6875,9450;g8380,8375;c8700,8375`. From the shelf
  (y 1500) `x94` works, and from the plateau (y 3450) `x96` reaches
  area 96, a snowfield with Popos.
- The hunter cannot move for ~1000 vblanks after entering a field area
  (and the Elder quest start), and `PSPRECOMP_MHFU_LOG_POS=N` (new) logs
  its position every N frames.

## 2026-12-11: Up to the Giaprey, and exit pads bigger than exits

- **Snowy Mountains (day) layout, by walking it.** Camp 98 → area 1
  (stage 099) → 95 (area 2, terraces and ivy up to 94 and the 96
  summit), → 92 (ice cave, behind two ledges at x≈15300, z≈7700 and
  7300: y 0 → 200 → 500) → 93 (three more ledges at x 16300..16800,
  y 600 → 900 → 1200 → 1450, then the exit) → 94 and 100. Census per
  area (kind x count): 99 Popo (70) x3, 95 kind 5 x1 + Anteka (69) x3,
  96 Popo x3, 92 kind 10 x1, 93 **Giaprey (kind 35)** x3 + kind 19,
  94 Giaprey x2 + kind 19, 100 Anteka x3. Routes (not committed, they
  are test inputs): runs/area1_to92_walk.txt, area92_to93_walk.txt.
- **Quest 3 (Hunt the Carnivore!, 5 Giaprey) clears** with that route
  and `PSPRECOMP_HUNT_KIND=35 HUNT_ROAM=1 HUNT_ROAM_WAIT=1200`: 3 in 93,
  2 in 94, ~45000 vblanks; ✕ every 500 vblanks from 38000 gets through
  the reward menu (it times out by itself), the score page and back to
  the village with a save (runs/save_cleared4).
- **Exit pads are not the exit circles.** The exit record (52 bytes:
  to-area, centre, radius, height 1000, ..., arrival) is a circle, but
  the area changes when the hunter stands on the exit's floor pad
  (high flag bit, 0x80010b00 in 93), a box that reaches past it: 93's
  exit to 100 has r 1000 around (12500, 4500) and a pad x 11550..13043,
  z 3751..5324. Giaprey gather right at that corner, so the chase, the
  attack lunge and the carve walk each carried the hunter into 100.
  The adapter now widens each exit's radius to its pad's corners (once
  the new area's mesh is in: exits switch first), and the shared hunt
  keeps off pads (backs away instead of lunging; carves only off-pad);
  routes treat other exits' pads as obstacles.
- The game's randomness differs run to run (monsters move differently
  with the same inputs), so one passing run is not proof: these were
  checked over 6 runs (q3d..q3k).
- **Old scripted walks leaned on the old measure.** With straight
  waypoints measured from the hunter (2026-12-10), the training-camp
  zig-zag in quest1/hunt/route_area1 no longer stumbled onto the exit
  pad: the old camera-target measure called those waypoints stuck and the
  hunter wandered across it. hunt and route_area1 now use `x99`; quest1
  keeps its walk (its button script is timed to it) with
  `PSPRECOMP_WALK_CAMERA_PROGRESS=1`.
- `PSPRECOMP_HUNT_ROAM_WAIT=N` (new): small monsters respawn in place;
  wait N vblanks of an empty area before roaming. The roam also prints
  "[hunt] area A has kind K xN ..." and the area's exits once per visit.

## 2026-12-11: The wall mesh pointer, and quest 5 at night

- **Wall mesh pointer: 0x09D19A90**, right before the floor's 0x09D19A94:
  it points 8 bytes into a second "HITS" block whose +0x24 is the wall
  mesh (same 56-byte triangles). Checked in areas 92, 93, 95, 96 and
  102. Groups: 0 (cave sides, scenery), 0x1010000, 0x1030000,
  0x2050000, 0x100000, 0x20000, ivy 0xA00/0xA01.
- **Walls in the navmesh over-block.** With every steep wall triangle in
  (adapter `PSPRECOMP_MHFU_WALLS=1`, nav_probe `WALLS=1`), the night
  camp (107) lost 37% of its walkable cells and split in two (group
  0x1010000 cuts it; `WALL_SKIP=1010000` reconnects it), and area 102
  disconnected from its exits. So walls stay out by default; why they
  over-block (low rims inside the agent's height band? cave ceilings?) is
  open.
- **Night map = day map with other ids**: camp 107 (day 98), area 1 108
  (99), 104 (95), 101 (92), 102 (93), 103 (94), 105 (96), 109 (100);
  the day climbing routes work unchanged (x108/x101/x102).
- **Species ids** (the actor byte +0x1E8) match Pokee (MIT) `lock_on.cpp`
  icon ids where both list them: 5 Bullfango, 19 Vespoid, 35 Giaprey,
  69 Anteka, 70 Popo, 77 Giadrome. Kinds 10 and 29 have no icon there.
- **Quest 5 is "Slay the Blangos!"** (board shows 05/05, main monsters
  Blango and Anteka, SnwMntains(Nght)). Blango is species 61 (0x3D).
- **Kind 29 is a breakable ice block**, not a monster: an actor with hp
  80 at a round spot, its origin under the floor, that blocks the 102
  corridor toward 103 (the hunter stops ~450 units short). Attacks from
  ~500 units break it (`PSPRECOMP_HUNT_RANGE=520`, screenshots show the
  hunter hacking at a blue ice block): 2 in 102, 1 in 103. By day they
  are absent and the corridor is open. Kind 10 (area 101) has no icon
  either and may be the same sort of object.
- **Two lists.** The adapter's actors come from the 20-slot list at
  *(0x09C122B0)+0x1220 (monsters and objects such as the ice blocks).
  Pokee (MIT) documents the quest entity list: manager *(0x09D19860),
  newest node at +0x19030, node +4 older, +12 entity, +36 type (1 =
  player). In 102 at night it holds the hunter and the three Anteka,
  not the ice blocks.
- **Quest 5 (Slay the Blangos!)**: census at night: 108 Anteka x3 +
  kind 19, 104 kind 5 + Popo x3, 101 kind 10, 102 **kind 29 x2** +
  Anteka x3; 103 Vespoid x2 + Giaprey x2; 105 Anteka x4; 109 Anteka
  x3. No Blango in any of them: **they are in 106** (day 97, the night
  summit, reached 102 → 109 → 106): three Blangos there, killed by the
  hunt (`HUNT_KIND=61`), and the quest clears ("Slay the Blangos!",
  ✕ through reward/score/save, village; runs/save_cleared5). With all
  five LV★ quests cleared, Farm and Kitchen are still "??????".
- `exit_position` now picks, among several exits to the same area, the
  nearest one the navmesh reaches (93/102 have two each to 92 and 94).

## 2026-12-11: The LV★ urgent quest (The Carnivorous Leader)

- After all five LV★ Elder quests the Elder talks about the Giadrome
  (about 10 boxes; ✕ every 300 vblanks from 7400 gets through), then the
  level list has **Urgent Quest** at the bottom with the cursor on it:
  "The Carnivorous Leader" (Giadrome + Giaprey, Snowy Mountains day,
  900z, fee 150z). Accepting ends with "When you're ready to set off ...
  press □ at the entrance": **one** ✕ closes that box; a second ✕ talks
  to the Elder again and offers to cancel the contract (Yes is the
  default). Then □ at the gate and ✕ to depart (runs/urgent_buttons.txt,
  urgent_walk.txt).
- The hunt (`HUNT_KIND=77 HUNT_ROAM=1`) from area 93 followed the
  Giadrome 93 → 100 → 96 and killed it (~49500); ✕ through the end
  screens, save, village (runs/save_cleared6). Farm and Kitchen are still
  "??????" after it.

## 2026-12-11: LV★★ (Jungle and Desert open)

- After the urgent quest the Elder explains the Jungle and the Desert
  (night/day, a book on the house bookshelf); then "What level of Quest
  would you like to take?" and the level list with the cursor on LV★★
  (the bottom entry is now "????"). From save_cleared6: ✕ every 300 from
  7400 to 10100, ✕ 10500 (level), ✕ 10900 (LV★★) shows card 01/18 by
  ~11200; Right steps through the cards.
- LV★★ (18): 01-03 Gathering Snowy/Jungle/Desert (12z); 04 The Carnivorous
  Leader (CLEAR); 05 Reckless Bulldrome Hunter (Snowy day); 06 Slay the
  Giaprey!; 07 The Pack of Blangos (night); 08 The Taboo of Negligence!
  (gathering, night, 20 min); 09 Hunt Down the Velocidrome! (Jungle day);
  10 Jungle Menace (Jungle night); 11 Rarest of the Rare Beasts (Jungle
  night); 12 Hunt the Rare Forest Congas! (Jungle day); 13 Attack of the
  Giant Bugs! (Jungle day); 14 Collect to Combine (Jungle day); 15 Hunt the
  Gendrome! (Desert day); 16 The Land Shark (Desert day); 17 Liver of
  Legend! (Desert day); 18 Gone Fishin' (Desert day).
- Species ids from Pokee's icon table for these: Cephadrome 8, Velociprey
  16, Velocidrome 27, Gendrome 28, Ioprey 30, Congalala 52, Bulldrome 68.

## 2026-12-11: The Jungle (navmesh fixes; Velocidrome cleared)

- Jungle day ids: camp 110, then 111-120 (the Velocidrome quest: 110 →
  111 → 112 → 113 → ledge → 117 → 119). The camp has no exit pads.
- **Triangle count from the HITS header.** `+4` of the HITS block is its
  size; `(hits + size - mesh) / 56` is the exact triangle count (whole in
  every area checked: Jungle camp 488 floor / 247 wall, Snowy 107 503/254,
  102 1288/231). The array can hold degenerate triangles (zero normal: two
  in the Jungle camp), so they are skipped. Scanning until the first bad
  triangle had stopped the Jungle camp at 287 of 488.
- **Ungrouped ground.** In the Snowy Mountains nearly all ground has a
  surface group (flags `0x1xxxx`), so "no group = scenery" worked. The
  Jungle camp's ground is ungrouped (0x300 x216, 0x400, 0xb00; only 44
  grouped), and a sea-floor plane spans the whole map. Rule now: if fewer
  than half the floor triangles are grouped, only ungrouped triangles with
  an edge over 3000 are scenery (adapter and nav_probe; BOUNDS_EDGE still
  overrides in the probe). Snowy results are unchanged.
- **Stale exit lists.** For a moment after an area change the landmark list
  is still the old area's. The hunt recorded those as the new area's links
  and went in circles (114 "led" to 110-120). A list with an exit to the
  current area is now ignored (the old list always has one: the exit just
  taken). Also: an exit that stays unlisted 300 vblanks is forgotten, and
  after 16 area changes without reaching the target's area it is skipped.
- **Button climbs in routes.** 113's exit to 117 is on a ledge 216 above
  the floor. MovementLimits now has `climb_action` / `climb_button`
  (MHFU 260, circle): the grid gets ledge links up to 260 and
  follow_route, when the next point is >100 higher, stands 30 vblanks then
  holds circle with the stick toward the top (retries every 120 vblanks, 4
  tries). It climbed the 113 ledge first time.
- Velocidrome (kind 27) killed in 119 (~35800); quest cleared, saved
  (runs/save_cleared7). runs/velo_buttons.txt: 8 Right presses from card 1.

## 2026-12-11: Ivy in routes; the Bulldrome (LV★★ 05) cleared

- The Bulldrome (kind 68) starts in 96 (the summit), which is reached only
  by climbing: 99 → 92 → 93 → 100 → 96, or up area 2 (95). The first try
  went round 98/99/95.
- **Ivy as links.** CollisionTriangle has a new kind, Climbable. The MHFU
  adapter passes the wall mesh's ivy faces (flags 0xA00/0xA01 without the
  0x80000000 side caps) as Climbable even with walls off. NavGrid::build
  groups touching Climbable triangles into strips and links the walkable
  layer in front of each strip's foot to the one behind its top
  (one-way). Climbable triangles do not block like walls.
- **Climb limit 320** (area 1's second ledge and 92's ledges rise ~300) and
  **agent radius 40** (MovementLimits::agent_radius, new): at 60 the area 2
  terraces and the 92 ledges are too narrow to keep clear of both edges, so
  no route existed. With 40 nav_probe routes area 2 from the entrance up
  the terraces and both ivy strips to the exit to 96, and 92 to 93.
- The route climb keeps steering while the hunter rises (ivy takes ~600
  vblanks), and only re-tries when it has not risen.
- Run bull2: the hunt climbed four area-2 ledges and both ivy strips on its
  own, entered 96, followed the Bulldrome 96 → 97 → 100 → 96 and killed it
  (~87000); saved (runs/save_cleared8). One area-1 climb failed ("could
  not climb") and it took area 2 instead. From save_cleared7 the Elder
  opens the LV★★ cards straight away, so q5_buttons (4 Right) picks card 05.

## 2026-12-12: The Desert (Gendrome, LV★★ 15)

- Desert day ids: camp 140, then 141-147 (144 is a dark cave; the Gendrome
  started in 141/146 and moved 141 → 144 → 143 → 146). 14 Right presses
  from card 01 pick card 15; everything after shifts 800 vblanks from
  q5_buttons (runs/gend_buttons.txt).
- **Flagged exit records.** The Desert's exit lists include records whose
  first word has a flag in the upper half (0x1008F, 0x10092: areas 143 and
  146 plus 0x10000), placed off the map at (20000,-9500) and (29500,20000).
  The adapter skips them; the hunt had tried to route to "area 65679".
- **Retry spin.** With every way to the target blocked, "skipped" then
  "retrying" alternated every other vblank (9214 lines, the hunter
  standing still). Retries now wait 600 vblanks and the hunter roams.
- **Rocks.** 141 is open sand with boulders; the boulders are only in the
  wall mesh (off by default), so routes ran into them ("stuck ... giving
  up"). All walls on closes the narrow corridor to 147. New triangle kind
  Obstacle: wall-mesh triangles (not ivy) come in as Obstacles, the grid
  groups touching ones (shared vertices) and only groups at most
  `obstacle_max_extent` across block (800; 1000 closed the way up area 1's
  ledges, 2000 closed 141's corridor). With 800 every probed route still
  works (area 2 climbs, 92, area 1, Jungle camp, 113, Snowy 107) and 141
  routes around its rock. `PSPRECOMP_MHFU_WALLS=1` still adds all walls.
- **Slopes taken for ledges.** Two climbs in the Desert (147 to 141, 144 to
  145; rises of ~110) failed: ○ does nothing on them. A route climb now
  makes two button tries, then two tries of plain walking toward the top.
- Without help the Gendrome was not killed (gend2, gend3): the hunter fought
  it in 144 for ~12000 vblanks, it fled, and the 147 → 141 climb (walking
  did not help either) and two stuck routes in 144 kept the hunter from
  following. With `PSPRECOMP_MHFU_MONSTER_HP=60` (gend4) it died in 144
  at ~23900: Objective cleared, rewards, save, village
  (runs/save_cleared9). Open: the 147 ledge and the 144 routes.
- **147 → 141 was a slope, not a ledge.** The route's next point rose 113
  over ~400; the follower pressed ○ for any rise over 100. Climbs now need
  a rise of more than half the distance across (real ledges here: 0.75+).
  Across that slope runs a cliff band (a long wall group, so not an
  Obstacle); the way up is a gap at its east end.
- **All walls as a fallback.** When a route fails on the ground (stuck, a
  climb that does not work) the grid is rebuilt with every wall group
  blocking and the route planned again; it goes back to the usual grid
  when that also fails, or on an area change. All walls by default breaks
  5 of 8 probed routes (area 1, Jungle camp, 113, 141, 102), so it is only
  a fallback. In gend5 it left the hunter in the Desert camp for 50000
  vblanks (every exit closed and the area never changed): fixed.
- **Unreachable exits expire** after 3000 vblanks in the hunt.
- gend6 (no help): the hunter now follows the Gendrome through 144, 147,
  141 and back, fighting it often, but does not kill it by 115000 with the
  starting gear. gend7, `PSPRECOMP_MHFU_GEAR=best` and no HP cap: killed in
  144 at ~23460, Monster Log updated, saved, village.

## 2026-12-12: LV★★ progress (Cephadrome, Yian Kut-Ku)

- Card N is N-1 Right presses from card 01; everything after them in
  q5_buttons shifts (N-5)*80 vblanks (and so do the walk's wait and the
  hunt start). With `PSPRECOMP_MHFU_GEAR=best` and HUNTER_HP=max, no
  monster HP cap:
  - 16 The Land Shark (Cephadrome, kind 8, Desert day): found in 145,
    worn down over several meetings (720 → 47 → dead ~37560), cleared
    (runs/save_cleared11).
  - 10 Jungle Menace (Yian Kut-Ku, kind 6, Jungle night): the night Jungle
    uses stage ids 1-26 (camp then 4, 5, 1, 2, 3, 18, 26, 23 on the way);
    a Rathalos also showed up. The Kut-Ku was left at 18 HP and died as
    it moved to 23; quest cleared (runs/save_cleared12).
- Cards 10-13: Jungle Menace (Kut-Ku), Rarest of the Rare Beasts
  (Congalala, Jungle night), Hunt the Rare Forest Congas! (Velocidrome,
  Conga; slaying), Attack of the Giant Bugs! (Vespoid, Hornetaur;
  slaying). Ids: Kut-Ku 6, Vespoid 19, Hornetaur 24, Conga 62,
  Congalala 52.
- After 6 LV★★ quests (Velocidrome, Bulldrome, Gendrome, Cephadrome,
  Kut-Ku, plus the urgent from LV★) the bottom entry is still "????": no
  LV★★ urgent yet; Farm/Kitchen still locked.

## 2026-12-12: Congalala, 10 Congas, rolling out of snags

- 11 Rarest of the Rare Beasts (Congalala, kind 52, Jungle night): cleared
  ~71660; on return "New Quest at the Training School: Congalala
  Training" (runs/save_cleared13).
- 12 Hunt the Rare Forest Congas! is "Slay 10 Congas" (kind 62, Jungle
  day). congas1 reached 9 kills, then the hunter stood wedged in 112 at
  (11863,15957) for 140000 vblanks: replanning (also with all walls) gave
  routes, but walking did not move it a unit.
- Fix: on each "no progress" replan the follower rolls aside: for 45
  vblanks the stick points 300 units across the way (alternate sides each
  time) and the dodge button (✕, `PSPRECOMP_NAV_DODGE`, 0 = no button)
  is pressed once after the stick is set. congas2: 11 rolls, 10 kills by
  ~53870, cleared (runs/save_cleared14).

## 2026-12-12: Slay 20 Vespoids

- 13 Attack of the Giant Bugs! is "Slay 20 Vespoids" (kind 19, Jungle
  day). The sword hits them in the air with no change. bugs1 stopped at 7:
  in 111 three Hornetaurs (kind 24) stood around the hunter, every exit
  failed in turn, and the roam ended with "nothing left to hunt".
- Fix: when every exit of the area failed only a moment ago (blocks expire
  after 3000 vblanks) the hunt waits and roams again, until the kill count
  is reached. bugs2: 20 kills across 111, 113, 115, 118 by ~54540, cleared
  (runs/save_cleared15). Still no LV★★ urgent after 8 LV★★ quests.

## 2026-12-12: Giaprey cleared; the Blango cliff in Snowy night 104 (open)

- 06 Slay the Giaprey! is "Slay 20 Giaprey" (kind 35, Snowy day): 20
  kills by ~78170, cleared (runs/save_cleared16).
- 07 The Pack of Blangos is "Slay 5 Blangos" (kind 61, Snowy night, stage
  ids 101-108; camp 107 → 108 → 104). Six tries, no kill. The only Blango
  in 104 stands above a cliff ~245 high that runs along x 5940-6860 at
  z ~10600; the grid offers a climb anywhere along it and none works.
  What each try showed, and what stays:
  - The hunt's own "no progress, skipped" (600 vblanks) came before the
    follower's third stall, so all walls never got a turn: a skip now
    switches the next try to the other grid.
  - A failed climb now keeps later routes in the area off its top (an avoid
    circle, r 120, cleared on an area change). Along a long cliff it only
    moves the try along: 9 tops in one run.
  - After one failed route the hunt walked straight at that target for the
    rest of the quest (into the rock). Now for 1200 vblanks, then routing
    again.
  - A skipped target was retried at once (the skip takes 600 vblanks, the
    retry gate was 600), so the hunter never roamed: retries now also wait
    1800 vblanks after the latest skip, when roaming (`PSPRECOMP_HUNT_ROAM`).
    Without roaming the delay left nothing to do, the hunt ended "nothing
    left to hunt" and elderquest, bigmonster and cart failed; now the retry
    is at once there, and a hunt with targets waiting for their retry never
    ends.
  - Tried and taken out: no climbs at all in an area after two failures.
    From 104's entrance (from 108) nothing else is reachable on foot, so
    every exit failed too.
- The `pos frame` log in 104 printed one fixed position for the whole run
  while the follower's own positions moved: do not trust it there.
- Open: why the 104 cliff climb fails (a different climb, a wall in front,
  or not climbable at all). A RAM dump in 104 and a probe of the cliff
  band are the next step; meanwhile the other quests go first.

## 2026-12-12: LV★★ deliveries and the LV★★ urgent quest

- New walk step `w`: wait until the gather autopilot has finished (it may
  run while the walk waits there), then walk on. Gather then deliver in
  one script.
- 08 The Taboo of Negligence! is "Deliver 15 Mountain Herbs" (Snowy night,
  20 min). The gather roam (5 areas) picked 6 Herbs and could not route
  home from 103, so time ran out. With `PSPRECOMP_MHFU_POUCH=173:15` the
  night camp (107) red box is where the day camp's is (15000, 15850): walk
  in, ○, "Objective cleared!", cleared (runs/save_cleared17).
- Item ids (text table 1, read from a RAM dump: the item names are one
  string after another in id order; 7, 93, 163, 173 matched): 142
  Goldenfish Bait, 162 Sunset Herb, 164 Antidote Herb, 165 Fire Herb, 167
  Sleep Herb, 175 Special Mushroom, 176 Select Mushroom, 177 Blue
  Mushroom, 183 Spicy Mushroom, 184 Chaos Mushroom, 240 Small Goldenfish,
  241 Goldenfish, 303 White Liver, 308 Piscine Liver, 318 Dragon Herb.
- Camp red boxes (spot type 0x21, from the stage's spot list): Jungle day
  camp 110 at (10736, 12190) (also 0x17 at (11400, 13740), 0x18 supply box
  (9900, 12170), 0x1E bed (11132, 13014)); Desert day camp 140 at (8477,
  13553) (0x18 (8700, 12378), 0x1E (9088, 13192)).
- 14 Collect to Combine: "Deliver 10 Special Mushrooms" (Jungle day),
  pouch 175:10, cleared (save_cleared18). 17 Liver of Legend!: "Deliver 3
  Piscine Livers" (Desert day), pouch 308:3, cleared (save_cleared19).
  18 Gone Fishin': "Deliver 2 Goldenfish" (Desert day).
- **The LV★★ urgent quest** opened after 12 LV★★ quests (all but 01-03
  gathering, 07 Blangos and 18 Goldenfish). The Elder: a Khezu (white,
  blind, electric; a Flash Bomb does not stop it, a Shock Trap does) is
  coming toward the village. Then the level list with the cursor on
  **Urgent Quest**: "Shadow in the Snow" (Hunting, Khezu + Giaprey, Snowy
  Mountains day, 2100z, fee 350z). From save_cleared19 ✕ every 300 from
  7400 to 11900 accepts it; one more ✕ (12500) closes "When you're ready
  to set off". Khezu is kind 15 (Red Khezu 45).
- Walking past the Farm entrance (a route from the Elder toward the Desert
  red box's coordinates, after a quest accept went wrong) makes the Farm
  Felyne explain Pokke Farm (crops, insects, ore; a lift to the
  waterside).

## 2026-12-12: LV★★ urgent cleared (Khezu)

- Accepting: ✕ every 300 from 7400 to 11900, then ✕ 12500 and 13000 (one
  more than the LV★ urgent: the first only finishes printing "When you're
  ready"); walk on at 14000, □ at the gate 15000-16200, ✕ 16400; camp 98
  by ~19000 (runs/khezu_buttons.txt).
- The Khezu starts in 94 (the cave). Routing there failed both ways: from
  95 the exits to 94 and 96 are above the cliff (the same layout as the
  night 104), and from 99 the grid's second climb toward 92 fails (to
  15211,7123 from 15323,7188) while the old walk's climb (c15117,7243 from
  15317,7363) works. So the walk from the LV★ urgent (camp → 99 → 92 →
  93) runs first, shifted 3000 vblanks, and the hunt starts at 27000.
- In 94 the hunter stood at its arrival spot for the rest of the try: the
  hunt held back from the exit pad to 93, whose circle is widened to the
  pad's far corners (r 1337) and covers the arrival spot. A hold now ends
  after 240 vblanks in a row.
- khezu4: the hunter followed it 94 → 93 → 100 → 97 → 96 → 95 → 94 and
  killed it at ~78540 (best gear, HUNTER_HP=max, no HP cap); reward, the
  gallery movie "Light in the Dark" (Khezu Ecology), save, village
  (runs/save_cleared20).
- Open: the grid's climb choice in 99 (why the walk's line works and the
  grid's does not), and the 95/104 cliff.

## 2026-12-12: LV★★★ opens

- After the Khezu the Elder speaks of two new areas, the Forest and Hills
  and the Swamp (books on the house bookshelf), says to gather materials
  and improve equipment (there will be more than one Khezu), and that a
  distant Pelagus was heard last night. The level list then has the cursor
  on LV★★★ (LV★★ is not marked CLEAR!; the bottom entry is "????").
- From save_cleared20: ✕ every 300 from 7400 to 11600 (15 presses) shows
  card 01/15; Right every 150 steps through. Accepting card n: ✕ at T,
  T+400, T+800, T+1200, T+1600 with T = 12300 + (n-1)*150 (card → fee text
  → Yes → "When you're ready" → closed); then the Khezu timings shifted by
  T + 1600 - 13000 (walk on at 14000+, □ 15000-16200+, ✕ 16400+).
- LV★★★ (15): 01 Gathering Swamp, 02 Gathering Forest and Hills, 03 Shadow
  in the Snow (Khezu; CLEAR!), 04 The Subterranean Glutton (gathering,
  Snowy night, Giadrome/Blango), 05 Blango Slaying Tactics (Snowy night),
  06 A Swarm of Hermitaurs (Jungle day, Congalala/Hermitaur), 07 The
  Lurking Desert Giant (Daimyo Hermitaur, Desert day), 08 Water Wyvern in
  the Desert (Plesioth), 09 Slay the Genprey! (Desert day), 10 Gypceros:
  Venomous Terror (Swamp night), 11 Attack of the Blue Kut-Ku (Swamp
  night), 12 The Mischief-maker (Congalala, Swamp day), 13 Fang of the
  Iodrome! (Swamp day), 14 Slay the Great Kut-Ku! (Forest and Hills day),
  15 A Killing from Mushrooms (gathering, Forest and Hills day).

## 2026-12-12: Faster testing: story progress by switch, waits on game state

Why: playing every quest in order takes 30-60 minutes a quest, and a timed
button script breaks whenever the game shows different dialogue (twice
today). The plan is to test each new monster, map and feature once.

- **LV★★★ so far:** 14 Slay the Great Kut-Ku! (Forest and Hills day, first
  visit; stage021 -> 039/035/036/033/038, killed at 45037), 13 Fang of the
  Iodrome! (Swamp, first visit; stage151..160), 12 Congalala, 10 Gypceros.
  11 Blue Kut-Ku and 07 Daimyo Hermitaur failed in a batch (not looked at
  yet). After the first LV★★★ clear the Elder skips her LV★★★ introduction,
  and the LV★★ quest-card timings fit again.
- **Species ids** (from Pokee's lock-on table): Genprey 13, Gypceros 20,
  Plesioth 21, Iodrome 31, Blue Kut-Ku 38, Daimyo Hermitaur 48,
  Hermitaur 66.
- **Story progress is the quest-clear bits.** Village RAM dumps from twelve
  saves in story order: the bytes at GameSys+0x444C grow one bit per clear
  (+0x444E bit 0 = the LV★★ urgent; +0x444F 0x40 Kut-Ku, 0x20 Iodrome,
  0x10 Congalala, 0x04 Gypceros: card n = bit 16+n of the u32 at +0x444C).
  Setting +0x4428..0x445F to ff (`PSPRECOMP_MHFU_POKE=0x4428:ff…`) makes the
  Elder play every story event still owed, one after another (each ✕ while
  the hunter is free talks to her again): the Blangonga returned and was
  slain, the Volcano opens, Elder Dragon rumours, a reward, Tigrex, the
  Farm's ice barrier, the Pokke Ticket, Guild requests... Earlier (12-10)
  the same poke changed nothing in Select Destination; the Elder is where
  it shows. Other bytes that change with progress: +0x524, +0x530, +0x538
  (changed when the Elder stopped giving the LV★★★ introduction), and
  +0x6ADEA..0x6ADED (looks like maps visited: +0x6ADED gains 0x10 with the
  first Forest and Hills trip, 0x40 with the first Swamp trip).
- **Dialogue state:** 50 RAM dumps 50 vblanks apart through a known Elder
  conversation, labelled from screenshots (printing, waiting, Yes/No, card
  list, free). The byte at 0x09971527 is 0 while a message box is open and
  1 otherwise. No byte tells printing from waiting, but ✕ while printing
  only finishes the text, so "✕ while the box is open" is safe except at a
  Yes/No (✕ = the highlighted answer).
- **New: `PSPRECOMP_CTRL_STEPS`** (host, any game): presses that wait for
  a condition instead of a fixed vblank, in order. `+N` (after the last
  step), `@N` (from vblank N), or guest memory `ADDR[*OFF][.8|.16|.32][&MASK]=V`
  or `!=V`, with `~K` = held for K vblanks; joined by `&&`. A step fires
  at least 12 vblanks after the previous press ended. The walk waits for
  step K with `sK`. Checked: `@7300&&0x09971527.8=0:0` fired at 7300 as
  the Elder's box opened.

## 2026-12-12: All village levels open; LV★★★★★★ cleared with test switches

- **The whole story backlog in one run** (save_cleared24 + all clear bits
  set): ✕ every 120 vblanks from 7700 plays every owed Elder event and
  ends at about 27,000 with "A Troublesome Pair" (LV★★★★★★ 01/09,
  Rathalos + Rathian, Forest and Hills day, fee 1400z) accepted. The level
  list then shows LV★ to LV★★★★★★ all CLEAR! and an "Urgent Quest" entry.
  More ✕ only cancels and re-accepts that quest ("What's the matter? ...
  cancel [Yes]").
- **Navigation, the first try:** with MONSTER_HP=1 both showed hp 1, but
  the hunter could not reach area 40 (exits to 37, 40 and 21 "cannot
  reach"), and from vblank ~58,000 to the stop at 120,000 it sat in area
  42 with every exit failing.
- **`PSPRECOMP_MHFU_SUMMON` now takes a list** ("11,1"). With it both
  monsters were pulled to the hunter and the quest cleared (Rathian killed
  at 39049; the Rathalos fell too). Results: 8400z reward, Update
  Information: new G-Level Training courses at the Training School. Then
  game_task -> movie_task (demo_sub, an in-engine cutscene, not identified
  yet) -> the village. The save (runs/save_allopen) has every village level
  open. Rathalos is kind 11 and Rathian kind 1 (Pokee's table).
- **New: `PSPRECOMP_STALL_EXIT=N`** (host, any game): ends a run when the
  hunt makes no progress for N vblanks (no kill, no area change, no move of
  600+ units). It logs "[stall] ... area A at (x,z)", one line per stuck
  spot, for a per-map list of navigation trouble.
  `PSPRECOMP_STALL_IGNORE_AREA` (MHFU: 139, the village) is an area where
  standing still is expected. Use N of 9000 or more: results screens count.

## 2026-12-12: Running in place, logged with screenshots

- **New: `PSPRECOMP_BLOCKED_LOG=N`** (host, any game): when the autopilot has
  steered for N vblanks and the hunter moved under 80 units, it logs
  "[blocked] vblank=V area A at (x,y,z) pushing (dx,dz)" and takes one
  screenshot per spot (same area, within 300 units). At exit it logs each
  spot with its hit count. The walk, hunt and gather steering all record
  their direction (g_steer_dir).
- **First use** (the Rathalos quest without summon, with STALL_EXIT=9000):
  15 spots in Forest and Hills. Worst: area 39 (8621,9333) 8 times, area 35
  (8655,7630) 6 times, area 38 (10928,16913) 5 times. The stall stop ended
  the run at 62,595 (area 35, no progress for 9000 vblanks) instead of
  120,000. The screenshots show the hunter pushing into rock ledges and
  low walls that the navmesh counts as walkable (Forest and Hills has many
  climb-only or drop-only ledges). In one, the hunter stands on a rock with
  the camera inside it. Hitting the same ledge 8 times means the planner
  does not remember a blocked edge.
- **Next fix:** on a blocked report, try the climb, then mark that edge as
  impassable for this mesh revision, as bad_climbs does, and replan.

## 2026-12-12: Ledges: cliff faces were taken for climbs; blocks remembered

Measured on the same Forest and Hills run each time (the Rathalos quest
without summon, BLOCKED_LOG=90, STALL_EXIT=9000):

- **Block memory** (vcs_profile.cpp, follow_route): on a "no progress"
  replan, the spot about 110 units ahead toward the next turn goes on a
  per-area avoid list that survives leaving the area. Failed climbs go on it
  too: bad_climbs was cleared on every area change, so the same climb was
  retried on each visit. Not used while chasing a monster (route owner
  0x1...): a Popo walking away looks like no progress, and the remembered
  "blocks" closed in around it (regression elderquest failed, 2026-12-12).
  `PSPRECOMP_NAV_REMEMBER_BLOCKS=0` turns it off.
- **Why climbs kept failing.** RAM dumps in areas 39 and 35: each area has
  two HITS blocks back to back, walls (*0x09D19A90, almost all steep) then
  floor (*0x09D19A94). The adapter already passes the walls on, but only
  compact groups block walking, and the grid's ledge test only compared
  floor heights. At the failing climbs (rises 165-300) the wall between the
  two levels rises to y 2000: a cliff face, not a ledge. At the climbs that
  worked, the wall ends just above the top. Wall flags do not separate the
  two (0x0, 0x2050000 and 0x1030000 appear at both).
- **Fix** (nav_grid.cpp step 5): a per-cell highest-wall map from every wall
  triangle (cliff lines included, ivy, water and bounds not). A climb link is
  refused when a wall between its ends rises more than
  Settings::ledge_wall_margin (150) above the top.
- **Result:** blocked hits 47 -> 25, worst spot 11 -> 7. The cliff-face
  climbs in 39 and 35 are gone, and the hunter takes 39 -> 38 directly.
  Left: a 0 -> 500 climb in area 38 (7 hits), and area 42, where neither
  exit (to 34, to 43) is reachable once the hunter is in it (a drop it
  cannot climb back?).
- There are no unit tests for host/nav yet. NPC hunters will depend on it,
  so it needs them.

## 2026-12-12: Hunt: walk straight at a near exit the grid cannot reach

In Forest and Hills 42 the grid said "not connected" for both exits (to 34
and 43), including the one the hunter had just come in by, and the hunter
stood there for the rest of the quest (stall at vblank 61015, 1 kill).
travel_to now walks straight at an exit within 2500 units for 900 vblanks
before giving it up. Same run: the hunter left 42 four times, 7 kills, no
stall. Left: ping-pong between two areas (38 and 32, 39 and the camp 21),
and one spot in 38 (11592,14896) hit 13 times.

## 2026-12-13: Hunt: roaming, cut-off targets, failed ledges

Same Forest and Hills run as above (rath7 -> rath10):

- **Roaming** picks the neighbour entered longest ago, not the one with the
  fewest visits. Fewest visits sent the hunter from 39 into the camp (a dead
  end) again and again until the counts caught up.
- **Cut-off target:** with no known path to the target's area and an exit
  into it already failed, the target is skipped at once. Before, the hunter
  wandered to the least-visited neighbour: 38 <-> 32 eight times for a
  Rathalos in the nest (40).
- **Failed climb:** the top and 200 units either way along the ledge
  (across the climb direction) are kept off, radius 120 each. Before, the
  planner tried the next top 120 units along, three times. One wide circle
  (300) made it worse: the foot is inside it, and circles around the hunter
  are dropped when planning, so the same climb came straight back.
- **Result:** kills 7 -> 9, immediate back-tracks 39 -> 15, worst spot
  23 -> 13 pushes, failed climbs 2.

## 2026-12-13: LV★★★ list grows; Blue Kut-Ku, Daimyo cleared; Desert exits

- **The card list grows as quests are cleared.** After Gypceros it had 16
  cards: a new 07 "The Purple Poison Menace" (Desert day; its large
  monster is kind 39, hp 1400) moved Daimyo to 08 and Blue Kut-Ku to 12.
  The batch's 11 and 07 had taken Gypceros again and the new quest; that
  was the "failure". Check the list (Right through it with a screenshot
  per card) before trusting a card number.
- **Species ids confirmed in game:** Gypceros 20 (hp 1200), Blue Kut-Ku 38,
  Daimyo Hermitaur 48, kind 39 in Purple Poison Menace. The hunt census
  now logs hp per kind and, once, every monster in the quest with its area.
- **Cleared:** 12 Attack of the Blue Kut-Ku (save_cleared25), 08 The
  Lurking Desert Giant (save_cleared26), both with MONSTER_HP=1.
- **Desert day is stages 140-150** (Swamp night is 016/044/067-073).
  Exits: 140: 141 144; 141: 140 147; 142: 143 144 150; 143: 141 142;
  144: 142 145 147; 145: 144 150; 147: 141 144; 150: 145 142. No listed
  exit leads to 149, where a Daimyo at hp 1 goes (its nest, as Forest and
  Hills 40); PSPRECOMP_MHFU_SUMMON=48 brought it out. A Daimyo burrows and
  comes up elsewhere (143 -> 141 several times).
- **Exit fixes** (vcs_profile.cpp): exit zones can reach past the mesh
  (150 -> 145 is centred at x 14700, r 1500; the mesh ends at 13484), so
  the walk-to point is snapped within 1.2 r when 0.8 r finds nothing. And
  when the hunter is at the walk-to point but the area has not changed
  (140 -> 144), it walks on toward the zone centre for 600 vblanks, then
  gives the exit up. Each area's exits are logged on the first visit.

## 2026-12-13: Village LV★★★: every hunting and slaying quest cleared

All with MONSTER_HP=1 (SUMMON for a monster that goes to its nest), from
save_cleared24 on. Clears: Blue Kut-Ku (25), Daimyo (26), Purple Poison
Menace (27), Aim for the Jungle Crab (28), Water Wyvern in the Desert (29),
A Swarm of Hermitaurs (30), Master of the Giant Lake (31), Slay the
Genprey! (32), Blango Slaying Tactics (33).

- **The board grows with clears:** 15 cards, then 16 (Purple Poison
  Menace), 17 (Aim for the Jungle Crab), 18 (Master of the Giant Lake).
  Screenshot the list (runs/lv3_list.ps1) before each run.
- **Read the goal on page 2 of the card** (□ flips the pages): Hermitaurs
  is "Slay 10", Genprey "Slay 20", Blango "Slay 10". The old batch counts
  (5, 10) were guesses and made the runs look like failures.
- **Species ids seen in quests** (hp at normal HP where known): Rathian 1,
  Kut-Ku 6, Rathalos 11, Genprey 13, Khezu 15, Gypceros 20 (1200),
  Plesioth 21, Iodrome 31, Blue Kut-Ku 38, Purple Poison Menace's monster
  39 (1400), Master of the Giant Lake's 46, Daimyo Hermitaur 48, Blangonga
  51, Congalala 52, Blango 61, Hermitaur 66 (96-108), Giaprey 69 (62; it is
  not Blango: 14 kills of it did not count), Popo 70 (102), the Blango
  quest's large monster 77 (400). Not certain which game names 39, 46 and
  77 are.
- **Maps by stage:** Jungle day 001-005, 018, 019, 022, 023, 026 and 110-120
  (two different sets; which is which is not yet clear); Swamp night 016,
  044, 067-075; Snowy night 101-109; Desert day 140-150; Swamp day 151-160;
  Forest and Hills 021, 032-043.
- **The hunter's kill count is not the game's.** Genprey: the hunter counted
  19 when the game cleared at 20. The quest's own counter should be found
  and used ("[hunt] done" on the game's count, not ours).
- Slaying runs: ask for exactly the goal, and keep STALL_EXIT larger than
  the time from the last kill to the reward presses, or the run stops on
  the reward screen.

## 2026-12-13: Deliveries by spot type; LV★★★ urgent; LV★★★★ opens

- **Walk item `pTYPE`** (vcs_profile.cpp run_walk): route to the nearest
  spot of the game's type TYPE in the current area. `p0x21;b0x2000` walks
  into the camp's red box and presses ○, in any camp (Forest and Hills
  camp 21: the box at (10350, 10640)). With PSPRECOMP_MHFU_POUCH this does
  a gathering quest: 18 A Killing from Mushrooms, pouch 175:10, cleared
  (save_cleared34). Paw Pass Ticket is item 927 (gathering quests 01, 02).
- **Its clear starts the LV★★★ urgent.** At the Elder: "Now the Blangonga
  has returned...", and the dialogue itself accepts "The Ruler of the Snow"
  (Blangonga 51, Snowy day, stage 098). ✕ every 120 from 7300 for 15
  presses, one more at 12100 to close "When you're ready...", walk at
  12400, □ ×9 from 13400, ✕ 14800, hunt 17900; more ✕ re-opens the Elder
  and cancels the contract. Cleared with MONSTER_HP=1 (save_cleared35).
- **LV★★★★ opens:** the Elder introduces the Volcano, rumours of an Elder
  Dragon, and the Blangonga reward; the LV★★★★ list starts with
  "Gathering - Volcano" (15 cards).
- Species 77 (with the Blangos) is Giadrome: the Subterranean Glutton card
  lists Giadrome and Blango.

## 2026-12-13: Volcano delivery box: ring approach, push, settle

- Volcano is stage 161; its camp red box (spot 0x21) centre is (8640, 8014),
  inside the cart: the grid route there jams ("not connected" at the cart).
- `pTYPE` now: within the spot's radius counts as arrived; if the route to
  the centre fails, it picks the nearest reachable point on a ring of 150
  around it (once per waypoint, skipping the point where it jammed), walks
  there, pushes toward the centre for 60 vblanks, then stands still to
  vblank +240 before the next item. ○ right after the push did not deliver;
  ~200 vblanks later it did ("Paw Pass Ticket delivered", "Objective
  cleared!"). Gathering - Volcanic Zone cleared with POUCH=927:1
  (save_cleared36).
- LV★★★★ board (15 cards): 01 Gathering - Volcanic Zone, 02 The Ruler of the
  Snow (cleared), 03 Red Shadow in the Swampland, 04 Twin Velocidrome,
  05 Attack of the Giant Bugs!, 06 Battle of the Blos, 07 Trapped by Yian
  Kut-Ku, 08 The Ioprey Leader, 09 Basarios: Unseen Peril, 10 Commander in
  the Flames, 11 Ioprey Hunting, 12 A Band of Ceanataurs, 13 More Coal
  Please, 14 The Frozen Dictator, 15 Hermitaur Buffet.

## 2026-12-13: Village LV★★★★ and its urgent cleared; LV★★★★★ opens

- **PSPRECOMP_HUNT_KIND takes a comma list** (`6,38`): "Trapped by Yian
  Kut-Ku" is "Hunt the Yian Kut-Ku and Blue Yian Kut-Ku".
- **Do not SUMMON monsters that enter later.** SUMMON rewrites the area byte
  every frame; a big monster that has not made its entrance stays a record
  off the map (The Frozen Dictator: fixed at (9589, 9529), never shown), and
  with two big monsters the second never appeared after the first died.
  Without SUMMON both quests cleared (the hunter walks to the area).
- **Species (kind byte), LV★★★★:** Basarios 22, Red Khezu 45, Velocidrome 27,
  Blos (Battle of the Blos) 26, White Monoblos (The Silver Horn) 44,
  67 (Commander in the Flames, Volcano 058; Supreme Ruler of the Swamp,
  Swamp day 151), 54 (The Frozen Dictator, Snowy night 107; The Elder
  Dragon of Wind, Jungle 001), Tigrex 75 (urgent "Absolute Power", Snowy
  night; arrives in area 106 around vblank 40000). Small: Hornetaur 24,
  Ceanataur 73 (11 kills cleared "slay 10"; kind 30, hp 120, is not),
  Ioprey 25 (Volcano 058; wrong: the Ioprey is 30, and 25 is a large
  brown monster of the lava areas, 2026-12-16), 29 is a flyer (hp 20) the
  hunter cannot reach.
  Coal is item 212.
- **The board grows as quests clear** (The Silver Horn, Supreme Ruler of the
  Swamp were inserted mid-list; cleared Elder Dragon of Wind left it): list
  the cards (lv3_list.ps1) before each batch and check the first stage.
- **Urgent "Absolute Power"** comes after More Coal Please (15 Coal,
  delivered with p0x21); Ioprey Hunting and Hermitaur Buffet were not
  needed. Its dialogue is longer than LV★★★'s: ✕ every 300 from 7400 for 17
  presses, one more at 14100 to close "Good luck!", walk u14400, □ from
  15400, ✕ 16800, hunt 19900, HUNT_KIND=75. Clearing it opens LV★★★★★ and
  the Tigrex Screamer (Farm ice barrier).
- **Open:** Ioprey Hunting (slay 20) stalls at 15–17: Ioprey stop
  appearing in reachable areas (SUMMON=25 did not help). Hermitaur Buffet
  is on stage 089, a map with no exit records (exit_count 0, 62 triangles
  in camp): the hunter stays in camp.

## Open questions / next

- ~~Minimap area shapes missing~~: fixed by the same alpha fix (quest1 shot 18,270 shows areas 1 and 2).
- ~~Training School → back to the village~~: works; `quest1` now ends in the village (Finish Training → Exit School → "Return to Pokke Village?" Left, ✕; `arcade_task → lobby_task`, `stage098 → stage139`).
- ~~Data Install: the ON setting is lost at "Save Game Settings"~~: fixed 2026-12-15 (entry below).
- ~~Combat test switches~~: `PSPRECOMP_MHFU_HUNTER_HP` and `PSPRECOMP_MHFU_MONSTER_HP` (above). Still to do: a monster freeze (only to isolate a bug), and checking god mode against real damage.
- DATA.BIN files 0..2: different encryption or compression; not needed yet.
- Verify the addresses taken from Pokee (system pointer 0x089CC558, pad 0x08A62D94).
- Overlay-safe mod hooks: re-apply after each overlay swap, keyed by overlay name + offset.
- Name functions: start from mhfu-decomp (CC0) names, as Coded Arms did with its `re/` database.
- Performance is unmeasured; generated code is still `-O1`.

## 2026-12-13: Village LV★★★★★ and LV★★★★★★; quest-clear bits; exit after save

- **Quest-clear bitfield.** Each cleared quest sets one bit at GameSys + 0x4448
  (GameSys = word at 0x089CC558; seen at 0x0999E1E8). Bit n is byte n / 8, mask
  1 << (n % 8). Bits follow the Elder's board order: LV★★★★★ Runaway Diablos 89
  through Empress 96, Mist 97, Overseer 98 (bit numbers past 96 read from RAM
  diffs); A Troublesome Pair 104, Dual Plesioth 105, Pink Dance 106, Four Horns
  107, Shogun's Encampment 108, Attack of the Rathalos 109. Per-quest clear
  counts (u16) sit near GameSys + 0x4720. Found by diffing village RAM dumps of
  saves one clear apart; the save file itself is encrypted and differs almost
  entirely between saves, so diff RAM, not the save.
- **PSPRECOMP_MHFU_QUEST_CLEAR="bits"** (comma list, ranges lo-hi) ORs those
  bits in a second after a hunter goes live; the game's next save keeps them.
  Used to skip quests that repeat a monster + map + type already tested. Setting
  89-103 made the Elder offer the LV★★★★★ urgent; setting 105-109 shows
  LV★★★★★★ CLEAR!! with no urgent: the last row stays "????" and the Elder
  points to the Gathering Hall.
- **PSPRECOMP_EXIT_AFTER_SAVE=N** ends the run N vblanks after a save file is
  written once PSPRECOMP_HUNT has started, instead of idling in the village
  until PSPRECOMP_STOP_VBLANK. Save writes now log "[savedata] vblank=V wrote F".
- **Species (kind byte):** Kirin 33, Diablos 14, Gravios 17, Black Diablos 43,
  Black Gravios 47, Rathalos 11, Rathian 1 (these two stood here the wrong way round until 2026-12-26), Pink Rathian 37, "Overseer of the Ancients" 64
  (species not confirmed; the earlier "Akantor-class" was a guess), Elder Dragon of Mist 59.
- **A Troublesome Pair** (Rathalos + Rathian, Forest and Hills day): Rathian
  flies to her nest at low HP, which the hunter can't reach; PSPRECOMP_MHFU_SUMMON
  =1,11 keeps both in reach and the quest clears.
- **New Elder dialogue** after an urgent clear runs on every run from that save
  until a later save exists; lv3_batch gets -Talk N (extra ✕ presses) and
  -TalkShift (vblanks the board opens late; 3000 after the LV★★★★★ urgent).
- **Board drift:** clears insert, remove or rotate cards (Kirin comes and goes),
  so list the board before each batch and check the first stage of each run.
- **Parallel lanes:** three games at once from copies of one save run fine; the
  14 regressions in three lanes take ~6 min instead of ~25. Quest clears made in
  separate lanes land in separate saves, so chained progress stays serial.
- **Parked:** Tower area 130 has no exits in its stage table (exit pointer 0, one
  type 0x17 spot), so climbing it likely goes through floor pads; Shakalaka
  (Seeking the Strange Mask) kind unconfirmed; Ioprey kill count stalls at 15-17
  of 20; Hermitaur map 089 has no exits.

## 2026-12-14: Guild Hall: quest-clear bits, HR, urgents, menu steps

- **One quest-clear bitfield** at GameSys +0x4428 (the village bits at +0x4448
  are part of it, from bit 256). Bit n is quest id n of the table at
  0x0899C1C8 (u16 ids): 1-10, 101-109, hall 1001-1022 / 1101-1126 / 1201-1220
  (bits 19-86, Low Rank LV1-LV5), 2001-2015 / 2101-2130 / 2201-2240 (High),
  3001-3030 / 3101-3130 / 3201-3240 (G), 4001-4007, then the village 10001...
  The bit order and the HR byte (+0x44BC, HR minus 1) are from the Pokee
  reference notes (MIT), checked here. Found by diffing village RAM dumps of
  the saves before and after the first hall quest (only +0x442A bit 3 = id
  1001 changed in the field).
- PSPRECOMP_MHFU_QUEST_CLEAR_AT=0x4428 makes PSPRECOMP_MHFU_QUEST_CLEAR count
  from there; PSPRECOMP_MHFU_POKE=0x44bc:02 sets HR 3.
- **Urgent and key quests** are flags in the quest packs, DATA.BIN entries
  5342-5352: a pack starts with one word per quest (record offsets); record +3
  bit 0x02 urgent, 0x04 key; quest id is the u16 at record +0x18, the name at
  +0x34 then the goal. Hall urgents: 1104 Blangonga, 1201 Tigrex, 1218 Shen
  Gaoren (Fortress, HR3), 2120 Lao-Shan Lung, 2201 2 Tigrex, 2225 Shen Gaoren
  (Town), 2226 Akantor, 3009 2 Hypnocatrice, 3103 Nargacuga, 3228 Yama
  Tsukami, 3233 Ukanlos. Setting an urgent's own bit greys the menu's
  "Urgent Quest" row; it turns red when available, and the menu cursor then
  starts on it.
- **Hall UI bytes** (heap, stable across runs): 0x08A8C8E4 = 1 roaming / 3
  talking or in a menu; 0x08A8C995 = 1 quest board open; 0x08A8C8D0 = 1 in the
  level menu (also 1 while roaming, so test it with 8E4 = 3).
- **Repeat-until steps** in PSPRECOMP_CTRL_STEPS: `N|cond:buttons` presses the
  buttons every N vblanks until cond holds. Replaces fixed ✕ timings, which
  drifted by one press between runs (cancelled or wrong quests).
- A save made in the hall loads into the hall with a greeting box; dismiss it
  with `300|0x08A8C8E4.8=1~60:0x4000` before walking.
- Leaving with a quest: walk toward the door (4450,4700 then 5300,4520) while
  pressing □; □ alone without walking did not depart.
- Village ★6 still holds 10509 (Shen Gaoren urgent), 10510 Rajang and 10511
  Lao-Shan Lung; per Pokee, village 7★ opens once 10501 and 10509 are cleared.

- **Level menu and board bytes** (lobby_task data, stable): 0x09B19F7E = level
  menu cursor row (0 LV★ ... 4 LV★★★★★, 5 Urgent, 6 Event); 0x09B19F7C = card
  index on the board; 0x09B04058 (u16) = the shown card's quest id. The menu
  opens on a row that varies, so pick with `150|0x09B19F7E.8=ROW~20:0x10` and a
  card with `120|0x09B04058.16=ID~20:0x20`. Rows hold: row 0 ids 1001-1022,
  row 1 ids 101-109, row 3 ids 1101-1126 (so the ids are not in row order).
- **Fortress quests** (stage 014 camp, 010/030/028): 1218 The Approaching
  Gaoren (Shen Gaoren, kind 55) and 1124 A Giant Dragon Invades! (Lao-Shan
  Lung, kind 7) load, play their intros and the dragons walk the areas with
  the hunter under them. Not cleared: the autopilot's hits never land (HP held
  at 30 stays 30 for 50,000 vblanks). Parked: aim at a reachable part.
- **High Rank counter** is the second (yellow) girl, talked to from 4350,5340 ->
  4350,5200 -> 4200,5200; first visit has a longer intro (menu at ~17600).
  Rows: 0 = LV6 ids 2001-2013 (HR4), 1 = LV7 2101-2127 (HR5), 2 = LV8
  2201-2236 (HR6), then the urgent row and Event. The packs hold the lists:
  5347 / 5348 / 5349. With every High Rank bit set except urgents, LV8 shows
  22 of its 36: Silver Rathalos 2214, Gold Rathian 2215, Fatalis 2223-2227,
  Nargacuga 2228/2229 stay hidden (another unlock; not found yet).
- **Cleared:** 2202 The Rajang in the Snow (Snowy, stage 094; Rajang flees at
  low HP, SUMMON 53 finished it). The reward screen needs ✕ presses.
- **New maps load and play:** Town 179 (2219, Teostra kind 65 never reached:
  camp 179 exits to 176/177, no route to 178), Great Arena 089 (2230 Two
  Queens: one of two killed with SUMMON 37,1,11), Battleground 008 (2232
  Kirin kind 33 beside the hunter, not killed). The arenas' camp areas have
  no exits in the stage table (the arena is entered through a gate), so the
  autopilot cannot walk there yet.

## 2026-12-14: Giant monsters clear; MONSTER_HP=0 kill test

- PSPRECOMP_MHFU_MONSTER_HP=0 now writes 0 (before, 0 was ignored). With it,
  1124 A Giant Dragon Invades! (Lao-Shan, Fortress 014), 1218 The Approaching
  Gaoren (Shen Gaoren, Fortress 014) and 2226 Rise to the Summit (Akantor,
  stage 088) all reach "Quest Cleared", pay out and save. So the fights and
  quest flow work; only the autopilot's hits miss these big bodies (a range of
  900 did not help: it attacks the centre, not a reachable part).
- More LV8 cards appear as other bits are set: High Rank incl. urgents = 24,
  plus village bits 256-511 = 25 (adds Legendary Black Dragon 2223, Rise to
  the Summit 2226, The Approaching Gaoren 2225). Silver Rathalos, Gold
  Rathian, Nargacuga still hidden.
- Akantor's first clear (time-out fail too) adds the "Akantor Ecology"
  gallery movie; Fatalis 2223 is Castle Schrade, stage 025.
- Also cleared with MONSTER_HP=0: 2219 The War of Immolation (Teostra, Town
  179) and 2232 Phantasmic Battle (Kirin, Battleground 008). Fatalis 2223
  (Castle Schrade 025) does NOT die at HP 0: it stands there; its death likely
  needs a hit (next: HP 1 plus attacks).

## 2026-12-15: G Rank counter and first G clears

- G Rank counter: talk from 4350,5340 -> 4350,5060 -> 4200,5060. First visit
  explains the G-level urgent. Rows: 0 LV G1 (HR7, ids 3001-3025), 1 LV G2
  (HR8, 3101-3127), 2 LV G3 (HR9, 3201-3233), 3 Urgent, 4 Event. To leave for
  the quest walk 4200,5060 -> 4200,5200 -> 4450,4700 -> 5300,4520 (going
  4350,5060 -> 4350,5200 -> 4450,4700 snags at ~5190,4640 short of the door).
- 4200,5480 is a lady who hands out the all-quests-cleared prize (a songstress
  video) when every bit is set.
- Fatalis 2223 at MONSTER_HP=1 with the autopilot: Fatalis fights, flies and
  carts the hunter 3 times (one-shots beat the per-frame HUNTER_HP=max top-up),
  "Quest Failed". It needs a landed hit to die.
- Cleared at MONSTER_HP=0 (maps load, quest flow, reward, save): 3011 Old
  Jungle (stage 203/204), 3012 Plum D.Hermitaur, 3020 Emerald Congalala, 3023
  Purple Gypceros on the Old Swamp (228/229), 3106 Lavasioth (161), 3110
  Terra Shogun Ceanataur, 3117 Yian Garuga (261/266), 3120 Copper Blangonga
  (219/222). With HP capped at 30 instead, the autopilot fights on all these
  maps (Lavasioth to 27, Copper Blangonga to 7) but loses targets between
  areas on the unfamiliar maps.
- Also cleared at MONSTER_HP=0: 3233 Absolute Zero (Ukanlos, stage 080),
  3209 Silver Rathalos and 3210 Gold Rathian (Tower 057), 3229 Shen Gaoren
  defend the Town (179), 3007 Vespoid Queen (022), 3104 Nargacuga (232),
  3107 Old Volcano (062), 3124 Great Forest (254), 3003 Old Desert gathering
  (216, QUEST_TIME=300), 3103 Ever-Present Shadow (Nargacuga urgent, 264),
  3228 The Floating Dragon (Yama Tsukami, Tower 121).
- The G urgent row shows one quest, chosen by HR (byte +0x44BC = HR-1): HR7
  (06) = 3103 Nargacuga, HR8 (07) = 3228 Yama Tsukami, HR9 (08) = 3233
  Ukanlos; its own bit must be clear. With nothing due it reads "????".
- G Event board is empty (download quests). Treasure quests 4001-4007 are on
  no board opened so far. 3231/3232 (Fatalis variants) stay hidden with every
  bit 0-511 set and HR up to 100; the quest records hold no unlock field, so
  the rule is in code (not found yet).
- Fatalis (kind 2) does not die from the monster HP field (+kMonsterHp) that
  kills every other monster: at 0 it stands, at 1 with the autopilot it
  takes no fatal hit. HUNTER_HP=30000 keeps the hunter up through its
  one-shots (no faints), and walking into it while attacking (a tried
  HUNT_PRESS switch, reverted) still left it alive. Likely another HP copy
  or per-part HP for Fatalis; needs RAM diffs during a real hit. Parked
  with 2223/3230-3232.
- Village 7-9 stars hold no monster not already played (Monoblos, Basarios
  and Lunastra are in village 3-4 stars), so they count as repeats.
- Correction: Fatalis has one HP field like the rest (actor +0x2E4; 20000 at
  HR, one autopilot hit took 191). HP 0 never kills because death is checked
  on a hit, and the autopilot landed ~1 hit per 25000 vblanks; three full
  50-minute runs at HP 1 (HUNTER_HP=30000, ranges 300/500/800) all timed out
  with no hit. Fatalis needs better aim (its hitboxes, not the centre).

## 2026-12-15: The Guild Hall batches never attacked; Fatalis cleared; the G Fatalis unlock rule

- **Root cause of the "autopilot cannot hit Fatalis" entries above:** the
  scratch batch scripts for the Guild Hall runs never set
  `PSPRECOMP_HUNT_ATTACK` (the regression tests do, `0x1000`). With
  attack 0 the hunter walks up to the target and never swings; the rare
  "hits" were other inputs. With `HUNT_ATTACK=0x1000`,
  `HUNT_CARVE=0x2000` and `HUNT_SHEATHE=0x8000`, Fatalis at HP 1 died about 400 vblanks
  into the hunt at range 220 and at 400, and 2223 "Legendary Black Dragon" cleared, paid out,
  unlocked gallery movies and saved. The HP-field notes and the "needs better aim" note
  above are wrong. The aim is fine, and so is the HP field. The
  hunt now logs once when `PSPRECOMP_HUNT_ATTACK` is unset.
- **3230-3232 unlock rule** (lobby_task 0x09A8A878 switches on quest id;
  the condition function is game_sub 0x09C19680):
  - 3230 is condition 164: 3009 cleared, and every quest of list 7 cleared.
    The lists are pointers at 0x09CCF310[n] with counts at 0x09CCF338[n],
    checked by 0x09C1AB30.
  - 3231 is condition 165: story flags 213, 214, 215 and 216, list 8, and condition 164.
  - 3232 is condition 166: flag 217, lists 6 and 9, and condition 165.
- **Story flags:** they are bits in u16 words at GameSys+0x508. Bit n is word n>>4, bit n&15; read by 0x0884FB38 and
  set by 0x0884FAC4. On a monster kill, 0x0886F670 sets them when the mode byte
  ([[0x08A62D9C]+76]+68) is 5:
  - kind 54 sets 213
  - kind 65 (Teostra) sets 214
  - kind 59 sets 215
  - kind 2 (Fatalis) sets 216
  - kind 36 sets 217

  Flags 213-217 live in the word at GameSys+0x522 (bits 5-9). Poke
  `0x522:e013` to set them and keep bit 12, which was already set in the test save.
- **Results with attacks on** (HP capped with `MONSTER_HP`, `HUNTER_HP=30000`, range 220):
  - 3230 "Legendary Black Dragon" (G, Castle Schrade 025) cleared.
  - 3231 "The End Times" (Crimson Fatalis, volcano 088) cleared.
  - 3232 "Ancestral Dragon" (White Fatalis, stage 124) cleared.
  - 3231 and 3232 came onto the G★★★ board only with flags 213-217 poked, which confirms the rule above.
  - G Lavasioth 3106 at HP 30 now kills all three of its monsters across areas and saves. The "loses targets" note above was the same missing attack.
- **Full HP is a separate gap:** at HP 2000, Fatalis outlasted a whole 50-minute quest. The hunter fought the whole time, but the weapon went blunt and the autopilot never sharpens. A whetstone step would help long fights.

## 2026-12-15: Training School lists, story flags, treasure quests

- **Training School menu** (sign at 8400,9700, □ opens arcade_task): Solo
  Training, Group Training, Beginner Train, Exit. Group Training needs the
  WLAN switch, which the port reports off (no ad hoc), so the game asks for
  it to be switched on.
- **The Solo list grows with story flags.** In the Guild Hall test saves
  (every quest-clear bit set by test switch) Solo Training lists only
  School Rules. With story flags 6, 46, 47 and 209 poked (bits of the
  GameSys+0x508 words) it lists Battle Training, "????", G-Lv Training,
  Arrange Item and School Rules. Which flag opens which entry has not been
  checked. In normal play these are set by events the quest-clear bits skip.
  Battle Training opens 8 courses ("1/8 Yian Kut-Ku Training, Area: Great
  Arena") with fixed gear (Poison Battleaxe, Leather Vambraces, Hermitaur
  Tasset, Green Pants).
- **"????" stays locked** even with every flag in the first 16 words set,
  so it hangs on something else (a quest-clear set or a count).
- **Treasure quests (4001-4007):**
  - They are list 33 of the quest-list table at 0x089B1FDC. Lists 0-8 are
    the training levels and 13-21 the key quests per level.
  - Their unlock conditions (in the lobby_task unlock switch, condition
    function 0x09C19680):
    - 4001 has none.
    - 4002/4003 need condition 10, 4004/4005 condition 12, and 4006 condition 14.
    - 4007 needs condition 120, which is 3009 cleared.
  - They are not on the Low Rank counter (exactly 7 rows: 5 levels, Urgent,
    Event) or past Event on the High Rank counter. Where they are offered is
    still open; the locked "????" entry and Group Training are the candidates.
- **A Battle Training course plays end to end.** Solo Training (✕), Battle
  Training (✕), course 1/8 (✕), then Select Equipment. Left/Right there
  changes the equipment set; ✕ asks "Are you ready for this training? YES
  [NO]", so press Left, then ✕. "Yian Kut-Ku Training" loads the Great
  Arena (stage 089). It was cleared with MONSTER_HP=0. The results show
  Training School Points (clear time, record updates), a conversion to
  Pokke Points, the reward and a save, then the game returns to
  arcade_task.
- **Group Training with the WLAN switch on:** the new test switch
  `PSPRECOMP_MHFU_WLAN_ON=1` makes the switch read on. The game then goes
  straight to "A communications error has occurred." and back to the
  Training School menu, with no crash. Its description says Group Training
  is for playing with others ("Challenge Quests"), so it needs real ad hoc
  networking. That leaves the locked Solo "????" as the most likely home of
  the treasure quests.
- **Pokke Farm loads.** On the village bridge zone (12283, 11787) the game
  shows "□: Go to Pokke Farm". □ loads stage046, where the game plays the
  farm intro flyover, says an item was added to the item box, then gives
  control.
- **House (stage066):** the Poogie pet walks about and reacts to ✕. "△ Select Destination" lists:
  - Home
  - Pokke Farm
  - "??????"
  - Offline Gathering Hall
  - Online Gathering Hall
  - Training School
- **Two entries stay locked with story flags 0-479 all set** (60 bytes of
  ff at GameSys+0x508): the house's "??????" (probably the Felyne Kitchen)
  and the Solo Training "????". The conditions the lobby and Training School
  code check are all story flags or quest clears that are already set, so
  these locks hang on something else (a counter, such as chefs hired or
  points). Parked.

## 2026-12-15: The house's "??????" is the Felyne Kitchen

- **Select Destination** in the house builds six rows in lobby_task
  0x09A637D0; each row's lock is 0x09A63A08(menu, index), a switch:
  - 0 Home: always.
  - 1 Pokke Farm: condition 5 (story flag 28).
  - 2 Felyne Kitchen: 0x09C1B968, the word at GameSys+0x696F4 is non-zero.
  - 3/4 Offline and Online Gathering Hall: condition 7 (story flag 0).
  - 5 Training School: not 0x0885057C.

  A locked row prints label 0x25, "??????". Whether an open row can be
  picked from where the hunter stands comes from 0x09A63948.
- **The kitchen word** (GameSys+0x696F4) starts the kitchen block. Five chef
  records of 0x70 bytes follow from +0x696FC. Its values run 0 to 7, set by the
  kitchen's lobby scenes (1, 4, 5, 6, 7 written in lobby_task) and read by
  game_sub's jump tables at 0x09CF9440/60/80. The Pokee notes (MIT) call it
  "0 before the kitchen opens". Every RAM dump of the test saves, the
  naturally played village LV★★★ ones included, has it at 0 with no chef, and flag 28
  clear. So the event that hires the first chef never ran in these saves.
- **With the word poked to 1** (`PSPRECOMP_MHFU_POKE=0x696f4:0100`):
  - The house list shows Felyne Kitchen, greyed from Home.
  - In the house at about (1816, 938) the bar reads "□ Enter the Felyne Kitchen".
  - □ loads the kitchen room, stage013, and the walk route
    4760,5520 → 4800,5100 → 4850,5030 → 5160,5030 → 5100,5240 → 5060,5275
    reaches "Order Food" at the low table.
  - □ there plays a short reaction and returns, as expected with no chef hired.
- Still open: what hires the first chef in normal play (a guide says the
  Wandering Chef hides in a barrel near the house), and the Felyne Comrades.

## 2026-12-15: The ending plays; what opens the Farm

- **Ending.** The ending comes after 3233 "Absolute Zero" (Ukanlos, the G
  urgent). It was cleared at `MONSTER_HP=0` from save_hall1 with every other
  bit set, and this time without `PSPRECOMP_EXIT_AFTER_SAVE`, so the run
  went on after the save. The sequence:
  - The game saves (vblank 66016), then goes game_task -> movie_task with
    demo_sub.
  - It plays about 6.5 minutes of ending: movie scenes (snowy village,
    hunters, the Felyne kitchen) and the full "MONSTER HUNTER FREEDOM UNITE
    STAFF" roll with clips beside the names.
  - It returns movie_task -> lobby_task in the Guild Hall, with "Update
    Information" (new Training School courses: G-Level Training, Terra
    S.Ceanataur, Rajang).

  The movie frames come out 480x272 in shots, the PSP's size, so a montage
  must crop them at that size.
- **Flag 28 (Pokke Farm on the house list)** is set by command 30 of the
  lobby's dialogue-script interpreter, 0x09A960D8. It switches on the word
  at +4 of its object (0..0x66, jump table 0x09B0EDD0), and other commands set
  flags 12 and 199. So a conversation sets it, not a quest clear. Which NPC
  says it is not known yet. A save played normally up to the LV★★ urgent
  (save_cleared20) still had Farm and Kitchen locked when entering the
  house.

## 2026-12-15: Felyne Granny opens the kitchen; the farm man sets flag 28

Both locks were waiting on village NPCs nobody had talked to. A guide
answer ("a Felyne Granny outside your house sells chefs or comrades") led
to the first one, and RAM dumps confirmed both.
- **Felyne Granny** (a woman with a large basket, beside the house at
  about (11000, 11721)). Walk `4000@g10950,11800;11000,11721`, then □ and
  about 30 ✕:
  - She explains Felyne Chefs and Felyne Comrades, then shows a Hire list
    (name, kitchen level, skills).
  - The first chef costs 0z and the rest 150z each. Hiring all five ends
    with "You cannot hire any more Felynes".
  - The kitchen word GameSys+0x696F4 then reads 2.
  - In the same run, the house's "□ Enter the Felyne Kitchen" plays the
    kitchen intro with the chefs. "Order Food" opens Today's Meals (Meal
    A / Meal B).
- **Farm man** (by the farm bridge, at about (11517, 11904)). Walk
  `4000@g11450,11880;11517,11904`, then □ and about 30 ✕:
  - He introduces Pokke Farm, Treshi and Pokke Points.
  - Halfword GameSys+0x50A goes from 0 to 0xD000, which sets flags 28, 30
    and 31 (the flag array is GameSys+0x508, one bit per flag, set by
    0x0884FAC4).
  - His menu: Renovate (Field Raw+1 130pts, Fishing Field+1 230pts,
    Mining Point+1 400pts), Point Exchange, Explain Points.
  - Then `g12280,11450` reaches "Go to Pokke Farm", and □ loads stage046
    with the farm intro.
- The peddler granny by the Elder (about (9450, 8780)) only offers Buy /
  Sell / Buy (to Box). The Felyne in front of the house tells fables. The
  NPC on the path below the house explains Epic Hunting Quests.

## 2026-12-15: Treshi and the treasure quests

- **Treshi** stands at the back of the Guild Hall, at about (5816, 5151).
  His handler is lobby 0x09A9D590:
  - While story flag 12 is clear, he plays his introduction (dialogue
    0x1D), which sets the flag.
  - Once it is set, he opens the quest counter in mode 5 (0x09A87360 sets
    the counter type at +0x69). Mode 5 builds the list from quest list 33,
    which holds 4001-4007 (builder 0x09A89D60).
  - So the "????" at the Training School was a wrong guess.
- **How to reach him** from save_hall1:
  - Run the hall walk, then about 20 ✕ and 6 ○ to close the receptionist
    chat. Then walk `u12200;4350,5340;g5696,5271;5816,5151`.
  - □ and ✕ give the introduction, and □ again opens
    "TreasureHuntersQuest 01/06". The first quest is "Treasure in the
    Mountains!": 1000z reward, 500z fee, 20 min, Snowy Mountains (Day),
    Giadrome, "two hunters or less, no personal items".
  - ✕ (fee Yes) gives "Very well... bring back a bag with loot". Further
    ✕ talks to him again and asks whether to break the contract, so stop
    pressing there.
- **The quest:**
  - `g5300,4520` and □ at the gate load stage098 with an empty item bar.
  - Treshi waits at the camp at about (14798, 15296). ○ gives his talk:
    look everywhere, monsters may drop treasure, bring it to me for points.
  - Gathering works; the plant spot 0x1b in area 99 gave Mega Potions.
  - Handing in a scored treasure for points is not tested yet, because
    Mega Potions are not treasure.
- **Handing in treasure.** Treasure items are ids 1164-1182 in the item
  name table (1164 Pokke Snowman, 1165 Felyne Crown, 1167 Dynasty Vase,
  1168 Mysterious Mask, 1170 AncntCatKingStat...). With
  `PSPRECOMP_MHFU_POUCH=1167:3,1165:2`, ○ at Treshi in camp gives
  "Wooooooo! This is really an incredible treasure!". It then shows
  "Delivered Treasure & Points": Dynasty Vase 3000 x3, Felyne Crown 2000
  x2, total 13000, and the pouch empties.
- **The end.** The quest runs to its 20-minute limit, then:
  - "QUEST CLEARED", the reward screen (Take reward / Send to Item Box),
    and the score screens: 13000 treasure points, Pokke Points
    equivalent, "High Score Updated".
  - It saves (vblank 108916) and goes game_task -> lobby_task, back in the
    Guild Hall (run tres_end).

## 2026-12-15: Mining and bug catching work with the tool button (□)

- **Why nothing was mined before:** the gather autopilot pressed ○ at every
  point. In MHFU, ○ gathers plants only. Mining and bug catching use the
  selected item: with the pickaxe or the bugnet in the item bar, □ swings it.
  Near a point the tool's icon on the item bar loses its red X; that is the
  game saying "in range".
- **Point types confirmed** (a new log line, `[gather] area A point 0xID type
  T ...`, lists every point of an area once per visit):
  - type 0: plants
  - type 3: mining
  - type 4: bugs, marked in the field by green glowing specks
  - Only these three appear in the Snowy Mountains (areas 92-96, 99, 100) and
    the Volcano (161-166). Area 99's type 4 point at (14800, 10000) is the
    meadow beside the lake, not the lake: I first took it for fishing. Fishing
    spots are not in this list.
- **New switch `PSPRECOMP_GATHER_TOOL_BUTTON`** (shared host): the button
  tapped at mining and bug points, default the gather button. MHFU: 0x8000
  (□), with `PSPRECOMP_MHFU_POUCH` putting the tool in slot 0 so it is the
  selected item.
- **Mining** (`snow_m2`): Elder quest "Mountain Herb Picking", Snowy area 92
  point 0x0. Four swings gave "Iron Ore obtained." and the point was used up;
  the Iron Pickaxe stack went 10 -> 4 (pickaxes wear out).
- **Bug catching** (`snow_bug2`): area 99 point 0x19 with the Bugnet gave
  Bitterbug, Insect Husk, Carpenterbug and Royal Rhino, then the point was
  used up; the Bugnet stack went 10 -> 4.
- The Volcano runs reached few points because its navmesh blocks most routes
  there (area 162 to 163/166). That is a navmesh gap, not a gathering problem.

## 2026-12-15: Fishing works: bait and □ to cast, ✕ when the float goes under

- **Where fishing points are:** fishing points are not in the gather list.
  They are landmark spots of type 23 (0x17), in the same list as the camp's
  red box (type 33). Each area visit now logs its spots too, as
  `[gather] area A spot type T at x,z rR`.
  - Snowy Mountains area 99 has one in the lake at (12191, 9448), r530.
  - The Jungle has several. Some sit past water the navmesh cannot cross:
    the area 1 ship deck stops the hunter at the edge, 388 from the centre.
  - The walk step `p23` reaches the Snowy one.
- **How to fish:** with bait selected in the item bar (Worm, Cricket...),
  □ casts. When the float goes fully under, ✕ hooks the fish. □ and ○ do
  nothing while the line is out. If the bite passes, the game says "You
  didn't catch anything."
- **Repeatable runs, a new shared switch:** `PSPRECOMP_RTC_FIXED=<unix
  seconds>` makes sceRtcGetCurrentTick start at that time and advance
  1/60 s per vblank, instead of reading the PC clock.
  - MHFU seeds its random numbers from the clock, so before this every run
    differed: G quest 3007 started in area 19 or 4 at random, and fish bit
    at different times.
  - With the switch, two runs gave byte-identical screenshots.
  - The bite was then found with one cast and a screenshot every 6 vblanks:
    the float is under from 20696 to 20726 (save_trained, Elder quest, walk
    + `p23`, cast 17500, RTC 1800000000).
  - ✕ at 20705 caught a Bomb Arrowana (run `det_x`); the Worm went 10 -> 9.
- **Test pouch entries with count 0 only watch an item** (`230:0`); getting
  one logs `[mhfu] pouch: item 230 0 -> 1`.
- **Wrong turns:**
  - The type 4 gather point in Snowy area 99 is the bug meadow beside the
    lake, not fishing.
  - Blind □ tapping for an hour caught nothing, because □ never hooks.

## 2026-12-15: A Felyne Comrade joins a hunt

- **Spots in the kitchen (stage013).** Rooms without gathering now list their
  landmark spots too (`PSPRECOMP_GATHER=<vblank>` with `_KINDS=x` only
  lists them).
  - Type 1 at (4870, 6260) is the door: "□ Return to Bedroom / △ Select
    Destination".
  - Type 13 at (5038, 5274) is Order Food.
  - Type 11 at (4640, 5430) is the Kitchen Board.
  - Type 12 at (5450, 5725) is the Felyne Comrade Board.
  - Type 7 at (5428, 5495) was not tried; in the Guild Hall type 7 is the Small Item Box (2026-12-24).
- **Spots in the bedroom (stage066).** Type 5 at (2340, 640) is the bed
  ("Save Game Data"), type 6 at (2100, 1300) the item box, type 10 at
  (1900, 816) the bookshelf, and type 1 the two doors.
- **Making a comrade.** No hired Felyne was a comrade: the Comrade Board
  said "No Felyne Comrades available". The fix was the Kitchen Board:
  - Change/Dismiss → Change → pick a chef → "Change this Felyne?". No is
    the default, so press ← then ✕.
  - A short cutscene plays and the chef (Tap) becomes a comrade.
  - Comrade Board → Active/Reserve → Sel Comrade → Tap shows the comrade's
    card and stamps a paw: Tap is the partner.
  - In menus ✕ selects and ○ cancels.
- **Walking in the kitchen.** The chefs start talking (tips, the first-visit
  intro) when the hunter stands near their counter, and the walk stalls
  during the talk. Walking from the door straight to a board avoids it:
  4760,5520 → 4874,5464 → 5417,5730.
- **New save, `runs/save_comrade`** (from save_gall, local only): bed save
  right after Tap became the partner.
- **On a quest.** On offline Guild Hall quest 1123 (Volcano) from that save,
  the quest HUD lists "Hunter" and "Tap" with status icons, and Tap (green
  helmet) follows the hunter between areas.
  - With the hunt autopilot, Tap ran into the Shogun Ceanataur fight next to
    the hunter (run `cmh_ore`).
- **Scripts:** the whole kitchen sequence is in run `kit_save`, using
  `PSPRECOMP_RTC_FIXED=1800000000` so the chefs' talk lands at the same time
  in every run.

## 2026-12-15: Bowguns fire with ○; gestures work

- **Bowgun buttons:** △ draws the gun, and △ again reloads ("LOADING"). ○
  fires: a muzzle flash, one round off the clip, and "RELOAD" when the clip
  is empty. ✕ rolls, and R + △ aims without firing.
  - The 2026-12-10 runs tapped △, which only reloads; that is why no shot
    ever landed.
  - Both the Bone Shooter (light, `GEAR=6:70`) and the Shooter's Barrel
    (heavy, `6:1`) fire, with Normal S Lv1 in the pouch (`POUCH=96:99`).
- **Under the hunt autopilot:** `PSPRECOMP_HUNT_ATTACK=0x2000` fires, and a
  △ tap every 500 vblanks in the button script reloads.
  - The light bowgun killed a Popo (102 HP, killed at vblank 20193, run
    `bl_hunt`).
  - The heavy bowgun fires and empties its clip next to the Popos, but its
    shots go wide: a drawn heavy bowgun turns too slowly for the
    autopilot's facing nudges (run `bh_hunt2`, 10,000 vblanks, HP stayed
    102). This is an autopilot aiming limit, not a port bug.
- **Gestures:** Start opens the quest menu (Items, Combine, Quest Info,
  Gestures, Advice, Pause). Down ×3, then ✕, lists 12 gestures (Wave, Bow,
  Growl, Call, Dance, Cheer, Mad Head, Praise, Taunt, Frustrtd, Shake Hd,
  Despair). ✕ on Wave makes the hunter wave (run `gest`).
- **Great Sword:** with `RTC_FIXED` and more time, the Bone Blade killed its
  Popo at vblank 19029 (run `gs_hunt`), just after the old 19000 cutoff.
  All 11 weapon types now fight: ten kill a Popo under the autopilot, and
  the heavy bowgun fires but the autopilot cannot aim it.

## 2026-12-15: PC extras: higher resolution, widescreen, mouse camera

- **Higher resolution** was already in place. `InternalScale=8` renders
  3840x2176 (run `hires`), with no slowdown at test speed.
  `InternalResolutionMode=Custom` takes any InternalWidth/InternalHeight.
- **Widescreen.**
  - The shared widescreen code expected the game to build a wider camera
    itself, as VCS does through its aspect function. MHFU builds a 16:9 one.
  - New `[Widescreen] WidenProjection=true`: when the GE projection matrix
    completes, the host scales its clip-X column (entries 0, 4, 8, 12) by
    1/stretch. The window stretches the frame back, so shapes keep their
    proportions and more of the world shows.
  - The existing DX12 HUD shrink keeps the 2D interface in the middle 16:9.
  - Checked at 1904x816 (21:9) against WidenProjection=false. Off, the 3D is
    stretched; on, the hunter keeps his shape and the sides show more snow
    and mountains (runs `ws_on`, `ws_off`).
  - Menus and dialogue stay centred. Full-screen 2D pictures (title logo,
    loading screen) are stretched.
  - The game still culls with its own 16:9 view, so objects may pop in at
    the far edges. Pokee (MIT) instead writes the game's aspect field at
    [0x089CBD04]+0x8, which also widens culling: a better fix if pop-in
    shows.
  - MHFUNative.ini now has `AspectRatio=Stretch` and widescreen on. At 16:9
    nothing changes. Its header no longer says Coded Arms, and the Coded
    Arms-only keys are gone (their defaults are the same).
- **Mouse camera.** Hold the right mouse button and move the mouse.
  - Hook on the camera update 0x08886E50: the camera is the argument +
    0xA0; the yaw target is at +0x80 and the drawn yaw at +0x82, u16 with
    65536 to a turn (facts from Pokee's notes, MIT; our own code). The mouse
    turn is added to both just before the update, so the game's collision,
    L recentre and minimap follow.
  - The window's new `display_window_set_mouse_look` turns on right-drag look
    without the shooter key layout or pointer capture, and the right button
    stops backing out of menus meanwhile.
  - It is on while the camera update has run in the last 10 vblanks.
  - Horizontal only: the game tilts between fixed presets (D-pad up/down).
  - Tested with `PSPRECOMP_LOOK_FILE` (0.01 rad per vblank): the view
    circles the hunter while the walk autopilot still reaches its target. A
    rising yaw turns the view left, which is the mouse-left direction (runs
    `mlook`, `mlook2`).

## 2026-12-15: Smithy armor and upgrades

- **Armorcraft:** Weaponcraft / Armorcraft / Decorations comes up about
  8700 vblanks into the `craft` script. Down then ✕ gives Create Armor /
  Improve Armor, then Helmet / Plate / Gauntlets / Waist / Leggings, then
  "Create which armor?". Greyed rows lack materials; R shows what is needed
  (Mafumofu Hood: Anteka Pelt; Leather Helm: Disk Stone). With Disk Stone
  (id 201) in the box, the Leather Helm (150z) is made and equipped: box
  201 20 → 19. Regression `armorcraft`.
- **Improve Weapon:** after forging, ○ twice returns to Create / Improve
  Weapon. Improve shows the weapon grid (1/8 pages). The second slot holds
  a Bone Blade, whose Bone Blade+ (850z) needs 3 Sm Monster Bone (id 281).
  Yes, then "Equip this item now?" Yes: attack 336 → 384, box 281 20 → 17.
  The next upgrades (Bone Slasher, Red Stripe, Bone Katana "Wolf") then
  appear. Regression `improve`.
- More item ids from the RAM dump: 201 Disk Stone, 281-286 Sm / Med / Lg
  Monster Bone, Monster Bone+, Hrd / Hvy Monster Bone, 25 Monster Fluid.

## 2026-12-15: Every Gallery entry plays; movie sound

- From save_comrade the Gallery lists 17 entries (Opening, MHF2 Opening,
  Proof of a Hero, Promotion Video, Startling Hunter, The Roaring King,
  The Sly Hunter, Behold the Kut-Ku!, ...). Run `gall_all` played each for
  ~500 vblanks: Down, ✕, then ○.
  - 8 are PMF movies. `PSPRECOMP_MPEG_DIAG` names each file: 002f, 002e,
    0032, 0033, 0036, 0038, 0035, 0039. Frames decode at stride 512.
  - 9 are in-engine Ecology scenes rendered at full resolution.
- Shots of a PMF movie are 480x272. A montage crop sized for the 1440x816
  game picture shows them tiled three times across the top: not a bug.
- Movie sound: the intro was recorded with `PSPRECOMP_FRAME_LIMIT=1` and
  `PSPRECOMP_AUDIO_WAV`. It is loud all through the movie, and the ATRAC
  path returns 8192-byte blocks. Without the frame limiter the WAV is
  silent: the run goes faster than the audio clock.
- Not reached: PMF files 0031, 0034, 0037 and 003a-003e.

## 2026-12-15: Data Install fixed: memory-stick paths reach the save folder

- **Symptom:** after a full install, Options → DATA INSTALL ON → "Save
  Game Settings" showed OFF again, and a reboot read nothing from the
  install.
- **Cause, found with `PSPRECOMP_IO_DIAG`:** after reloading the save, the
  game checks the install by opening a file directly:
  `sceIoOpen("ms0:\.\PSP\SAVEDATA\ULUS10391DAT\00000007")`. Not through
  the savedata utility. The runtime mapped every device to the game folder
  (`extracted\PSP\SAVEDATA\...`), while the utility writes saves beside the
  executable (or to `PSPRECOMP_SAVEDATA_DIR` in tests). The open failed and
  the game showed "Install Data not found ... Data Install Option has been
  switched to OFF" (logged as `[msgdialog]`).
- **Fix (shared runtime):**
  - New `Runtime::set_savedata_root`.
  - `translate_path` sends `ms0:` / `fatms0:` / `mscmhc0:` paths under
    `PSP/SAVEDATA/` to that root.
  - The host sets the root to `savedata_root()` in `install_profile`.
- **Checked:**
  - ON survives Save Game Settings (`inst_f`).
  - A boot from that save opens the installed files 137 times on the way to
    the village, and the village draws normally (`inst_h`,
    `PSPRECOMP_FILE_OBJECT_DIAG` logs each open).
  - The install itself: Game Menu Down ×4 from Continue, ✕ ×4 pages, Left
    + ✕; 183 WRITEDATA calls; "Data Install option has been set to ON".
- `runs/save_inst` (installed, option OFF) and `runs/save_inst_on`
  (option ON) are local saves of about 580 MB each.

## 2026-12-16: Ranged aim bot (bows and bowguns)

- **What it is:** `PSPRECOMP_HUNT_AIM=1` turns the hunt autopilot into a
  ranged hunter. In range it stands still and the game adapter's new
  `aim_at(point)` (capability `aim`, adapter version 7) writes the hunter's
  body facing, aim heading and aim pitch straight at the target every
  vblank; the game's own shot code then fires where it points. Shared code:
  `host/game_adapter.hpp`, the hunt in `host/psp/vcs_profile.cpp`. MHFU
  side: `aim_at`, `player_weapon`, `player_yaw` in `mhfu_adapter.cpp`.
  The same call is meant to drive NPC hunters later (Living World plan).
- **Fields** (followed hunter `*(*0x089CBD04 + 2692)`; from Pokee, MIT,
  credited in THIRD_PARTY.md): +488 weapon class byte (5 = heavy bowgun,
  10 = bow, both logged), +500 low half = body facing, +800 aim heading,
  +804 action (1001 = bowgun drawn; bow 1400-1499: 1405 drawing, 1415
  aiming), +1662 signed pitch byte -100..100 with the aim angle
  `(p + 100) * 34 - 2816` (65536 per turn). The bow's class is the index
  of 0x09A8AF98 in the jump table 0x09C0C830.
- **Conventions (measured):** facing 0 looks along +z and grows toward +x
  (`atan2(dx, dz) * 65536 / 2pi`); a positive pitch aims up. The pitch
  range is about -15 to +22 degrees, so the bot steps back from a target
  high overhead (`pitch clamped` in the log).
- **Bow (Hunter's Bow I, id 116):** kills a Popo (102 HP) from 220-650
  units, standing in one spot and turning with it (run `aim_bow_a`,
  killed at vblank 19619). Regression `aimbow`.
- **Heavy bowgun (Shooter's Barrel):** now hits at range (102 -> 66 in each
  of three runs; before, it never landed a shot). Up close the herd's other
  Popos stand in the line of fire, and the clip empties between reloads
  (`PSPRECOMP_HUNT_RELOAD=0x1000:150`). Holding R made no difference.
- **Remobras (Ancient Tower, "slay 10"; save_cleared55 card 12, kind 63):**
  at real HP (144-160) the bow shoots them down 300-670 units overhead
  (runs `tower_aim1`, `tower_aim2`: 2 kills each in area 123, the old
  melee run needed `MONSTER_HP=1`). The other eight are higher in the
  Tower, past area 130's climb; no Remobra respawned in 123 in 50,000
  vblanks, and `PSPRECOMP_MHFU_SUMMON=63` does not move small monsters.
  So that quest now waits on Tower climbing, not on aiming.
- **Shakalaka ("Seeking the Strange Mask", card 10, kind 57, slay 5):** 4
  kills at real HP (run `shaka_aim3`; the old melee runs got 2). Fixes on
  the way:
  - Targets at the edge of the range (~885) took no damage: after 600
    aimed vblanks without damage the bot closes in to half the range, and
    after 1200 more it skips the target for a later retry
    (`PSPRECOMP_HUNT_AIM_GIVEUP`). Closing in killed the next one at once.
  - **Ghost actors:** slot 0x090CE6D0 reappears after its kill parked at
    its spawn point (exactly 9955, 11432; y 1.6) with full HP, drawn
    nowhere, and no shot hurts it. RAM dumps of the slot live (vblank
    17400) and parked (61800): the parked one has the word at +0x334 = 0
    (live Shakalaka 1, live kind 12 5) and action +0x324 = 1015 (live
    1003). Two dumps only, so the adapter does not filter on it yet. The
    fifth Shakalaka never appeared in 120,000 vblanks; open.

## 2026-12-16: The Tower's hidden exits; Remobra quest cleared

- **"Check the Ancient Tower" (Remobras, slay 10) is cleared** by the bow
  bot at real HP (run `tower_f`, save_cleared55 card 12; save
  `save_tower_f`). Route and kills: 123 (2), 130, 129 (3), 128, 125 (2),
  127, 83 (3); stage ids. `[hunt] done (kills 10)` at vblank 45729.
- **Areas whose table lists no exits.** Tower stages 130, 129 and 128 have
  a null exit pointer (table +48) and count 0 (+61), yet the game takes
  their exits. RAM dumps in all three: the 52-byte exit records sit right
  before the table, two sets back to back. In 130 and 129 the two sets are
  the same; in 128 the east exit leads to 127 in one and to 125 in the
  other (the game took 125). An area whose table does point at its exits
  has no records there (Jungle 39 dump). The adapter now reads the
  records before the table when the table lists none, and drops repeats.
  - 130: to 123 at (9990, 12776), to 129 at (9990, 6800).
  - 129: to 130 at (5400, 10845), to 128 at (15100, 11779).
  - 128: to 127 / 125 at (15600, 11850), to 129 at (4700, 11700).
  - 127 lists exits to both 197 and 83 at one spot; the game took 83.
- **Area 130's root.** A trunk with a root around it fills the middle of
  the hall (walls group 0x1030000 from y -652 to 2027, slanted root
  surfaces up to y 18). Walking straight at x ~10040 crosses it (one run
  did, y -155 on top); when the walker sidesteps, it ends up against the
  trunk at x 9500-9750 and the grid with every wall says the exit side is
  not connected.
- **Warp for test bots (`PSPRECOMP_HUNT_WARP=1`, adapter `teleport`).**
  When walking straight at an exit fails, the hunter is put on the
  exit's walk-to point once per area visit and the game does its own area
  change (130 -> 129 in runs `tower_e` and `tower_f`). The hunter
  object holds its position three times, at +0x80, +0x240 and +0x250;
  writing only +0x80 did nothing (the game put it back from the others).

## 2026-12-16: Test bot leftovers cleared: Hermitaur Buffet, Shakalaka, Pair, Ioprey; heavy bowgun

- **The game's slain count.** A halfword per monster kind from 0x09A0619C
  counts the kills of the current quest. RAM dumps every 250 vblanks across
  the first kills: kind 25 went 0, 1, 2, 3 at 0x09A061CE, and Hermitaurs
  (66) at 0x09A06220, 82 bytes = 41 kinds further on; no other byte
  followed the kills. Rathian (1) + Rathalos (11) counted 1 and 2 in A
  Troublesome Pair. Every kind counts, not only the quest's target (kinds
  25 and 30 both did on Ioprey Hunting), so it says nothing about the goal
  by itself. A Popo killed on the training quest stayed 0 at kind 70; why is
  not known. Adapter `slain_count(kind)` (`kCapSlainCount`); the hunt
  logs `game count N` and goes by it when it is higher than its own count.
- **Hermitaur Buffet (LV★★★★ card 15, "Defeat 20 Hermitaurs") is cleared**
  (run `hbuf_d`, save_cleared36). It is on an arena map: camp 089, then
  arena 091, where Hermitaurs keep walking in.
  - Camp 089's table lists no exits either. Its records sit right after
    its spots: three records at one exit (6754, 10000) r 600, to 90, 91 and
    82; the game took 91. The adapter reads them there when none lie
    before the table.
  - Arena 091 has no exit records at all. The hunt used to stop there
    ("nothing left to hunt"); in an area with no exits it now waits for
    more monsters while the goal is not met.
  - The game cleared at 20 while the hunter had counted 19 (the reason for
    the slain count above).
- **"Seeking the Strange Mask" (Shakalakas, slay 5) is cleared** with the
  bow (run `shaka_w2`, save `save_shaka_w2`). The fifth Shakalaka stood on
  a ledge in Jungle area 35, about 150 units above the hunter; the hunter
  got no closer than 430 units and no arrow landed. With
  `PSPRECOMP_HUNT_WARP` a target that cannot be reached or hurt is now
  warped beside (150 units off, at its height) instead of skipped, at most
  once per 3000 vblanks each. The parked ghost slot (0x090CE6D0) took no
  damage even from 126 units, so it really is not there.
- **Far exits with no route are warped to as well.** Jungle 32 -> 40,
  42 -> 43 and 33 -> 37 had no route and were never visited.
- **A Troublesome Pair (LV★★★★★★ card 1) clears at real HP without
  `PSPRECOMP_MHFU_SUMMON`** (run `pair_w1`, save_cleared59 with -Talk 9
  -TalkShift 3000): the warp took the hunter into Rathian's nest (area 40).
  Kills at 51161 and 119421.
- **Heavy bowgun: it had no ammo.** The ammo line of the HUD was empty;
  with `PSPRECOMP_MHFU_POUCH=96:99,97:99` the Shooter's Barrel hits (6 per
  shot on a Popo, 102 HP) and killed one (run `gun_line4`). Reload is ○
  (`PSPRECOMP_HUNT_RELOAD=0x2000:150`); the earlier runs pressed △, the
  fire button. A monster standing in the line of fire now becomes the
  target if it is a hunted kind, or is stepped around (sideways) if not.
- **Ioprey Hunting (slay 20) is cleared: the Ioprey is kind 30, not 25**
  (run `iop_g`, save `save_iop_g`, `HUNT_KIND=30`; Quest Cleared at the 20th
  kill, vblank 74147). Every earlier run hunted kind 25, written down as
  the Ioprey on 2026-12-13: a large brown monster of the lava areas
  (Volcano stages 063, 064, 079, hp 160). There are 17 of it per quest
  (6 + 9 + 2 in three runs), hence the "stall at 17". Kind 30 (hp 120) is
  the red raptor: 3 each in stages 060 and 061 at the start. The minimap
  labels stage 061 as area 1 and 059 as area 4. Found by checking a
  walkthrough (area 1 should hold Ioprey; ours held kind 30) and
  screenshots of both kinds. Lesson: check a kind's look before naming it.
  Roaming now goes back to an area with kills once 6000 vblanks have passed
  since the last visit (kind 25: 17 by vblank 80391 instead of 118421;
  straight back and forth between two areas found no more).

## 2026-12-18: Modern keyboard and mouse controls (first mod)

- **What:** a third-person PC layout in place of the PSP buttons
  (`mods/modern_controls/mhfu_controls.cpp`). In the field (village, halls, hunts) the
  pointer is grabbed and the mouse always turns the camera; WASD moves
  relative to it (the game's stick already does). Left click △ (held for
  charges), right click R (guard, aim, charge), E ○, Space ✕, F interact
  (□ in `lobby_task`, ○ in `game_task`), R □, Q and wheel down L+○, wheel
  up L+□, middle click L, Tab SELECT, Esc START, arrows the D-pad. Keys
  live in `mhfu_keys.ini` beside the exe, written with the defaults on
  first start. `PSPRECOMP_MHFU_CONTROLS=psp` gives the old layout back.
- **Why MHFU had no real keyboard layout before:** it never called
  `display_window_set_gameplay`, so every key went through the menu table
  (WASD as the D-pad), and the only gameplay table was Coded Arms' (left
  click = R). The window now takes a per-game mapper
  (`display_window_set_gameplay_mapper`); Coded Arms keeps its own table.
  "In the field" is the camera update running, the same test the mouse
  camera already used.
- **One layout for the field and its menus.** The Start menu, item box
  and shops open while the camera runs, so they get the field keys: Esc
  opens the menu, E (○) closes it, Space confirms (checked: run
  `ctl_village`). The mouse still turns the camera behind such menus.
- **Camera tilt:** MHFU tilts between fixed heights with D-pad up/down, so
  mouse Y is gathered into steps of 0.17 rad, each a D-pad tap. Mouse down
  raises the camera to look down, as in other third-person games (run
  `ctl_village2`, `PSPRECOMP_LOOK_FILE` "0 0.004").
- **Weapon drawn: bit 0x8 of the word at hunter +1040** (1 sheathed, 9
  drawn; RAM diff with `PSPRECOMP_MHFU_HUNTER_DUMP`, sheathed/drawn,
  standing/walking, light bowgun and sword and shield; the only byte that
  split them in both runs). Pokee's bow code tests the same bit.
- **Weapon classes (+488) seen:** 1 light bowgun (Bone Shooter), 4 sword
  and shield, 5 heavy bowgun, 10 bow. Action 1001 is "drawn and standing"
  for the sword and shield too, so the adapter's old rule (any class seen
  in action 1001 is ranged) would call a sword ranged; `player_weapon`
  now goes by class. `aimbow` and `hunt` still pass.
- **Bowguns: ○ fires, △ reloads** (light bowgun, run `ctl_gun3`: one ○ =
  one round off the clip, "RELOAD" when empty, △ refills it). So while a
  bowgun is drawn the layout swaps left click and E: left click fires, E
  reloads; sheathed, left click (△) draws it. The heavy bowgun (Shooter's Barrel, run `ctl_heavy`) is the same: E (△) refilled the empty clip, then R + left click (R+○) fired with a muzzle flash. So the 2026-12-16 note "Reload is ○" was wrong; that bot run pressed both buttons (attack △, reload ○), which is likely why it still hit.
- **Testing the PC keys without the real keyboard:**
  `PSPRECOMP_MHFU_KEY_SCRIPT="vblank:Key+Key:vblanks;..."` holds keys
  through the window's own key path (`display_window_set_test_keys`); in
  that mode the real keyboard and pad are ignored, and input is read even
  with no key held. `PSPRECOMP_MHFU_CONTROLS_LOG=1` prints what the keys
  send. Needs `PSPRECOMP_WINDOW=1`.
- **Wrong turns:**
  - Item-bar taps were first timed in milliseconds. Scripted runs go about
    30 times faster than real time, so a 70 ms tap lasted 100+ vblanks and
    a second tap merged into it. Taps now count vblanks and last at least
    two pad reads (the window reuses one reading for 4 ms).
  - The first scripted key of a run was swallowed: the window latches keys
    held when the layout changes, and its very first reading counted as a
    change. The first reading no longer latches.
- **Open / next:**
  - A person has not played with it yet: feel, mouse speed
    (`[Controls] MouseSensitivity` in the ini), whether F, R and Q sit well.
  - Does L+○ / L+□ scroll the item bar? The taps reach the game (log), but
    the test pouches held one usable item, so no scroll was seen.
  - 1–4 quick items need the item bar's RAM (cursor and list).
  - The wheel cannot be scripted yet.
  - Menus over the field still turn the camera with the mouse; a
    "menu open" flag would stop that.
  - The pad keeps the PSP layout; a modern pad layout (Pokee's
    `modern_pad` is a reference) is still to do.

## 2026-12-18: The "Test" character (a loadable save for play-testing)

- **What it is:** `runs/save_test` (local only, like every save), also put
  in the player's own SAVEDATA folder (it was empty) so the game's
  Character Select offers "1 Test". Made from `save_comrade` (post-ending,
  kitchen and comrade Tap) by test switches, then saved at the bed by the
  game itself: the save file is encrypted, so every change goes into RAM
  first.
- **What it holds** (checked by a clean reload with no switches and a RAM
  dump):
  - Name "Test": UTF-16LE at GameSys+0x4A0 (16 bytes; "Hunter" was
    `48 00 75 00 ...`). The name tag over the hunter changes at once.
  - 9,999,999z; HR 9 as before.
  - Every quest-clear byte (+0x4428..+0x445F) and every story flag
    (+0x508, 60 bytes) set; after the save 476 of 480 flags stay set (the
    game clears 4 itself).
  - Item Box: 1,000 stacks of 99, by priority. First the consumables,
    ammo, coatings, tools and gathered items (ids 1-301). Then every
    decoration (944-1115). Then monster materials (302-830) and the first
    ores and coins after them, until the box was full. Left out: the 16
    "dummy" ids, the Info items (831-859), and quest-supply and delivery
    items (860-878, 882). Coins and tickets from 884 on, and the
    treasure/kitchen items (1116-1260), did not fit.
  - Worn: Ukanlos Soul Hatchet (Sword and Shield) and White Fatalis Z
    (blademaster). In the equipment box: the strongest weapon of every
    class and the gunner White Fatalis Z set.
- **Data found on the way:**
  - Item names: text table 1 of the text block at `0x089CC560`; real names
    run from id 1 to 1260 "Embroidered Flag" (id 0 is blank).
  - **Weapon class:** byte at `0x089785A8 + model`, the model being the
    u16 at the start of the weapon record (blademaster 24 bytes from
    0x0895A0EC, gunner 28 from 0x08960CBC). 0x0885CCD0 reads it; it is the
    hunter's +488 byte. Checked against known weapons: Bone Shooter 1
    (light bowgun), Shooter's Barrel 5 (heavy), Hunter's Bow 10, Shining
    Wyvern Blade 4 (Sword and Shield). Eleven classes, 0-10 (MHFU has no
    Switch Axe; Pokee's table lists one). The strongest by raw are all
    Ukanlos weapons: Destructor (class 0, blade 677), Trampler (2, 1095),
    Calamity (3, 814), Soul Hatchet (4, 944), RuinerBlades (6, 945), Slicer
    (7, 678), Horned Flute (8, 1096), BlazeGunlance (9, 815); gunner
    Ukanlos Cannon (1, 267), "Ukanlos Flame Bow" (5, 207), Ukanlos Bow
    (10, 345). Gunner raw is a guess (u16 at +8); the names of classes
    0/2/3/6-9 come from these names only, not from the game's menus.
- **Recipe** (one run from save_comrade, ~9,600 vblanks):
  - Walk: `4000@g10950,11800;11000,11721;g10270,11420;u6300;1830,945;2340,640`
    with `PSPRECOMP_WALK_CAMERA=89CBD04` and `PSPRECOMP_RTC_FIXED=1800000000`.
  - Buttons: the save_comrade prefix, then □ at 4700 (Enter House), and
    at the bed □ 7200, ✕ 7500 (the game writes the save at 7640), then
    ✕ 8000/8500/9000.
  - Switches: `PSPRECOMP_MHFU_POKE`, `_BOX` (the 1,000 ids), `_GEAR`, and
    `_ZENNY`.
- **Wrong turns:**
  - A second □ right after entering is the house's "Exit": the hunter
    walked straight out again, and the walk then stalled at the door.
  - In the PowerShell run script, a variable `$name` silently replaced the
    `-Name` parameter (PowerShell names ignore case), so the run went out
    under the hex name.

## 2026-12-18: Controls, round 2 (Shift run, universal Esc/I/F, village mouse camera, attacks face the camera)

After the user played the first layout: "how do I run?", Esc and I should
both open the menu and Esc go back, one interact key instead of
Space/F/Enter, the mouse camera in the village, and a camera like Black
Desert Online's (the hunter acts where you look).

- **Layout 2** (`mhfu_controls.cpp`): LShift sprint (R; MHFU runs with R
  held while sheathed: run `hunt_sprint` logged R + stick up), E second
  attack (Backspace dropped), Space roll (Enter dropped), F interact, Esc
  and I menu. An `mhfu_keys.ini` without the first line
  `; MHFU keys, layout 2` is renamed to `mhfu_keys.ini.old` and the new
  defaults are written, so players with the first layout get the new keys.
- **Menu open flag** (`mhfu_adapter.cpp`): GameSys (`*0x089CC558`) +0x10
  is 1 while the START menu is open (village and hunts). Off a hunt the
  byte at `[0x08A632C8]+0x12F` is 1 when the hunter is free, 0 with the
  START menu and 5 with the item box or a Yes/No prompt (RAM dumps ram3,
  ram4, ram6); on a hunt it is always 5, so it is only read off a hunt.
  With a menu open the window uses its menu table (WASD/arrows move, F or
  Space confirm, Esc or I or E back) and frees the pointer; the camera
  stops turning. Checked: Esc opens and closes, I opens and closes (run
  `free_cam2`).
- **F everywhere:** off a hunt F presses □ and ✕ together: □ works doors,
  the bed and boxes, but only ✕ talks to people (run `elder_x`: ✕ opened
  the elder's dialogue where □ did nothing, with or without the mod). On
  a hunt F is ○. In menus F confirms (✕). Checked with F alone: house
  door, Felyne Kitchen door, bed → "save?" Yes (saved), "Exit game?"
  closed with Esc (run `interact_f2`); elder dialogue through to the quest
  panel (run `interact_elder2`).
- **Attacks face the camera** (`face_camera = on` in the ini): on a hunt,
  with a blade and no movement key held, an attack start holds the stick
  forward for 8 vblanks, so the hunter turns to the camera's direction
  before swinging (run `hunt_face`: camera turned ~90°, left click, the
  hunter drew facing away from the camera).
- **Village and hall mouse camera.** Those spots have fixed cameras; the
  hunt camera hook runs there and its yaw changes, but the view ignores
  it, and the D-pad does nothing. What did not work, in order:
  - Hooking 0x08886B2C (fills one camera block): never reached, because
    its caller 0x08812BD0 calls it through `invoke_chained_direct` (a
    direct call into another generated unit skips guest hooks; only
    dispatch calls and same-unit gotos that test `guest_hooked` reach
    them).
  - Writing a turned eye into the active block (`*0x089CBD04`, eye +0x20,
    target +0x30) after 0x08812BD0: the next fill puts it back
    (`PSPRECOMP_WATCH_WRITE` on the eye: our write, then 0x08812D7C's), and
    writing it just before 0x08814E18 (still inside the fill) did not move
    the picture either: the game builds its matrices elsewhere.
  - Turning the GE view matrix: MHFU always sends an identity view and
    bakes the camera into every world matrix.
  - What works: as each **world matrix** arrives at the GE
    (`ge_set_world_adjust`, new in `host/psp/ge_renderer.cpp`), turn it in
    camera space about the hunter: yaw about the world's up axis, then
    tilt about the camera's x axis. The hunter's camera-space place and the
    up axis come from the camera block. Only perspective draws are turned
    (flat HUD draws keep their place). The keys move the hunter relative
    to the turned view (the stick is turned by the same angle). Runs
    `free_cam10`, `free_cam14`, `free_cam18`: the scene swings round the
    hunter, W walks into the new view, mouse left turns left, mouse down
    raises the camera (capped at 1.15 rad above level).
  - **Limits:** the village was built to be seen from its fixed cameras.
    Turned far round, the edge of the sky backdrop (a grey band) and the
    edges of the ground show, and the game still culls with its own view,
    so objects behind its camera can be missing. Draw distance and scale
    do not single out the sky: the terrain uses the same far origin, and
    skipping either big-scale draw left the band (runs `free_cam13` to
    `free_cam17`).
- **Test switches:** `PSPRECOMP_LOOK_FILE` takes "yaw pitch [until [from]]",
  so a hunt camera turn can start after the village walk;
  `PSPRECOMP_MHFU_CAMERA_LOG=1` prints the hunt yaw and the free yaw/pitch.
- **Corrections to older notes:** the 0x08A8C8xx "Hall UI bytes" are a GE
  display list being built, not UI state. `save_hall1` loads in the
  village, so the hall free camera is untested (it runs the same code).

## 2026-12-18: Mouse menus and a Black Desert style camera

The user asked for the mouse on menus, then for the camera to be "just like
BDO" (Black Desert Online: the camera always follows the mouse, actions go
where you look, a key frees the cursor).

- **Point-and-click menus.** The shared menu-click navigator (built for
  Coded Arms: snapshot the frame, find the highlight, step the D-pad until
  it is under the pointer, click = also confirm) now takes the game's
  highlight colour (`host_set_menu_highlight`; Coded Arms keeps its orange).
  MHFU marks the selected item with a green bar: about (20, 135, 65) on the
  START menu and lists, (15, 100, 15) on Yes/No buttons; grass is a yellower
  green with red 64..96, so the test is g >= 85, r < 60, g - r >= 60,
  g - b >= 30. MHFU runs the navigator only with the modern layout and only
  while a menu is up. Checked (run `menu_mouse`): hovering "Quest Info"
  moved the bar there without opening it; clicking "Guild Card" walked the
  bar there and opened its sub-menu. The wheel already moved menu
  selections (the window drops the game's key mapper on menus); right click
  already backed out.
  - Not checked: menus whose cursor is not a green bar (the item box grid
    may use a frame). On a screen with no highlight found, a click is a
    plain confirm.
- **Ctrl frees the pointer** (`cursor = LCtrl`; shared
  `display_window_toggle_pointer`): the mouse lets go in the field, the keys
  keep working, Ctrl again or a left click grabs it back. Not testable in a
  scripted run (test keys count the mouse as grabbed); needs a person.
- **Hunts: smooth tilt.** Mouse up/down no longer steps the game's fixed
  camera heights; the picture is tilted about the hunter at the GE, as in
  the village (world matrices), while the game keeps turning the camera
  (run `hunt_tilt`).
- **Bow and bowgun aim follow the mouse.** With a bow (class 10) or bowgun
  drawn and right click (R) held on a hunt, the game is in its aim mode and
  steers the aim with the stick, so the mouse's motion each vblank becomes
  stick deflection (0.02 rad in one vblank = full stick, times `aim_speed`
  in the ini) and the camera holds; the tilt eases back to level so the
  game's flat crosshair stays over its target. Run `aim_mouse` (light
  bowgun): stick 64,153 for a scripted mouse move left and down, and the aim
  view swung left and down. The bow is untested.
- **Play log:** the camera now prints one `[camera] vblank N: ...` line per
  change (field, hunt, free camera, menu open), so a play log shows which
  camera was in charge. The desktop launcher writes
  `runs/play_last.log` (local).
- **Test switch:** `PSPRECOMP_MHFU_KEY_SCRIPT` takes `vblank:Click@u,v:0` and
  `vblank:Hover@u,v:0` (u, v 0..1 across the picture), through the shared
  `display_window_test_pointer`.

## 2026-12-19: Key layout 3, and the village camera does not turn

- **Layout 3** (the person's request after playing): Q draws or puts away
  the weapon (△ when sheathed, □ when drawn, from the drawn bit at hunter
  +1040; run `key_q`: 0x1000 then 0x8000), E uses the item (□), F stays
  interact, and E, F and Space all advance a dialogue (E joined the shared
  menu keys as ✕). The second attack (○) moved to Mouse4 or C. An older ini
  is kept as `.old` and rewritten. Regressions hunt, aimbow, elderquest and
  Coded Arms pass.
- **The person reported "W goes the old way" in the village** with the free
  camera turned. Not reproduced: runs `walk_turn0` / `walk_turn90` hold W
  through the window's key path and the hunter runs into the turned view.
  Looking for a cause, the village's own view turned out never to turn:
  the drawn heading (voted from the world matrices of unrotated scenery,
  each axis normalised alone because the ground is scaled about 3% unevenly)
  stays at -2.533 rad while the hunter walks, runs sideways or turns (runs
  `hold4_*`, `side_*`). The camera block at `*0x089CBD04` is a follow
  camera that only slides. So the free camera never needs to cancel game
  turns there; a "hold the view" pass was written, tested and taken out.
- **The person's play log then showed it**: the stick was being re-aimed
  for the picture's turn, yet in play the hunter did not follow the mouse.
  Asked to "use the movement from the battles", the village now turns the
  game's own camera with the hunt code (run `vgame90`: turned 90 degrees,
  the follow camera swings behind the hunter and W runs him into the view).
  **Wrong, corrected the same day:** the person found the camera only
  tilted. Runs `vcal_0` (no turn) and `vcal_a` (90 degrees) end on the same
  picture: the village ignores the camera yaw; its fixed angles change as
  the hunter walks, which `vgame90` mistook for the turn. The picture turn
  is the default again (the test switch was later removed).
- **Measured properly, with control runs** (rule from here on: no "it works"
  without a same-script run that has the change off and comes out different):
  - The village view never turns. The dominant GE world rotation is the same
    to three decimals at vblank 3990 and 4490 of a walk (runs `vcamA`,
    `vcamB`), the GE heading vote stayed -2.533, and no camera-shaped
    rotation in RAM changes over a walk (dumps `vwalk`, six of them). The
    pictures differ because the camera slides with the hunter. ("Its fixed
    angles change as the hunter walks", written above, was itself unchecked
    and is wrong.)
  - `*0x089CBD04` is the camera object of the hunt camera hook (object -
    0xB0; its pose matrix at + 0xC40 and + 0xC80). Rotating its eye, or its
    eye and pose matrices, after the update changes nothing drawn (runs
    `vt_m1`, `vt_m2` against `vt_ctl`, identical shots). The village does
    not draw from it.
  - W with the picture turn, by the hunter's world position (`LOG_POS`):
    no turn runs at heading -2.53 (the camera's); turned -1.58 runs at 2.17,
    turned +1.58 at -1.01, each the turn exactly (runs `dir_0`, `dir_p`,
    `dir_n`), and in the turned picture he runs up the path away from the
    camera. Turning while running (`dir_run`, 0.008 rad per vblank), the run
    heading stays within 0.12 rad of the view, which is the lag of the
    30-frame average used to measure it.
  - So the picture turn is right by every measure taken; what the person
    sees in play is still to be pinned down with them.

  - Pitfall met on the way: MHFU draws every other vblank, so a per-vblank
    tally of draws is empty on alternate vblanks; a log that prints on even
    vblanks only can show nothing at all.
- **Play log:** the launcher now sets `PSPRECOMP_MHFU_CONTROLS_LOG=1`, and
  each controls line carries the move keys and the camera turn
  (`keys x,y view turn r`), so the next report shows what the stick did.

## 2026-12-19: The START menu follows the pointer directly

- The person asked for native hover on the main menu instead of the
  navigator's D-pad walk (about a fifth of a second per step).
- RAM dumps while stepping Down (run `menu_ram`): a byte going 0,1,2,3 at
  `0x09A05DFC`, and one at `0x09A052DC`. Writing 1 to each at a chosen
  vblank (a temporary one-byte test write): the first moved the green bar
  and its help text to Combine (run `menu_pokeB`), the second did nothing.
  The byte is `[0x08BF3190] + 0xDE8`.
- Pages (run `menu_page`): the byte counts over both pages, 0..6 on page 1
  and 7..12 on page 2 (Right then Down gave 7, 8; Left kept the line, 1).
  Page 2's seventh line is an empty dash.
- Screens the menu opens (run `menu_sub`, the pouch): `+ 0xDE4` is 1 while
  one is up, 0 on the menu itself and when it is closed.
- Layout on the 1440x816 picture: rows 48 px high from y 192, x 1050..1405;
  page arrows at y 140..185, x 1035..1075 and 1378..1418.
- Shared hook `host_set_menu_pointer`: the game handles the pointer for menus
  it knows (returning buttons to press once), else the navigator walks as
  before. MHFU: hover writes the row; a click writes it and presses ✕; an
  arrow click presses Left/Right. Checked (run `menu_hover2`, key script
  `Hover@u,v` / `Click@u,v`): hover Guild Card, click the right arrow (page
  2, line kept), hover Status, click Reference (it opened).
  - Pitfall: `PSPRECOMP_HOVER_FILE` / `PSPRECOMP_CLICK_FILE` were not taken in
    run `menu_hover1`; the MHFU key script's pointer entries were.
  - **Confirm reads another copy** (the person's play: a click opened the
    row selected before). `+ 0x2C8` mirrors the row on the menu itself
    (every dump: menu_ram 0..3, menu_page 0,7,8,1; screens the menu opens
    reuse it). Both are written now; run `menu_click3`: hover Guild Card,
    click Combine, Combine opens.
  - Not checked: the START menu on a hunt (same menu block assumed), and
    other window shapes than the 16:9 picture.

## 2026-12-19: Living World, milestone 01 (regions and travel from camp)

The owner's brief ("MHFU PC: Living World Mod") starts with regions: one map's
scenery, several regions with their own state, travel between them from camp,
the quest clock running on. Built as `mods/living_world/mhfu_world.cpp`, called from the
adapter's `on_vblank`, off unless `PSPRECOMP_MHFU_LIVING_WORLD=1`. The model is
the owner's Three Banners one: the region the hunter is in runs in the game
itself; the others are records the module keeps and writes back on arrival.

- **What a region holds:** its large monsters as individuals (id, kind, HP,
  max HP, area, position, alive), small monsters slain there (from the quest
  tally at 0x09A0619C), the areas visited, visits. A large monster is any
  monster-list entry not of a small kind with HP >= 100 at first sight (the
  training Giadrome has 240, under the first guess of 300: run lw3).
- **Travel:** the live monster object of each bound individual gets the
  destination's individual of the same kind (HP int16 +0x2E4, area byte
  +0x29A, position +0x40). A region that never had that kind gets a new
  individual at full HP at the quest's own spawn point for the kind. The
  hunter goes to the camp start through the adapter's teleport (all three
  position copies). The quest timer is not touched, so it runs on.
- **Refused trips:** the current region, away from camp (98/107), and while a
  game menu or dialogue is up (run lw3: the instructor's opening dialogue was
  still up when the scripted T came, and nothing opened).
- **The game takes the written HP:** MONSTER_HP writes to the same field kill
  on the first hit (2026-12-10, gend4). The world module reads the live HP
  every vblank, so whatever the game does to it afterwards is what the region
  keeps.

Measured (Giadrome training quest, save_trained, walk to the village gate
only, so the hunter stays in camp):
- lw6: North to South to North to South, with South's Giadrome set to 150
  between trips. North's came back at 240, South's at 150; the hunter was put
  back at (15000, 1198, 15000) each time.
- lw6ctl (control: same script, no travel keys): the HP set to 150 stays 150
  and the hunter stays where he walked (14703, 1136, 15815). So the swaps and
  the move in lw6 are the module's, not the game's.
- lw7: ten trips through all four regions; South, East and West set to 150,
  120, 90. The second lap found 240/150/120/90 again, one individual per
  region (#1..#4, never a #5). North's Giadrome had roamed from area 97 to 96
  while North was current, and that is what North kept. Quest clock 50:00 to
  49:18 across the run, with no jumps.

Wrong turns:
- `vcs::mod_input_capture(true)` (the Lua console's capture) also stops the
  MHFU key mapper, so the key states the travel menu reads froze while the
  menu was open (lw4: the menu opened and never took Enter). The menu now asks
  `modern_controls_capture_keys`, which keeps the mapper reading keys but
  sends the game no buttons and a centred stick.
- The first arrival point was taken on the first camp frame, while the quest
  was still loading: the hunter was teleported off the map (lw5). It is now
  taken after 5 s of the field running in camp with no menu up.
- Test screenshots (`PSPRECOMP_SHOT_*`) save the game's frame before the mod
  HUD is drawn, so they never show the banner or menus. The evidence for those
  is window captures (PrintWindow) taken at the same vblanks.

Limits, for the next milestones:
- A region whose large monster died would get a new one on the next trip
  (the game object can be overwritten but not removed). In the training quest
  the Giadrome is the target, so killing it ends the quest; untested.
- Small monsters respawn as the game does; only the slain counts are kept.
- Only the Snowy Mountains map; regions are a table in `reset()`.

### The world save (same night)

(Since 2026-12-26 this text is a part of the character's own world and is written only when the game saves: "One world per save slot".)

- `SAVEDATA/LivingWorld/world.txt` (or under `PSPRECOMP_SAVEDATA_DIR`):
  text, first line `mhfu-living-world 1`, then `next_id`, and per region its
  visits, monsters (id kind hp max area x y z alive), slain counts and areas,
  then the journal. Written to `world.txt.tmp` and renamed over the old file;
  on each trip, a kill, the end of the expedition and once a minute.
- At a quest's start, a large monster of a kind the region already has alive
  is that individual: its HP is written into the game's monster (scaled to
  this quest's HP if the quest's monster is stronger or weaker), and its last
  area and position too if they are on this map (day 92..100 and night
  101..109 use different numbers).
- A monster that leaves the game's list with HP left (the quest ending) stays
  alive in the record. A kill is seen first, as HP 0; a capture by its count
  (2026-12-23, "How a capture works").
- Runs: lwsA (fresh, left South 150 and East 200; the menu offers the next
  region, so the trips went North, South, East, West) wrote the save. lwsB
  (a new quest from lwsA's save folder) found #2 at 150 and #3 at 200, no new
  individuals. lwsC (control: the same, with `PSPRECOMP_MHFU_WORLD_FRESH=1`)
  made new ones at 240. lwD (the save edited to North 100/240): the game's
  Giadrome held 100 from the quest's first frame (WORLD_LOG); lwE (the save's
  version edited to 9) set it aside as `world.txt.v9.bak` and started fresh.
  The character save in lwsA's folder is byte-identical to save_trained's.
- Regression `livingworld_save` starts from `runs/save_lwpersist` (local,
  like every save under runs): save_trained plus lwsA's world save.

## 2026-12-19: Pokke Village from RAM (groundwork for a livelier village)

Read from village RAM dumps already on disk (runs/farmdump vblanks 4300 and
9000, runs/grandump 10400), no new runs. Drawn by `tools/pokke_map.js` (the
picture is local only). Checked by the map script unless marked "(reported)",
which is a research pass's reading not yet re-checked.

- **Villagers are a list:** u32 pointers at 0x09B23B3C (lobby_task's BSS), 15
  in use then empty slots; the word at 0x09B23B8C is 15. All 15 objects share
  the method table 0x089BB154. Position x, y, z at +0x40; the villager's
  number is the byte at +0x480 (0..13, 29, 31; Pokee reads its talk type from
  the same offset). The list likely holds 20 (5 empty slots follow; reported,
  an inference).
- **Two already walk:** across the three dumps number 12 moves between three
  points ((10714, 10046), (10149, 9220), (9319, 9884)) and 29 wanders near the
  peddler (9550, 8900). The rest stand still.
- **Stage spots** start at 0x09D63518 (24-byte records, u16 type at +2, then
  x, y, z, radius); the older note's 0x09D6351C reads 4 bytes in. Types: 2
  gate (9562, 8376) and the door at (10840, 12340); 3 school sign; 1 house
  door, (9126, 9130), farm bridge. Four talk points (32-byte records, x at
  +16) at the Elder, (9640, 10440), (8800, 10170), (12280, 11450).
- **Collision covers the village:** floor HITS 558 triangles at 0x09750C34
  (124 of them a skirt out to the 20040 box), walls 146 triangles at
  0x09746C5C over x 1600..12803, z 395..12671 (the west part is the house and
  hall scenes). The walls, not the floor, outline where one can walk. So the
  "second array 0x09750C34, 558" seen in Snowy area 1 earlier is likely the
  village mesh left in RAM (reported).
- **Placement table (reported):** 147 records (x, y, z, id 0x66..0xAC) in
  lobby_task.ovl's data at 0x09B092F8, covering the village, house and hall;
  145 fall in the map's box. What picks the subset that appears (story, time)
  is unknown.
- Next for a livelier village: NPC paths over time (dumps every 150 vblanks
  standing still), which records appear per story save, then a spawn test (a
  16th list entry, against a control run). A physically bigger village needs
  new collision, drawn geometry and camera views: weeks, so walkers first.

## 2026-12-19: Living World, milestone 02 (dead stays dead, small-monster populations)

- **Out of the field:** writing 255 to a monster's area byte (+0x29A) every
  vblank takes it out of the hunter's field. hide2A (the hunt autopilot
  fighting the summoned Giadrome, hidden from 14000) against hide2C (the same
  without the write): the control's Giadrome went 240 to 40 under attack and
  stayed on camera; the hidden one froze at 155 from the moment of the write,
  was in no later shot, and the autopilot stopped finding it and roamed on.
  hide3A against hideC: area 99's Popos gone from the picture. The game ran
  on for 6000 vblanks without errors. Its AI still moves it (the position
  changes), harmlessly. Writing a real area back puts it in again (travel).
  The runs are deterministic: the two runs' shots are byte-identical before
  the write.
- **A dead region stays empty:** at a quest's start, or on arrival, a region
  whose individual of that kind is dead and that has no live one keeps the
  game's monster of that kind out of the field (`kept_out`). deadA (save
  with North's Giadrome dead): area 255 from the first frame; the trip to
  South wrote South's #2 back in (HP 150, area 97), then East's and West's.
  Regression `livingworld_dead` goes back to North at the end. Note: a quest
  whose target is kept out cannot be finished in that region; the hunter has
  to travel to one where it lives (renewal is milestone 03).
- **Small-monster populations:** per region, per (area, kind). On a region's
  first visit to an area the module counts the game's animals for 150 vblanks
  (the most seen, less kills meanwhile); kills (the quest tally at
  0x09A0619C, credited to the hunter's area) lower it. After that, the game's
  live animals beyond the count are kept out of the field, and ones the module
  kept out come back if a region's count is larger. Ice blocks (kind 29) are
  not animals. Kept in the world save as `pop area kind count`.
- popA2 against popC2 (`PSPRECOMP_MHFU_WORLD_POPULATIONS=0`, otherwise the
  same): area 99 counted 5 Popos; two killed by a test write (HP 0; the game
  counted both in its tally, so population 3); the hunter walked to camp and
  back. The game spawned 5 again in both; with populations on, 3 in the field
  and 2 out at every log tick (journal: "Popo in area 99 of Snowy Mountains
  North: 3 live here, 2 kept out of the field"), the control 5 in the field.
  The shots agree (a herd in the control's, one Popo in view in the other).
  The game did not respawn Popos in place within 9000 vblanks (popA/popC).
- **Not found yet:** part breaks. The brief lists them with injuries; finding
  them needs a fight that breaks a part, with RAM dumps around it and a
  control fight that does not.

## 2026-12-19: Lively Pokke (walking villagers, hunters in and out)

`mods/living_world/mhfu_village.cpp`, on with `PSPRECOMP_MHFU_VILLAGE=1`. Every finding
below was checked by a run against a control that differs only by the
switch under test (run names in brackets, local).

- **Who spawns comes from lobby_task's own tables.** The spawn function at
  0x09ADBC50 reads a per-scene count (u8 at 0x09B0AE80[scene]) and record
  array (u32 at 0x09B0AE68[scene]). Scenes: 0 house (2), 1 village (16),
  2 Felyne Kitchen (22), 3 farm Felynes (10), 4 Guild Hall (8), 5 unknown
  (2). The Guild Hall is a stage (stage085) of the same lobby_task, so its
  tables stay loaded (hall run with the plan matches the control).
- **A record is 24 bytes:** +0 type (talk identity and name; lands at object
  +0x480), +1 body kind (0 Elder type, 1/2 people, 3 armoured hunter, 5
  Felyne, 6 Poogie, 7 barrel, 8 kitchen pot/Felyne), +2 variant, +3 flags
  (0x04 stays put: vwalkD), +4 u16 facing, +8 f32 scale, +16 look data,
  +20 script. Types 0x1C and 0x20 never spawn; type 7 depends on the area.
- **Scripts are 20-byte steps** {x, y, z, action, arg} ending in action
  0xFFFFFFFF; the first step decides where it spawns (vwalkA against vwalkC).
  Felynes walk with action 0x76 (go) and 0x7A/0x7B (pause): a route of our
  own in free memory works (vrouteA). People's actions (0x66..0x71) are poses
  only; their script never advances.
- **Records can be appended.** Copied to free memory (0x09B48000) with the
  scene's pointer and count changed, the village took 20 records and drew
  them all (vaddA, vaddB, vrec7: a copy of record 8 is a second armoured
  hunter). The live list at 0x09B23B3C (count 0x09B23B8C) holds them.
- **People walk when the host moves them.** Motion 2 (channel 1: 102), set
  through 0x09ABD1A0, is a natural walk with root motion of about 1.5 a
  vblank (vmc2 against vmc620/vmc621); the host only steers (+0x1F4 facing,
  +0x4D2 the facing it returns to). The game snaps a villager back home when
  the hunter comes near unless the position copies at +0x200, +0x210, +0x260
  and +0x490 move with +0x40 (vpeopleA against vpeopleB, found by dump
  diff). Behaviour class (+0x1E8) 1 people use their own motion bank and
  are left alone.
- **Far from the hunter the game stops animating** (about 1800 on), so root
  motion stops too; the host moves a walker 1.5 a vblank itself when it did
  not move since the last vblank (vhunt8g stuck at (10178, 8818), vplanD
  through to the gate).
- **The departure zone ends at a wall** past the Elder: a villager put at
  (9400, 8100) never got in (vplanA). Hunters come in and go out at
  (9640, 8300); while away they wait at (0, -6000, 0), off the map.
- **Talking:** lobby_task's word 0x09B100C8 is 1 while a conversation is
  open and 0 otherwise (two talks against three quiet dumps, vtalkE);
  0x09D16868 points at the villager talked to (it keeps the last one). A
  walker held while both say it is the one stands for the whole talk
  (vtalkF, still from 10000 to 11000) where it walked off mid-talk without
  the hold (vtalkE, gone by 10250).
- **The plan:** the two chatting women walk the plaza with stops; two copies
  of the hunter (record 8) come in from the gate, stand at the store or the
  plaza, walk back and are away 2400 or 1800 vblanks; a man (copy of record 3)
  and a Felyne (copy of record 12, game-driven route) are added. Regression
  `village`.
- Not done: recoloured outfits (look data +16 holds material/colour pairs),
  the house or hall, day and night.

## 2026-12-19: The Guild Hall gets hunters

Same switch (`PSPRECOMP_MHFU_VILLAGE=1`); the hall is scene 4 of lobby_task
(stage085), so its record table can grow the same way. Runs from
save_cleared1 by the house door's Select Destination; the first visit's
welcome is pressed through with `6000|0x08A8C8E4.8=1~40:0x4000`.

- **Type decides spawning per area.** 0x09ADC578 lets type 8 (the village
  "Hunter") spawn in area 0x8B only, or in 0x42 under a further check (likely
  the online hall): twelve type-8 copies added to the hall never appeared
  (vhallS), while copies with hall types did (vhallU).
- **Type also decides the talk.** In the hall 0x12 opens the Hunter's Shoppe,
  0x0E the Guild Manager's welcome, 0x11 Treshi's treasure talk, and type 8
  (set on the object at +0x480 after spawning) a box with "?" (vhallN,
  vhallT0E, vhallT11, vhallR). 0x13 is the rival hunter's talk ("Hmph! You,
  huh?"), the one that fits a hunter (vhallT13); the hall's kind-4 villager is
  the rival himself. The name tag reads "Hunter" in every case: it follows
  the body. Record flag bit 0x01 does not turn talk off (vhallF00, vhallF04).
- **The table's benches are seats:** x 4800 (west side, facing +x) and 5025
  (east, facing -x) at z 5260 and 5460 (the stage's type-8 spots). Group-6
  pose 609 sits there eating; 604 drifts by itself (root motion, about 0.5 a
  vblank west: vhallSeat2).
- **Class-1 villagers cannot go to the hall:** a copy of village record 5
  (kind 3 variant 1, class 1, its own motion bank) crashed the game in its
  motion player at the hall's load (vhallPlan first run, guest_pc
  0x088637C4). Hall hunters are copies of record 8 only.
- **The hall camera looks -z** (north) from wherever the hunter stands.
- **The plan:** three hunters at the table; one comes in by the door, stands
  at the quest board (4650, 4720) and the counter (4250, 5250), goes out and
  is away 1500 vblanks; one wanders between the board and Treshi's corner.
  The table is empty without the switch (vhallPlanC). Regression
  `hall_lively`.
- Not done: other looks for hall hunters (the look data, or bodies whose
  motions the hall has), talk lines of their own.

## 2026-12-19: Villagers are random, not the same every visit

The fixed routes above became random walks on two place graphs (village and
hall: nodes joined by straight walks already seen to work; a villager
blocked on a link counts as there after 90 vblanks). Each villager goes to
a random spot by the graph's route and stands a random time there. Gate and
hall hunters visit one to three random spots per trip and are away a random
time. How many gate hunters (1-3), extra people (1-2, copies of the man or
the women), which hall seats are taken (1-3 of 4), hall visitors (1-2) and
wanderers (0-1), and the extra Felyne's three spots are drawn when
lobby_task loads.

- The generator is seeded from the clock each load, or from
  `PSPRECOMP_MHFU_VILLAGE_SEED` for tests; `[village] seed N` is logged, so
  a visit can be replayed.
- Checked: seeds 1 and 2 give different villages (1 against 2 gate hunters,
  2 against 1 extra people, different positions at every log), and seed 1
  twice gives the same log line for line (vrnd1, vrnd2, vrnd1b). Hall seeds 1
  and 3 take different seats (vhallS1, vhallS3).
- With seed 1, the talk at 9800 in the `village` regression lands on gate
  hunter record 16, which stands for the talk (vtalkS1); seeds 2 and 3 meet
  no one or another walker there. The regressions pin seed 1.

## 2026-12-19: A scene director (cinematic villagers)

Same switch. Walkers became actors with task queues (walk, stand, talk,
wait for the group, leave, come in), and a director per scene stages group
scenes (mods/living_world/mhfu_village.cpp, "The director").

- **Gestures.** Lobby motion pack groups 0, 2, 4, 6 and 8 swept on a pinned
  hunter and a woman (vgest, vgestW; the sweep now holds the villager in
  place, since walks and runs carry it away). Used: 651-658 talking with an
  arm out, 659-661 arms folded, 640 hand to the face, 622 and 630 arms
  flung or a shrug, 620 a raised fist, 625 a stomp, 623 pointing, 859 a
  wave; sitting: 609 eating, 613, 615 an arm raised, 618. 207/617 lie down,
  624 a deep bow, 2 walk, 3 run. A gesture holds its last frame, so the
  director changes it every 50-320 vblanks.
- **Bodies.** Record +1/+2 (kind, variant) pick the body: kind 3.0 and 4.0
  are the same armoured hunter, 4.1 and a copy of record 5 (3.1) the
  trader with his pack, 3.2 a barrel; 3.x and 4.x past those crash
  (0x088B89B0 on a null pack, vlook3, vlook4). Behaviour class (+0x1E8)
  picks the motion bank slot (0x09ADB650: resource 0x10 + class). So the
  lobby has one hunter look; others need armour models loaded. Record +16
  is talk/pose lists, not a look.
- **Scenes checked.** An argument filmed from the side (vargue3: face to
  face, gestures, the stomp, one runs to the gate and is gone, the other
  shrugs) against the same opening as a chat (vchat3: nobody leaves).
  Seed 2 over 16000 vblanks: four arguments, many chats, arrivals and
  departures (vdir2). The hall: parties at the board and counter, hunters
  sit at the table (vdirH1).
- `PSPRECOMP_MHFU_VILLAGE_OPENING="argue@9/4700"` (or chat): the two
  hunters in the plaza start that scene at that node, not before that
  vblank. The `village` regression uses `chat@7/9000` so someone is at the
  store front for its talk.
- Not checked: coming back to the village from the house or a quest (the
  scene is rebuilt; actors that were present hide and come back in by the
  gate), an argument in the hall (at the quest board, out by the door).

## 2026-12-19: NPC hunters in real armour

The user wants low, mid and high rank hunters in the game's armour sets.
What is known so far (runs arm1, prev1, dyeA/dyeC/dyeO, boxeq, armprev):

- **The lobby's villager bodies are DATA.BIN entries 0x150B-0x1517** (a
  pack each: skeleton, one pmo, a TMH, motions). Lobby_task loads
  0x150B-0x150F into the slot table at *(0x09A4F210) (12-byte entries: u16
  state, u16 file id, pointer); body class n uses entry 16 + n. 0x150B holds
  all the people (the one armoured hunter included), the rest are the Elder
  and traders, Felynes and Poogie outfits. No other hunter armour there.
- **Recolouring works but is not wanted** (the user: use the real sets). The
  hunter armour is image 0 of the people TMH; every villager object keeps
  its own GE texture commands (8 words an image from about +0x3800: TPF,
  TBP, TBW, size, CLUT mode, CBP, CBW, CLOAD), so a per-object CBP gives
  per-hunter colours; object +0x70 is not what the draw uses (dyeO = dyeC).
- **Armour files.** file = base[sex][part] + model number, bases u16 at
  0x089B662C: male legs 0x6C7, body 0x7FF, head 0x81F, chest 0x974, arms
  0xACA, waist 0xC1C; female 0x052, 0x18A, 0x1AA, 0x2FE, 0x452, 0x59F; bare
  head = hair 0x959 (male). Model numbers and rarity from the 40-byte armour
  records (male u16 +0, female +2, who +4, rarity +5). A new hunter wears
  legs 0x769, chest 0xA31, arms 0xB83 (model 162/189/185: inner wear).
- **The game block** (*(0x08A62D7C), 0x090B3540 in the village) keeps part
  packs for 4 hunters x 8 slots at +0x80258 + (hunter*8 + slot)*4, slot
  sizes at +0x800A8 + slot*8 + 4 (0x8000, 0x2800, 0x4800, 0x7800, 0x5800 x3,
  0x2000). Slots: 0 legs (main model + skeleton), 1 body, 2 head/hair,
  3 chest, 4 arms, 5 waist, 6 weapon, 7 a texture. Hunters 1-3 (the
  multiplayer reservation) are unused in single player.
- **0x08867F34 (block, object, hunter, slot) builds a part** on a hunter
  object: slot 0 at +0x50 (motion at +0x80), slot n at +0x830 + (n-1)*0x20
  (motion at +0x8D0 + (n-1)*0x140). Copying armour files into hunter 1's
  buffers and calling it put the models on a lobby preview hunter
  (0x089BB0D8, built as 0x09A60E08 does): +0x50 the legs model, +0x70 the
  slot 7 texture (arm1). It was not drawn in the village.
- **Hunter classes** share the core at 0x088CE05C (constructor); 0x088CE298
  copies a hunter record's equipment into the object. Method tables: base
  0x089BAECC, core 0x089BAF48 (built by 0x088DCF3C), lobby player
  0x089BB05C, preview 0x089BB0D8.
- **Calling game code from the host:** call_guest (invoke_isolated_aot) runs
  one compiled body and stops at a call into another unit, silently;
  vcs::call_guest_now runs the dispatcher (call_game in mhfu_village.cpp).
  The mod heap 0x0B000000-0x0BEC0000 (vcs::mod::mod_alloc) is free memory
  for armour files; whether the GE draws from it is not tested.
- **The host can read DATA.BIN** itself (read_data_bin: the table at
  0x0899A138 and the sector-seeded keystream).
- **How the player is drawn** (probe1, probe2: PSPRECOMP_MHFU_PROBE logs
  callers of core functions): the lobby player's own slot 14 (0x09AA94C8)
  calls the shared character step 0x08865934, which calls slot 15 (+0x3C;
  0x088D6488 for hunters). Villagers do not go through 0x08865934. A built
  armour object put in lobby_task's NPC list (20 entries, full with the
  plan) or stepped with 0x08865934 from the vblank was not drawn (armP,
  armS against prev1). The base hunter table 0x089BAECC crashed in its
  set-up (armB). Next: find what the player's draw needs (its slot 15
  0x09AA98D8 path, a draw list or a flag), or use the game's own
  other-hunter path (hunters 1-3: at most 3 armoured hunters at a time).
- **Armoured NPC hunter: drawn and animated (2026-12-19).** Recipe that works
  (runs armC1/armC2, armR, armM1/armM2 against armH2/prev1 controls):
  1. Allocate (block heap 0x08859B44, block + 0x80000), memset, 0x08864544,
     base constructor 0x088CE05C, preview class 0x089BB0D8, its set-up (slot
     4). The core class's own set-up 0x088DCFCC crashes (null + 0x1C).
  2. Armour files into hunter 1's part buffers, then 0x08867F34(block, obj,
     1, part) for parts 0-5.
  3. Link into object group 2 (hunters): head block + 0x80028 + g*4, tail
     + 0x80064 + g*4, next +0x1C4, previous +0x1C8, group +0x1C0, count
     block + 0x800A0. Only grouped objects are updated and drawn. (Group 2
     with the preview class also drew a large green slab and changed the
     player's look; both went away with the core class.)
  4. Switch the method table to the core class 0x089BAF48: its step is the
     shared 0x08865648 with no pad input (the preview class turns on the
     analog stick; it is the smithy turntable).
  5. Motions: hunters share one table (id < 1000: *(0x09A4F204) + 0x40,
     100 per group). Per channel: data = slot 8 0x088D6108(obj, id), then
     0x0886574C(obj, id, data, channel). Channel 0 = legs, 1 = upper body:
     1,101 standing idle; 2,102 walk (moves the root); 0 is empty.
  6. Every frame: 0x088640F8(obj + 0x80, obj + 0x10, f12-f14 = 1.0), as the
     villager update does (0x09ABCAC0). It composes the bone world
     matrices from the object matrix at +0x10 (position row +0x40). Without
     it the motion runs but the body draws in the bind (T) pose.
- **Several armoured hunters (2026-12-19, hun3 vs hunC):** each spawned hunter
  gets its own file buffers; the part builder is pointed at them by swapping
  hunter 1's buffer pointers for the call. The builder copies a slot's
  texture into a fixed VRAM area per hunter and slot (0x08866B8C: VRAM base
  *(block + 0x8023C) + hunter * 0x1A800 + table 0x089A6180[slot]) when the
  byte flag at block + 0x800A8 + (hunter * 8 + slot) * 8 is 1. Two different
  sets built as hunter 1 then share one area and the GE hangs (hun27b,
  hunFar); the same set twice works. With the flag cleared for the build the
  texture stays in our buffer and any number of sets can coexist. The GE
  draws models and textures from the mod heap (0x0B000000) fine (hunM1).
  The game heap (block + 0x80000) holds only about one hunter's files: use
  the mod heap. (A first count of "full sets" here assumed the five parts of
  a set share one model number; they do not, see the sets below.)
- **No cap (hun8):** eight armoured hunters in eight sets, no crash. The part
  builder's own allocations (model instances, bone nodes; about 0x8000 per
  hunter) also come from the game heap, which ran out at the sixth hunter
  (null + 0x250). A hook on the game heap allocator 0x08859B44 hands those
  to the mod heap while one of our hunters is built. About 0x28000 bytes of
  mod heap per hunter (object 0x6000, files, instances): the 15 MB mod heap
  holds dozens; hunters in the same set could share their files.
- **Armour sets (sets3.js over a village dump):** the pieces of one set do
  not share model numbers (Leather: head 15, chest/arms/waist/legs 6), and
  the record index differs per table. They do share the record bytes +5
  (rarity) and +8..+0x11 (price, defence, resistances); blademaster and
  gunner versions differ there. Grouping by those gives 358 complete sets
  for each sex (head, chest, arms, waist, legs, the sex's bit in +4): 67 of
  rarity 0-3 (low rank: Leather, Chain, Hunter's, Bone, Rathalos...), 140 of
  4-6 (high rank: S, U, Soul), 151 of 7+ (G rank: X, Z, Kirin S...). Names:
  text tables 7, 9, 11, 13, 15 (head, chest, arms, waist, legs) at
  0x089CC560. A head record with model 0 (Kirin Piercing) is bare: the hair
  file from 0x089B6644 (male 0x959, female 0x2E3).
- **Files by sex:** bases u16 at 0x089B662C, male then female (legs, body,
  head, chest, arms, waist): 0x6C7, 0x7FF, 0x81F, 0x974, 0xACA, 0xC1C and
  0x052, 0x18A, 0x1AA, 0x2FE, 0x452, 0x59F (0x08866E10 adds the model from
  0x088D6388). Slot 7, the skin texture, is file *(0x089B665C + sex * 2)
  (0x08866FB0): the player's buffer held 0xF7D, the male one; female 0xF79.
  The weapon (slot 6) is file 0xD50 + model (0x08866F6C), the model from the
  blade records (0x0895A0EC, 24 bytes) or gun records (0x08960CBC, 28 bytes).
  Built on a body (vArm1) the weapon lay flat at its feet; in the village
  the player's own weapon slot (+0x8D0) is empty (vArmD dump): hunters in
  town carry no weapon, so the NPC hunters carry none either. (Wrong: see
  2026-12-23, "Weapons, hair and helmets in town".)
- **In the director (vArm1 against vArm0, hArm1 against hArm0):** each NPC
  hunter stays a villager (the director's steering, the talk, the game's
  walk and gesture motions) and wears a body of our own: the villager's
  model count (u16 +0x1A0) at 0 was taken to hide its model (it does not,
  and the body does not face by the matrix: see "Looking at the hunters",
  2026-12-20), and each vblank the body
  copies the villager's matrix (+0x10..+0x4F: position, facing and size),
  its position copies, and its two motion ids (+0x324, +0x326) when they
  change; the hunter pack has the villagers' gestures, the hall's seated
  pose and eating. Same scenes as the control (the looks use their own
  random stream, so a seed's scenes do not move), the hunters' talk works,
  house to village and village to hall fine (the hall back to the
  village not run). A hunter gets a random set of
  its rank (35 % low, 40 % high, 25 % G) and sex (35 % female) when it first
  appears. About 190 KB of mod memory a body.
- **Leaving the lobby frees every grouped object (abArm1 crash):**
  0x088665A8(block) calls each grouped object's +0x8 method (a1 = 1) and
  frees it into the block heap (0x08859C40), then resets the heap; a body
  freed there crashed in the heap code (guest_pc 0x08859C40). Lobby-internal
  stage changes (village, house, hall) do not call it (block lists are
  simply re-initialised by 0x088662B8). A hook takes the bodies out of the
  groups first and keeps them out until a scene is built again; a hook on
  the free ignores mod memory addresses; lobby_task's next load frees the
  bodies' mod memory and the next visit builds new ones (abArm2 against
  abArm0: same stages, 821 KB again). Regression `village_return`.

## 2026-12-19: A bigger Pokke (research, first proof)

Goal (owner): make Pokke Village bigger now that it runs on a PC: more
ground, more buildings. "Find our own way", in the spirit of the Coded
Arms x Dragon Age level. This entry maps what the village is made of, how
the game draws and collides with it, and proves the first step: copies of
the village's own buildings, placed anywhere, drawn by the game and solid.
`host/mhfu_stage_edit.cpp`, off unless `PSPRECOMP_MHFU_VILLAGE_BUILD` is set.

**What the village is (found by matching DATA.BIN entries against a
village RAM dump, scratch `resident.js`).** The stage pack is DATA.BIN
0x16F2, six parts: 0 the scenery PMO (22 meshes, 79 groups, 46 materials,
about 11 250 triangles), 1 its TMH textures (42), 2 a second, smaller PMO
(20 meshes, not identified yet), 3 and 4 small tables, 5 a pair of "HITS"
collision blocks (walls, then floor). The pack sits in the game heap
(0x096B26B0 in that dump, not a fixed address). Meshes 0, 8 and 15-17 are
the far backdrop (mountains, sky band; tens of thousands of units across),
mesh 7 is the hunter's house, 18-21 lie near the origin (x 1264-2744),
apart from the village.

**PMO 1.0 as the game reads it.** Header: +8 file size, +0xC clip
distance, +0x10 scale (3 floats), +0x1C mesh count, +0x1E material count,
+0x20 mesh headers (0x18 bytes each), +0x24 group records (16 bytes),
+0x28 material remap, +0x30 materials, +0x34 mesh data. Mesh header: two
UV scale floats, two GE state words (+8, copied into a per-mesh table at
load), u16 material count, first material, group count, first group.
Group record: material offset, bone count, then the stream, vertex and
index offsets (relative to the mesh data). Each group's GE stream starts
with ORIGIN, so its VADDR/IADDR are relative to the stream: the bytes can
be copied anywhere. Positions are s16 times the header scale / 32768
(vertex type 0x91A or 0x111A: u16 UV, RGBA4444 colour, s16 position, u8
or u16 indexes). The format notes of the Monster Hunter modding community
(svanheulen's mhff and AsteriskAmpersand's PMO-Importer, both GPL-3) were
read as documentation only; no code was taken. Our reader is our own and
checked against the game (header offsets per PMO-Importer: +8 is the file
size, 0x45BE0 for the village, which settles it against mhff's layout).

**How the game draws it.** The stage overlay keeps a model record at
0x09D639E0 (overlay + 0x8E0), after a 4x4 world matrix at 0x09D639A0:
- +0 the PMO;
- +4 **where the mesh data really is: VRAM (0x0414E000)**. The game copies
  the PMO's mesh data to VRAM at load, and the draw calls it there;
- +8 a material table (16 bytes each: colour, shadow colour, texture);
- +0xC a per-mesh table of GE state (8 bytes each, sized to the mesh count
  at load);
- +0x10 the scale, +0x20 the TMH, +0x24 texture GE lists, +0x28 their count.

0x08861694 loops over the mesh count read from the PMO header every frame
and calls 0x0886171C per mesh. That reads groups through the header
(0x0886272C mesh header, 0x088627B4 group, 0x08862768 remap, 0x08862E54
the per-mesh table) and emits BASE + CALL to *(+4) plus the group's stream
offset. The file is read live, never compiled into something else.

**How to add scenery (done).** Build a bigger PMO in mod memory:
- the original bytes;
- then the copied streams with their positions moved and turned about the
  mesh's centre;
- then a new group table, in which the copied mesh owns the extra groups;
- then a new mesh header table.

Point +0 at it and +4 at its mesh data in RAM; the GE reads lists from RAM
just as well. Meshes are never added, because the per-mesh table at +0xC
has no room. Groups and materials are read from the file only, so extra
groups are free. Copies reuse the original's materials and textures.

**Mistake, caught by the control run (sb1 vs sb0):** with +4 left at VRAM,
the new streams were CALLed from VRAM past the uploaded block. The house
copy drew, but the ground, trees and characters vanished: the GE list ran
into garbage. Lesson: when a renderer takes a pointer, check whether it is
the file or a copy made at load.

**Collision (HITS), corrected.** A block is:
- +0 "HITS", +4 size;
- +8/+0xC the cell size (501), +0x10/+0x14 the cells across (**40 x 40**,
  not 501 x 501 of 40 as written earlier), +0x18/+0x1C the origin (0, 0);
- +0x20 the cell table, indexed cx * 40 + cz with cx = x / 501. Each cell
  is a list of triangle pointers ending in 0xFFFFFFFF;
- +0x24 the triangles (56 bytes each);
- in the order header, table, lists, triangles.

So a block covers 0..20040 on both axes, and the village uses about
5700..14000: there is room inside the grid on every side. Only
*(0x09D19A90) (walls + 8) and *(0x09D19A94) (floor + 8) point at the
blocks, so a rebuilt block in mod memory is swapped in the same way.

The village's walls are **one-sided and partial**: the house has ten wall
triangles, all on its east face, facing the walkable side, because its
back is the village edge. Copied walls left the copy open from behind
(sc1: the hunter walked through). So each copy now also gets a closed box
of walls round its footprint, facing out and in. The footprint is the x/z
box of the mesh's lowest 250 units, so roof overhangs are left out.

**Ground.** A copy keeps its height above the floor: the floor height
under its footprint (centre and four inset corners, the highest floor
triangle with n.y >= 0.35) is measured at the old spot and the new one,
and the copy moves by the difference (`[stage] copy of mesh 7: ground -200
-> -616, dy -416`). The copy waits until the village's own floor block is
current.

**Proof runs (same script, control first):**
- sb0/sb1: the house copied 1400 east. The copy draws, and the rest of the
  frame matches the control.
- se1/se2: a copy on the village route. The walk is stuck at z 10528
  against its wall, where the control walks on; se2 stands on the ground.
- sf1: turned 90 degrees.
- rt1 (village_return's script with a copy): the copy is freed when the
  quest stage loads and rebuilt when the village comes back, with the
  armoured hunters in mod memory too.
- Regression `village` passes.

**The plan for a bigger Pokke (our own way):**
1. **Kitbash from the game's own pieces** (this entry). A layout is mesh
   indexes, moves and turns, never game data, so it can be published.
   Still to do: hiding an original (a group count of 0 in the rebuilt
   PMO), so pieces can be moved, not only copied. Also the door and talk
   zones (the stage overlay's zone table, 0x09D6351C), so a copied house
   can be used.
2. **More ground.** The floor block already reaches the grid's edges with
   large shell triangles. The edge of the village is its one-sided walls
   and the backdrop meshes. Growing it means:
   - floor triangles added to the floor block (the same rebuild);
   - the edge walls moved out, and the backdrop meshes moved out (move =
     copy + hide);
   - ground drawn: tiled copies of the game's ground meshes, or a host
     terrain as in the Coded Arms x Dragon Age level.
   Past 20040, the grid's cell size or count must change; whether the
   game's query code takes other counts is not checked yet.
3. **Pieces from other stages.** Another stage's pack can be loaded from
   DATA.BIN at runtime, but its textures need the game's model set-up (the
   TMH upload and the texture GE lists at record +0x24). Find the loader
   that fills the record.
4. **New buildings of our own (mods).** Draw a glTF/OBJ model through the
   framework's mod renderer, and give its triangles to the same HITS
   rebuild for collision.
5. **To check before the ground grows:** the camera's clip distance (PMO
   header +0xC, 77450), fog, the village map screen, the villagers' routes
   (Lively Pokke's nodes), the gate and exit zones.

## 2026-12-19: New ground round Pokke, its camera, and layout files

The second step of "A bigger Pokke": ground all round the village that the
game draws, the hunter walks on and the camera follows, and a layout file
read again while the game runs (the start of a map editor). Copies land on
the new ground's height where they stand on it (run ex3: a house at
14346, 13329 on the grass).
`host/mhfu_ground.cpp`, `host/mhfu_stage_edit.cpp`, `layouts/`.

**The floor block's "skirt".** 134 of the village floor's 558 triangles are
long, nearly flat fans from the village's walkable edge out to the grid's
border (a corner at x or z 4 or 20040). They make an invisible floor round
the whole island; the edge walls are what stop the hunter. Part of the
real floor is skirt too (the plaza east of x 10800, the low ground at y
-700 west and east). So "is there floor here" says nothing about where the
village ends. The new ground leaves the skirt out of the floor block and
re-lays the island's own skirt-floor quads (623 quads of 125) at the
skirt's height, so nothing that could be walked before is lost.

**Where the village ends.** A grid of 125-unit quads over the area. Per
quad: is there floor (5 samples), is it firm (not skirt), and the highest
point the village draws over it (all triangles, and flat ones only; the
backdrop meshes 0, 8, 15, 16, 17 and the trees, 3, do not count). The
village's walls do not make a closed ring (short pieces with gaps), so a
flood from the firm floor that stops at walls leaked everywhere (run gd2).
What works: a floor quad is inside when the straight line to its nearest
firm quad crosses none of the village's walls (gd3). Outside quads are new
ground unless something of the village stands up through it (more than 150
over the new ground: a rock, a building) or its flat ground lies just
below the new ground (within 300: the river bed, which would vanish).

**Heights.** Each new quad starts at the height of the nearest inside
floor, 25 lower (where the village is drawn it stays on top), with rolling
noise growing from 400 to 4000 units out, hills rising at the east, west
and south edges and a drop at the north edge (the mountain view stays open).
Six box-blur passes over every corner not on an inside quad remove the
steps where two sources meet (gl1 had white stair-steps at the island's
edge; gl2 is smooth).

**Drawing.** The new ground is extra groups on village mesh 9 (a ground
mesh), using its own materials: grass (material offset 7, texture 18) and
snow (offset 2, texture 28); the textures are checked at load. Each group is
one block: a GE stream (ORIGIN, BASE 0, IADDR, VADDR, VTYPE 0x111A, PRIMs of
independent triangles, OFFSET 0, RET), then u16 UV / RGBA4444 / s16
position vertices, then u16 indexes, at most 16000 quads a group. The UVs
repeat every 500 units (a whole number of quads; 450 gave seams), and the
colour is baked from the slope like the game's own. Square dirt patches
were dropped: a quad takes one texture and there is no blending yet. Snow
is above a ragged line about 700 over the village, or on steep slopes far
out.

**Collision.** Two floor triangles per walkable quad (flags 0x10300, wound
so cross(v1 - v0, v2 - v0) points up, as the game's own), two-sided walls
along the area's outer edge, and the village's walls with new walkable
ground within 400 behind or in front of them left out (27 of 146). The
rebuild now takes added triangles and a filter for originals in general
(`HitsEdit`).

**The camera.** Past about x 14000 the view snapped to a fixed shot of the
plaza (eye 11088, 138, 12611) and stayed there (runs ge2, ge4: the eye is
the hunter plus about (266, 195, 378) until then). The village's camera
zones are in pack part 4 (the pack begins 0x40 before the PMO: a u32 count,
then offset and size pairs). A zone record has 0.7f at +0x10 and at +0x14 a
pointer to its area, four corners: their x values, then their z values. The
main zone is x 4820..13796, z 5568..14310; the camera follows the hunter
only inside a zone. Patching its south-east corner's x (pk2) kept the camera
following past 14000; patching that corner's z instead (pk1) did not, which
also showed the corner order (SW, NE, NW, SE). The zone round the plaza is
now grown to the new ground's area (and put back when the layout changes),
and the camera follows the hunter out to x 16500, z 16000 and back (gl1).

**Layout files.** `PSPRECOMP_MHFU_VILLAGE_LAYOUT=<file>`: lines `ground
[x0 z0 x1 z1 [step]]` and `copy MESH DX DZ [DY|g [TURN]]`
(`layouts/README.md`). The file's time is checked twice a second. A changed
layout is applied over the game's own model and blocks (they stay in
memory, untouched). The game is pointed at the new ones, and ours from
before are freed 8 vblanks later, because the frame being drawn may still
CALL into them. Run lv1: a house copy, then while playing ground and a
turned copy were added (rebuilt in place, picture changed). lv2: a bad line
was refused with its line number and the layout in use kept, then an empty
file gave the village back as the game has it (pictures before and after).

**Runs and checks.** Control: walking east from the plaza without the
ground is stuck at 12089, 11795 (ea0, gr2). With it: 16500, 12500, then
16500, 16000 (gl1, gl2). Leaving the village and coming back (rtg1) freed
and rebuilt everything at the same addresses. The model grows to 1.19 MB,
the floor block to about 1.7 MB (29660 triangles added), all in mod memory.
Regression `village` passes; `village_ground` is new.

**Still to do:**
- An in-game edit mode on the layout file: point at a piece, move or turn
  it with the mouse, save.
- Move originals (hiding them is done: `hide MESH`, next section), and the
  door and talk zones for copied houses.
- Joins: a few square edges show where the new ground meets the island's
  cliff faces, and a quad's single texture gives hard grass/snow edges.
- Villagers (Lively Pokke) do not use the new ground yet; their route
  graph is fixed nodes.
- **Fixed (next section): the hunter vanishes for a while after stopping far south.**
  Stopping on the new ground past z about 14300 (the old camera zone's
  south edge, 14310) hides the hunter (the name still shows) and hazes the
  frame for 100 to 260 vblanks, then all is normal again for as long as one
  stands there. Runs ex5, ex6 (stop at 15600, 14300: hidden 7480..7560),
  st2 (14200, 14800: hidden 7240..7480); st1 (15600, 13600) never; the
  plaza with and without the ground (pz1, pz0) is the same picture. Not a
  door or talk zone (all r300 circles in the village), not periodic. The
  camera keeps following. Lead, unchecked: pack part 4 also holds byte
  grids (values 0x01..0x80, after each camera record) that look like
  per-place values, maybe light for characters, and the hunter may be read
  outside them. The camera record itself: +0x8 100, +0xC 2500, +0x18 the
  eye's offset from the hunter (266.6, 380, 377.75), then 185 the look-at
  height.
- Beyond 20040 the collision grid must grow: done 2026-12-20 ("Ground
  past the old grid").

**Switches.** `PSPRECOMP_MHFU_GROUND_DUMP=<file>` writes the quad classes
(one byte a quad after a header of nx, nz, x0, z0, step) for a top-down
picture. `PSPRECOMP_MHFU_LOG_POS` now also logs the camera's eye and target.

## 2026-12-19: The hunter lost in the cloud bank (fixed), and `hide MESH`

**The bug.** On the new ground south of the village the hunter vanished
(his name still showed), the frame hazed over and the village signs went,
for 100 to 260 vblanks at a time, then all came back. Walking runs (dirS,
dirN) showed it is not about stopping: it came and went while walking on,
and again on the way back, so not a position threshold either.

**What it was not.** RAM dumps at a hidden (7520) and a visible (7640)
frame: identical display lists (same CALL and VADDR targets in every list
region, same state commands apart from UV scroll), the same hunter object
(only frame counters differ), the same 2D draws. Frame traces of the two
frames: the same 121 batches, textures, viewports, fog and vertex alpha;
the texture cache identical (89 textures, none evicted or rejected). The
bug stayed with feedback draws skipped (`PSPRECOMP_DX12_SKIP_FEEDBACK=3`),
batch merging off, hardware transform off, and widescreen and MSAA off.
Hiding village meshes (`hide`, below: {0,3,8}, {15,16,17}, all but 9)
did not bring him back.

**How it was found.** The frame trace now prints a hash of every batch's
draw state, transform, vertices and indices, and the transform's raw
words. Diffing the two traces: the hunter's batches differ only by
animation, and a few village batches have a changing transform. A new
debug switch, `PSPRECOMP_DX12_SKIP_BATCHES=first-last` (1-based, as in the
trace), leaves batches out of the frame. Bisecting with it at 7520: 2-66
brings the hunter back, then 56-66, then draw 61 alone (60 does not; skip
61 at 7520: hunter shown, control without it: hidden).

**The cloud bank.** Draw 61 is the stage's second model (record 0x180 after
the village's, 0x09D63B60; DATA.BIN 0x16F2 part 2, a 20-mesh PMO of 0x7330
bytes), mesh 1: a ring of cloud that turns slowly about its origin, whose
transform changes every frame (its x and z axes turn; y stays). From the
village draw's model-to-view (the village model is only a scale) the ring's
origin is world (6017, 0, -15508). Its wall stands from 31047 to about 34000
out and reaches 5507 high (the mesh's outer side falls to -12704 at 56000).
The game's own village ends just inside it: its far corner is about 30800
out. The new ground reaches 37515 out, so far south the hunter stood inside
the cloud wall, and as the bumpy ring turned, its depth hid him and its
texture was the haze.

**The fix.** With the ground on, the ring is widened in x and z about its
own centre until its inner wall is 4000 past the ground's farthest corner:
x1.34 for the default ground. That means the PMO header's bounding radius
(+0xC) and scale x and z (+0x10, +0x18), which the draw reads every frame
(the village record showed our own model's scale the same way), and the
record's copy of the scale (+0x10, +0x18). They are put back when the
layout changes, and forgotten on a stage change or reset (the stage is
reloaded). Runs fixA (stop at 15600, 14300: hunter shown at 7480, 7520,
7560, 7640) and fixB (on to 15600, 15800 and back: shown at 7520, 7600,
8240, 8280, 8320), against the same script before the fix (hidden at 7520,
dirS hidden at 8240..8320). The plaza with and without the ground
(plazaG, plazaV) has the same sky and clouds.

**`hide MESH`.** A new layout line: the village mesh is not drawn. Its own
groups leave the group table (the mesh keeps any copies and generated
ground groups it owns); its walls and floor stay. Runs hideA/B/C: "3
hidden", "15 hidden", the pieces gone from the picture.

**Lesson.** When two frames have identical inputs but different pictures,
check the inputs harder before suspecting the renderer: the frames were
not identical (one transform turns every frame), the printed summaries
just did not show it. Hash everything, diff, then bisect by leaving draws
out.

## 2026-12-19: The in-game village editor

**What it is.** With a layout file set (`PSPRECOMP_MHFU_VILLAGE_LAYOUT`;
the file may not exist yet), F6 in the village opens an editor on the
layout (keys in `layouts/README.md`). It edits the same `Layout` the file
poller fills, marks it changed, and the normal `apply` rebuilds the
village; Enter writes the layout back to the file (comment lines at the
top kept, through a temporary file and a rename), and the poller is told
the new file time so the save is not read back in.

**Input.** `modern_controls_capture_keys(true)` while it is open: the game
gets no buttons, but the key snapshot (`modern_controls_vk_down`) is still
filled (it is stored before the capture check), as for the Living World
travel menu. Edges are taken for all keys once a vblank, and the edge state
is refreshed when the editor opens, so a key held before does not fire.
The mouse: `mouse_camera_vblank` hands its look motion to
`stage_edit_take_mouse` first; while the editor is open and a mouse button
is held, that motion drags the piece (left: move, right: turn) and the
camera stays still. Scripted tests use `PSPRECOMP_MHFU_KEY_SCRIPT` (needs
`PSPRECOMP_WINDOW=1`) and `PSPRECOMP_LOOK_FILE` for the motion.

**Directions.** Moves follow the view as the hunter's keys do. The game's
camera (eye and target from the active camera, +0x20 and +0x30) gives the
forward direction on the ground. Screen right is (-fz, fx): checked against
the village draw's model-to-view matrix in a frame trace, where world +x maps
to view (0.817, -0.224, 0.531) and the view looks along (-0.577, -0.817).
The free camera's turn (`modern_controls_view_turn`) rotates both, as
`mhfu_controls.cpp` rotates the stick. Run edit1: D moved the piece right
on screen. Run edit3: a scripted left-drag (yaw -0.01 a vblank for 60
vblanks, 4000 units a radian) moved the copy by (1947, -1403), 2400 along
the view's right.

**Cost.** A full apply took 50 to 85 ms, which is a visible hitch ten times
a second. Most of it was the new ground and the floor block. Now the ground
is kept while its area, the model and the blocks stay the same, and the
floor is not rebuilt then (copies add no floor). A rebuild while a piece
moves takes 12 to 21 ms (runs edit1, edit3), at most one every 6 vblanks.
Stage log lines are quiet while the editor is open; one "[stage] applied"
line is printed per rebuild.

**The panel.** It is drawn with the mod HUD (`hud_rect`, `hud_text`).
The HUD goes over the presented picture, after the frame the test shots
copy, so shots never show it. To see it, capture the game window with
PrintWindow (flag 3, PW_RENDERFULLCONTENT) while the run is up: this worked
on the DX12 window (run edit4).

**Tests.** Runs edit1 (F6, N, D, E, Enter, F6) and the regression
`village_edit` saved the same file, `copy 7 1489 -420 g 45`. Run edit3
covered the drag, H (hid mesh 11, the original nearest the plaza), save,
Delete, and U (the file read back: 1 copy, 1 hidden). `regress.ps1` now
takes `Files` (written fresh before a run) and `{runs}` in switch values.

**Still to do:** ground beyond the collision grid: done 2026-12-20
("Ground past the old grid"). Copies' doors: done ("Doors for copied houses").

### The marker and the pointer (2026-12-20)

**World to screen.** Mods have no camera matrix of their own in MHFU: the
GE view matrix is identity, the camera is in each draw's world matrix, and
the free camera's turn is baked into it too (`adjust_world`). So the editor
asks the DX12 backend for the village model's own draw:
`ge_gpu_backend_watch_model(sx, sy, sz)` with the model's PMO scale (header
+0x10..0x18). Each frame the backend looks for a hardware-transformed draw
whose model_to_view columns have those lengths (within 0.1%) and keeps its
model_to_clip and viewport (`ge_gpu_backend_watched_model`). The village
model is only that scale, so world to clip is model_to_clip times
diag(1/scale). Picture position (480 x 272) = ndc x viewport scale +
viewport centre - offset (240, -136, 2048, 2048, about 1808 and 1912 here).
The watch costs nothing while off (lengths zero) and is turned off when
the editor closes.

**Checked.** `PSPRECOMP_MHFU_EDIT_LOG=N` logs, every N vblanks, the hunter's
and the selected piece's place on the picture, and each press's ray. Run
edit9: the ray through a press, projected back, lands on the press to 0.1
px (eye (11355, 376, 12499), about 600 units behind the hunter); the hunter
projects to (240, 209) and stands at about (241, 218) in the shot (the
position is above the feet). The house sent to a ground press at (96, 122)
stands there in the next shot.

**The pointer.** `display_window_set_edit_pointer(true)` lets the mouse go
and keeps it free: a left press in gameplay is then recorded for the tool
(place on the picture, button down, press count) instead of taking the
mouse, and WM_LBUTTONUP (new) lets it go. `display_window_edit_pointer`
reads it. Tests drive it with `Down@u,v`, `Up@u,v` and `Move@u,v` in
`PSPRECOMP_MHFU_KEY_SCRIPT` (`display_window_test_edit_pointer`).

**Picking.** The ray from the eye is tested against each copy as an
upright cylinder: its turned footprint's half diagonal, between its foot and
its top (both moved by its height). The nearest wins. Otherwise the ray is
marched to the ground (the new ground's height, or the village floor
block's, 30 units a step, then halved 12 times) and the selected piece's
footprint middle goes there.

**Dragging.** The first try dragged over the ground under the piece: a
press near a house's top met that plane far behind the house, and a small
pointer move sent the house behind the camera (run edit7). Now the drag
plane is level through the point the ray met on the piece, so that point
stays under the pointer (run edit8: an 86 px move moved the house by
about 40 px, no jump).

**The marker** is mod HUD: dots every 60 units round the footprint, 15
units above its foot, pulsing; an arrow 120 units above the top, bobbing;
the other copies' numbers. Window grabs need the grabbing thread to be
DPI aware (`SetThreadDpiAwarenessContext(-4)`): otherwise PrintWindow gives
only the top left 1152 x 652 of a 1440 x 816 window at 125%, which looked
like a misplaced marker.

**Tests.** Regression `village_pointer`: Ctrl, a press on the second piece
picks it, a press on the ground at (0.30, 0.50) brings it to (10700, 12091),
Enter saves. The same press positions came out the same in three runs
(edit8, edit9 at (0.20, 0.45): 10626, 12188; edit11 and the regression at
(0.30, 0.50): 10700, 12091). Control run editctl, the same script without
Ctrl: no piece picked, the file saved unchanged.

**A HUD list that was never cleared (fixed).** `render_begin_frame` (which
empties the mod HUD list) was called only from the Living World's vblank, and
only with `PSPRECOMP_MHFU_LIVING_WORLD=1`. Without it the editor's quads piled
up every vblank: old note text stayed on screen past the panel's edge, the
panel looked solid (its 0.85 alpha drawn hundreds of times), and the list
grew without end. The adapter now empties the list once a vblank before the
editor and the Living World draw. Same script before and after (runs edit13,
edit14): the leftover text is gone and the panel is see-through again.

### Undo and the ground's edges (2026-12-20)

**Undo** keeps whole layouts (a few dozen copies: small), the layout as it
was before each step. The editor copies the layout at the start of each
vblank; when something changes it pushes that copy if a new step starts. A
step starts on a key press that does one thing, on a pointer press, or
after 20 vblanks with no change (so a held W is one step); a drag never
splits. Z and Y swap layouts between the two lists and do nothing else in
that vblank. Run edit15 and the regression `village_undo`: N, D, Z, Z, Y
saved the piece where N put it (753, 99); control run undoctl, the same
keys without Z and Y, saved it moved by D (1489, -420).

**The ground's edges.** The new ground can only lie inside the village's
collision grid (0 to 20040 on both axes, already checked when a layout is
read), and the default area (1500 to 19500 x, 6000 to 19500 z) fills most of
it: the room is about 6000 to the north and little elsewhere. Going further
means a bigger grid (more or larger cells, at most 4096 of them): not done.
Building a new ground takes about 40 to 70 ms (runs edit15, edit16), so a
ground change waits until the edge has rested 20 vblanks (and the button is
up) and is built once. The camera zone was widened from its own values each
time, so it could grow but never shrink back; it now starts from the values
the game made.

**The outline.** The north edge is the foot of the new ground's 3500 unit
cliff: dots at the floor height there are far below the view and were drawn
over the near ground in front of the hunter (run edit15). Each dot is now at
the higher of the floor at the edge and 1000 units in. The hunter's room is
1500: with 500 the cliff opened right beside them (run edit16). Run edit17:
a press near the hunter pulled the north edge to 10621, 1500 short of the
hunter at z 12121.

### Doors for copied houses (2026-12-20)

**The spot table.** The village's doors, gate and sign are one table,
reached through a pointer in the stage overlay's header, **0x09D63640**
(the table itself is at 0x09D63518, part of the overlay). Records are 24
bytes: u16 0, u16 type (1 door, 2 gate, 3 sign), x, y, z, radius, and a
last word (0x20000 for the house door and both gates, 0x40000 for the
school sign and (9126, 9130), 0x80000 for the farm bridge; its meaning is
not checked). A record of type 0 ends it, and
the talk points start right after, so the table cannot grow in place. The
talk points have their own header pointer, 0x09D63664 (0x09D635B0, 32-byte
records, x, y, z at +0x10). In a RAM dump (armZ_dump, vblank 4600) the
only other words holding 0x09D63518 were old stack frames (0x089C....,
mixed with return addresses), so the header slot is the one to change.

**What the editor does.** The slot is pointed at a table in mod memory: the
game's records, then for each copy a moved and turned record of each spot
that belongs to the copied mesh (the same move as the copy's vertices,
`Placement::apply`). A spot belongs to the smallest mesh whose x/z box,
grown by 150, holds it (meshes over 6000 wide are skipped, the ground).
The house door (10270, 11420) belongs to mesh 7; a copy moved by
4500, 2000 has its door at (14770, 13420). A hidden mesh's spots are
left out. The table is rebuilt only when it changes and the old one is
freed 8 vblanks later; a new stage (the house) puts the game's own pointer
back, and ours is freed at the next village apply. The talk points are left
alone: they are the villagers' (the Elder's and three more), not the
buildings', and none belongs to mesh 7 by the same rule (run door1, when
the talk table was still handled the same way). A talk point copied without
its villager was not tried.

**Tests.** Same walk, with and without the new table
(`PSPRECOMP_MHFU_VILLAGE_SPOTS=0`):
- door4, door4c: the game's own "□ : Enter House" prompt shows at the
  copy's door only with the table.
- door5, door5c: □ there at vblank 7300 loads the house (stage139 to
  stage066), and □ inside comes back out; the control never leaves the
  village. The hunter comes back out at the original house's door: the
  game knows only its own way back.
- hide1, hide1c (`hide 7`, the hall route to the house door): the door
  is left out and □ does nothing; the control enters the house.
- edd1: N, D, Z in the editor rebuild the table with each move (two copies'
  doors), and Z puts the door back with the piece.
- The walker's first tap, right as it stopped (vblank 7113), did nothing
  in either run (door4): the prompt was not up yet. The regression waits
  to vblank 7300.

Regression `village_door` is door5.

## 2026-12-20: Ground past the old grid

**The limit.** The village's collision blocks (HITS; walls `*(0x09D19A90)`,
floor `*(0x09D19A94)`, each pointing 8 bytes into its block) are grids of
40 x 40 cells of 501 units from (0, 0). Nothing past 20040 in x or z had
walls or floor, so the layout check and the editor kept the ground inside
0..20040.

**What reads the grid** (RAM dump armZ_dump, vblank 4600, village):
- 0x09D1A160 points at the collision manager (0x09D19880). +0x210 and
  +0x214 hold the walls and floor blocks (+8); +0x218/+0x21C and
  +0x220/+0x224 hold 1/501 for x and z (walls, then floor).
- The queries are in the sub overlay and read cell size and counts from
  each block's header (+8/+0xC size, +0x10/+0x14 counts, +0x18/+0x1C
  origin, +0x20 cell table, +0x24 triangles of 56 bytes). The inside test
  (0x09C3A470 floor, 0x09C3A558 walls) is x >= 8 and x < size x count - 8.
  0x09C3B5C0 turns a position into a cell range, clamped to the walls'
  counts - 1, and stores it as bytes at manager +0x8D0..+0x8D3. 0x09C41790
  and 0x09C417B8 index the table at cx x rows + cz. 0x09C41568 uses the
  walls' 1/501 for both blocks.
- No 40 is built into the code (the 0x27/0x28 constants nearby are motion
  and object numbers). So the cell size stays 501 (the reciprocals are
  the manager's, set when the stage loads), walls and floor get the same
  counts (one cell range serves both), and a side has at most 255 cells
  (bytes). The origin stays (0, 0): the grid grows only towards +x (west)
  and +z (south).

**The change** (`host/mhfu_stage_edit.cpp`). When the ground's area goes
past the grid, both rebuilt blocks get x1 / 501 + 2 columns and z1 / 501 + 2
rows (61 x 61 for 30000, 101 x 101 for 50000). The game's own cell lists
move to their new places (cell c goes to (c / old rows) x new rows +
c % old rows). The area may now reach 50000 in the layout check and the
editor. `PSPRECOMP_MHFU_GRID_GROW=0` keeps the 40 x 40 grid (for control
runs).

**Memory: far ground in big quads** (`host/mhfu_ground.cpp`). Ground to
50000 at the 125 step would be about 160,000 quads, some 32 MB. The mod
heap is 14.75 MB and holds the old and new layouts together for 8 vblanks.
Where a 4 x 4 block of quads (one texture period, 500 units) is all open
ground at least 2000 from the village, and one quad over it stays within
60 units of the small quads' corners, it is drawn and walked as that one
quad. The corners in and round it are put on its surface, so small quads
beside it meet it without cracks and the height lookup gives the surface
walked on. `PSPRECOMP_MHFU_GROUND_MERGE=0` turns this off.
- Default ground: 7858 quads drawn, 463 of them big (14803 before).
- 1500,6000,30000,30000: 11692 quads, 2089 big; model 989,104 bytes,
  walls 244,032, floor 1,564,384.
- 0,0,50000,50000 (run maxg): 26168 quads, 8870 big, 3 groups; model
  1,857,744 bytes, walls 481,104, floor 3,535,632 (101 x 101 cells). About
  5.9 MB, built in 353 ms; no "no mod memory".
- Merging on and off on the `village_ground` walk (run vgnomerge,
  `PSPRECOMP_MHFU_GROUND_MERGE=0`): the same picture at vblank 8500 but for
  the outline of the far hills.

**Runs** (save_trained, the village_buttons start, the walk camera on, area
1500,6000,30000,30000):
- big1 and control big1c (`PSPRECOMP_MHFU_GRID_GROW=0`), walking to
  (23000, 12500) and (23000, 23000). Both get there: outside the grid the
  floor query finds nothing and the hunter keeps his last height. In
  big1c he stays at y 134 over the hills past 20040; in big1 he follows
  the ground (y 66, 43, 42, 110).
- big2 and control big2c, walking west to (31500, 12500). big2 climbs the
  rim hills and stops at the area's edge wall (29952, y 3079). big2c goes
  through the hills at y 135 and out of the area to 31477. Regression
  `village_far` is big2.

**Found here, fixed in the next section: the camera on the rim hills.** Climbing the hills at
the edge of the new ground, the view cuts to the fixed plaza shot (eye
11088, 138, 12611) once the hunter is 1000 to 1500 up, still inside the
camera zone. In big2 it held at (28203, 429) and was gone at (28896,
1569). With the default ground on the south rim (run rimdef) it held at
(16479, 961, 17996) and was gone at (16482, 2088, 18683). In big2c, which
stays at y 135, it held until the hunter left the zone at x 30000. So it
goes by height, and it is older than this change. Not checked: whether
the zone has a height range or the camera gives up when its eye is under
the ground (the eye sits uphill of the hunter in both runs).

## 2026-12-20: The camera at the edge hills

**The zone's height.** The village camera's zone area (record +0x14, after
the four corners' x and z) goes on with a base point (+0x20; its y at +0x24
is -1728.73 in the main zone), an up vector (+0x30: 0, 1, 0) and a depth
(+0x3C: 3080). So the zone is a box from y -1729 to 1351, and the camera
follows only while the hunter is inside it in height too. Run rimdump
(default ground, a walk south up the rim, position every 20 vblanks, RAM
dumps every 40) predicted and showed it: followed at hunter y 1346, the
fixed plaza shot at 1441. The second zone (the hunter's house inside, found later; not the farm end) has -1209
and 1755. Widening the zone now also stretches the band over the new
ground: from its lowest point less 500 to its highest plus 1000 (-4654 to
4785 for the default ground). Run rimfix: the camera follows to the crest
(y 2822), where rimdef lost it.

**The view on the hills.** Following him up there showed what the cut had
hidden: the village camera sits at a fixed offset from the hunter in the
world (266.6, 380, 377.75), so up the steep part of the south and west
hills its eye is inside the slope. The picture then shows the hill's
underside and the black where nothing is drawn; from the crest, the void
past the area (rimfix pictures; rimdef at vblank 9000, hunter at y about
600, already had the black). The hills were meant as scenery.

**The fix** (`host/mhfu_ground.cpp`). A second ring of walls, both ways, at
the foot of the hills (`kHillFoot`, 2300 in from the east, west and south
edges) and at the top of the north cliff (`kCliffTop`, 900 in), where the
ground beyond is open. There the hills are under 300 high and the slope
beyond stays under the camera (by about 100 at the steepest noise). The
outer walls stay. The editor keeps an edge at least `kHillFoot` + 200 from
the hunter (was 1500), so he is never left between the two rings.
- rimwall: stops at (16477, 187, 17077), camera eye (16743, 567, 17455),
  the hills in front of him. Regression `village_rim`.
- big2w (30000 ground, west): stops at (27577, -11, 12509), camera
  following. Regression `village_far` now expects this, and forbids the
  fixed plaza shot.
- Not walked: the east hills and the north cliff (the same code, other
  sides).

## 2026-12-20: The village camera turns like a hunt's

**What changed.** In the village, the hunter's house and the Guild Hall the
mouse used to turn the picture (the world matrices turned about the hunter
as they reach the GE) while the game's own camera stayed fixed. Now the
game's own follow camera is turned: the mouse moves its eye round the
hunter and up and down, the game draws, culls and steers the stick from
that view, and W runs the hunter into it, as on a hunt
(`mods/modern_controls/mhfu_camera.cpp`). Where a stage has no follow camera the picture
turn is still there; `PSPRECOMP_MHFU_VILLAGE_ORBIT=0` forces it (the
control).

**How the camera is found.** A follow camera record (type 0x102 at +4)
puts the eye at hunter + (+0x20, +0x24, +0x28) and looks at hunter + (0,
+0x48, 0), and the game reads the offset again every frame. Poking it
(run zt1, the offset turned 90 degrees) turned the game's view, and W
went the new way; control zt1c did not. The game's camera-zone state at
0x09999900 holds the record in use (+0) and the stage's camera part (+0x1C,
part 4 of the stage's pack), the same address in all three places (runs
orb7, hallcam, hallcam2). The model slot does move: 0x09D639E0 in the
village, 0x09D63960 in the house, 0x09D63AE0 in the hall. So the records
are found from 0x09999900, and the drawn model by stepping back from the
camera part to the pack whose part 4 it is (part 0 is the PMO).

**The second record is the house.** The village pack's second follow camera
(offset 223.2, 170, 227.8; look-at 120) is not the farm end, as the edge-hills
section guessed: it is the hunter's house inside (stage066, the house's
meshes 18 to 21 are in the village model). The first version turned all
records to the first one's heading and could not put the second back once
the stage changed, so the house kept the village's heading, 9 degrees off
the game's (run hallcam: eye 2484, 170, 1461; the game's is 2523, 170,
1428). Now each record turns from its own heading, and a record that drops
out of the list gets the game's offset back wherever ours still stands. The
turn starts again from the game's view when the record in use changes (a
new place), as a hunt camera does in a new area.

**Which way.** With the turn added to the heading, a mouse move left turned
the view right, the opposite of the picture turn (runs orb1 / orb1c at
4320: the picture turn slid the scene right, the orbit slid it left; the
eye's heading fell from 215 to 157 degrees, a right turn by the editor's
screen axes). The sign is flipped: run orb11 and control orb11c now show
the same picture at 4320, and W runs the hunter along the turned view
((-0.95, -0.30) against a view direction of (-1, 0.05)).

**Keeping the eye out of houses.** Turned freely, the eye goes where the
fixed camera never did. At the hunter's door, swung round, it was inside
his house (runs orb4, orb13x: the picture all beams and roof). A first try
tested the line from the look-at point to the eye against the collision
walls (HITS): the eye came in at invisible walls in the open (orb5 at 4640
and 5080 to 5200) and still ended up inside the house, whose eaves stand
past its walls (orb5 at 4910; the house is mesh 7, x 9365 to 10327, z
10780 to 11877, and the eye sat at 10192, 89, 11412). The test now uses the
drawn model instead: every triangle of the stage's PMO (11251 in the
village, 11852 in the hall; the editor's rebuild when it is up), filed in
1000-unit cells, read again when the model or the stage changes. The eye
comes in to 40 units short of the first hit at once and eases back out
(12% of the gap a frame). Runs orb8 and orb12 (a full turn at the door):
every picture clean. orb9 (a full turn on the plaza) is the same as before
the test, so nothing in the open pulls the eye in.
`PSPRECOMP_MHFU_ORBIT_CLEAR=0` turns the pull-in off (control orb13x: eye
9907, 194, 11484 inside the house at vblank 5000, where orb12 has 10217, 63,
11517).

**Limits seen.**
- The cloud bank round the village is dark grey on the sides the fixed
  camera never faced (orb9, looking north and east over the cliff).
- The house and the hall have no wall on the side where the game's camera
  sat: turned round, that side is black (hallA, hallC). The old picture turn
  showed the same.
- Only what is drawn stops the eye, so a thin fence post or a tree trunk
  between can bring it in for a moment.

**Regressions.** `village_orbit` (a 1 radian turn on the plaza, then W),
`village_orbit_door` (the pull-in at the door, forbids the control's eye),
`hall_orbit` (the house's eye at rest is the game's own, and a turn in the
hall from its own model).

## 2026-12-20: Village hunters that move like people

**What was wrong.** A play test of Lively Pokke found hunters standing
inside each other, every hunter walking the same lines in and out by the
same gate, and every change of motion a hard cut. Run vh1 (the play test's
seed, 3011315004, `PSPRECOMP_MHFU_VILLAGE_LOG=10`) measured it: in 137 of
336 logged vblanks two villagers stood within 45 units, and in 90 within
30 (one pair at 1). Three hunters came in at the same spot (9640, -959,
8300) and two in the hall at (4500, 4, 5700).

**What changed** (`mods/living_world/mhfu_village.cpp`, "Moving like people"):
- *Lanes.* Each walk gets its own lane (14, 22, 30 or 38 units to the right
  of the route's line), so two hunters on one route walk side by side. The
  last point of a walk is not moved.
- *Steering.* A walker turns away from anyone (villager, hunter or the
  player) within 95 units ahead of it, more the nearer and the more ahead
  they are. The steer fades as the walker nears its last point, so it still
  arrives.
- *Places to stand.* A walk's end is moved to a free spot (65 then 125 units
  out, first toward the walker, on ground no more than 80 units higher or
  lower) when someone stands there or has claimed it. Seats stay exact.
- *The gate.* A hunter waits out of sight while anyone is within 80 units
  of where it comes in (at most 600 vblanks).
- *Routes.* Routes are found by link length, each link made 0 to 60% longer
  by the seed, so hunters take different ways round. 35% of hunters come
  in by the Training School path (new graph nodes 22 to 28, from the
  plaza's west side to the school sign at 8400, 9700), 30% of departing
  hunters run, and one hunter in ten on its own heads off to the Training
  School. These use their own random stream (`g_style`), so a seed's scenes
  (`g_rng`) stay the same.
- *Turning.* A running hunter (about 3 units a vblank, turning 3.9 degrees)
  turns in a circle 44 units across, wider than the 30-unit arrival
  distance, and circled its point (run vh2: "record 19 stuck"). Near its
  point a walker now turns up to four times faster, and 1.5 times when
  running (vh3: no circling, nothing stuck). A first point that lies
  behind a standing walker is skipped (vs3: a villager turned round twice).
- *Motion blend.* The game's own motion player cross-fades:
  0x08863E70 (the villager's player, data, speed, **blend frames**,
  channel) and, for an armoured body, 0x08865810 (object, id, data,
  channel, f12 = blend frames) next to the hard set 0x0886574C. The mod
  passed 0 everywhere, so every change was a cut. Now 8 frames
  (`PSPRECOMP_MHFU_VILLAGE_BLEND=n`, 0 = the old cuts); the first motion
  after a hunter appears is still set hard. **Not yet seen in pictures:**
  runs vb1 and vb1c (blend 8 and 0) differ in the stop's timing (vblank
  4876 against 4866), but the shots at test size do not show the blend.
- *Armour per hunter.* The armour set was drawn when a hunter first showed,
  so any change in who shows first re-dealt everyone's armour (regression
  `village_return` failed on the walk changes alone), and a hunter got new
  armour after every quest (the bodies are freed on the way out). The set
  is now fixed by the seed and the hunter's key (`look_pick`). Seed 1 in
  `village` and `village_return` (hunters showing in another order) built
  the same five sets, and in `village_return` the hunter in set
  216,234,247,240,219 wore it again after the quest. The three regressions
  that named a set now name one of the new picks.

**Measured.** vh3 (same seed as vh1): 4 of 336 vblanks with a pair within
45. vs4 (seed 2, 16000 vblanks, 1231 logged): 63 within 45 and 28 within
30, mostly hunters passing each other on the plaza (closest 17); no
circling, nothing stuck, and two hunters walked to the Training School and
left. Scratch tools for the logs: overlap (pairs nearer than d), circles
(more than 270 degrees of turn in 120 vblanks while walking), track (one
actor over time).

**Seen but not changed.** The G-rank set some hunters wear has an orange
bar at the waist in every run (the armour's own design), and the walking
pose looks crouched in runs from before and after this change alike.

## 2026-12-20: A camera with weight (village, house, hall and hunts)

**Why.** After the village orbit the play test called the camera "weird"
and asked for one that feels like Black Desert, Final Fantasy XIV or The
Witcher 3. Those cameras share a few things: the view eases after the mouse
instead of snapping, the camera trails the character a little, it comes
round behind a running character when the mouse is left alone, the wheel
zooms, and a post between the camera and the character does not make it
jump in. All five are in `mods/modern_controls/mhfu_camera.cpp` now.

**The pieces.**
- *Ease.* The shown turn and tilt close 20% of the gap to the mouse's
  each vblank (about 0.1 s). On hunts the game's yaw takes 35% of the turn
  still owed at each camera update while more than 24 units (of 65536 a
  turn) are left, instead of all of it at once. Aiming a bow or bowgun is
  untouched (the mouse steers the aim there, not the camera).
- *Trail.* The camera's place closes 12% of the gap to the hunter's each
  vblank, and both the eye and the look-at move with it. Further than 400
  units (a door, a new place) it is there at once. The look-at offset is
  +0x44 / +0x48 / +0x4C of the follow record (x and z are 0 in the game's
  records). Run cs1f against control cs1c: the look-at stood 27 units
  behind a walking hunter instead of 0, so the game does read +0x44 and
  +0x4C.
- *Swing.* After 75 vblanks without the mouse, the turn eases (ramping in
  over 60 vblanks, at most 0.011 radians a vblank that the hunter moves:
  it moves every other vblank, so about 19 degrees a second, measured in
  cs1) toward the one that puts the eye behind the way the hunter is
  running. It is scaled by how far the run is along the view (cosine), and
  is off past 80 degrees, so a sidestep does not swing it. Without that a
  held sidestep turns into a circle: the swing turns the view, which turns
  the sidestep. Run cs1 (swing on): the eye's heading went from 86.8 to
  48.1 degrees while the hunter ran; cs1f (`PSPRECOMP_MHFU_CAMERA_FOLLOW=0`)
  held 86.8. Run cs2: 300 vblanks of D held 86.7 throughout.
- *Zoom.* In the village, the house and the hall the wheel zooms (0.9 a
  notch, 0.45 to 1.6 of the game's distance, easing 15% a vblank); on hunts
  it stays the item bar's (`modern_controls_set_wheel_zoom`). Run cs1:
  three notches took the eye from 502 to 366 units (502 x 0.9^3) in about
  0.4 s. `PSPRECOMP_MHFU_CAMERA_ZOOM=f` starts at f, and the key script
  takes `vblank:Wheel@n:0`.
- *Thin things.* The pull-in casts three rays, to the eye and to points 28
  units either side of it, and uses the middle answer, so a post or a trunk
  across one ray is let through while a wall or a house still brings the
  eye in. The ease back out is slower (8% a vblank, was 12%).

**Controls.** `PSPRECOMP_MHFU_CAMERA_SMOOTH=0` is the camera as it was (no
ease, no trail, one ray, no swing); `PSPRECOMP_MHFU_CAMERA_FOLLOW=0` leaves
the rest on and turns off only the swing. Run cs1 against cs1c (`SMOOTH=0`,
the same 1 radian look-file turn): the eased view trails the mouse by about
2 degrees during the turn and stops at the same heading (86.8).

**Not tested yet.** No run has put a thin post between the hunter and the
eye, so the three-ray test is shown only by the door pull-in still working
(`village_orbit_door`). How it feels with a real mouse is for a play test.

## 2026-12-20: Looking at the hunters (the plain hunter inside, facing, the camera's aim)

**Why.** The play test of the two changes above said "nothing changed":
hunters looked one way whichever way they walked, the default hunter
T-posed inside every armoured one, and the camera still felt buggy. The
earlier checks read logs (where each villager was, its facing value, its
motion ids) and never looked at a hunter close up in a picture. All three
faults were plain in pictures, and two had been there since the armour
went in. A villager's own values were right each time; what is drawn
comes from other places.

**The plain hunter inside the armour.** The villager's model count
(u16 +0x1A0) at 0 only stops the game posing its bones. The model is still
drawn, every bone collapsed at its feet: a hood and two arms lying flat
on the ground inside the armour (runs hp1, and hp1b on the build before,
1c8e710). Run hpN (count 0, no body) shows it alone; hpK (count kept) shows
the plain hunter animated inside the armour; hpA (`PSPRECOMP_MHFU_VILLAGE_ARMOUR=0`)
none. What did not hide it: posing its bones at zero size (hz1); +0x1A2
at 0 as well (hb1). Its fade alpha (u32 +0x230) at 0 or 1 hides it (ha1,
ha2), but the game then treats the villager as faded out: no talk bubble,
and regression `village` failed ("stops to talk" missing). What works:
skipping its draw. The villager class's method table (0x089BB154) holds
the draw at +0x0C, 0x09AB84B0 in lobby_task (reads +0x4 and the alpha,
writes the draw state, draws the model at +0x50). The mod hooks it after
every lobby_task load and returns at once for a villager wearing a body
this vblank. Run hk1: the figure is gone, and `village` passes, talk
included. `PSPRECOMP_MHFU_VILLAGE_HIDE=old` leaves it drawn (the control).

**Facing.** Two separate faults.
- *The body.* The armoured body runs the hunter's own update and draws
  facing its own u16 +0x1F4 (a hunter's body facing; +500 in the aim bot's
  notes, the same place as the villager's). The mod copied the villager's
  matrix and position into the body each vblank, but never its facing, so
  every body kept the facing it was built with. Run hf5 against hf5a: a
  far hunter walking right was drawn facing left (towards the camera)
  without the copy and the way it walked with it. The matrix copy alone
  changed nothing drawn (hf4 against hf4a, same pixels).
- *The villager's matrix far away.* Near the player the game builds a
  villager's matrix from its facing each frame; further off (about the
  distance where it stops animating them) it does not, so a villager the
  mod walked kept the matrix it last had there (hf1: record 18 drawn at 60
  degrees for 24 logged steps while it walked at 108 to 135). The mod now
  writes the facing into the matrix (rows +0x10 and +0x30, size kept).
  This is drawn for a villager without a body: hf7 against hf7a (armour
  off) shows the plain villager turned the way it walks.
`PSPRECOMP_MHFU_VILLAGE_FACE=0` leaves both as before (the control).

**The camera's aim.** With the view turned, the hunter stood about 80
pixels to one side of the middle for as long as the turn lasted, and
swung right across the picture when the turn changed side. The game's
follow camera has a dead zone: it keeps its look heading until the true
direction to the hunter is more than 6.37 degrees off it, then drags it
along. The game never turns that camera's eye, so it never shows there;
turned by the orbit, the heading stopped at the zone's edge on the side
the turn came from (runs ct7c, ct7d: turned either way, the heading 6.37
degrees short, 51 units at the village's 462). The heading is a local of
0x08888B98 (a write watch, `PSPRECOMP_WATCH_WRITE`, found its stores at
sp+282); the state it comes from was not found. What did not work:
- writing the look-at back to the camera block after the update (ct6: the
  same as its control frame for frame);
- correcting the record's look-at offset by what the game made: a whole
  step a update shook the hunter 30 units every frame (ct8), half a step
  was steady but lagged the zone when the turn changed side (ct8b: 44
  units off, then back).
What works: lead the look point by the zone. Each update the look point is
turned 6.37 degrees about the eye, ahead on the side the eye is turning,
so the zone drags the game's heading exactly onto the hunter and never has
to cross itself when the turn changes side; a quarter-step correction from
what the game made picks up what is left. Run ct9 (four turns, changing
side each time): the hunter within 12 units of the middle (the trail's,
while it walks), 0 once still, and no step bigger than 3 units a frame;
ct9a (`PSPRECOMP_MHFU_CAMERA_AIM=0`, the control) 63 units, steps of 15,
and 51 off once still. The look file (`PSPRECOMP_LOOK_FILE`) now takes one
"yaw pitch until from" segment a line, for turns that change side.

**Two tests the aim moved.** In the full run (34 scenarios) `village_far`
and `aimbow` failed; with `PSPRECOMP_MHFU_CAMERA_AIM=0` both passed, the
same as the last commit. W follows the view, so the aim changes the walk:
village_far's hunter stopped at the same wall 8 units below its line
(z 12492, 12504 without the aim), outside the test's 12500-12599. In
aimbow only the village walk before the quest differs, yet the hunt,
the same to vblank 17400, then parts (the Popo walks elsewhere) and it
dies at 22107 instead of 21915, past the 22000 stop. With the clock
fixed every run repeats exactly (aimbow three times without the aim, two
builds), so the walk leaves some state the hunt does not log different
(not found which). The tests now take any z on the line and stop at 24000.
A first "control" set the switch in the shell and changed nothing:
run_game.ps1 clears inherited `PSPRECOMP_` variables. `regress.ps1 -Env`
passes one (docs/TESTING.md).

**Lesson.** For anything a player sees, a picture of it, close up, before
and after, with its control. Logs said where things were and which way
they meant to face; only pictures showed what was drawn.

## 2026-12-20: Villagers who take their time (pace, gestures, facing, the store)

**What was wrong.** The owner's second play test (of 38320d1): everything
works, but the people do not look real. They repeat motions fast, walk,
stop and do random things, some talk sideways, and near the shop they talk
to the wall. Run auth0 (the play session's seed 1743865022, the plaza walk,
`PSPRECOMP_MHFU_VILLAGE_LOG=10`, vblanks 4000-16000) measured it with a
scratch tool (facing between talkers, facing at the store, how long each
task lasts):
- A villager changed task 9.3 times a minute; idle spells lasted a median
  1.0 s, stands 1.3 s, talks 10.5 s.
- Talkers faced the nearest other talker within 30 degrees in 78 % of
  samples, and were more than 60 degrees off in 10 %.
- At the store front 63 of 200 samples faced more than 60 degrees away from
  the store.

**Why** (pictures auth0 5400 and 8700, and the code):
- The store-front node (7, at 10450, 9300) is by the fence, 380 units from
  the shopkeeper (10813, 9451, facing +z). A lone stander there kept the
  facing it walked in with (115 degrees off) and did a thinking gesture at
  the fence. No lone spot had a facing.
- Two conversations sent to the same meeting place became one clump (an
  argument and a chat, four people, each turned to whoever was nearest).
- A speaker faced the middle of the ring it was given, not its listeners;
  when its place was taken and it stood beside it, the middle was off.
- Gestures: the director swapped the gesture every 100-220 vblanks (50-110
  in an argument). Measured on a villager the director left alone (run
  chd4: `PSPRECOMP_MHFU_VILLAGE_PEOPLE=8:10200,9700,30000`, the sweep on
  record 8, the channel's frame counter dumped each vblank): of the 42
  motions in lobby group 6, 19 loop, 16 play once and hold their last
  frame (651 70 frames, 653 56, 640 62, 624 16, 604 30, 608 86, 610 66,
  611 162, 612 130, 614 66, 617 178, 619 56, 621 118, 631 206, 642 118,
  643 30), and 603, 613, 616, 630, 649, 654 and 660 run past 300 frames.
  So a one-off froze for seconds, and a loop repeated on the spot (the
  stomp 625 and the fist 620 loop).
- The motion channel (npc + 0x80 + channel * 0x40): +0x10 the frame (one a
  vblank), +0x38 the motion, +0x3C flags; +0x20, +0x28 and +0x2C hold the
  motion it blends from. The counter only runs while the game animates the
  villager (one far from the hunter stays at 0: the first sweep, chd1).

**What changed** (`mods/living_world/mhfu_village.cpp`):
- *Pace.* A villager waits 4-15 s before its next thing (it was 0.3-4).
  The first version had a chat last 20-40 s (8-18); the owner, after the
  second play test, asked for "authentic", and at that length a chat ended
  before it looked like one. Now (`chat_length`, `meal_length`,
  `visit_length`): most chats 1-3 minutes, one in four 5-20; a meal at the
  hall's table 2-10 minutes, three in ten 10-20; a visit to the store or
  the board 30 s to 2 minutes; an argument 30-60 s of talk and 30-60 s of
  row; an arriving party's chat 30 s to 2 minutes; the Elder 8-15 s; a lone
  stand 30 s to 3 minutes. Speaking turns last 5-11 s (2.5-5), 2-4 s in an
  argument. The director starts a chat in 1 % of vblanks, then waits
  7-20 s (3 %, 2.5-8 s).
- *Gestures.* A talker keeps one base loop for its turn (talking 652 or
  656-658; listening its own pose, arms folded 659 or 661, or 650). Now and
  then it plays a one-off accent for its own length and goes back to the
  base: 651, 653, 640 or 623 for a speaker every 3-7 s, 640 for a listener
  every 7-15 s, 620, 625, 651 or 630 in an argument every 1-2.7 s. A stand
  with a gesture goes back to the own pose at its end.
- *Facing.* A speaker faces where its listeners stand (their middle);
  listeners face the speaker. A lone stander faces the plaza (on the plaza,
  the store) or the hall's table. Standing turns are gentler: 0x1C0 a
  vblank, about 150 degrees a second (it was 0x300-0x400).
- *The store.* Customers stand in front of the shopkeeper (10813, 9560,
  reached from node 12), facing her, and lone villagers go shopping too.
  `PSPRECOMP_MHFU_VILLAGE_OPENING=shop/N` sends the plaza pair there at
  vblank N (a test).
- *Meeting places.* A chat meets at the nearest place no group is talking
  at (within 200 units) and the player is not standing at (within 120),
  and an arriving party at a free one. With the player on the plaza's
  middle, a pair met there 180 units apart with the player between them
  (auth2, vblank 15000).
- *Parties.* Hunters came back alone almost always: a party formed only
  when two were ready on the same vblank (run hall_long, the hall over
  24000 vblanks: 16 of 16 alone; none in the village's auth0 either).
  Now, half the time, hunters due back within 15 s come with the first
  (hall_long2: 5 of 16 arrivals were parties of 2 or 3). The hunters
  already on their way into the hall when you enter come as parties: the
  first two share one arrival time, each later one joins the one before
  half the time, and hunters with one arrival time always come in
  together (the owner's lower-lane plan: visiting parties move to the Hall
  together).
- *The log says how long.* A chat's and a meal's start line ends "for N s"
  (the planned length), so the lengths can be checked from a run without
  waiting for them: hall_lively, meals of 521 and 301 s; village, chats of
  932 and 139 s.
- *The hall test.* With visits at a person's pace a hunter goes out on a
  quest only well after 10000 vblanks, so hall_lively runs to 24000, and
  it checks the hall plan's shape, not one roll's numbers.

**Measured** (auth1: the same seed, walk and vblanks as auth0, the
control): 4.4 task changes a minute (9.3); talks a median 22 s, idle
5.8 s; talkers facing within 30 degrees 98 % (78), more than 60 off 1.7 %
(10). What is left is people turning at the start of a chat, and two lone
hunters one behind the other at the Elder. shop1 (`OPENING=shop/4700`,
seed 1): the pair at (10819, 9565) and (10751, 9561), both facing 0x8000
(set and drawn), in front of the shopkeeper in the shots. With parties and
the player's place (auth3, same seed): 97 % within 30 degrees, 2.3 % more
than 60 off (people at the store counter left out: they face the
shopkeeper), 5.3 changes a minute, talks a median 22 s.

**Not yet checked:** how the motions look over time (the shots are
stills), and the Elder's spot, 270 units from him (not looked at).

## 2026-12-20: The third play test (clipping, backs, the drop to the ground, the sound lag)

The owner played 9dac710: "npcs clip near each other when talking. And
some have their backs to another person. Also sound lag", then "what is up
with npcs kneeling down a lot?", and later: "Talking and then doing the go
to the ground and slam fist emote. Same when standing".

- **The drop to the ground is motion 623.** Pictures through the motion on
  an armoured hunter (run slam2, a sweep of group 6 with shots every
  15-25 frames): it stands for about a second, goes down from about its
  70th frame and is still down at 140. The stills of the first sweep
  (chd5) were taken 30 frames in and missed it, so it had been listed as
  "pointing" and used as an accent for speakers, quest-board readers and
  shoppers. Taken out of all three lists. Run auth4 against kneel1 (same
  seed and walk): 0 log samples of 623 against 123. Pictures of 620, 622,
  625 and 640 through their motions (slam1): fist pump, arms flung, arms
  out, a hand to the head; none goes down. 609, 615 and 618 are seated
  poses (a squat without a bench), played only at the hall's table seats.
- **Clipping.** Talkers were placed 96 apart, but a walk ended up to 30
  short, so pairs stood 60-80 apart (auth3: 266 samples under 60). Now a
  walk to a place in a conversation stops within 10 (`kArriveClose`), and
  the places are 116 apart for two, 118 for three (auth4: none under 100).
- **Backs to others.** Mostly people passing right behind a talker, or
  standing alone behind one: record 20 stood 93 behind a talker for half a
  minute (kneel1, vblank 7140). Walkers now keep 125 from people standing
  still who are not their company (`kAvoidStill`), and someone standing
  alone picks a spot where no group talks and the player does not stand
  (`quiet_spot`). auth4: 4 samples of anyone within 130 behind a talker,
  one passer-by for a moment, against 373 in kneel1.
- **The armour mix.** At the owner's request most NPC hunters wear low rank
  armour: 70 % low, 25 % high, 5 % G rank (it was 35/40/25). Three tests
  that check one hunter's models were updated to the new sets; village_return
  still checks that a hunter keeps its armour after a quest.
- **The sound lag.** Same exe, sound and the frame limiter on, the village
  for 9000 vblanks: 523 audio resyncs with Lively Pokke, 16 without (runs
  snd_on, snd_off). Frame-time lines over vblanks 7000-10000 (ft_off,
  ft_on): 13.4 ms a vblank without, 20.9 with (budget 16.7); GE 9.3 against
  16.0 ms, game code 3.5 against 4.2. The game sends about 2,600 draws a
  vblank without the extra people and 3,800 with them, about 5 vertices
  each: a character is drawn as many small pieces, each with its own bone
  matrix, so the DX12 backend cannot merge them. That is shared drawing
  code: research queue items 7 (merge skinned draws) and 6 (the async GE
  worker). Not drawing the hunters away on a quest changed nothing
  (ft_on2: GE 16.1 ms), so it was taken out again.
- **What the mod itself costs.** "[village] cost" lines every 600 vblanks:
  the villager code 0.2-0.6 ms a vblank; each armour load 20-28 ms (up to
  106 ms in one vblank for four). The loads are a hitch on a hunter's
  first showing; not yet spread out.
- **New log fields.** The actors line ends each actor with `#ch0.ch1`, the
  motions on its two channels (a hunter's body copies them); each villager
  logs its own pose once ("own pose": 656/657 for the people, 659 for the
  hunters).
- **Not yet checked:** a play test of these fixes.

## 2026-12-20: The fourth play test (the lag, talking to the air, the nod, walls)

The owner played d3a93b6: "Lag still exists badly with other hunters.
Noticed a single npc talking to air ... I rather they just stand silently",
"they walk thru walls like the guild school to the guildhall to get thru the
gate. Same with the market. Lets make them use the road and not uniformed",
and, of the test pictures, "3 hunters are nodding emote instead of just
standing quietly", "There is a pose that's just standing with arms crossed
with no nods".

- **Where the drawing time goes.** `PSPRECOMP_GE_PHASE_DIAG=1` splits GE
  time; the village with Lively Pokke, vblanks 7000-10000: about 6,300
  PRIMs and 31,000 vertices a vblank; vertex decode 8-11 ms (each piece of
  a person, about 5 vertices, skinned and lit on the CPU, too small for the
  parallel decoder), draw setup 3-4 ms, handing to the backend 2-4 ms, the
  display list 4-5 ms. Not GPU draw calls: a new `gpu_batches=` total on
  the `GE GPU backend:` line shows about 80 game draws merged into one
  GPU draw already. Moving small pieces into view space so more of them
  merge cut GPU draws by 15 % and changed frame time by nothing measurable
  (runs bon1/2 against boff1/2, alternated); not kept. The timings swing
  with what else runs on the machine (the same build: GE 17 to 24 ms), so
  every comparison here is alternated or run side by side.
- **People the camera cannot see are not drawn.** The villager draw is
  skipped, and an armoured hunter's body taken out of its group, when the
  person is outside a cone of 40 degrees each side of the camera's look
  (its view is about 25 at 16:9) plus a body's width, and farther than 350
  from the eye. Same seed and walk, the test camera on the plaza: GE 15.8
  ms against 17.2, 5,890 PRIMs against 6,267 (con1/con2 against
  coff1/coff2); about one person out of view there, more when the free
  camera looks away. `PSPRECOMP_MHFU_VILLAGE_CULL=0` is the control; the
  cost lines give "out of view" per vblank.
- **Armour loads while the scene loads.** Every hunter's body is built on
  the scene's first vblank (eleven in 230 ms, behind the loading screen)
  instead of one as each first walks into view (a 20-28 ms hitch each,
  up to 106 ms for four in one vblank). Decrypted DATA.BIN files are kept
  (up to 48 MB), and a file goes into guest memory in one copy, not byte
  by byte.
- **The async GE worker (`PSPRECOMP_GE_ASYNC=1`) hangs MHFU at boot**: the
  game stopped after 6 vblanks (run ga_on). Making it work is engine work.
- **What is left of the lag.** About 20 ms a vblank (GE 15-17, the game
  3.5-5) against 16.7 with the camera on the crowd. The next lever is the
  vertex decode for small skinned draws (shared code; research queue item
  7 has the numbers).
- **Talking to the air.** The people's own standing poses (656, 657) are
  talking loops with an arm out, so anyone standing alone or waiting
  talked to no one. Their stand is now 661. And a talker whose group has
  all gone (left, called away) stops after two seconds ("no one left to
  talk to, stops").
- **The nod.** Pictures of a hunter facing the camera through 27 motions
  (runs still3, still4): 659, the hunters' own pose, crosses the arms and
  nods (the head moves 30-50 a shot); 661 crosses them and only breathes
  (10-30, as 650, hands clasped). 643 and 649 are crouches; 642, 654 and
  660 move about. Everyone stands with 661; standing alone, 661 or 650;
  659 stays for listening in a conversation, where a nod fits.
- **Walls.** `PSPRECOMP_MHFU_VILLAGE_WALL_DUMP=file` writes the village's
  floor and wall triangles. The school route's points (the hunter's own
  walk) sat in pockets closed by walls, and four of its legs went through
  them; the store front (7) and the spot before the counter (12) were
  behind the store's front wall, and customers stood 23 inside the
  counter. Measured on walkers' steps 10 vblanks apart: 14 of 297 went
  through a wall (con1). Now the school route is the open way down the
  road (walked by the hunter in run roadwalk; pictures show the dirt
  road, then grass by the houses), 7 and 12 stand in front of the wall,
  customers 47 in front of the counter, and the gate street's points 45
  further from the wall north of it. paths1 (before the gate street
  move): 6 of 216, all on the gate street; paths2 (45 south): 2 of 171,
  at the wall's corner; paths3 (80 south): 0 of 171.
- **Not one line each.** A walker's lane now moves by up to 10 either way
  on every leg.
- **Tests.** The village test's walk ended by the old store front, where
  the opening pair chats (node 7): it now ends by the new one. village_return
  frees 11 bodies, not 5 (every hunter's body is built at the start).
- **Not yet checked:** a play test of all this.

## 2026-12-21: Where the village's roads are (a ground map)

The owner, after the wall fixes: "look at the visible map too? See where
roads actually are?". The wall dump says where people cannot go, not where
the road is.

- **Pictures looking down.** `PSPRECOMP_LOOK_FILE` with a pitch of 0.03 a
  vblank for 60 vblanks tilts the village camera to its steepest (1.15 rad);
  `PSPRECOMP_MHFU_CAMERA_ZOOM=1.6`, `..._FOLLOW=0` and `..._SMOOTH=0` keep
  the hunter at the same spot of the picture, its feet at about (710, 485)
  of 1440x816. The game's camera (the `[mhfu] pos frame` line gives eye
  and target) looks toward -x, -z in the village, so down in a picture is
  toward +x, +z.
- **The sweep.** The hunter walked every spot 160 apart that keeps 45 from
  the walls (a path over the wall dump, greedy nearest; 650 spots, some
  past the walkable ground, skipped after "stuck"), with a picture every 24
  vblanks (run groundsweep, 1,650 pictures, 44,500 vblanks). The colour in
  a ring of 45-115 pixels round the feet, read as dirt (brown or grey),
  grass (green) or snow (white), drawn at the hunter's place, is the map.
- **What it showed.** The gate road is one straight dirt diagonal from the
  departure zone's edge to the plaza's corner; the street's old points
  1-3 were on snow and grass east of it. The way to the Training School is
  a wide dirt road along the cliff fence, from the gate road by the bonfire
  and from the plaza; the old school route (both the hunter's own walk and
  the first wall fix) ran on the snow by the houses. The plaza and the
  market are dirt; the plaza's south part is snow, open ground. Pictures at
  six spots of the new routes all show the hunter on the dirt road.
- **The routes now.** Gate road 0-6 evenly along the diagonal; school road
  22-28 along the dirt road, joined at 4 (by the bonfire) and 11 (plaza).
  Every link of both is on dirt and keeps 45 from the walls.

## 2026-12-21: The people's vertices, decoded faster (exactly)

The lag with Lively Pokke is the GE's CPU work. The game draws a picture
every second vblank; in the village with the extra people a picture is
about 11,800 draws, 57,000 vertices and 41,000 GE commands (`[ge-phase]`
on the vblanks that draw), and the GE took about 36 ms of it against a
33.3 ms budget that also has to hold the game (about 12 ms).

- **Census.** `PSPRECOMP_GE_DECODE_CENSUS=1` prints, at exit, per vertex
  format the draws, vertices and time in the vertex decode, a least-squares
  split into a cost per draw and per vertex, and the lights per draw. The
  people (GE vertex types 0x000B22, 0x004B22, 0x008B22, 0x00CB22, 0x001322...:
  u8 weights for 1-4 bones, s8 normal, s16 position, u16 UV, no vertex
  colour) were about 80 % of the decode, 165-200 ns a vertex, lit by 3
  directional diffuse lights (no specular, no point lights). The plain
  unlit models (0x00111A, 0x00091A) were 70 ns a vertex.
- **The fast path** (host/psp/ge_renderer.cpp, `decode_fast_skin`): for a
  draw whose vertices lie in one span checked once, the same arithmetic in
  the same order, but reading the bytes straight, and the lighting terms
  that are the same for the whole draw (the base, each light's ambient, the
  diffuse colour products: with no vertex colour the material is the
  draw's) worked out once per draw; the colour rounding inline (exactly
  lround for 0..255). `PSPRECOMP_GE_FAST_SKIN_CHECK=1` decodes every
  vertex both ways and compares the bytes: 306 million vertices, 0 differ
  (run fsk2_check); pictures byte-identical on, off and checking.
  `PSPRECOMP_GE_FAST_SKIN=0` is the control.
- **Gain** (three runs side by side, same seed, vblanks 7000-10000): vertex
  decode 6.9 ms a vblank against 11.1, GE 19.4 against 23.5 (fsk2_on
  against fsk2_off). The people's vertices 132 ns against 227, the plain
  ones 64-84 against 122-138 (these include the timers and the per-draw part).
- **What is left.** Per picture the GE still spends about 2 microseconds
  a draw outside the decode (setup, handing to the backend, the display
  list): about 23 ms of 11,800 draws.

## 2026-12-21: A line profile of the GE, and the palette hash

- **How.** `PSPRECOMP_GUEST_PROFILE=60` with `_FILE` already sampled the
  guest thread's host instruction pointer (`<file>.host.txt`). A host built
  with `-DPSPRECOMP_HOST_LINE_TABLES=ON` (line tables only; in the existing
  MHFU build only the 40-odd host files recompile, 84 s) lets
  `tools/host_lines.js` give each sample its source line and inlined
  function. A separate build folder is no shortcut: it recompiles the
  generated game, hours.
- **Found.** The single hottest line was the palette (CLUT) checksum: every
  textured draw hashed its palette window byte by byte (5 % of all samples
  in the village). `clut_window_checksum` keeps the last 8 windows with a
  copy of their bytes and reuses the value on an exact match (memcmp of the
  whole window), so the key is unchanged. Setup 4.2 to 3.0 ms a vblank, GE
  22.5 to 21.1 (three runs side by side, pe_base / pe_new / pe_new2).
- **Tried and dropped.** Writing the upload vertices in bulk (resize, then
  fill) was slower than push_back: resize first fills each vertex's
  defaults. Only the index copy became one insert.
- **Comparing pictures between sessions.** At vblanks 8000 and 9500 of the
  village run, one strip of grass at the snow's edge (y 252-313 of 1440x816,
  with a pig there sometimes) differs between runs started at different
  times or run at different speeds, even with the same exe (it follows real
  time, not vblanks); runs of the same speed started together match exactly.
  Compare with that strip masked (rows 240-330), or run the control in the
  same batch. The rest of the picture is identical.

## 2026-12-21: Drawing on its own thread (PSPRECOMP_GE_ASYNC)

A village picture alone is about 47 ms: GE 33.4, game code about 12,
present 1.7 (run solo_new). The GE runs on the game's thread in turn with
the game, so overlapping them is the biggest lever left. The worker for
that exists (shared, from the VCS port) and hung MHFU at boot. Found and
fixed so far, each only active with the switch on:

- **The frame-start wait.** sub_088597BC loops on byte 0x08A62D65 with no
  system call; the GE finish callback (0x08859768) sets it. On the PSP an
  interrupt runs the callback; with the worker it waited for a system call
  that the loop never makes. A hook on the function
  (`mhfu_hle.cpp`, `vcs::host_ge_settle_for_poll`) finishes the GE work
  and starts the callbacks first.
- **Callbacks stranded on a sleeping thread.** They were queued for the
  thread that submitted the list, which could be asleep waiting for the
  very signal. Now they run on whichever thread is running at its next
  system call, and are handed over only where they start at once.
- **A lost stall move.** If the game moved a list's stall while the worker
  was stopping at the old one, the list stayed stalled for good; it now runs
  on.
- **A callback that ran the system call again** (the stop at vblank 18,
  in the shared runtime, `src/runtime.cpp`). The hook that runs after every
  system call can start a GE callback, which resumes where the thread was
  when it returns. For a call that returns normally that was the call's stub
  (the generated thunk moves the pc to the return address only afterwards),
  so the callback resumed into the same system call a second time. MHFU took
  its lock 771 (sceKernelWaitSema from sub_088A5B50) twice and waited on
  itself. Found with semaphore waits and signals in the in-memory trace: the
  second wait came from the same return address with no signal between. The
  hook now sees the return address, and the stub comes back if it started
  nothing.

With all four, MHFU boots and plays with the switch on. Pictures are the
same as without it (0 pixels differ at vblank 1000 and 2900 of the boot,
and at 8000 and 9500 in the village). The village, three games side by
side, 1499 pictures each (run gv1):

| | median | p90 | over 33.3 ms |
|---|---|---|---|
| GE in turn | 40.8 ms | 55.2 | 90.5% |
| GE on its thread (two runs) | 37.1, 37.2 ms | 58.4, 56.5 | 82.7%, 82.9% |

The gain is smaller than the game code's whole share because the game waits
for the previous picture's GE work at the start of each frame
(sub_088597BC): only the game code between handing over a list and that
wait runs alongside.

**On by default for MHFU** (`mhfu_hle.cpp`; `PSPRECOMP_GE_ASYNC=0` turns it
off; the shared default, and Coded Arms, stay off). All 34 MHFU tests pass
with it on (sweep_async2) and off (sweep_v16); Coded Arms passes with the
runtime fix. The game alone in the village, one run after the other, 1499
pictures each:

| | median | p90 | p99 | over 33.3 ms |
|---|---|---|---|---|
| GE in turn (solo_sync) | 34.0 ms | 49.3 | 65.4 | 56.8% |
| GE on its thread (solo_async) | 29.6 ms | 46.7 | 60.8 | 22.9% |

The median is now inside the budget. With the thread on, the game's own
thread waits about 17 ms of each picture for the GE, so the GE alone sets
the pace now; further cuts have to come from the GE's own work (per draw
about 1.3 us over about 11,800 draws, per vertex about 184 ns).

A second thing besides the grass follows real time: the green ball hanging
from the rope above the market sways, so runs at different speeds catch it
at different points (vblank 9500, x 796-807, y 224-234). Runs started
together at the same speed match there exactly.

The shader compiler (D3DCOMPILER_47) is 8% of a whole village run's host
samples: the five GE shaders are compiled at start-up, every start. A disk
cache of the compiled bytecode would cut seconds off the boot.

## 2026-12-21: The hitch every 20 vblanks was the test harness's log writes

With the GE on its own thread, the slowest pictures came on a beat: every
20th vblank took about 55 ms against 27 (and every 600th more). Drawing,
the GPU and sound were ruled out each by a direct test (GPU waits logged
over 3 ms: none; sound off: the same beat). Profiling only those vblanks
(`PSPRECOMP_GUEST_PROFILE_VBLANKS=20:0:2:7000`) showed the game thread
waiting in ntdll; timing MHFU's per-vblank hook (`hooks_us` on the
frame-time line, then `PSPRECOMP_MHFU_SLOW_HOOK_DIAG` on its pieces) put
23 ms on one block: the position log, one `fprintf` every 20 vblanks.
Start-Process's redirection wrote each piece of a line through to the
disk: 20.5 ms a line, against 0.34 ms through cmd's (the play launcher's)
and 0.005 ms for one `cerr.write` of a whole line (writecost test).
run_game.ps1 now redirects through cmd. With the position log still on,
the 20th vblank is 31.1 ms against 30.0 for the others; before, 56.9.

So the owner's play (play_mhfu.cmd) never had this hitch, and every timing
run before today carried it: their p90 and p99 were worse than play. The
stack scan in the profiler named callers that were stale return addresses
left in reused stack space (run_click_navigator, then
display_window_set_gameplay); timing the blocks found the real one.

## 2026-12-21: Shaders from a cache: 8.3 s off every start

The GE backend compiled its eight shaders from HLSL at every start, the
large CloudWorks cloud march (a port from the VCS side, not drawn in MHFU)
among them: 8327 ms. `host/platform/shader_cache.hpp` keeps the compiled
bytecode next to the exe in `shader_cache\` (keyed by source, entry point,
target and flags; checked on reading) and the next start takes 3 ms.
Pictures from cached and freshly compiled shaders: 0 pixels differ. The
start-up line says which: `[dx12 ge] shaders ready in 3 ms (8 from
shader_cache, 0 compiled)`. `PSPRECOMP_SHADER_CACHE=0` compiles as before.

## 2026-12-21: Where play stands, measured without the harness's hitch

One game at a time, the drawing thread on (the default), position log off as
in play, from the trained save:

| Scene | Average | Median | p90 | p99 | Over 33.3 ms |
|---|---|---|---|---|---|
| Lively Pokke village, walking (solo_v3) | 25.7 ms | 25.4 | 29.9 | 34.2 | 1.8% |
| Big monster hunt, vblanks 12500-20000 (bigmonster_ft) | 14.7 ms | 14.2 | 19.1 | 23.8 | 0.1% |

Earlier tables in this file (29.6 ms median, 23% over) carried the log-write
hitch. Full speed is 33.3 ms a picture; the frame limiter holds it there in
play, so these are headroom.

What the drawing thread does with its time (village, sampled with
`PSPRECOMP_GUEST_PROFILE_THREAD=ge`): 12% idle, waiting for the game's next
list; about a quarter of the busy time skinning and lighting characters on
the CPU (`decode_fast_skin`, 74-89 ns a vertex with three lights); the rest
spread thin over the per-draw path (decode set-up 200-330 ns a draw, the
vertex copied into the upload format, batch merging, texture and palette
keys). Draws are small, about 13 vertices each and about 12 000 a picture,
so splitting a draw over cores would not pay; moving skinning and lighting
into the vertex shader is the large remaining saving.

## 2026-12-21: Characters skinned and lit on the GPU (PSPRECOMP_GE_GPU_SKIN)

The draws the CPU's fast skin path took (u8 weights, s8 or no normal, one
morph, directional diffuse lights or none: MHFU's people and monsters and
its plain unlit models) now go to the DX12 vertex shader `VSMainSkin` as
they are. Per draw the CPU appends one record (layout, material colour,
lighting base and terms, world matrix, the bones it uses; see
`build_gpu_skin_record`) and the draw's untouched PSP vertex records to
`skin_data`; per vertex it writes two words, the byte offsets of the record
and of the vertex. The shader reads both through a raw buffer view (the 64th
root-signature DWORD) and does decode_fast_skin's arithmetic in the same
order, `precise` so nothing is fused. Strips and fans become lists exactly
as the CPU path made them, so batches merge as before.

| Village, vblanks 7000-9600 | Average | p90 | p99 | Over 33.3 ms | Game waits on drawing |
|---|---|---|---|---|---|
| side by side, on (gs_on) | 25.4 ms | 29.7 | 41.6 | 2.8% | 19.1 ms a picture |
| side by side, off (gs_off) | 30.8 ms | 36.2 | 46.7 | 23.1% | 26.9 ms |
| alone, on (solo_v4) | 21.8 ms | 24.3 | 27.8 | 0.3% | |
| alone, before (solo_v3) | 25.7 ms | 29.9 | 34.2 | 1.8% | |

Pictures on against off at vblanks 3000, 6000, 7600, 8000 and 9500: 0, 1,
1, 0 and 1 pixel differ. Positions are exact (GPU add and multiply round
like the CPU's); the lighting's square root and division may round an ulp
apart, which can move a colour by one step.

Two things to know. The shader failed to compile at first (fxc's X4000
"potentially uninitialized" on early returns, an error under
WARNINGS_ARE_ERRORS), and the DX12 GE then stayed off without a word: the
game crawled through vblank 4120 in ten minutes and looked hung. A compile
failure now prints `[dx12 ge] shader compile failed`. And Coded Arms keeps
it off: its frame interpolation blends CPU-skinned vertices between frames,
and GPU-skinned batches have none to blend.

## 2026-12-21: Testing GPU skinning across all 34 scenes

Every scenario was run three times: GPU skinning on (the morning sweep, one
game at a time), off (`-Env PSPRECOMP_GE_GPU_SKIN=0`, tag gsoff, three at a
time) and on again (tag gson, three at a time): 78 pictures each.

| Pair | Pictures within 10 pixels |
|---|---|
| on against off | 28 |
| on against on | 29 |
| on (gson) against off | 30 |

So most differences are the game itself, not the drawing: a hunt goes
differently (elderquest's control even missed its kill in time), the fire
in the hall flickers to another frame. Four pictures differed on-vs-off
and not on-vs-on. Two (the shop's left edge, the abandon dialog's
background) differ as much between two CPU runs (this morning's against
gsoff): a villager walking past. One (village_door at 7400 and 7850) is
steady per path: both GPU runs show a red bird on the right of the window,
both CPU runs a blue bird on the left. The village's birds follow the
host's timing, and GPU skinning changes the timing. No picture showed a
character drawn wrong or missing.

Along the way the texture coordinates in `VSMainSkin` became `precise`
too: unprotected, fxc may fold the 1/128 or 1/32768 into the draw's UV
scale, and an alpha-tested edge then moves a pixel. That did not explain
the bird (it was never a UV), but it is what the CPU computes.

## 2026-12-21: Hunts got slower with GPU skinning, then much faster

The village gained, but the big-monster hunt lost: 17.0 ms a picture with
GPU skinning against 15.4 ms with it off (vblanks 12500-20000, same build).
The game's own CPU work had dropped; the time went to `present`, waiting on
the drawing (0.5 to 3.3 ms a vblank). `PSPRECOMP_GPU_DRAIN_DIAG=1` showed the
graphics card itself was only 0.2 ms slower (1.9 against 1.7 ms of GPU work
a picture), but a picture had about 1,100 batches instead of 79: the CPU was
recording 1,100 draws.

Copying the skin records from the upload heap into video memory before the
draws (reads from the upload heap cross the PCIe bus on a discrete card)
changed nothing measurable, and was not kept.

A counter on `adjacent_batch_merge_compatible` showed why. Skin batches did
merge with each other (88% of skin draws joined the one before), but 11%
followed a draw drawn the old way, and each switch starts a batch. A second
counter in front of the GPU-skin branch named those draws: their index
stream is sparse (the used vertices span more than twice the draw's count,
so there is no compact range and `contiguous_raw` is null). That was about a
quarter of a hunt's character draws, and they took the slowest path of all,
`decode_model_vertex_for_gpu` one vertex at a time.

Now such a draw's used vertices are gathered into one block (the sorted
unique indices, as the CPU fallback already lists them) and its triangles
index that block through `occurrence_remap`.

| Big-monster hunt, ms a picture | 12500-20000 | 20000-30000 | 30000-40000 |
|---|---|---|---|
| GPU skinning off (ft3) | 15.4 | 13.2 | 6.9 |
| GPU skinning, before the gather (ft2) | 17.0 | 17.0 | 10.5 |
| GPU skinning with the gather (ft5) | 10.0 | 9.4 | 6.0 |

Batches a picture are back to 74, GPU work is 1.5 ms, and the scenario
finishes in 160 s instead of about 250 s.

The village, one game, vblanks 7000-10000: 16.0 ms a picture (median 15.9,
p99 20.7, none over 33.3 ms), against 21.8 ms before the gather and 25.7 ms
this morning. The 34-scene sweep passes (34/34) and takes 17 minutes
instead of 22. `PSPRECOMP_GE_GPU_SKIN_SPARSE=0` leaves sparse draws on the
CPU, for an A/B.

One picture changed for good: quest1 at vblank 27900, 252,188 pixels, small
colour steps across every textured surface, edges and the hunter's pose
exact. It was steady (gather on: the same picture every run; off: the old
picture every run), so it had to be explained. The fast-skin checker
(`PSPRECOMP_GE_FAST_SKIN_CHECK=1`, extended for the test to sparse draws)
found the CPU's fast math equal to the generic decoder on all 420 million
vertices. Gathering only the lit or only the unlit sparse draws each gave
the old picture exactly; only both together, the fastest run, gave the new
one. And the gather run slowed by `PSPRECOMP_GPU_DRAIN_DIAG=1` gave the old
picture to the pixel. Same drawing code, other speed, other picture: the
game's lighting at that moment follows host time, like the village's
birds. The control the rule asks for is that slowed run.

## 2026-12-21: Hitches, and textures placed in shared heaps

With averages at half the budget, the next thing a player feels is a single
slow picture. A survey ran every scenario with `PSPRECOMP_FRAME_TIME_DIAG=1`,
two games at a time, and counted pictures (vblank pairs) over 33.4 ms that
were not within 30 vblanks of a file read. Two traps on the way: half of all
vblanks draw nothing (`ge_calls=0`), so that is no sign of loading; and the
harness's own screenshots cost about 50 ms each, two vblanks after every
`ShotAt` point, so those windows are left out.

What it found: most scenes have a handful of slow pictures. aimbow (228) and
elderquest (191) had many more, in stretches, but those two ran side by side
in the survey: aimbow alone (with committed textures, as then) is 5.0 ms a
vblank over the same stretch and has 2 slow pictures. Two games at once is
fine for averages, not for counting hitches. What did repeat: the three hall
scenes share one large spike, the first picture of the Gathering Hall
(vblank 6091), 116-179 ms, all of it on the drawing thread.

That spike was 31 new textures. Each was a committed resource of its own,
and on this machine (laptop RX 6800M) `CreateCommittedResource` costs about
2 ms a texture, with or without `D3D12_HEAP_FLAG_CREATE_NOT_ZEROED`: 62 ms
for the hall, 108 ms for the 54 textures entering the village. A placed
resource in an existing heap costs about 60 us. Textures now live in 64 MB
heaps (`ALLOW_ONLY_NON_RT_DS_TEXTURES`, 4 KB alignment when the texture
allows it, first fit over a free list merged with its neighbours); the first
heap is made at start-up, a block freed by an evicted texture is reused only
after every frame that could sample it has passed its fence (as the SRV
slots already were), and a placed texture gets an aliasing barrier before
its first copy. `PSPRECOMP_DX12_TEXTURE_HEAPS=0` goes back to committed
textures.

| Village, one game, two runs each | Average | p99 | Worst picture of the run |
|---|---|---|---|
| committed textures | 16.5, 16.3 ms | 21.9, 21.3 | 198, 199 ms (entering the village) |
| texture heaps | 16.3, 16.4 ms | 21.2, 20.9 | 91, 83 ms |

The hall's first picture: 116 ms before, 31-57 ms with the heaps. What is
left there is mostly decoding the new textures: the drawing thread waits on
the worker pool (`RowWorkerPool::run`), and waking sleeping workers costs
more than the decode. `PSPRECOMP_GE_PARALLEL_TEXTURE_DECODE=0` brought the
hall's first picture to 15-26 ms, but the village averaged a little slower
with it in one pair of runs (18.5 against 17.4 ms, within this machine's
run-to-run noise of about 1 ms), so it stays on for now.

MHFU 34/34 with the heaps (sweep tag heaps); the only pictures that moved are quest1's two timing pictures. Coded Arms boot, training, real save PASS.

## 2026-12-21: Worker threads that were not needed went back to sleep

The rest of the hall's first picture was texture decoding on the worker
pool (`RowWorkerPool`), slower than decoding on one thread. Each batch
wakes every parked worker (`atomic::notify_all`, 15 workers on the Ryzen 9
5980HX's 16 threads) though a texture uses only some of them, and every
woken worker then spun about a millisecond or more (`kWorkerSpins`) before
parking again: fifteen spinning threads took the cores the participants and
the GE thread needed. Now a worker that was not part of the batch parks at
once; participants still spin, to stay ready for the next texture.
`PSPRECOMP_POOL_IDLE_SPIN=1` restores the old spin.

| Hall, one game, two runs each | First picture of the hall | Hall average a vblank |
|---|---|---|
| idle workers spin (before) | 66, 46 ms | 6.32, 6.29 ms |
| idle workers park (now) | 24, 24 ms | 7.76, 6.89 ms |
| one thread (`PSPRECOMP_GE_PARALLEL_TEXTURE_DECODE=0`) | 25, 20 ms | 6.70, 6.27 ms |

The village, two runs each: average 16.9, 17.8 ms against 17.0, 16.8 ms
before (this machine's noise is about 1 ms); p99 23.8, 25.7 against 21.5,
22.5, higher in both runs; worst picture 112-114 against 92-128 ms. Another
project's test games may have been running then. Rerun with nothing else
running, alternating, two runs each:

| Quiet machine | Village average | Village p99 | Village worst | Hall first picture |
|---|---|---|---|---|
| idle workers spin (before) | 15.7, 16.1 ms | 20.3, 21.3 | 93, 95 ms | 29, 33 ms |
| idle workers park (now) | 15.6, 16.1 ms | 20.1, 23.5 | 84, 92 ms | 15, 16 ms |

The village is the same within noise (one p99 apart, one equal); the hall's
first picture is half. Kept, with the switch to undo it.

MHFU 34/34 (sweep tag pool); the only stable picture that moved is quest1 27900, the known timing picture. Coded Arms boot, training, real save PASS.

## 2026-12-21: Taking in the research branch; a picture that follows the build

Opus reviewed and merged the research agent's fixes in three steps
(8a66e41, 4a4b685, 6631146): the overlay dispatch fix, the TEXFLUSH texture
fix, and the code generator's vsocp, vcrs.t, vdet.p and signed madd. MHFU
main was regenerated with the new generator: unit 0000 (11 madd sites) and
unit 0004 (vsocp in the atan helper the Boomerang's pitch uses) changed,
nothing else. The previous generated main is kept outside the repository.

**Speed.** The overlay fix moved the game thread's own time within noise.
The texture fix, timed by alternating the exe from before and after on the
same machine: village 16.9, 17.1 ms against 17.1, 17.4 ms. Reading whole
textures instead of 16 samples of 64 bytes made no difference (village
17.3, 17.6 against 17.1, 17.3 ms; a temporary switch, removed). A first
comparison against earlier runs looked like 0.5 ms lost, but the machine
was busier than earlier in the day: compare builds alternately, not against
yesterday's numbers.

**A picture that follows the build.** All 34 scenes passed; livingworld_save
12090 had changed: a small flying creature above a tree was there in every
run of the new build and in none of the old. Swapping the regenerated files
back one at a time pinned it to unit 0000, the madd unit. But printing from
every madd site showed none of them runs in that scene, and that printing
build, whose game code does exactly the same, brought the old picture back.
So the creature follows the build, not the madd code, most likely through
timing (not measured): stable within one build, flipping between builds. A
picture that repeats across runs of one build is not proof of a real change:
the control is a build with an inert change.

MHFU 34/34 on the merged build. Coded Arms boot, training, real save PASS.

## 2026-12-21: The town maps all the way round

The free camera turns to sides of the town maps the game's fixed cameras
never faced, and those were never built. A full turn on the spot in each
(the look file, nine pictures) showed:

- **Village:** the sky (mesh 0) is a cone over the village with an apex and
  rim columns, but only over 159 degrees. On the rest the cloud ring (pack
  part 2, all the way round) was blended over plain black: a dark storm with
  a hard vertical edge.
- **Hunter's house** (meshes 18-21 of the village model, drawn from a record
  of its own at 0x09D63960): no wall on the camera's side (+x), and the walls
  beside it stop short.
- **Guild Hall** (record 0x09D63AE0): no front (+z), no roof over the last
  400 units, side walls that stop early.

**The fix** (`host/mhfu_map_look.cpp`, on by default,
`PSPRECOMP_MHFU_MAP_LOOK=0` turns it off). As a stage loads, its record is
pointed at a bigger copy of the model with groups added, all in the maps' own
materials: the rest of the sky between its two end columns; a wall with a
door in the house; a front with the doorway the carpet runs out of, the
landscape behind it, the roof's last strip and the side walls' ends in the
hall. Nothing of the game's is moved or removed. With a village layout set,
the editor's rebuild takes the sky groups in instead.

**What went wrong on the way:**

- **Culling does nothing.** The game draws these maps with culling off, and
  the renderer's GPU path ignores the CULL command anyway
  (`gpu_hardware_cull_enabled`). The game's camera stands outside both rooms,
  so one-sided walls still covered its view. Now each block carries its own
  plane and the room's, and `face_pieces` empties the PRIM of those the eye
  is behind, once per vblank. Only the free camera sees them.
- **Positions end at the model's scale.** They are s16 times the scale: the
  landscape meant for z 6264 was clamped to 6057, in front of the hall's
  camera, and filled the screen. A position out of range is now logged, which
  at once caught the sky's far side too (69083 against 58921).
- **Only the normal view showed it.** The full turn looked nearly right while
  the hall's ordinary picture was covered completely. Check the view everyone
  has, not only the one being fixed.
- **Counting drawn pieces found a bug pictures hid**: "11 of 12" was a door
  post turned edge-on.
- The sky texture is a panorama in two rows; where the path changes rows
  matters. The best column (0.578 in both) differs by 8 levels at worst, the
  place first copied from the game by 26, a visible line.

**Checks.** The game's own views, two runs on against two off, counting only
pixels steady within each pair: village 0, house 0 in nine pictures each. The
hall differs by 6-495 pixels, in the area of its fires and people, and by a
brightness step in the one picture taken during the fade-in. `village_orbit`
and `hall_orbit` check the pieces (0 of 8 from the game's eye, 8 of 8
inside); `hall_orbit` fails with the switch off. MHFU 34/34. No shared code
changed, so Coded Arms was not run. Speed over a full turn, alternating on
and off, one game at a time (average `frame_us` a vblank): village 6.42, 6.58,
6.49 ms against 6.27, 6.55, 6.62; hall 9.05, 9.37 against 9.16, 8.71. Within
the spread of single runs.

**Still there:** as the eye swings out through the hall's front, the new
walls go at once and black shows where the roof ends, as in the game's own
view. Creatures can still stand in front of the lens (the eye only avoids the
map). In the village a full turn was photographed at three spots: the
hunter's start, his door, and beside his house. By the house the turn
showed backs that were never built, with sky through them where it was black
(closed on 2026-12-22, see "The backs of Pokke's houses").

**How common the unbuilt backs were:** a first count from 43 grid spots said
6.8% of the picture; the better one is in the next entry (4.0%, from places
the hunter can really stand).

## The backs of Pokke's houses (2026-12-22)

The owner said to close them. Only added pieces: nothing of the game's own is
moved, hidden or removed.

**What was there.** Each house is one roof slope, the long wall under it and
one gable; the cliff under the hunter's house stops at a cut edge, and the
rock by the steps has no west face.

**What is added** (`host/mhfu_house_backs.cpp`, 43 groups, 1601 triangles,
about 25 ms once as the village loads): the built side of each house mirrored
over its ridge (hunter's house and its dormer, both shops, four Guild houses,
porch, tower), the hunter's house's gable wall stretched over its missing
sides, a wall in its doorway, the cliff carried on round to the hill, the
rock's face, and the snow between. In the materials and textures that are
there. The shapes come from the game's own model at run time; the source has
only ridge lines, corners and the cliff's outline.

**When it is drawn.** Only while the free camera is turned, tilted or zoomed
from the game's view (mark "BACK", `town_view`), and never from
behind (the planes of the entry above). The camera stops at them too
(`map_look_walls`). At some spots by the shops a piece of roof comes into
view as the turn starts; it fades in (the next entry).

**Mistakes on the way.**

- "Is this triangle there already?" was asked of its centre only. A long snow
  strip on an eave plank crossed the new roof just there, and left a
  triangular hole. Now the material and all three corners must agree.
- The game's slopes reach a little past the ridge. Mirrored, those bits came
  out on the good side, as a loose plate at the shop's eaves. They are left out.
- Two shops have planks where the new slope goes, so it is raised over them,
  and sky showed under its front edge until a strip closed that.
- The gable wall that is copied stops 30 units short at each side, behind its
  corner posts, so each copy left a strip of sky at the corner. It is pulled
  out to the corners, and a board joins the hunter's house's leaning post.
  Only turns at three spots showed it; the count from the model did not.
- Looking for overlaps against every triangle took 195 ms of the load; a box
  test first made it 25.

**Checks.**

- The game's own view, on against off: at the start spot, nine pictures each:
  one run matched to within 24 levels everywhere, the others differ in
  0.02-0.18% of the pixels, all inside the box where a villager moves (off
  against off: 0.01-0.21%, the same box).
- From the model, at all 2174 places the hunter can stand: the eye's place in
  the game's own view is the same with and without the new walls, and none of
  the 8131 steps between them goes through one.
- Over 267 of those places at 24 angles, the insides of shells fill 2.2% of
  the picture instead of 4.0%, and views more than a fifth full of them fall
  from 232 to 107 of 6408. Most of what is left is the eye held close to a
  wall, porch or doorway the hunter stands against, not a missing back.
- `village_orbit` checks the pieces and fails with
  `PSPRECOMP_MHFU_MAP_LOOK=0`. MHFU 34/34 on the final build; CTest 9/9. No shared code changed, so Coded Arms was not run.
- Speed: a full turn in the square, alternating on and off, one game at a time
  (average `frame_us` a vblank): 7.29, 7.14, 7.24 ms against 7.25, 7.24,
  7.08. Within the spread of single runs.

**Not covered:** an editor layout that hides one of these houses still leaves
its back standing. Beyond the fences the village is open air, as the game
has it.

### Made to look natural (2026-12-22, later)

**The fade.** A back came in at once as a turn started. Now it fades in over
24 vblanks (0.4 s) and out again on the way back to the game's view; a cut to
or from another camera still switches it at once. The vertices' alpha is no
use for this: the alpha test drops everything under half. So each block has
room before and after its PRIM for a blend by a constant (DF/E0/E1) and the
game's own blend again, written once per vblank.

**The order matters.** With the pieces in their own houses' meshes, the
half-seen roof hid the tree and the mountain behind it, and a black sliver
showed: those are drawn later, and the roof was already in the depth buffer.
The pieces now hang on mesh 14, the last one the village shows. Meshes cannot
be added (the table at +0xC), but a group names its material by a **signed**
byte from its mesh's first material (0x08861950), so a group on mesh 14 can
use mesh 4's. Groups hung on 16, 17 or 18 are never seen in the village; why
was not looked into.

**Also added.** Lit rock over the nearly black end of the cliff under the
hunter's house (it stood out as a black rectangle next to the new cliff), and
snow in the corner between two of the Guild's houses, where the ground had a
hole. 43 groups, 1617 triangles.

**Mistakes on the way.**

- The first fade test compared two equal runs: the camera had swung in behind
  the walking hunter, so the view was turned long before the nudge. With
  `PSPRECOMP_MHFU_CAMERA_FOLLOW=0` it starts from the game's view.
- Three runs were made after a failed build, with the old program. The runs
  now wait for a build without errors.

**Checks.** One nudge of the camera, then held, in the square: before it, the
picture with the pieces is the same as without them, pixel for pixel; with the
fade the change is spread over seven pictures, with
`PSPRECOMP_MHFU_BACKS_FADE=0` it is there in the first. The eye's place in the
game's own view is still the same at all 2174 places, and none of the 8131
steps goes through an added wall. MHFU 34/34; `village_orbit` fails with
`PSPRECOMP_MHFU_MAP_LOOK=0`. A full turn in the square, one run each: 7.44 ms
a vblank with the pieces, 7.25 without (runs without them earlier the same day: 7.08 to 7.25).

**Not covered:** one swaying branch behind a shop's roof still goes at once
when the fade starts (it is drawn after the map). Posts can still fill the
view when the hunter stands right against a house.

## 2026-12-22: Out of a copied house at its own door

The game puts the hunter back exactly on its own door's spot, (10270, 11420),
whichever door he went in by. The editor now remembers the copy's spot he
last stood in, and when he appears within 60 of the spot it was copied from,
moves him as the copy was moved and turned (`follow_doors`,
`stage_edit_take_return`). A quest or the title in between forgets it.

- **Two objects.** The position is in the object at [0x08A62D7C] (+0x80); the
  heading (+0x1F4, and +0x320 beside it) is in the camera's followed hunter
  ([0x089CBD04] + 2692). The same offset in the first object is something
  else: writing the heading there did nothing visible.
- **On the way out the table goes first.** The next stage's overlay replaces
  the spot table while the village's model is still up, so "no table" must
  not clear the remembered door (the first try did, and never moved him).
- He appears at vblank 7573 and is moved in the same vblank, under the black
  of the fade; the game's camera follows a vblank later.

Runs (same script, copy of mesh 7 at +4500, +2000):
- doorback_new: out at (14783, 13420), walks off, goes in again and comes out
  there again. doorback_ctl (`PSPRECOMP_MHFU_VILLAGE_DOOR_BACK=0`): out at
  (10270, 11420).
- doorback_orig: in by the original door with the copy standing: out at the
  original.
- doorturn_90d, doorturn_180d: copies turned 90 and 180 degrees: at their
  doors, heading 13653 turned to 30037 and 46421, his back to the house.
- The Guild Hall in between (door_hall): from the hall he comes out at the
  hall's own village entrance (9126, 9130), the same with and without this.
- A quest in between (door_quest): back at the village's usual start
  (11088, 12121). Its control run took another path and never left on the
  quest, so that one has no valid control.

Regression `village_door` now also checks where he comes out.

## 2026-12-22: Living World, milestone 03 (time in the regions)

- **A large monster's place off screen comes from a route.** Left alone, the
  training Giadrome goes 97, 96, 100, 97, each a fixed set of points
  (run lwt_roam, 48,000 vblanks). Writing its area and position moves it, but
  the route goes on: put into area 100 it stood on area 97's points,
  (8548, 9977) and (6859, 10449), for about 750 vblanks before the game took
  it to 96 (lwm_100; 300 vblanks in lwm_96). Milestone 01's trips do the same.
  The route's own state in the object is not located.
- **The quest clock** ([0x08A62D9C] + 0x10, 30 a second) is what the regions
  run on, by the difference from vblank to vblank, so a trip, a pause or a
  new quest adds nothing.
- **Letting an animal back in** is writing its area again: a Giadrome held at
  255 from the quest's start came in as the newcomer and roamed (lwt_on).

## 2026-12-22: The lower lane

A street of homes south-east of Pokke on land of its own
(`mods/living_world/mhfu_lane.cpp`; `PSPRECOMP_MHFU_VILLAGE_LANE=1` or `lane` in a
layout). Made from numbers with the village's textures; 19,846 triangles in
14 groups, 1478 floor triangles and 636 walls, built once per load in about
40 ms offline.

**Where it can join.** The village is closed: a flood over its floor from
(10300, 11150), the hunter 15 to 60 wide, stays inside x 8350..12650,
z 8300..12400. The ledge beside the Farm Lift ends at one wall of two
triangles (x 12670, z 10810..11302). That wall is left out (the owner's
decision) and a bridge starts there; nothing else of the village's is
changed. Its invisible floor beyond x 13000 is cut (the part before the cut
stays in the same plane), so the lane can lie lower.
- lane1: over the bridge, to the lane's end and back. Control lane1c (no
  lane): stuck at (12622, 11057).
- le_edge: walked at every side of the lane (rail, yard, hill, houses, both
  corners of the far end): stopped each time, never below y -260.
- le_home: into the hunter's house and out again: the lane is back.

**The village is the same.** Two runs without the lane give the same pictures
to the pixel, so a difference means something. With it (cw_lane against
cw_a): the same hunter positions throughout, and the same pictures but for the
bridge and the land at the right edge from the ledge, and a far slope over a
far mountain in one turned view by the Guild Hall (0.09%; the slope's edge has
been moved east since, not measured again). In an earlier pair (cv) the hunter
touched the opened wall, and his path differed by a unit from then on.

**The camera's zone is not a plain box.** Widened to the lane's own corner
(18467, 14310), the game still let go of the hunter at (16320, 11870): the edge
from the village's corner to ours is a slant. It is taken 6500 past the lane
both ways, and only while the hunter is past x 12900, so that in the
village it is the game's own.

**Below the lane.** The village draws nothing below its cliffs but sky colour,
and its camera never looks there; the lane's does. Snowy slopes run from the
height of the shelf under the village (y -2750) to the mountains' feet.

**People** (`lane_people` in `mods/living_world/mhfu_village.cpp`).
- **The game keeps 20 people in the village** (the list at 0x09B23B3C). The
  plan's five hunters already fill it, and records added after them never
  show: in run lr1, with 23 records, the list held 20 and the added
  townsperson had no object. So Lively Pokke's one or two "more people" and its
  extra Felyne have not been showing in the village either. The lane's three
  take the places of three of the hunters.
- `floor_height` did not accept a floor block in mod memory, so with any
  layout that changes the floor the villagers kept their old height. It does
  now.
- Seeds 5, 8 and 11, and a long one (lhome, 27,000 vblanks): the one in the
  family home goes to the woodpile and the ore bins and back in; the two
  hunters talk in the yard, take a quest from the Elder, leave by the gate, come
  home over the bridge and go in. None got stuck.
- Villager code: about 0.55 ms a vblank while they walk, against 0.28 to 0.41
  without the lane (runs lr1 to lr3, three games at once).

**Not covered:** the doors of the lane's homes do not open; people vanish and
appear at them. The village's cliff, seen from the lane by the Farm Lift, ends
in a straight edge against the sky. Running (rather than the walk script's
pace) and the play test are the owner's.

MHFU 38/38 (sweep tag lane1).

## 2026-12-22: More than 20 people in the village

- **The limit is one list.** lobby_task keeps a scene's people at 0x09B23B3C
  (owner 0x09B23B30, count +0x5C), room for 20. The function that adds one
  (0x09ADB450) does nothing when it is full, but the caller has made the person
  and put it in object group 7 already, so it is stepped and drawn; it is only
  lost: found by no lookup, not freed when the scene changes, and not steered by
  the mod, which read the same list. Ten functions in one block of code
  (0x09ADB3C8 to 0x09ADCA08) are all that touch it.
- **People past 20 crash the game** on the way out of the village: with
  `PSPRECOMP_MHFU_VILLAGE_CROWD=20` and 34 records, going into the house ends in
  a read of 0x250 in the spawner (0x09ADB96C; scene `village_crowd`, run
  vc20). Never add records past 20 without the second list.
- **`mods/living_world/mhfu_people.cpp`** keeps whoever is past 20 on a second list and
  hooks five of them (add, step, clear, freeze, mark). The clear runs the
  game's own function over our list first, 20 at a time. The game looks for
  someone to talk to by index 0 to 19, so people the mod added change places
  between the lists: the ones nearest the hunter are on the game's.
- **Checked:** same seed and walk, 32 people against 20 with
  `PSPRECOMP_MHFU_VILLAGE_CROWD=20` and 20 with `=old` (cr_new, cr_20, cr_old).
  Into the house and out: 20 + 13 freed, 33 back (cr_home).
- **The quest loop:** two parties of two to four hunters who stay together.
  They come in by the gate, tell the Elder (done four times in five, then a
  cheer), meet, go to the store or the new smithy stop, stand about, and after
  1.5 to 4 minutes set off again for the Elder and the gate.
- **The owner on the first picture: people inside each other, one talking to no
  one.** Measured from the log (every 20 to 60 vblanks): three townsfolk
  started on one spot (0 apart); a pair 57 from the women; parties at the Elder
  stood 550 from him (now 240, where the hunter stands to talk to him); the two
  women chatted 180 apart (now 116); the last of a party at one stop kept
  talking to the others already at the next (same group, other place:
  `talks_here`); idle people kept the talking pose they are made with.
- **Keeping apart is a rule now** (`keep_apart`, after everyone moved): no two
  nearer than 56 (Felynes 42, moved aside as the game walks them). A walker
  gives way and slides round; two share it; never into a wall or off the floor.
  Same script, seed 21: 7 of 566 samples have two nearer than 40 with
  `PSPRECOMP_MHFU_VILLAGE_APART=0` (ap_off); with it 1 of 1,932 (aq_a, aq_b). Without the slide, walkers met head-on stood walking on the spot
  until they gave up (ap_a, record 19); with it none was stuck.
- **A circle met where someone stood alone** (aq_b, vblank 22480): one of the
  three found its spot taken, stopped in the middle and talked with its back to
  the others. A meeting place now counts as taken when anyone stands within 130
  of it, and a circle turns so that no spot of it is another person's
  (`place_taken`, `circle`).
- **The sides first** (the owner: "wouldn't most people hang around the sides
  and not the middle street unless it's already packed?"). Nearly every spot
  was 130 to 500 from the nearest wall. Five meeting places and ten spots for
  one, 60 to 170 from a wall, are taken first (nodes 31 to 45, each the end of
  a link, so no one's way leads through a conversation); the old ones only when
  no side is free. People standing more than 230 from a wall, the game's two
  women left out: 55% and 73% before (aq_a, aq_b), 15% and 0% after with the same
  seeds (sd_a, sd_b), and only while every side place was taken.
- What is left of "talks to no one" in the log are single samples of people
  still turning as they arrive.
- Two of a party came in at the gate in the same vblank and walked as one for
  160 vblanks (sd_b, 22730): whoever comes in now counts as standing there at
  once. A Felyne sat so that a walker was wedged between it and a talker (sd_a,
  11400): Felynes give way to villagers, sitting too.
- **Cost**, one game alone, uncapped, seed 21, vblanks 5000 to 6800: 12.6 ms a
  vblank against 10.2 with `=old` (drawing 10.0 against 8.3, the hooks 0.9
  against 0.4), 99th percentile 30 against 25 (ft_new, ft_old).
- **More villagers than hunters, each in their place** (the owner: "more
  villagers should be roaming and less hunters? And most hunters being near the
  shops and guild? ... I want it to be... authentic"). Nodes 46 to 55 are places
  by the Guild Hall and the school road; hunters use their own places 85 times
  in 100, take a quest as often in the Guild Hall as from the Elder, and
  villagers go from place to place on their own. Same seeds, before (sd_a,
  sd_c) and after (rp_a, rp_c): villagers walking 2 to 5% of the time, then 38
  to 39%; hunters standing by the shops 1 to 24%, then 50 to 60%; by the Guild
  0%, then 25 to 28%. About 10 villagers and 6 hunters are about at once.
- **36 people filled the game's own heap** (block heap, alloc 0x08859B44): it
  returned null and the village crashed as it loaded, the same read of 0x250 at
  0x09ADB96C as with the full list. The model instances (0x09ADB804) and bones
  (0x09ADB850) of people now come from mod memory and are freed through the
  heap's free hook.
- **`floor_height` found no floor by the Guild Hall and the school**: the ground
  there is strips 9400 long, and triangles over 3000 were skipped. Two
  villagers stood 17 apart, and `keep_apart` could move neither (ro_b, 23 of 743
  samples). With the limit at 12000 none stand nearer than 40 in 1,486 samples
  (rp_a, rp_c). The other half was `roam` planning three places ahead: two
  picked one place, each not yet on the way there. It plans one.

## 2026-12-22: A country round the lane

- The owner on the lane's film: "make the background look natural and not
  obviously just a map". The village's backdrop is only to the north. South,
  east and west there was bare sky and a floor of one texture.
- `mhfu_lane.cpp` now makes a valley all round (`country`), with a hillside
  under the lane, pines in clumps, and a low ridge far out, and stands four
  copies of the village's own mountains (mesh 8) round it, turned and mirrored
  so that their cut ends stand behind one another, with three bigger, paler
  ones behind. Looked at through 360 degrees from the yard, the lane's end, the
  bridge and the plaza (bh0 to bh5).
- **The model holds nothing past x 58,921** (16-bit positions by its scale).
  What is farther than 24,000 is drawn in towards the lane and made smaller by
  as much (`drawn_in`), so that it looks the same from there.
- **The village's own views stay as they were**: pieces before the game's sky
  are drawn when the eye is east of x 13300, or when the player has turned the
  camera. The walking test's follow camera counts as turned; to compare the
  game's own views, set `PSPRECOMP_MHFU_MOUSE_CAMERA=0` and
  `PSPRECOMP_MHFU_VILLAGE_ORBIT=0`. That way 27 of 29 pictures were the same to
  the pixel, and the other two (at the bridge) are why the line moved from
  12900 to 13300.
- `PSPRECOMP_SHOT_AT` dropped pictures asked for every second vblank
  (`vcs_profile.cpp`); 900 of 900 are written now, enough for a film at 30
  pictures a second in one run. Two runs joined into one film make people jump
  at the join: film in one.

## 2026-12-22: The upper street

- The owner: "I think the new map should have a 2nd floor? Since this is a
  mountain village? Then has walls to defend from monsters?" The land behind
  the lane's first row is a terrace now, 380 higher, held by a stone wall:
  a street, five homes, two stairs up, a palisade along the hill and across
  the lane's end, a barred gate, a watchtower and a great bow. The south is a
  cliff with a rail. All in `mhfu_lane.cpp` (`terrace`, `steps`, `palisade`,
  `gate`, `tower`, `ballista`). The tower's ladder and the bow cannot be used.
- **A stair is a slope to the game**: one sloped floor, with the steps drawn on
  it, and the ground under it left out, so that no point has two floors.
- **Land measured square to a bent lane folds over itself** on the inside of
  the bend: from 1,250 up, places 500 apart along the lane lay on one another,
  and two homes stood in one another (run us_h stopped at an unseen corner).
  The hill now goes up nearly one way for the whole lane (`uphill`). Checked
  offline: 2,999 floor points, none covered twice, and no two homes touching.
- **Walls hold** (run ut_h, scene `village_upper`): from the street one cannot
  step off the terrace or through the palisade.
- **Woods and foothills** (the owner on the pictures: "sudden cliff and nothing
  below", "we need more trees", "slopes and hills would also help"): the
  hillside comes up to 250 under the lane, ten hills stand between it and the
  mountains, and pines cover both. Near ones are the village's own trees (67
  or 100 triangles); from 3,000 out they are a fir of 8 (`fir`), which looks
  smudged from close by. Lower tops near the lane keep the view open. Trees by
  the rail stood in the camera's way and are gone.
- `hash(k)` gives like values for numbers in a row: a patch of the slope stayed
  bare. Number the places with a multiplied index (`pick`).
- **The village's own views:** 27 of 29 pictures the same to the pixel with and
  without the lane (go_on, go_off); the two at the bridge show its rail.
- **A red square on the ground is a sunk villager**: the game's red arrow over
  the head of one the hunter can talk to. The village's floor has a skirt out
  to its collision box, which runs on under the lane; since `floor_height`
  takes long triangles (needed by the Guild Hall) it counted, and who came out
  of an upper home stood 230 under the street (rd_on; gone with the villagers
  off, rd_off). East of x 12700 the top floor counts now. The check this
  brought, `/sunk` and `/above` in the villagers' log, found a second case:
  the two who argue on the slope east of the plaza stood 68 and 102 deep,
  being put at the plaza's height. Ours are set on the ground when first seen
  (0 of 543 samples off the floor in sl_b and in sl_c; sk_a, before: 1,086
  entries). `village_crowd` and `village_lane_people` forbid it.
- Two villagers live up there and go to the rail, the bow, the gate or the
  yard. One who stops on the lane is in the way of the walking test, as any
  villager is; `village_upper` runs without people.

## 2026-12-22: The hot spring

- The owner: "isn't Pokke village known for their hotsprings? We should make
  that. And it looking like a tourist spot with tourist shops?" The Monster
  Hunter Wiki's page on Pokke says so too, and the game has a pool of its own
  below the Guild Hall (x 7655..10105, z 9871..11223), with green water,
  steam and a small fall. The lane's ledge is widened to the south at 4,200
  along: a pool one wades into (66 deep), rocks, screens, an arch with a cloth,
  a bathhouse; three stalls and two lines of flags on the lane (`bath`,
  `stall`, `bunting` in `mhfu_lane.cpp`).
- **The water moves because it is the game's own**: the village has a second
  model (record 0x09D63B60, 20 meshes, 0x7330 bytes) with the pool: mesh 6 the
  water, 8 the steam, 5 the fall. Groups added to those meshes
  (`spring_groups`, swapped in by `map_look_vblank` while the lane is up)
  are blended and moved by the game like its own.
- **What stands south of the road hides the hunter**: the game's camera looks
  north from there, and the first stalls' awnings covered the picture (run
  hs_a). They stand on the uphill side now.
- **The village's skirt goes over the lane too, not only under it**: at the
  new ledge it is 210 higher, and with "the top floor counts" three people
  floated (run hs_b, 227 samples each; 0 of all samples in hs_c and hs_d). The
  lane's floor pieces are at most 663 long and the skirt's are longer than
  1,000: `floor_height` takes only short ones there.
- **The village's own views:** 27 of 29 the same to the pixel, as before
  (gp_on, gp_off); the two at the bridge show the lane's rail.
- Scene `village_bath`: into the pool, its far edge holds, out again; guests
  come out, soak and shop. (Here they still bathed in their winter clothes;
  see "More hot springs, visitors and clothes" below.)
- **Frame time** (run hs_ft, nothing else running, uncapped, villagers on, one
  run): along the stalls 12.6 ms a frame (p99 27.3), at the pool 13.2 (27.8);
  the plaza with the lane was 12.1 (30.2) on the build before.
- A flag pole on the verge stopped the walk of `village_upper` (run
  village_upper_hs): the poles stand 255 off the middle of the road now.

## 2026-12-22: More hot springs, visitors and clothes

- The owner: "we need more hotsprings no? ... Proper tourist area with...
  maybe a few tourists? With touristy... outfits? ... some of the stalls going
  inside another object." Now three pools (`kPools`: two on the ledge, a wide
  one on a shelf below, down a path of flat stones), a foot bath by the road,
  benches under paper parasols. A pool is 92 deep: at 66 those who sat in it
  had only their legs in the water.
- **The lane's own measure shrinks on the south side**, inside its bend: at
  1,340 off, a step along is about a third of one on the lane. Two pools set
  side by side there stood in one another; the wide one is 620 "long" to be
  some 230 to each side.
- **Clothes for villagers:** the hunters' armour goes on anybody. A record
  that copies record 8 and has an `outfit` (`kOutfits`, model numbers for
  legs, head, chest, arms, waist) is dressed by the same code as the hunters.
  Model 0 is what a hunter wears with nothing on (the game's own innerwear);
  a head below 0 is another hair (the bare hair's file plus that number).
  `PSPRECOMP_MHFU_VILLAGE_WARDROBE=1` prints every piece of armour with its
  name and models (the game's own tables), `=2` also lines up all outfits on
  the lane. Pieces that look like clothes: Hunter T-Shirt, Mafumofu,
  Maiden's, Healer, Helper, Bistro. Mizuha, Melahoa and Obituary look like
  armour from near.
- **Who:** four bathers in innerwear (homes 5 to 8), five visitors in clothes
  (homes 10 to 14) who go round the stalls, the foot bath, the benches and
  the view, and a cook at the food stall. The table-sitting motion (609) fits
  a bench 38 high and the foot bath's rim with the feet on the ground.
- The village's list of people has room for 60 now (0x600 bytes a scene; 58
  were up at once in run wd_a).
- **What stands in what** can be found from the numbers: each part's
  triangles kept apart, and an edge of one through a triangle of another
  listed by pair. All three stalls stood in a roof, the first also in the
  drying rail; now no stall, bench or flag pole meets anything. (Left: the
  trees behind the upper street reach into its roofs.)
- The hill south of the lane rose through the new shelf and buried the lower
  pool; the hill dips under it now.
- A sheet of steam that is nearly flat shows as a white line when seen along
  its edge: they were curved for a while, and are flat, thin and many since
  2026-12-29 (see "What a slow camera shows").
- **Frame time is the people, not the scenery** (uncapped, nothing else
  running, one run each; a game frame is two vblanks, 33 ms): with no
  villagers 15 ms a frame anywhere on the lane (run tr_f0). With them, 34 at
  the pools and 39 on the shelf (tr_ft): the camera's cone held half the
  village from there, the plaza included. From the lane, people more than
  6,000 off or wholly behind one of its homes (`lane_house_between`) are not
  drawn now: 23 and 29 (tr_f1). Twelve pictures of that walk against
  `PSPRECOMP_MHFU_VILLAGE_CULL=0` differ only in where people are in their
  step (cu_on, cu_off).
- **The village's own views:** 27 of 29 the same to the pixel, as before
  (gq_on, gq_off), on the build before that change, which does nothing while
  the camera is west of 12,800.

## 2026-12-22: Basins down the stairs, and a stream

- The owner: "each stairs having spring pool going downwards and it leading to
  the stream? ... While there are food stalls or other stalls around?", and
  "different ground for hotspring areas".
- **Basins** (`kCascades`, five stone ones beside each stair): the water comes
  out of a trunk in the terrace's wall and falls from one to the next. For
  the room, the first stair moved 125 east and the cottage 95 west and 80
  back.
- **The stream** (`stream_line`) crosses the road under planks and runs along
  the open side to 2,850, the lowest place on the lane, then over the ledge.
  It cannot run to the big pools: the lane rises towards them.
- **Five stalls:** the new ones sell hot spring eggs (by the first basins) and
  keepsakes (upper street). The numbers check of the section above finds no
  stall in a roof (one triangle's edge touches the red one).
- **Ground** (`grounds`): the village's own dirt laid 3 to 6 over the land,
  tinted by vertex colour (grey and wet round the springs, dark by the
  stream, as it is before stalls, doors and stairs), with the village's
  dirt-to-grass strip round each. Two sheets that meet differ in height by
  0.35 or more. A sheet laid over a stair's foot let the lowest steps
  through: it ends before them.
- **Four people sit in the basins all day.** Two faults on the way: they were
  put at the land's height, up to 215 under a basin's floor (run ca_a: 150
  samples each `/sunk`; now `lane_cascade_floor`), and they stood up again,
  because their clothes load after the sitting motion starts and set the
  standing one (cb_a: `stand#659`). `Do::Stand` now starts a post's motion
  again when it finds another.
- **Frame time** (uncapped, nothing else running, one run each, a game frame
  is two vblanks): past the stairs 18.1 ms (p99 24.2) against 19.7 (26.1)
  before; on the shelf 26.7 (35.7) against 29.1 (42.9). So no slower; one run
  each cannot show that it is faster. `PSPRECOMP_MHFU_VILLAGE_LOG=30` puts a
  spike of about 20 ms on every 30th vblank (it looks for the floor under
  everybody): leave it off when timing.
- Regression `village_springs`; the walk of `village_upper` goes up the moved
  stair.

## 2026-12-22: The great steps

- The owner, of the basins by the stairs: "I want them a lot bigger ... proper
  stair stalls along the path downwards? Those existing pools near the stairs
  could just be for the cats ... The proper ones ... heading downwards to the
  already existing pool spot".
- **The dell** (`dell`): the land south of the road now goes down 330 behind a
  stone wall (`bank`, with a rail that holds), and the three old pools lie at
  the bottom. The road, the yard and the village are as they were.
- **The way** (`kHead`, `way`, `great_steps`) has directions of its own: u down
  it, v to its open side. Four landings 312 apart, a flight of 82 down after
  each. On one side of a landing a stall, on the other a pool of about 296 by
  630, four times and more the size of a basin each way. The land is dug out
  under the pools, landings and flights, as its coarse grid came up through
  them.
- **The stream** ends at 2,725 now and feeds the first great pool: this undoes
  "it cannot run to the big pools", as these begin at the lane's lowest place.
- **People:** all go to the springs by the steps. Nine stalls (`lane_stall`),
  seven pools (`lane_in_pool`); five sit in the great pools all day.
- **Felynes in the basins** are copies of record 12 with one step, its pause
  (0x7B), and stay where they are put. Their basins' floors are 48 under the rim.
- **Two faults found on the way.** Our record array held 60, the plan came to
  exactly that, and the two Felynes that walk the plaza, added last, were
  silently left out: it holds 90 now (0x900 bytes a scene). And the bathhouse's
  roof covered the third stall: it moved 55 along and is smaller.
- **Frame time** (one run each, a game frame is two vblanks): on the second
  landing 19.7 ms (p99 25.2), on the old shelf 16.0 (20.4). The shelf was 26.7
  before; its view has changed, so the two are not the same picture.
- Regression: `village_bath` walks it all (the rail, the first pool and its far
  wall, the four flights, the wide old pool). `village_springs` looks for the
  Felynes.

## 2026-12-22: Room at the springs

- The owner, of the great steps: "too cramped no? Vendors are too close to each
  other. Same with the hot springs. We need them far apart where people could
  walk and talk and a few could stand. And the vendors... chair?", and then
  "the hot springs area should have a wall separating the street? Kinda awkward
  to have villagers see them, no?".
- **Three tiers of 560** in place of four of 312, turned to run out from the
  lane (`kAlongWay`), not along it, and the land widened for them (`south`).
  Each has a pool with a terrace one can walk all round (`terrace`), a stall
  560 from the next with some 280 of open floor before it, and a bench. What
  runs out of a pool goes along a channel, over the edge and into the next. The
  three old pools and the bathhouse stand farther apart too.
- **Keepers** have a stool behind the counter and sit; they get up when the
  player or a customer stands at the stall and sit down when they have gone.
  Two more visitors, and four pairs who walk about and stop to talk.
- **The fence** (`spring_fence`): boards 232 high from the arch along the
  first terrace and along the wall that holds up the road; the arch, with its
  cloth, is the only way in. No one looks down at the bathers from the road
  now. From the upper street one still sees over it.
- **A fence in the camera's way.** The game's camera stands on the springs'
  side of the street. A piece marked `kMarkScreen` fades (0.4 s) while the
  line from the eye to the hunter's feet goes through it (`screen_between`);
  the bathhouse is one too.
- **The cloud bank again** (first met 2026-12-19). The way's foot is 31600 from
  the middle of the turning cloud ring, and the camera there stood in its wall:
  the picture hazed over, and people and water were gone (sp_c). The wall
  is ten flat panels, 31047 out in their middles and 32645 at the corners.
  Scaling the model would move the lane's water, which is in our copy of it, so
  `push_clouds` moves the wall's own 30 corners (60 points) out with the
  camera, and only once it is within 700 of the wall. Same walk: hazed for 7400
  to 7530 before, clear after (sp_e).
  **Mistakes:** the first try did nothing, since the model's size no longer
  matched the check for the game's own; the second moved 9 points, as that
  mesh's index list is bytes, not words. Neither said so by itself: the log
  line with the count did.
- **Villager code: 5 ms less a game frame.** `floor_height` and
  `wall_distance` read the whole collision list from the game's memory on each
  call. `TriangleGrid` reads it once and keeps it in cells of 256. With and
  without the cells (`PSPRECOMP_MHFU_VILLAGE_GRID=0`), 170 of 170 lines of
  everybody's places, turns and poses are the same (gd_on, gd_off).
- **Frame time** (one run each, uncapped, a game frame is two vblanks), before
  and after that: on the second landing 26.7 ms (p99 39.2) and 21.6 (28.3), on
  the road 25.2 (36.4) and 15.6 (21.6) (tm_a, tm_b). The smaller springs were
  19.7 on their second landing: the rest is more people in the picture.
- **A route left over:** visitors still had a way from the road straight down
  the wall to the bathhouse's door. It is gone.
- Regression: `village_bath` walks round the first terrace, down, behind the
  stalls to the wide old pool, and wants 60 cloud points, a keeper who gets up
  and one who sits, and a pair that talks. It has its own button list: the
  shared one presses on from 9800, which opened a talk with whoever was near.

## 2026-12-22: Hunts nobody sees

- The owner's design: hunters' choices and hunts run in the background, and
  Pokke shows them after a load. Rules, evidence and limits are in
  [LIVING_WORLD.md](LIVING_WORLD.md), milestone 04.
- **The village already acted it out** (leaving by the gate, the Elder, a
  cheer), with dice for the times and the outcome. `follow_guild` puts the
  guild behind it: `ready_at` far off while a party is out, now when it is
  back, and the hunt starts when the last one has left.
- **Balance is found by simulating, not by feel.** 40 guilds over 200 hours
  take under two seconds. The first numbers looked right overall (71% won),
  but the test of two even hunters against an even monster gave 24 wins of
  200: armour counted twice, in how often and in how hard one is hit. Counted
  once: 119 of 200, three hunters 186, all together 72%.
- **Faults found on the way:** a hurt hunter left behind got well in the
  middle of the hunt and had a share in it (`along`); the time to leave was
  read once, at the load; after a door a pair came back one by one; at the
  first prices no one bought armour in two hours, so nothing would have
  shown.
- The village held 32 armoured bodies and reached that; 40 now (190 KB each
  of 15 MB).
- The sets of a rank are in order of rarity, so a hunter's level picks the
  part of the list and its own taste the set within it.
- **Area links:** the exits of all nine Snowy Mountains areas and of the
  Desert, from the hunt autopilot's "exits to" log lines of earlier quests.

## 2026-12-22: They talk about their lives

- The owner's idea: "I love this armor set! ... Had to pay extra", and the
  same for hunts, food and places, so that a player hears the world is alive.
  `mods/living_world/mhfu_talk.cpp` makes the lines from what is true of the speaker now
  (its set and what it cost, its last hunt and how that went, who is laid up,
  what a stall sells, the springs); `mhfu_talk` in CTest checks that each fits
  the box and is true.
- **How the game talks.** One object at 0x09B100C0: +8 open, +0x30 the text's
  address, +0x34 letters shown, +0x3C the line. 0x09A9F520(talk, line) gives
  the text and 0x09A9F580 the other word of its 8-byte entry: 2 = "Next", 1 = a
  question, 0 = the talk ends. Each vblank the line goes to the main program's
  message window, 0x0883095C(window, text, letters, kind, flag), which starts
  over when the address changes. Rows hold 22 letters, a box 7 rows; colours
  are `~C04` and the like.
- So two hooks are enough: another text for the window, and 0 instead of 2
  after the second line. The talk itself stays the game's.
- **Type 8 is not for copies.** It is the retired hunter's own welcome, eight
  pages and more (tk_i), and it is the story's. Copied hunters are type 10 now,
  the chatting women's.
- **Who is being talked to: +0x2F4 of the player's hunter** (its pointer: word
  0xC + 4 x number of the object at [0x09A4F204]). 0x09D16868, used since
  2026-12-19, only looked like it: it is whose sound played last. The speaker
  nearly always, but at a stall by the great steps it was a cat splashing in a
  basin 800 away (tk_lane3), and in the plaza a hunter's words went over
  another's (tk_l). It could have cut the talk of a shop short. Two dumps that
  agree do not say what a word means; the code that reads it does.
- A first guess was wrong: "more than 64 people, so the numbers run into the
  next area's". They do (72 records), but those are the cats, whom no list
  held. The numbering is mended all the same.
- Regressions `village_talk` (a keeper on the lane, two talks) and `hall_talk`;
  control `PSPRECOMP_MHFU_VILLAGE_TALK=0`: the game's own story.

## 2026-12-22/23: A hunter in the field

- **Building one on a quest.** The hunter builder is the main program's, so the
  village's bodies can be made there too; only lobby_task's own set-up
  (0x09AB53B0) is missing and is written by the host. A weapon:
  0x08868234(block, object, hunter), file 0xD50 + model, pieces at +0xF60. Its
  class is byte +0x1E8, its model +0x534; the class of a model is a byte at
  0x089785A8 + model. Motions of class N are file 0xD45 + N, ids from 1000,
  pointer at +0x1AC. Weapon tables: blades 0x0895A0EC (24 bytes), guns
  0x08960CBC (28 bytes); +0 model, +2 rarity.
- **Two routines write the player's weapon into every hunter object:** the gear
  refresh 0x088D66F4 (skipped for ours) and the set-up of the core class,
  0x088DCFCC. The second has to run: without it bodies lie flat in the ground. So
  it runs and the weapon is put back. A great sword that had become a sword and
  shield made the draw look for a shield (guest error at 0x00000150).
- **Common motions, by filming them** (id and id + 100 are the two halves of a
  body): 1 idle, 3 run, 201 stagger, 208 flung from behind (205 from the front), 216 up again, 402
  a meal, 406 then 407 a potion (402 was read as drinking until 2026-12-28), 620/622 cheer. With the weapon: 1001 ready, 1004 run, 1400s attacks.
  Bit 0x8 of +0x410 is "drawn". The player runs at 8.0 a vblank.
- **How a monster sees hunters.** It asks 0x088DCEBC(list, number) for four of them
  each step and keeps distance, angle and seen at +0x658, +0x698, +0x6D8.
  Answering for numbers 1 to 3 when the caller is the monsters' code is all it
  takes: it turns to our hunters and charges them (sn_a, control sn_b).
- **How a blow lands.** 0x09C41F58 goes through the live attacks
  ([0x09C190D0]+0x502C, next at +4) and four hunters; 0x09C42750 tests the
  shape against two balls of the victim (+0x4A0 x y z, +0x4B0 radius 40, and
  0x20 on); a hit goes to 0x09C43000 (books it: attack number into 16 slots at
  +0x33E, next slot +0x398; the damage) and 0x09C2C370 (what the victim does).
  Our bodies keep the balls up to date, and those two are answered by the host
  for them. +0x35E not 0 means nothing hits it.
- One wrong constant cost three runs: the hook compared the caller with the address
  of the call; the return address is 8 further. A count of zero blows in a
  long fight was the sign, a trace of the loop showed it.
- **HP 0 written by the host kills** the Giadrome, in the player's area or another:
  it falls, can be carved, and the quest is cleared (Fatalis stays the
  exception).
- **Ledges.** The party came in by an exit on a ledge 550 up and had no way down: the
  path grid needs the adapter's climb and drop. The grid (10 to 100 ms) is
  made on another thread.
- Regression `field_party`; switches `PSPRECOMP_MHFU_WORLD_FIELD` (0: off),
  `_FIELD_SEEN` (0: monsters do not see them), `_FIELD_PARTY`, `_FIELD_TEST`
  (stands a hunter somewhere and plays its motions), `_FIELD_LOG`,
  `PSPRECOMP_MHFU_SUMMON_IN`.

## 2026-12-23: Blows that count, and who was there

- **How a hunter's blow is booked on a monster:** 0x09C43558(attack, owner,
  monster, .., place record, point). What stays on the monster: damage added to
  +0x3B8 + 2 x part (int16, 9 parts), +0x285 = 2 (was hit), +0x286 the part,
  +0x3CA what hit it, +0x2F0 the attack's record, +0x394 stun. The monster's own
  step (0x09A82CA0) then takes the parts' damage off its health (its class's
  function at +0x68), flinches and breaks. So the host writes those few fields
  and leaves the rest to the game: a Giadrome flinches (motion 1030, u16 at
  +0x324) at every 80 on its one part.
- **Where a monster can be hit:** a list for each kind, pointer at 0x09BB8AB0 +
  464 x kind + 0x50, 40 bytes a place: s16 bone (-1 ends it, 125 to 127
  special), s16 1 = not a ball, s16 which hardness, s16 part, +0xC radius,
  +0x10 and +0x1C two points on the bone. Bones: [+0x190] + 592 x bone, the
  matrix at +0xD0.
- **Blood:** 0x09C7B688(monster, bone, 0, how much, point, 1; size) and
  0x09C7BCA8(monster, point, 2, how much, kind, 1; size).
- **The game gives health back.** Under 20% a monster gains 15% as it picks its
  next move (seen on the training quest's Giadrome, with the player alone too:
  bigmonster's log, 40 to 74). That is why that scene's kill comes anywhere
  from 26,000 to 31,500. A slow party never outran it (pl_g went on for 9,000
  vblanks).
- **The write watch names the wrong place** for writes of compiled code and of
  the host: the pc is the last one recorded. Here it said 0x09ABBB74, an
  unrelated look-up.
- **A bug only a scene found:** when the player changed area the party went off
  screen without the hunt going back to the background (da2d1d4): it stood still
  until they came back. `field_left` holds it now. A run whose health fell all
  the way had looked like proof, but the player had come back in it.
- Regressions `field_help`, `field_left`; control `field_help` with
  `PSPRECOMP_HUNT=` empty (the player does not fight): not told as help.
- **The unchanged views, checked by picture:** two runs with the same settings can
  differ in 24 of 29 pictures by a villager or an animal some frames on in its
  motion (chance, two sets of outcomes). Make three runs, one with the lane and
  two without, and take the better match: 27 of 29, as before.

## 2026-12-23: The other five monsters

- **Each big monster has its own overlay,** above 0x09D00000, and its list of
  places to be hit is in there (Khezu 0x09D2F970, Monoblos 0x09D2B698, Tigrex
  0x09D58DD0). Hermitaur, Blangonga and Giadrome have theirs in the quest
  overlay (0x09BC....). A limit at 0x09D00000 in `body_of` left the first three
  without a body: the hunters stood ready, were hit, and never swung.
- **The Desert by night** is the day's areas minus 94 (47 to 56 for 141 to 150),
  the camp 45 for 140: the exits are the same to the unit. **140 is the camp:**
  the guild had it as a hunting ground.
- **`PSPRECOMP_MHFU_SUMMON` can freeze a monster.** The game puts it at its own
  entry place of that area and it stays there: the Khezu in the lake of 99
  (y -236), the Monoblos under the sand of 141 (y -1000). Hermitaur and
  Blangonga come round. For the others lead the player to where they live:
  `PSPRECOMP_HUNT` with `_WARP=1 _ATTACK=0 _RANGE=900`. `_SUMMON_AFTER=N`
  waits until the player has been in the area for N vblanks.
- **Quests used** (saves): Khezu save_cleared19, Blangonga 34, Hermitaur 25 card
  8, Monoblos 36 card 6 (Battle of the Blos, night), Tigrex 50 (Absolute Power,
  night; it is met in 106 at about vblank 34,000 after the game's own entrance).
- Regression `field_monoblos`; control with the old limit: 0 blows given.
- **No way up the peak.** The exits of 97 / 106 are at y -230 and -640, the
  peak at 300: no walkable link. Hunters back from the camp stood below for good
  (fm_tigrex: health still at 1472 for 5,000 vblanks, which first looked like
  a slow fight). They now go to the nearest ground from where the monster can be
  walked to. Without a way they also looked for one at every vblank: now three
  times a second.
- `elderquest` can fail by chance: the hunt bot follows a wandering Popo past
  the scene's end (failed once in the sweep of 02:45, passed again after).
- **What varies between runs of one scene:** a big monster's full health is rolled
  by the game (Monoblos 2000, 2400 or 2800), and so is every fight. A scene must
  not hold an exact figure of it, and must leave time: `field_party` was won in
  under the 20 seconds after which the player counts as having watched.

## 2026-12-23: Arrows and bullets of hunters who are not the player

- **A shot is one of the live attacks,** in the list at [0x09C190D0]+0x502C (an
  earlier note said 0x09C19090: wrong). Fields: +0xC kind (0x18 arrow, 6
  bullet, 0x17 a melee swing), +0xD ammunition, +0xF whose kind (0 a hunter),
  +0x10 the owner, +0x15 the owner's number, +0x18 area, +0x1A id, +0x40 its
  place, +0x66 heading, +0xA0 its speed a game frame (106 to 132 units; a game
  frame is two vblanks), +0xB4 what pulls it down (arrow -1.98, bullet -0.92).
- **The game can be asked to shoot.** Bow: 0x09B652F8(_, hunter): the volley
  comes from the weapon's row (+0x4EA) and the charge (+0x60E). Gun:
  0x09B63810([0x09C190D0], hunter, ammunition (+0x55C, 0 = Normal S Lv1), bone
  0xE, 0; f12 1.0), with its flash and sound. The arrow's flight, trail and
  how it stays in the monster are then the game's.
- **An arrow looks its owner up by number, not by the pointer it holds.** As it
  sets off (return address 0x09B8D138, the attack in s3) it asks 0x088DCEBC for
  hunter +0x15. Ours have number 0, the player's, so their arrows left from the
  player: 2 of 10 hit (ar_a), 43 of 44 once that question is answered from
  +0x10 (ar_b, same script). A bullet starts from the owner's bones and was
  right from the first. The loop that tests attacks against hunters
  (0x09C41FD4) asks the same way and is left alone: with the player as the
  owner a shot never tests against the player.
- **Aim.** Once a shot moves, its speed is turned at the nearest place where the
  monster can be hit, raised by the fall on the way.
- **What it takes off** is the guild's, as for blades: the game books the hit
  (0x09C43558) with our hunter as the owner, then the part's sum is put back
  and the guild's added.
- **Motions.** Bow: 1405 draw (40 vblanks), 1415 let go (30). Guns: 1405 fire
  (52, the shot at 8), 1404 reload (124).
- Two runs never ended: `-Stop` from a `-File` call is text in PowerShell, so
  `$stop+50` made "1420050". Typed parameters since.
- Regression `field_ranged`; switches `PSPRECOMP_MHFU_FIELD_CLASS`,
  `_FIELD_SHOTS`, `_FIELD_WATCH`.

## 2026-12-23: Up a ledge and down again

The owner, on the archers' clip: "looks fine except the part where they could go
on top of the ledge without doing the animation". They slid up it.

- **The player's climb** (runs led_a, led_b; a ledge of 200): 30 (stops running),
  17 the hands on the edge, 18 the pull up (130 vblanks, 30 units on over its
  last 30), 1. With 17 the hunter's *place* is on top at once and the body hangs
  200 below it. Let go: 12 (falling), 13 (lands, 26).
- **The jump down:** 15, 5.5 a vblank and 0.17 more each, about 5 forward; the
  landing 62 (20 vblanks).
- Theirs: 17 for 24 vblanks and 18; onto a ledge under 140 a hop (15), a leap
  first above 220. 17 starts without a blend: eased in from a run the
  body stood in the air over the edge for some frames.
- One at a time at one place: two climbed inside each other.
- Regression `field_ledge` (they run over a ledge and back,
  `PSPRECOMP_MHFU_FIELD_RUN`): 12 times up, 11 down; control
  `PSPRECOMP_MHFU_FIELD_LEDGE=0` (le_f): none. A cliff that no climb leads up is
  still skipped (`climb`).

## 2026-12-23: Reading the monster's moves

Hunters in the field roll and guard (mhfu_field.cpp: `kReads`, `read_monster`,
`react`, `risky`).

**The Giadrome is a clock** (kind 77; `PSPRECOMP_MHFU_FIELD_MOVES=1`, runs mv_a
and mv_b). Its motion is the u16 at +0x324. Each attack can hit from the same
vblank after its motion begins:

| Motion | What it looks like | Hits from, to | Where |
|---|---|---|---|
| 1020 | rears up and leaps | 36 to 58 (hits seen at 50 to 54) | in front, up to 850 |
| 1022 | rears up and lunges | 34 to 100 | in front, up to 660, the body on the way |
| 1025 | a quick bite | 12 to 32 | 135 to 325, wide (1.2 rad to either side) |
| 1026 | head down, then up: a spit, by the white puff (not verified) | 68 to 92-100 | in front, 390 |

All but one of 131 attacks came out of the idle motion 1001, within 30 vblanks
of its start. That is the sign to wait for: a good hunter begins no blow then.

**The player's ways out** (`FIELD_SHOTS=1` logs the motion and +0x35E):

- Roll: motion 28 with every weapon but the lances, drawn or not, 62 vblanks,
  480 units (14 a vblank for 12, then about 6). Lance and gunlance: a hop back,
  1016, 44 vblanks, 233 units. +0x35E is 6 at its start and 0 after 12 vblanks:
  nothing hits in between.
- Guard: great sword 1412 (held in the same motion) and 1414 down; lance,
  gunlance and sword and shield 1005 up, 1006 held, 1007 down.
- The training quest dresses the player itself: `PSPRECOMP_MHFU_GEAR` does
  nothing there. Other weapons were recorded in the elder's quest (wp_gs, wp_la,
  wp_gl).

**Measuring.** One fight of 85 seconds proves nothing: with the same script
beginners were hit 19 times, then 8; masters 3, then 6. Pool several, and count
for each attack of the monster (table in LIVING_WORLD.md).

**An archer walked instead of shooting.** After each roll it went back to its
place on a ring round the monster, often 10 s away. Now it shoots from wherever
the shot is good: 24 shots in `field_ranged` instead of 10.

**Every monster is such a clock,** so nobody has to write tables (the owner did
not want to work on each of them). `mods/living_world/mhfu_moves.cpp` learns, for each move of
each monster, when its first blow comes, which move it came out of, and for 72
places round the monster (12 ways, 6 distances, seen from where the move began)
the first vblank an attack is there. One sighting is enough. Left to itself with
an empty book (`PSPRECOMP_MHFU_FIELD_BOOK=0`) it found the four attacks of the
Giadrome in the table above, with the same vblanks. The start book
(`mods/living_world/mhfu_moves.inc`) is what test runs learnt, packed by
`profiles/mhfu/tools/moves_to_inc.js`; what the player's hunts add is in
`LivingWorld/moves.txt`.

- **The shape of a live attack** is a list at +0x34 of its entry, in the format
  of a monster's body: 0x28 bytes, bone (u16), form (u16 at +2: 0 a ball, 1 a
  thick line between the two points), radius +0xC, points +0x10 and +0x1C, ends
  at bone 0xFFFF. Bone 0x7D joins two entries; 0x7E and 0x7F are no bone but the
  attack's own spot (+0x40), or the monster's when that is 0.
- **In a rage** a Khezu's moves all come at 0.77 of their time (68 to 52, 86 to 66,
  118 to 90 vblanks). The slowest is what is written; the first blow of a move
  tells how fast the monster is now, and the next ones are read by that.
- What a monster spits or throws has no place on its bones. Those are learnt from
  where they hit somebody.
- Going by which parts of the body moved, instead of the shapes, made masters roll
  4 to 16 vblanks early: 19 hits in 56 attacks against 6 in 29.

## 2026-12-23: Weapon out, weapon away

The owner saw that the hunters in the field had their weapons in the hand or on
the back from one vblank to the next. The game's own way, recorded of the player
with each class (runs dr_c0 to dr_c10, `PSPRECOMP_MHFU_FIELD_SHOTS=1`): out is
motion 1002, away 1003, away on the run a motion that depends on the weapon. The
drawn bit (0x8 at +0x410) changes on the first vblank of either; the motion
itself carries the weapon from the hand to the back.

| class | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| out, 1002 | 48 | 126 | 82 | 90 | 24 | 44 | 34 | 74 | 92 | 94 | 78 |
| away, 1003 | 62 | 122 | 76 | 94 | 48 | 68 | 54 | 68 | 80 | 94 | 86 |
| away running | 1017: 78 | 1009: 110 | 1009: 80 | 1009: 102 | 1009: 62 | 1009: 62 | 1009: 62 | 1005: 78 | 1003: 74 | 1009: 102 | 1005: 112 |

- The player goes on 60 to 80 units during 1002 and 1003, about 190 during the
  running ones.
- From motion 42 most weapons come out with a blow (1010, 1413, 1415, 1431, the
  bow's 1012); not used by the hunters yet. (42 was taken for the sprint here: it is the sharp
  turn-about, state 0x3F. The sprint is state 0x1F, and plays the run's motion 3.)
- **The bit is a state, not the motion's.** The first version set it whenever the
  motion was 1000 or more, so a hunter who was hit (201, 208, 216) had the weapon
  jump to its back and into its hand again as it got up.

**Two more faults of the reading, found against the Hermitaur** (masters were hit
as often as beginners): a hunter looked at a move only as it began, so one who
walked into it later did nothing; now it looks again every 5 vblanks. And
`village_talk` and `hall_talk` no longer name one hunt: the first checks that
what is said is a hunt that was lost, so a change of the odds does not break it.

## 2026-12-23: What hunters wear

- Rarity 1 has four full sets and no more: Leather, Chain, Hunter's, Mafumofu.
  Whether the shop sells them ready-made is not checked (no memory dump of the
  shop).
- A set is found by its chest piece's name: name, piece, mark ("Khezu Vest S").
  Marks: none low rank, S and U high, X and Z G. "Mail" is a blademaster's,
  "Vest" a gunner's cut; Leather, Chain and Mafumofu serve both.
- The tables have unfinished sets called "dummy" (chest 240, 241, 295 to 298).
  They are complete, so hunters could be given one until now.

## 2026-12-23: Weapons, hair and helmets in town

- **A weapon is drawn only with bit 0x400 of +0x614 set.** The hunter's draw
  (0x088DD26C) leaves out method +0x78 without it. The core's set-up sets it on a
  quest; a body built in the village never runs that. The host sets it, after
  0x088DAD58(object, model), how it hangs (+0x7F4), and 0x088CF210(object, byte
  +0x612), which of its parts show. In town the class's motions are not needed.
- 0x088D3F68, that method, places the weapon *and draws it*. Called from
  the host outside the draw it stopped the game with a bow (null read, runs
  hair_0; heavy bowguns got through).
- **Hair files are grey;** the colour is laid on: 0x088CEAB8(object) puts the
  one at +0x4E4 (0xBBGGRR) on the head's first material. Hairs 0 to 19 exist for
  both sexes (looked at, runs hair_0 and hair_10).
- Take the back view: from the front a bowgun was "seen" that was not there.
- Switches: `PSPRECOMP_MHFU_VILLAGE_ARMS=0` (control of `village_guild_gear`),
  `PSPRECOMP_MHFU_VILLAGE_WARDROBE=3,N` lines up hunters with hairs from N on.

## 2026-12-23: How a capture works

- **Counted** a halfword per kind from 0x09A06250, right behind the 90 of the
  kills (0x09A0619C). Kind 77 went 0 to 1 in both captures dumped, and stayed 0
  for one trapped but not caught (runs cap_j, cap_k, cap_f). The monster keeps its
  health and stays in the list; its action (+0x324) is 0x414.
- **The rule** (0x09AC7A08, 0x09AC85F8, 0x09AD8458): a Tranq Bomb adds 80 to
  +0x44C; at the limit (+0x450, a Giadrome's 100) bit 1 of +0x522 is set. Then, if
  it is trapped (+0x5F2 a Shock Trap, 5 while it holds; +0x5F0 is read as the pit)
  and its health is at most (its kind's ratio + 0.1) of the full (a Giadrome's:
  30%; less in some states), +0x521 turns to 1 and it is caught seconds later. If
  not, the bit is cleared and the drug is lost.
- **A guild hunter's blow in between woke it**, two to forty vblanks after
  +0x521 turned (cap_b1 to b3): with a party there the player could catch nothing.
  They now hold back from then on.
- Items: 74 Tranq Bomb, 78 Pitfall Trap, 79 Shock Trap, 42 Tranquilizer. The item
  bar moves with L held first, then circle: `PSPRECOMP_CTRL_STEPS` takes "A>B" for
  that. Bombs fly far: the hunt autopilot with square as its attack hits, a walk
  to a fixed spot does not.
- A fight plays out differently each run: wait for the trap's byte, not a vblank.
- Regression `field_capture`; `PSPRECOMP_MHFU_CAPTURES=0` is its control;
  `PSPRECOMP_MHFU_FIELD_LOG=0` logs trap, drug and condition.

## 2026-12-23: Names over heads, and the paper of the quest pages

- **The sheet of signs**: 256 x 256, 8 bit, swizzled, at 0x09156BA0, colours (32
  bit) at 0x09166BB0. The same in the village, the house and the hall. The quest
  paper is at (88, 96), 131 x 128; button signs in the top row; the green band of
  the hints at (224, 138). The host reads it from memory as the game runs.
- **The camera's angle** is at +0x0C of the camera block (0x089CBD04 points to
  it): the whole vertical angle in radians, 1.011 in the village, 0.930 in the
  hall. The 30.0 at +0 is not it: with that everything stood 2.05 times too far
  from the middle. Checked against the matrix of the village's own draw
  (`ge_gpu_backend_watch_model`): 245.7 up, 247.5 across, centre (240, 136).
  `camera_to_picture` (mhfu_camera.cpp) has it, with the mouse camera's turn.
- The board on the hall's wall does nothing in the game when one plays alone
  (run qb3), so square is free there. With someone standing near, square talks to
  them; the list waits 14 vblanks for 0x09B100C8 before it opens.
- **Test shots do not show what the host draws over the picture.** Take the
  window (PrintWindow, flag 3), and call SetProcessDPIAware first, or the right
  and bottom fifth are cut off.
- A change to the guild's dice changes what every seed gives. The scenes' seeds
  were found again by running mhfu_guild.cpp alone over thousands of seeds (seconds)
  instead of the game. `field_party` failed with seed 7 only because all three
  dodged every blow; seeds 8, 11 and 21 passed.

## 2026-12-23: A room more for the Guild Hall

- **The hall's floor to stand on is one flat sheet** from z 0 to 20040; only the
  invisible walls end it. The line across the way out is at z 5772 (x 3883 to
  4787), another in the dark at 6095. With those gone the hunter
  walks on, and the room needs walls but no floor of its own.
- **Its model ends at z 6057**, the most its 16 bit positions can hold (scale
  6057). Blocks beyond are written with float positions (VTYPE 0x1200119A, 20 bytes
  a vertex), in the same model; the game draws them like its own.
- **The camera** follows only inside a zone, as in the village: the record at
  *(0x09999900), its area at +0x18, four corners' x then z (x 2858 to 7464, z 2220
  to 7938). Past it the picture is fixed at (4322, 140, 6188). The zone is
  made wider only while the hunter is in the room, so in the hall it is the
  game's.
- **The way out** is a spot of the stage, record 5 at 0x09D63518 (24 bytes; type 1,
  z at +12). Moved to the new door, it leads to the village as before, and the
  next visit loads it anew. The prompt takes about 150 vblanks to come up; square
  before that does nothing (run hx1).
- **A wall between two rooms** has a face to each side, drawn only while the eye
  and the hunter are in the same room: else it stands between the two. Where the
  rooms meet, "in the hall" must be decided at the wall itself. 50 units short of it,
  a turning camera showed the wall's dark back for a few frames.
- The hall's views stay the same: ten shots of a walk through it, with and
  without the room and once more without. With and without differ by exactly as
  much as the two without (fires and people move), but for the prompt.
- The hall's furniture is laid out again from the player's own game: its triangles
  are read out of the model by the box they stand in.
- **Frame time** (runs hf1, hf0, nothing else running, one run each, uncapped): in the
  room with people eating 12.1 ms a frame (median 15.6, p99 30.4); by the quest board
  without the room 7.1 (8.1, 16.6). Not the same spot, so not the room alone.

## 2026-12-23: Fire and light in the dining room

The room's first look was even light on bare walls (the owner: "It looks boring,
no?"). What changed it: light with a place, fire, the hall's own things.

- **Which picture a piece has**: a group's material counts from its mesh's first,
  then goes through the remap table (+0x28, a byte each) to the material table
  (+0x30, 16 bytes; the texture at +8). Without the remap every piece was drawn
  with a wrong picture offline.
- **The hall's flames are not in its model**, but their pictures are in its
  textures: 26 is sixteen flames, 24 a round glow. The model record holds, at
  +0x24, a table of eight GE words for each texture (+0x28 the count, 29): TPSM,
  TBP0, TBW, TSIZE, CLUT. A block of ours copies them into its own stream, flushes
  the texture cache, adds to the picture (DF0000A2, both factors FFFFFF) without
  writing depth, and puts all back. Its corners are written once a vblank to face the eye.
- **Light by place**: each corner's colour is a dim, cool ground light and what each fire
  gives by its distance. The hall's moved furniture keeps a share of its baked light.
- **Things on a wall between two rooms** hide with it; free ones do not.
- **Felynes in the hall**: village record 12 works there, also walked by its script
  route. Its own talk (type 0x0C) has no words in the hall: a "?" that button presses did
  not close. As type 0x13 it talks, with our lines. A Felyne has no record number
  at +0x481 (one of record 10 held 5), so the two are known by where they are.
- The game shows 20 people at most: with the two Felynes two fewer hunters come in.
- **Speed** (one run each, 601 vblanks, a machine with nothing else running): 11.4 ms a vblank
  on average in the room, looking back at the hall, against 7.0 by the quest board
  with the room off; a drawn frame's list 18.9 ms at the median and 28.0 at worst,
  against 10.6 and 15.5. The limit is 33. The plainer room before it had 12.1 on
  average. The two places differ in what is in view, so this is the cost of
  standing there and not of the room alone. A frame has 16,170 draws
  there; the room adds 224 groups to the hall's model.

## 2026-12-23: The player sits in the dining room

- **Seats are spots of the stage, type 8**: records 1 to 4 of the hall's table at 0x09D63590 (24 bytes: u16
  number 0-3, u16 type, x, y 25, z, radius 75, facing 0xC001 or 0x4000), two on each side of the hall's table.
  In reach the bar reads "□ Sit Down", seated "□ Stand Up"; seated, the hunter
  holds a mug, and ○ and ✕ play drinking gestures. That is all the game's own.
- **A longer table did not work here.** The header word 0x09D63680 pointed at ours
  (seen in a RAM dump at the seat, 12 seats more), and there was no prompt. The copied houses'
  doors do work that way, but their table is in place before the village starts.
  Likely the game keeps what it found when the stage loaded; what it keeps was not looked for.
- **The records themselves are read live** (the way out moves so too), so the game's four seats go to
  the table nearest the player. A seat one of our people has, or walks
  to, gets radius 0: no prompt. Our people leave out a seat the player is within 90 of.
- Regression `hall_seat`: seated, a walk gets nowhere; stood up, it goes. Control `PSPRECOMP_MHFU_HALL_SEATS=0`.

## 2026-12-24: The last stop before a hunt

- **The Guild Hall has an item box of its own.** Spots 7 and 6 of the hall's table (0x09D63590, see
  the entry before this one) are type 7 at (5150, 4570), r 100, "□ Open Small Item Box" (as the
  house's, but Change Equipment is greyed out), and type 2 at (5412, 4459), r 200, the
  north door. Walked to on a save with no quest taken: the box's prompt and menu came, the door gave
  no prompt. The village has no box outdoors.
- **Our hunters use it.** A party done in the hall gathers by the box, each kneels
  at (5150, 4655) for 4 to 8 s (lobby motion 643; 649 looks the same from behind), then all go out by the north door
  (5412, 4440), which nothing blocks for them.
- **When to ask whether the box is free:** the first version asked as soon as a party was done, about 1,700
  vblanks before it got there in the test, and one knelt beside the player who had come to the box
  meanwhile. Now it is asked again on the spot (run `bxp`: the player stays at the box, they
  wait 3,600 vblanks behind and go without packing).
- Regression `hall_box` (`PSPRECOMP_MHFU_VILLAGE_BOX=first`: whoever comes in goes straight to the box; else it is
  minutes away). Control `=0`. Without the switch it was seen in `hall_lively` (one
  hunter, before vblank 24,000).

## 2026-12-24: The wheel never moved the item bar

The controls' leftovers: items by wheel and number keys, a modern gamepad, a
bow aimed with the mouse, menus without a green bar.

- **L and circle in one press do nothing.** The game scrolls the bar only after L has
  been held alone for 8 of its frames (a lead of 4, 8 or 12 vblanks fails, 26 works;
  Pokee's README says the same). With the weapon out the press was an attack
  (action 1405): the old wheel made the hunter swing.
- **So the slot is written.** The chosen pouch slot is the u16 at hunter +0x648; an item is on the bar
  when bit 0 of byte 1 of its 24-byte record at 0x0899D2B8 is set (both known from Pokee). Writing the
  slot during a drink still uses up the item that was started. Keys 1 to 4 use the first four
  items of the bar, each key the same item all quest; the weapon goes away first, and an attack, a
  roll or a guard calls it off (`mhfu_item_bar_rules.cpp`, unit test `mhfu_item_bar`).
- **The bow was never aimed by the mouse.** With R held the D-pad moves its line and the
  stick walks, so the aim sent through the stick (2026-12-18) was lost or walked the archer off.
  Aim is written now: heading +800 and facing +500 (u16, 65536 a turn, growing to the left), pitch the
  i8 at +1662 (34 units a step, up is +). Exact: 0.02 rad for 61 vblanks gave 12,725 units.
- **An aim starts where the camera looked before the press**: the game swings its own camera the
  moment R goes down. It turns to the view once a press, or it drifted 4 degrees a shot.
- **Gamepad**: the layout needs the triggers and both sticks, which the shared window kept to itself;
  a mapper can now ask for them (`GameplayKeys::pad`). Coded Arms does not and is as it was.
- **"[Yes] - No"** marks the answer with red letters (255, 65, 80), and shops keep the
  list with its green bar behind the question. The pointer walked that list instead, so a click on No
  did nothing. The red word is looked for first now (`host_set_menu_highlight`, second colour).
- **The item box's grid** marks a square with a frame that pulses from teal to white, so it is not looked for
  in the picture. Its cursor is a u32 at 0x09B1A988 (page * 100 + row * 10 + column), the
  same in the house and in the Guild Hall; 0x09B1A978 and 0x09B1A980 are 1 while it takes the
  buttons and 0 once the next list is open. Found by moving it (right, right, down,
  left, R: 0, 1, 2, 12, 11, 111) and comparing RAM dumps.
- **`field_ranged` failed once (9 hits of 12)** and passed three times on the same build. Its runs
  follow the clock's dice, 9 to 25 hits by the time of day; the scenario has a fixed clock now, and two
  runs gave the same 21, 20 and 20.

Regressions `item_bar`, `aim_keys`, `pad_village`, `click_no`, `box_mouse`. Controls, all failing as they
should: `PSPRECOMP_MHFU_ITEM_BAR=0`, a key file with `face_camera = off`, no right stick,
`PSPRECOMP_MHFU_MENU_ANSWER=0`, `PSPRECOMP_MHFU_BOX_MOUSE=0`.

## 2026-12-24: A mod manager

The owner's idea: "Something that we can turn on and off ... this way, it ain't hard
to know what's what". Each part of the mod had a switch, but in the launcher's
script and under names only a developer knows.

- **A file and a list.** `mods.ini` beside the executable, read before anything of the game starts
  (`install_early`), becomes the switches each part already reads once. So nothing in the parts changed, and a part
  that is off is not there at all. F3 shows the list over the game, with the mouse, the arrows or
  the gamepad (`mhfu_mods.cpp`, `mhfu_mods_panel.cpp`; rules and unit test without the game, `mhfu_mods`).
- **A change counts from the next start**, since the parts read their switch once; "Restart now" does
  it. The new game waits for the old one to end before it reads any file, and the switches the
  old one had set from the file are taken away first, or the new one would take them for the
  launcher's. Off the title screen it asks once more: unsaved play is lost.
- **A switch from outside wins** and the list says "set by launcher". Test runs read no file
  (`PSPRECOMP_MODS_FILE=0` in `run_game.ps1`), or the player's choices would change them.
- **Modern controls and the free camera are one mod.** With `PSPRECOMP_MHFU_MOUSE_CAMERA=0` alone the
  keys stopped working: the camera's vblank runs them. Off together, the PSP's own controls are back.
- **Wrong turn:** the test shots showed no list, which looked like a drawing fault. They are copied before
  the mod HUD is drawn (docs/TESTING.md says so); the window itself had to be photographed.
- **Two mods, not eight.** The first list had a line for every part. The owner, the same day: "the whole mod we did
  should just be under living world. And the new controls ... another. So just 2 mods". A mod is what
  a player calls one, not what has a switch; the parts keep theirs for tests. The backgrounds fill
  what only the free camera sees, and the lane has some too, so they are there while either mod is on.
- Regression `mods_list`. Control `PSPRECOMP_MODS_FILE=0`. Tried besides: both on (lane, people, guild and dining
  room all named in the log), both off (none of them), both turned round at the title and
  restarted; and from the PSP's controls F3 and a click turned the modern ones on again.

## 2026-12-24: MODS in the Game Menu, and a folder for each mod

The owner, of the F3 list: "Modding section should be a part of the actual Main
Menu on the start instead. And each mod is listed as active/inactive, just like
modern games. Separate folders for each mods too". The F3 list and `mods.ini`
of the two entries above are gone.

- **The Game Menu** is 0x09A61568 in demo_task: step at task + 28 (2 listens), cursor at
  [0x089CC558] + 1176, moves in 0x08A62D94, choices in 0x08A62D8C. It moves the cursor and wraps it at
  6 itself (Pokee had read this part). For a seventh line between the fourth and fifth, the
  cursor is 6 there, and the game is handed a cursor from which its own move ends right: 7 and "up"
  comes to 6, because up only looks for less than none. So the sound and the timing are the game's. The rule has a
  unit test that walks round both ways.
- **The drawing**: six calls of 0x0889198C (printer, x, y, edge, colour, text, 2, 2), 32 apart from y 70, and the green bar
  0x08831F3C. Both are wrapped and move only what this menu draws (by return address); seven lines stand 29 apart.
- **The page is made of the game's own pieces**, read from option_task: 0x088915B0 prints with a colour
  number (0 white, 3 green, 9 grey; 7 is pink), 0x08890DE8 sets the letters' size,
  0x088920A8 also takes `~B01` (cross) and `~B00` (circle) and keeps the colour of the line before,
  0x0882DCA0 draws the frame, 0x08883988 plays sound 114 (move), 115 (choose) or 20 (back).
- **The painted title** is a list of places on a sheet, 24 x 24 a letter, ended by FF FF (0x09C1B688, a list a page,
  by language). M, O, D and S are among the letters of the other titles, so "MODS" is painted by the game too.
- Being the game's own drawing, the page is in the test shots, which the F3 list never was, and the mouse works on
  it without a line of code: the pointer looks for the green bar.
- **Folders.** `mods/<id>/mod.ini` beside the executable, `active = yes` or `no`; no folder, not
  installed; no `mods` folder at all, both are made with the defaults. The keys moved to
  `mods/modern_controls/keys.ini`. The code moved to `profiles/mhfu/mods/<id>`. The shared
  host looks for Lua mods in the same `mods` folder (those with a `mod.lua`), which goes well together.
- **Going back restarts the game if something changed.** Nothing is unsaved in the Game Menu, so nobody has to be asked.
- **Wrong turn:** the first run with a test folder moved the player's own key file into it. It was put back,
  and only the player's own folder takes the old file now.

Regression `mods_menu` (mouse and keys, back, then CONTINUE into the village). Control
`PSPRECOMP_MHFU_MODS_DIR=0`, which is also what every test run has: the game's six lines where they were. By hand: OPTIONS, DOWNLOAD
and DATA INSTALL open their own screens with the seventh line there; both mods turned round and restarted; one folder missing.

## 2026-12-24: More than 20 people in the Guild Hall

- **The second list worked here already** (`mhfu_people.cpp` hooks lobby_task's functions, which the hall uses too); the hall's
  own plan stopped at 20. Eight more hunters pass through now (`PSPRECOMP_MHFU_HALL_CROWD`, 0 to 12): two parties stand
  about and talk when the player comes, the others come in later.
- **Where they stand** was read off a plan of the hall's walls (its collision triangles, from a RAM dump, drawn from above): two of
  the old meeting places lay in the walkways and one before the item box. Four new ones are out of the way: the corner by the hall,
  beside the first table, before the kitchen, and off the hearth.
- **A party that finds the board or the counter taken** talks somewhere free first. A place counts as taken in the hall
  too when one person stands there, as in the village.
- **One got stuck for 7 s** (run hc2): the way to the item box led through those reading the quest board. A
  point behind their backs is on the way now, and the direct link is gone.
- **An empty seat that would not take the player** (`hall_seat`): a party kept its seats from the moment it came in, minutes before
  its meal. It chooses the table now when it goes there.
- **Who is behind the wall is not drawn** (`mhfu_canteen_wall.hpp`): the box round a person, seen from the eye, is laid on the wall
  between the two rooms, and is hidden if no doorway or window shows any of it. Unit test: of 21,213 clear lines through an opening none is hidden.
- **Speed** was the real limit: see the next entry.
- **The hall's dice are put back** after the eight are made: they had shifted what the whole village did, and
  `village_lane_people` missed its woodpile.
- **A test that named an outfit** (`village_return`) had failed unseen since the hunters' gear changed on 2026-12-23; the commit before
  this one fails the same way. It asks for any armoured body now. A scene not run for eight commits is not known to pass.
- **Wrong turn:** the first run "out and in again" had only gone out: `n` at its end was the village's. The regression
  now asks for the hall's own number after the second way in.

## 2026-12-24: Nine draws in ten were strips that could be one

With eight more hunters the dining room's busiest view took 27 ms a picture on average, 1% of them over the 33.3 there are.
`[ge-phase]` showed why: 21,529 draws of 7 vertices each, and the cost is per draw.

- **`PSPRECOMP_GE_JOIN_CENSUS=<vblank>`** counts what stands between two draws. 91.3% were a strip straight after a strip with *nothing* between.
  The reader joined runs of triangle lists only, which VCS has; MHFU's models are strips.
- **Now a run of indexed strips (and lists among them) is one list** (`host/psp/ge_join.hpp`, `render_ge_joined`): the same
  triangles with the same corners, in order, so also the same picture. Only on the hardware-transform path, not
  for through, clear or morph draws. Shared code, on for every game; `PSPRECOMP_GE_JOIN_STRIPS=0` is the control.

| Dining room, 8 more hunters, one game, vblanks 7400-8000 | One by one | Joined |
|---|---|---|
| Draws a picture | 21,529 | 1,823 |
| Drawing work a picture (`ge_us`) | 29.5 ms | 7.3 ms |
| A vblank, average / 99th percentile | 15.7 / 37.5 ms | 8.4 / 10.8 ms |

Whole scenarios, three side by side: hunt 72 s for 126, aimbow 74 for 143, bigmonster 116 for 213, quest1 80 for 137.

- **Exact.** Unit test `ge_join`: 20,000 random runs against the single draws. Pictures: craft and three of quest1 have no pixel different.
  Others differ, and by as much between two joined runs (flames, birds and light follow real time). One did not at first: a Felyne in
  `village_orbit`, 0 pixels between two joined runs, 1,709 against the old way. Two runs of the *old* way
  then differed by 4,005 in the same place, so that is time too.
- **Lesson:** ask what stands between the draws before making each one cheaper. The work of 2026-12-21 took a draw's cost down
  by a third, five changes in all; this took away nine draws of ten.

## 2026-12-24: A photo key, and a wall that was there twice

The owner saw double walls on the shops, and asked for a key that takes a photo to point at.

**The photo key** (`host/mhfu_photo.cpp`): P saves what the renderer drew, at its full size, as a PNG, and beside it a
text file with what a picture does not say: area and position, the camera's eye and target, how far it is turned
from the game's own view, the overlays, the mods, who stands near. A photo of a fault is then also the place to go to.

- P was START on menus. The window now has one key a game can reserve (`display_window_reserve_key`, shared): it
  is no button anywhere, and START moves to O. Enter passes the title too. Coded Arms reserves none, so P stays START there.
- **The game ended with an error after a photo**: the thread that writes was still joinable at the end. The
  test had passed, since it only looked for the photo; the error was the last line of its log. Both photo tests forbid that line now.
- **Test keys held for 4 vblanks got lost** now and then. The window reads the keys every 4 ms at most, and a test
  runs a vblank in about 2. Hold them for 12.
- With Modern controls inactive the test keys did not play at all (they sat in the mod); they do now.
  The mouse does nothing on menus then, it belongs to that mod; MODS opens with the arrows and Enter.

**The double wall was ours.** `mhfu_house_backs.cpp` mirrors each house's built side to its bare one. The smithy is not
bare: it has a whole west wall of its own, and the copy stood 60 units before it. The copy is gone. The
item shop has two thirds of one; only the third by its north end is copied now, in line with the rest.

- **A hole in the smithy's new roof**, at the front corner: "is this triangle there already?" was asked before the roof is lifted
  over the planks, so triangles were left out for a surface that they then stood 24 above. It is asked after the lift now.
- **The other eight houses have none.** From the model: how much of the added upright area has a wall of the game's
  own within 130 behind it (ridge beams left out). The smithy had 61%, the item shop 37%, no other more than a few planks.
  The first version of this count gave the smithy 1%: it asked for walls facing the same way, and the game's face inward there.
  Try a check on the fault you know before believing it about the rest.
- **Lesson:** look at what the game has on a side before adding to it; the control picture with
  `PSPRECOMP_MHFU_MAP_LOOK=0` shows it at once. On 2026-12-22 the views were searched for holes only, not for things too many.

Regressions `photo` and `photo_menu`; control `PSPRECOMP_MHFU_PHOTOS_DIR=0`.

## 2026-12-24: Looking all round, and a buffer that ran over

The owner: "just look at everything [...] the papers are floating". A camera once round (12 pictures) at thirteen spots
of the hall, the village and the lane, each fault compared with the same run without our pieces.

| Seen | What it was | Now |
|---|---|---|
| Papers float before the hall's quest board | The game's own: two sheets 25 units before it, which its camera never shows from the side | They go back against the board as the camera turns, in step with the backs (`kHallNudges`); the two sheets on posts are drawn in to the posts' width |
| Two black feet in the lane's grass | Fifteen people's shadows on one spot | See below |
| The village's hills end in a straight edge, from the lane | Painted cards (mesh 10) for one view | They go on round and down, with firs (`hills()`), only with the camera turned |
| A trunk hangs over the pond; smeared rock by the farm steps | The game's, and ours (texture along the wrong axis) | On into the water; along the rock |
| Lane: pale squares and a dark line on roofs, light through the fence, grey rings on the snow | Ours | Lit by rows, a gable under the roof's curve, boards that overlap, no snow blots on snow |

**Shadows.** Each villager has a shadow object (class `0x089BDCB8`: +4/+8 the list, +0xC whose, +0x10 where), drawn by `0x09C57E08`
under bones 5 and 8 of the villager's own model, not at the object's place: moving the object alone changed nothing. Who
wears a body of ours has those bones no longer posed. `move_shadows` gives them the body's feet; hunters in armour have shadows
for the first time. Control `PSPRECOMP_MHFU_VILLAGE_SHADOWS=0`.

**The crash.** One of the camera runs stopped at vblank 5215: a read at 0x0000000C from `0x0888FD38`. It came every time, also with
today's changes taken out, and not in the builds of some days before.

- The object it wanted began with `0x2A000024`. That is no address but a GE command, bone matrix 36: a list had been written over it.
- The game builds each picture's commands in one of two buffers of 256 KB (`*0x08A62D60`, +0x198 and +0x40198; +0x80198 is where the next goes).
  About sixty places ask whether theirs still fit. The drawing of models (`0x0884C89C`) does not, and that view, with the
  crowd and the lane behind it, takes 260 KB for models and 13 for the rest.
- **Models have 1 MB a picture of their own now** (`host/mhfu_draw_room.cpp`). Moving the whole buffer would have been
  wrong: those sixty work out the room from the old place and would have drawn nothing. The game joins stretches by a jump with
  its BASE, so only the word that puts BASE back had to go before each. When even that is full a stretch is left out, the game's own way.
- The log says how much the fullest picture took: `[draw] a picture's commands: ...`.
- **Lesson:** a garbage pointer is worth reading as what it is. And turn the camera at crowded places: every test until then
  looked the game's way there.

Regressions `village_draw_room` (control `PSPRECOMP_MHFU_DRAW_ROOM=0`: the crash), and new lines in `village_lane_people`, `hall_room`, `village_orbit`.
With the game's own camera (`PSPRECOMP_MHFU_VILLAGE_ORBIT=0`) the hall's pictures with and without all this have no pixel different.

## 2026-12-24: The stalls are open

The Lower Lane's eight stalls sell. No menu of ours was needed: a villager's number (object +0x480, "Type also decides
the talk") opens the game's own. Tried on a keeper: 1 is the store (Buy, Sell, Buy to Box), 2 the shop for finished weapons and
armour, 3 the smith (Weaponcraft, Armorcraft, Decorations). Only 1 is used; 2 and 3 are there for a smith's place in the lane.

- **What a shop sells** is a list of u16 item numbers up to 0xFFFF. `0x09A7FD50` puts its address at +0x14 of the shop object
  (+4 is the villager): number 1's by progress (`0x09A802A0`, eight lists at `0x09B070A8`), number 4's, the trader with the big pack,
  by the day (`0x09A803C0`, five lists at `0x09B070D0`, the day at +0x44BD of the game's data), the hall's by `0x09A803F8`. Prices
  are the items' (24 bytes each from `0x0899D2C4`, the price first). A new list needs only its address there.
- **A stall sells what the store and, when she is in, the trader have that day and that fits its counter** (`mhfu_stalls.cpp`):
  herbs and seeds, things for a trip, meat and fish, warm food, drinks. So nothing comes earlier or cheaper than in the game.
- **The shopkeeper's news was used up.** Her talk (`0x09A98F20`: talk, villager, only looking) marks each piece of news as told
  in the player's save (bits from +0x508 of the game's data). A first talk at a stall set bit 0x13, her first meeting, and she
  would never have told it. At a stall the routine is now asked to look only. Checked with two memory dumps, before and after
  a talk: no bit changed; without the hook +0x50A went from 0 to 8.
- A keeper has number 1 only while the player is within 220 of its counter: the game finds its own people by number.
- The keeper says one thing of its own before the list, and a goodbye after it (the talk's line 2).

Regression `village_stall`: a Herb bought for 20z. Control `PSPRECOMP_MHFU_VILLAGE_STALLS=0`: the same presses only talk. The real
store, with the mod on, keeps her whole list and her first story (run sreal). All eight stalls opened by hand-made runs; Buy (to Box)
sends a Herb to the box, and Sell opens (with an empty pouch: nothing was sold).

## 2026-12-24: A smithy in the lane, and the hall's new way in

**The smithy** is the first building over the bridge (`smithy()`, one of the plan's later pockets): a workshop open to the lane with
a forge, a chimney that smokes, an anvil, and a smith whose number is 3 while the player is near. The menu is the game's.

- **His story has its own routine**, `0x09A99D28`, called like the shopkeeper's by the villager's number (the switch at
  `0x09A95E24` has one for each). The guard on hers did nothing for him: a first talk set bit 0x51 (+0x512, 1 to 3), the village
  smith's first meeting. Both only look now; two dumps show no bit changed, and with `PSPRECOMP_MHFU_VILLAGE_STALLS=0` and the
  number set by hand it still goes from 1 to 3. **Lesson:** a guard found for one villager says nothing about the next: dump again.
- **The smith's window says more than a greeting.** Our talk would have put village gossip in its place, so there only the
  greeting (the first text after the story routine is asked) and the goodbye (line 3) are ours.

Regression `village_smith`: a Buster Sword out of 3 Iron Ore and back out. Control `PSPRECOMP_MHFU_VILLAGE_STALLS=0`: only talk.

**The hall's way in** (the owner: "you teleport on the vanilla entrance... which is not the entrance anymore"). The way out had moved to
the dining room's south end, and whoever came in still stood at (4322, 5698), now the opening between the two rooms.

- Where one arrives is in lobby_task's own data, 20 bytes each (stage, x, y, z, heading), from +0xA4ECC of the image. All
  three entries for the hall (stage 85) have that one place.
- **Home from a hall quest is another place:** (5412, 4460), the quest gate, with the back to it (`hall_quest`: 1001 is
  cleared when its time is up). It is the gate one left by, so it stays. **Lesson:** I had read the table as covering this
  too and said so; the run said otherwise.
- `PSPRECOMP_CTRL_STEPS`: in `N|cond:buttons` nothing may stand before `N`; `@T&&300|...` presses from the start.
- He is moved once, when the game first puts him there: 139 before the new door, as he was before the old one, under
  the black of the fade. `PSPRECOMP_MHFU_HALL_ARRIVE=0` leaves him in the old place: there square does nothing, for the way out is not there.

Regressions `hall_room` (in twice, both times by the new door) and `hall_quest`. Scenes that walk from the old place have the switch at 0.

**`field_read` was too tight.** It failed once in a sweep with 10 hits, the limit being "fewer than ten". Six other runs gave 0 to 8 (three
masters who read the monster), the control 23 twice. The limit is 15 now.

## 2026-12-24: The Farm crash

The owner: "Pokke farm crashed the game". Every trip by the lift did, with the Living World on; no scene went there with it.

- The dining room's code (`push_flames`) reads the hall's model record at 0x09D63AE0 every vblank. That is the **stage's**
  overlay: at the Farm (stage046) other bytes stand there, 0x4604A03C came out as the model's address, and only its
  lower bound was checked. A guest read outside the RAM ends the game. All reads there are now checked against the RAM.
- lobby_task stays in while the stage changes, so "is lobby_task there?" would not have helped.
- **The report names the asker now.** The error's text only had the guest's last call (sceAudio), which had nothing to do with
  it. The first read outside prints `[guest-memory] outside at …, asked from …`: return addresses for `llvm-symbolizer --relative-address --functions -e <exe>`. It named the function at once.
- **Lesson:** an address read from an overlay's data needs both bounds and the thing's own mark before it is followed, and
  each place the player can go needs a visit with the mods on. Now visited: the Farm and back, home, the kitchen, the hall and the Training School.

Regression `village_farm`; its control is the build before the fix (five runs, all stopped).

## 2026-12-24: The village's open edges

Six photos of the owner's (the P key; the text beside each has the eye): a gap in the hills behind the pond, a bridge from nothing
to nothing, the lift's posts ending in the air over a green sheet, a shop's side wall off its corner, no rails at the drops.

- **Where the ground stops** is read from the model: `mhfu_village_ground.cpp` takes the edges of meshes 1 and 9 that only one
  triangle has, as chains with their outward side. Round them `mhfu_lane.cpp` builds rock down from the edge (`skirt`), a valley floor
  650 under it (`country`, `valley`), woods, the pond's far shore, the road past the sign and a spur of snow behind the two shops.
  All of it is added; nothing of the game's own is moved or hidden.
- **One mark for all that, `kMarkRound`:** drawn from the lane, and from the village once the camera is turned. Before, such
  pieces were stored twice, once a side. **The rails, the lift's posts and the bridge's piers are always drawn.**
- **Mod memory ran out, twice.** A village model of 9.96 MB found no room, and then *none* of the added pieces is there ("no mod
  memory for the village model"). At 4.9 MB it did fit, and run `va3` ended in the read of 0x250 at 0x09ADB96C
  as the village loaded: a person's record found no room (9.3 MB in armour, 5 in the model, of 14.75). The same run passes with the change (its control). Mod memory now has a
  second part, 0x0A400000 to 0x0B000000, where blocks of 512 KB and more go (`host/mod/mod_heap.hpp`, unit test
  `host_mod_heap`); below it is the renderer's patch scratch. **Lesson:** "it fits" is not enough; what comes after it must fit too.
- **Test cameras:** `PSPRECOMP_MHFU_VIEWS=<file>`, lines "vblank ex ey ez tx ty tz". The owner's photos can be taken again from the
  same eye. People the game's own camera does not see are left out.
- `PSPRECOMP_MHFU_ROUND=0` leaves all of it out, to compare. With the game's own camera (`PSPRECOMP_MHFU_MOUSE_CAMERA=0`), 21
  pictures on a walk through the village: on against off differs as much as two runs with it on (the crowd), but for the rails.
- **Cost:** 142,000 triangles in the added model (123,600 before). Unthrottled, with the camera turned, a vblank takes 8.1 and 8.2 ms
  against 7.5 without; loading 0.67 to 0.73 s against 0.70.
- **Photos "NOT written":** Windows' Controlled folder access keeps programs it does not know out of Documents (event 1123) until the user allows them. Not ours to fix.
- The red mark over some heads is the game's own pointer for whoever can be talked to.

**`field_capture` is a matter of luck.** It failed in the sweep and twice after it, having passed in the sweeps before. The same starts of
the hunt (`PSPRECOMP_HUNT` 12740 to 13040, six each) on the build before and on this one: 4 of 6 pass on both. One fight that
failed and one that passed came out line for line the same on both builds. Where it fails, the trap lies and the monster never steps on it.
**Lesson:** starts from 12600 to 12630 all begin at vblank 12649; six runs there were not six samples.

## 2026-12-25: The hollow

The last pockets of the owner's plan: homes, a bunkhouse, Felyne homes, a guesthouse. The plan has the bunkhouse on the village's
Hall side; there is no way out there but through a wall of the game's, which stays. All of it stands on two terraces
under the lane's first stretch, down a stair beside the bridge (`mhfu_lane.cpp`, "The hollow"; map x 12950 to 14800, z 11430 to 15430).

- **Room first.** The first layout had roofs almost touching; the land was made longer instead of the houses smaller.
- **A stair in the map's directions, not the lane's.** Built along the lane's bend it was skewed and narrow, and the hunter
  got stuck on it; then on the land's own bounding wall, which ran on under the stair. A walk with a target every
  few hundred units found both.
- **Houses that hide the player fade** (`kMarkScreen`, now with a depth: a box, not a line). The game's own camera looks from the south-east and up, so it
  stands *in* the houses at the hollow's foot. A line through a house was not enough: the roof reaches past it.
- **What fades is drawn last.** Half faded before the ground was drawn, a house kept the ground out, and one saw sky through it.
- **What the camera cannot see is left out** (`out_of_view`, `mhfu_map_look.cpp`; `PSPRECOMP_MHFU_MAP_CULL=0` draws everything). The added land was
  one piece a material, so all 169,000 triangles were drawn wherever one looked. Now it is in squares of 3000. Six views with and without it:
  the same, but for 0.003% of one. Drawing on the lane, per vblank, unthrottled: 5.7 ms before the hollow, 6.6 with it, 5.6 to 6.0 in squares.
  **Lesson:** squares of 2000 with the far country cut up as well made 2,218 pieces, and gained nothing: each piece costs too.
- **Loading:** the hollow took the lane from 0.7 to 1.1 s at the village's first load. More than half of that was `on_ground`, which asked every floor triangle
  for the height under each tuft and path. With the triangles sorted by squares: 0.35 s, and the same pictures.
- **The people come last in the list, with the dice put back** (`hollow_plan`), so that nobody else does anything different for them. In the game's own view
  the village is the same as before but for animals and people a few steps on.

Regression `village_hollow` (the walk down and up, and its people); its control is the build before.

**`elderquest` can fail by chance too.** It failed once in the sweep; then seven of seven passed on the new build and seven of seven on the one before,
and the two builds had the same few fights, to the vblank. Which one a run gets differs from run to run.

## 2026-12-25: The top street

A third terrace behind the upper street (`mhfu_lane.cpp`, `top_foot`, `top_brink`, `top_street`), for the plan's families "uphill on sheltered ground".
With it the lane has the plan's twelve family roofs, three hunters' cottages and six Felyne homes: twenty-four houses in all. One home moved
up from the upper street's crowded east end, where the third cottage stands now.

- **A step along the lane is not a step on the map up there.** The streets are laid out along the lane, which bends; 1650 units along it in the bend are 780
  of land on the top street. The first layout had two roofs in one another and a stair squeezed to 140 wide. A small script
  that turned every roof, stair and trunk into a rectangle on the map and listed what touched settled it in one go; pictures alone had not.
- **The slope at the west end** lets one round behind the first house, so the street is a loop and not a dead end. The game's own camera
  would stand in that house there: it fades (`House::fades`).
- **Grass edges on snow looked mown.** The path's and the bare ground's textures end in grass. Small snow patches along their edges, only where
  those edges are, hide it.
- **"The last house" was the bathhouse until the hollow came after it.** Its door cloth, sign and lantern had gone to a Felyne home's
  numbers, off the land, and a patch of bare ground ran up the springs' wall. No test looks at them; reading the code found it. It has a name now
  (`kBathhouse`, with a `static_assert`). **Lesson:** never take a thing in a list by its place from the end.
- **Checked:** 21 views of the village by the game's own camera are the same as before to the pixel. Drawing per vblank, the build before and this one:
  on the lane 5.4 and 5.6 ms, in the village 5.2 and 4.9.

Regression `village_top` (up, along, against the rail, down the slope and round, and its people); its control is the build before. It does not use the
buttons file, whose later presses open a talk with whoever is by.

## 2026-12-25: The cottages have their hunters

Two of the guild's parties, a pair each, live in the lane's two newer cottages (`mhfu_village.cpp`, `lodgers`, `home_to_lodge`): party 1 on the top street,
party 3 by the great bow. Nobody was added: they are four of Pokke's nine.

- **The way is long, their rest is short.** A villager walks 1.5 a vblank, so from the plaza to the top street takes about 100 s, and a party rests 120 to
  360 s between hunts. A round trip would be all they did. So at a load one of the two pairs is at its cottage and the other in the plaza, by
  turns of 20 minutes; and home from a hunt, once the Elder has heard, they go to the cottage only if 170 s or more are left.
- **The hunters before the Guild Hall are fewer for it:** with everyone at home five stand in the plaza at a load where seven did (three of party 0 and one pair).
- **Who waits needs something to do.** A meeting waits ten seconds at most; the one at the gear takes longer, so the other gave up, talked to no one and
  went in. Now it looks on for just as long.
- **They are ordinary hunters otherwise** (`home` stays 0, `lodge` says which cottage), so the plaza's rules and `parties_due` have them while they are about.
  Only while `indoors` does the director leave them alone. One laid up is in bed there; its friend is there too if the village loads in their turn or it comes
  from the hunt, else about the plaza, where the other joins it once well.
- **A plan that skips someone must still roll for them.** The pair at its cottage first took no place in the plaza and so no dice; the Guild Hall is planned
  after the village with the same dice, and two of its scenes (`hall_talk`, `hall_box`) came out different and failed. The full sweep found it, not the village's own scenes.
- **A review found what 78 passing scenes had not:** with one of a pair laid up, the other took over its partner's waiting time ("not yet") and was
  out of the door again after 3 s, every time; and one well again waited indoors for a friend who was talking in the plaza. No scene had a pair with one in
  bed. Regression `village_cottage_alone`.
- **Pictures need the player there:** from afar the village's culling does not draw them, and a camera moved on its own shows an empty yard.

Regressions `village_cottages` (at home), `village_cottage_home` (home from a hunt) and `village_cottage_alone` (one in bed); their control is the build before.

## 2026-12-25: A mouse that is a mouse

The owner clicked a language on the first screen and the choice went down one instead; and the camera "still doesn't feel like a mouse".

- **Why the click went down.** The shared navigator looks for the highlight's colour in the picture and steps the D-pad towards the pointer. The language
  screen has no highlight, but it has a green line along its edge, which was taken for one. A click on Italiano pressed Down, then Cross: French.
- **Ask the game, not the picture** (`mhfu_menu_mouse.cpp`). One function draws most lists (0x0882F580, 81 callers) and is told the window, the rows' step
  and the cursor. The shops' first menu is an arrow and slabs (0x08830FAC), moved by lobby_task's 0x09A7BF60. The language screen's choice is a word
  in its task. So the row under the pointer is known, and the presses go in right after the pad is read, one row a frame, checked against the cursor.
  The navigator took a sixth of a second a row and remains for the screens this does not know.
- **A hook on a function that waits comes back early.** The pad's reading (0x08868F50) yields half way for its system call. The hook's code after it ran before the
  pad was read, and the presses were overwritten. The start of the next call in the main loop (0x08890BBC, ra 0x0888FD70) is the place.
- **A list that is drawn does not always listen.** While the shop asks how many, its list is still there, and Down changes the number instead: moving the pointer
  over the list bought more. Who reads the pad tells them apart (0x0884FB6C's callers that frame, `ListSense`): once a list has moved under one set of
  callers, another set means it waits.
- **What a review found that the first scenes had not** (all reproduced or read in the code, all fixed): clicks passed the check above, so a double click in the
  shop answered "How many" and then "OK?"; the Game Menu and the language screen read their cursor again after the fade, so moving off a line just after
  clicking it opened another one (or, on MODS, stayed dark for good); a menu under an open one is drawn with a grey bar (colour 0x80808080 at +0x18) and took
  clicks for the one on top; blank rows on a shop's last page made the list deaf; a hover lost a click whose walk was still under way. And seen in the pictures after:
  a pointer beside a list walked the bar and turned the pages, and a click on a page arrow bought the first item. Beside the rows there is now nothing but the arrows.
- **On a hunt the game turned the view back.** The mouse's turn was put into the game's own yaw, but near a wall the game takes it an eighth of the way back
  behind the hunter each update (flag +0x89), so at the camp a full circle of mouse got the view about 35 degrees round and no further (now all 360). It had been like
  this since the mouse camera was built; no scene had asked whether the view was where the mouse had left it. The game has a better rule for the same case, for a hunter who faces along the view:
  pull the eye in before the wall (0x0888FCE4). With these controls it always does that. Regression `mouse_camera` checks the yaw to the unit.
  **Lesson:** measure the result of an input at its far end, not that it was passed on.
- **And then the eye was in his back.** A view that stays, with a wall close behind the hunter, is pulled in to 20 or 30 units from him and shows his
  shoulder blades. Found because `quest1` failed and its pictures were looked at. Below 240 units the eye now goes up to 190 over him and looks at
  the ground in front of him, on hunts only, and not in an aim: there the mouse turns the hunter and could not raise the view again (`aim_wall`). Its lowest
  camera height has the eye at 198 without any wall, so the bound goes with the distance the game wants. Only the copy that is used is changed (parent + 0 and
  + 0x10, at 0x0888D1BC): the camera's own fields (parent + 0xA0) go on from what the game made. There +0x40 is the eye as it would be
  without walls and +0x50 the hunter's shoulders; +0x10, the point looked at, is pushed on past him when the eye is pulled in, so it is not where he
  is. The mouse's tilt was held in bounds against the game's own angle each vblank, and the lifted eye ate it for good (0.71 to 0.38 past three walls): now
  only the mouse changes it, and only what is shown is held in bounds. Regression `camera_wall`.
- **`quest1` had passed by luck.** Its points led into the camp's rocks, and the turns the game gave the view there steered the walker round them. It also
  takes the point looked at for the hunter, which is wrong at a wall. Planned steps (`x99`, `g…`) use his position and pass with the hold and without.
- **A long aim lost the view.** The camera's +0x91 (follow the hunter's turn) is only for aiming a bow or bowgun (0x09A6F7B0), and a first version held it off
  as well. Its count at +0x92 then ran round, so the view followed for 4 seconds and stood still for the next 4. `aim_keys` aims for one
  second and saw nothing. It is left alone now, but for the start of an aim: there the game's recentre (0x0888E494) is held back until the hunter has
  turned to the view, which used to swing away and come back. Regression `aim_long`, ten seconds of it.
- **Scripted keys could vanish in a fast run.** The window's reading of the keyboard is kept for 4 ms, and a test run alone can pass 4 vblanks in that: `mods_menu`
  passed three wide and failed by itself, on the build from before as well (and "closed by the user" was the game starting again with a mod left switched).
  New test keys now make a new reading. In play, 4 vblanks are 66 ms.
- **A shop's "How many"** (lobby_task 0x09A7F600) has an arrow over its number and one under it: a click there is Up or Down, one on the window takes the
  number, one beside it does nothing.
- **The camera's ease.** The view eased after the mouse on purpose (2026-12-20, "weight"): a flick took 10 to 13 vblanks to arrive. Now it is there on the
  game's next frame. The swing in behind a running hunter also turned the view when the hand did not, so it is for the gamepad only. Monster Hunter: World's PC version
  had the same complaint at release (a mouse like a stick) and got mouse options in an update. What stays: the game draws 30 pictures a second, so a turn has
  30 steps a second.

Regressions `language_click` (control: the build before), `list_mouse` (control `PSPRECOMP_MHFU_MENU_MOUSE=0`) and `mouse_camera` (controls `PSPRECOMP_MHFU_MOUSE_SMOOTH=1` and
`PSPRECOMP_MHFU_CAMERA_HOLD=0`).

## 2026-12-25: The player's keys on the screen, and models that turn

The owner chose light, chunky keys in the game's own pixel style, "E as select and F as model viewer", a drag to turn the model and the wheel to zoom.

- **Where the game draws a button.** Its button pictures come from one sheet, by a few functions: a sprite (0x0882BBE8 and the coloured 0x0882A9DC), a
  code in a text (`~Bnn`: 0x08895220 queues the picture, 0x08892A88 draws them) and words ("the SELECT button", 0x08827918). `mhfu_key_caps.cpp` puts
  our own small texture in for the call and the game's back after it, so place, size, blinking and fading stay the game's. The return address says what
  the button is for there: on a hunt square is "use the item" in one place and nothing in another.
- **Drawn by us, on a grid of half pixels.** 32 x 32 cells in the place of 16 x 16. No game art is in the program. The letters come from Windows' own small
  font. The DX12 renderer masks a texture's address with 0x001FFFF0 to tell the screen's own memory, so a texture must not lie in the first MB of its 2 MB.
- **Two sets of keys.** What a key does in a menu had been fixed in the window's code (F, Enter and Space chose). Now nine `menu_` lines in keys.ini say it,
  and a key may mean one thing in the field and another in a menu. An older file gets the lines at its end, without the keys the player already
  moves with: with E, S, D, F for walking, F must not choose.
- **A gamepad brings the PSP's buttons back**, the mouse or keyboard brings the keys. Mouse motion counts only from 60 counts on: a table that shakes is not a hand.
- **Turning the model.** The shop's viewer (0x09AB5890) makes the model's place and turn afresh each picture and writes them to the skeleton's roots. Turning a
  matrix argument before that did nothing for models of several parts; turning the roots (node + 0x150) just before the bones are worked out
  (0x088640F8) turns everything and leaves nothing behind. Armour turns round where it stands. A weapon stands on its grip and swung out of the
  window, so it turns round the middle of its window.
- **The same list also asks questions.** "Buy it anyway?", the hunter's own box and the hair salon's first menu run in the same state as the lists with a model.
  There F did nothing and Esc could not leave. The test is now the game's own for whether SELECT does anything (step 6 and kind 1 in the shops; 6 and 2, or 7, at
  the smith's).
- **A key's meaning is settled as it goes down.** "No" with F led back to the list with F still held, where F opens the model, and it did. Any key whose meaning
  goes with the screen needs this.
- All from a review of the code before it was saved; every one of these was found by reading, none by the first test runs.
- What has no viewer in the game still has none: the equipment box, selling and decorations.

Regressions `key_caps` (controls `PSPRECOMP_MHFU_KEY_CAPS=0`, `PSPRECOMP_MHFU_MENU_KEYS=0`, `PSPRECOMP_MHFU_MODEL_VIEWER=0`) and `item_bar` (the keys on a hunt). With the PSP
layout the pictures are the same to the byte as the build's before. Unit test `mhfu_key_caps`.

## 2026-12-25: Saves that cannot be lost, and hunts that do not mix

From a look back over older work: ten readers on saving, the background hunters and the kind of crash the Pokke Farm had.

- **One write over the only copy.** The game keeps all three characters in one file, MHP2NDG.BIN, and the host wrote it straight over the old one. A
  crash or a cut of the power in that moment lost everyone. Now (`host/platform/safe_file.cpp`, for every game) the new file is written beside the old one,
  forced to the disk, and then takes its place; the one before stays as `.old`, and a file that is empty or all zeros is answered with it. If a write
  fails, the game is told so and the old file is as it was. Names with small letters do not show in the PSP's list of a save's files.
- **"good()" before the file is closed says little.** The last piece is written at the close: a full disk gave a whole-looking result and a cut file.
- **Our own histories carry their length and a sum** in a first line, so a file cut short is known for one, and the copy before is read. Older files
  without the line are read as they are. A file that another program holds is not "no save yet": nothing is written over it then.
- **A folder with other letters stopped the program.** `path.string()` throws when a letter is not in Windows' own code page (Ł, Ж, 狩). The program now
  asks Windows for UTF-8 (a manifest, `host/platform/utf8_paths.rc`; Windows 10 1903 and later).
- **A party was tied to a monster, not to a hunt.** It lost to the quest's Giadrome, went home, set off after a Tigrex, and the Giadrome's death was its Tigrex.
  A hunt is now known by when it began and what for.
- **The regions share the game's monster objects.** After a trip the same object is another animal: the party's wounds went onto each region's
  Giadrome in turn (240 to 83, three times). The party and its monster stay in their region now, and the background goes on with the hunt.
- **A wounded monster's health was taken for all it has**, so the party's share came off a second time at each quest's start.
- **The quest's objects are freed before its program goes.** For some seconds, through the results, the field module went on with freed motions: the
  same kind of fault as the Pokke Farm's crash. It ends at the freeing now.
- A blow too much for a guard carted a hunter twice. A party seated in the Guild Hall no longer sets off meanwhile.

A second pair of eyes on these fixes found more, all fixed the same day:

- **An old copy is only worth something if it is on the disk.** Two quick saves within seconds pushed out the last flushed copy, and a power cut could then
  take both. The old copy is renewed at most once a minute now, with a file that was flushed first.
- **A replace fails while any other program has the file open**, even one that shares it (a cloud folder, a virus scanner). The world's file was tried once
  at a quest's end, and the next quest read the older one. It is tried again each second now, and what is in memory wins over an older file.
- **Installed data is not a save**: 183 files of 2.2 to 3.6 MB. Copies are kept only for files up to 2 MB.
- **A region's dead monster still has an object** (area 255, out of the field). A party took it for theirs and slew it there. Not bound any more.
- **The hall's seats were given out at the load**, and a party that left before the player's first step in was still at the table.
- GDI's `TextOutA` does not follow a program's UTF-8 code page: the console draws with `TextOutW`.

Regressions `save_gone`, `field_dead` (control `PSPRECOMP_MHFU_FIELD_HUNTS=0`), `hall_seats`; `save_lost` (control: the build before makes a new character), `field_again` and `field_regions` (control `PSPRECOMP_MHFU_FIELD_HUNTS=0`),
`field_end` (control `PSPRECOMP_MHFU_FIELD_END=0`). Unit tests `safe_file` and `mhfu_guild`.

## 2026-12-25: Blows and the shield go where the camera looks

The owner's wish, as in Black Desert Online: attack and block in the camera's direction, not where the hunter happens to walk.

- **Two headings.** The game sets the body's facing (+0x1F4) from the hunter's (+0x320) on every frame, but for the frames where the stick turns him. Written
  alone, +0x1F4 was back at the next frame (run `a_la`). Both are written now.
- **A swing begins** when the motion changes to one of 1400 to 1499, or when the motion's clock (a float at +0x90, in frames) goes back: a lance's three
  thrusts are three times motion 1405 (at 13857, 13917 and 13977 in `a_la`). For ten vblanks from there he turns to the view, 35% of what is left each time.
- **Drawn on the run** the first blow starts in another motion: 1010 (lance, sword and shield, hammer, gunlance), 1006 (horn), 1415 (long sword), 1413 (dual
  blades), 1431 (great sword). They turn too, so he does not swing away from the view first.
- The great sword's charged blow is a motion of its own (1428) at the release, and so goes where the view is then; the hammer's too.
- **Not every motion that starts again is a new blow.** The lance's charge (1402) and the hammer's spin (1403) go round by themselves while the game lets the
  stick steer them a little; turned to the view at each round, the keys could not steer. The same with the horn's recital (1405) and the wyvern fire's wait
  (1418). They turn once, at their start. Motion 1012 (and 1013) with a blade is the side hop after a blow, not a draw: it goes where the keys say. (A review
  found these in the generated code; no run had shown them.)
- **The bots are not the mouse.** The hunt bot and the button scripts press the PSP's own buttons and aim with the stick. The turn to the view took their
  blows off the monster: `quest1` failed 3 of 3 and `elderquest` 2 of 2, and both passed with PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0. It now waits for a first
  blow or guard from the keyboard or mouse. `elderquest` had been listed as a matter of luck; a second scene failing beside it is what gave the fault away.
- **The guard's side.** Seven fights with the game's guard alone and five with the shield turning with the view, 64 blows by a Giadrome: all 19 blocked ones
  (1413, 1415) but one came from the front half (that one from 98 degrees, measured to the monster's middle), and nearly all of motion 204 from behind (two of 77
  degrees). Some land from ahead (202, 205), also with the game's guard alone: not every attack can be blocked.
- **R is sprint and guard in one.** With LShift held where he could not sprint (not the slope, as first thought: he was crouching), a click took the weapon out behind a guard (1412), and
  with it out LShift raised the guard. The sprint key sends R only with the weapon away and no attack pressed.
- Seen on the way: in a corner of the camp the camera's yaw goes with the mouse, but the picture stands still (runs `b_sns`, `b_gl`). See the next section.

Regression `attack_view` (control `PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0`).

## 2026-12-25: The camera that stood still, and walls

- **It was not the wall.** 50 of 266 stages have corners with a camera of their own. 0x08815024 (cameras = [0x089CBD04]) picks the record for where he stands
  (+0xA90; the stage's cameras at +0xAAC, the main record at their +0x28). Its byte +2 is the kind: 0 the camera that turns, 1 a fixed eye, 2 an eye on a rail,
  3 one that follows (village, house, hall). For 1 to 3 the picture is made from camera 2 (+0xA8D), and the hunt camera's update (0x08886E50) returns at once.
  Our hook had written the yaw before that, and logged it: **the yaw in the log says nothing about the picture.** The log now gives what is drawn too.
- On a hunt the function now answers with the main record, as the game itself does when +0xB14 is set (cleared at each update, so it cannot be set from
  outside). In the corner by the camp's tent (15106, 15606) the picture goes all the way round with the mouse; in the control it does not move at all.
- The town under siege (179) has such cameras over nearly half its floor; it plays with the turning one too. Not looked at in play.
- **Out from a wall.** The game takes the eye in before a wall and puts it back in one picture. It now goes out by 8% of what is left at each update, on the line
  from his shoulders to the game's own eye, so never further than the game found clear. The largest step out in that turn: 217 units before, 71 now.
  In is still at once (349 units at the tent's edge): slower, the wall would be between them.
- Measure how far the eye moves, not its distance to the look point: with a wall near, the game looks past him, and that distance jumps while the view does not.

**The wider view.** A hunt's camera sees 50 degrees up and down, Pokke's 58: that, more than the distance (490 and 502), is why hunts feel close. 0x08814E18
copies the camera in use to the block; 0x08815384 (its only caller 0x08812BD0) then builds the projection from +0x0C (radians) and, when that changed, the planes
the game leaves objects out by. Written there, before it, the picture and the leaving out agree, and the game sets the angle anew at each update. The scene
camera's number (+0xDC4) is one signed byte: read as a word it is never negative, and the view stayed at 50.
- Seven places in the overlays call the projection builder (0x088144B4) with 50 degrees written in the code, then put the block's own back: they get the wide
  angle too. None was reached in the two fights tried, so how those effects look with it has not been seen.
- An aim keeps the game's 50: whether its flat crosshair is true at another angle is not known.
- Speed, the big monster's hunt, two runs each: 2.9 ms a picture with 50 and with 58.

**How far the camera stands on a hunt** (V and the wheel, `camera_distance`, 2026-12-25). The camera takes its place from a table of the stage's (record + 0x20, in
RAM), an entry for each of the player's five heights: +4 the eye's height, +8 the distance, +0x10 the look point's height, +0x18 the least height over the ground.
The first two are scaled about the look point just before the update (0x08886E50 reads them in four places), and put back where the view is built (0x08815384, after
all six cameras). So the game's own wall tests, the 20 updates out of an aim and the lift over the ground are all for the place where the eye goes.
- Not put back after the game's update function returns: called from a hook it comes back at the first hook inside it, before it has read them.
- Only a record of kind 0. The table in the program (0x08933C00) is copied to new records by 0x08814BE0, and would keep the scale.
- He stays where he is in the picture. The lowest tilt is less from further off, so that the eye is no nearer to the ground.
- At 1.4: a turn in the tent's corner, an aim and back (to the unit), slopes, a whole quest over several areas. At 1 every logged view is as before.

**The sprint.** The camera goes 8 percent further back while the hunter it follows ([block + 0xA84]) is in group 0 (+0x298), state 0x1F, 0x20 (from a monster near) or
0x46 (+0x299). The game leaves those by itself when the stamina is out. `camera_sprint = off` is the control.
- What 0x08A62D7C leads to is not that object: +0x298 and +0x299 are always 0 there. The rule for a pulled-in view (0x088DA324) read it, and so never held.
- States 0x3B, 0x3C, 0x3D are the crouch: a roll or a talk script that ends on cross leaves him in it, and LShift then only sneaks. In a test take the weapon out and
  put it away first.

**The Farm's and the Kitchen's cameras** (2026-12-26). They follow him like Pokke's, but were left out by one word: a camera record's +4 is not its kind (that is +2: 0
turns, 1 fixed, 2 rail, 3 follows) but how the look point is made: 0 fixed, 1 the offset at +0x38 through the hunter's matrix, 2 his place and the offset at +0x44. +5 is
how many places it is for. Pokke's word is 0x102, theirs 0x101, with only a height at +0x3C (185 and 135, the Kitchen 145). While the player has turned the view they are
made the other kind, with that height.
- Until the mouse moves nothing is written: 2,511 and 2,018 logged views and steps of a walk at either place are the game's own to the last figure.
  A distance brought along from Pokke, or a run with a gamepad (the swing in behind him), is not the player turning the view there (both were taken for it at first;
  scenes `farm_brought_zoom` and `farm_pad_run`).
- The Farm has five places: two with a camera that follows, one with a rail, two with a fixed one. The game asks 0x08815108 whether he is still in the place of the camera in
  use, and 0x08815024 for a new one. Once the view is the player's, a camera that follows is never left and any other always; the game takes the eye there itself (15
  updates), and the turn is set so that the view keeps its heading.
- On that way the game's look point is between the two cameras' (byte +0x48C of the block): the aim's correction waits, or it would wind up and swing the view after.
- The dead zone of the look point goes with the angle seen: 6.4 degrees in Pokke and at the Farm, 5.4 in the Kitchen (record +0x50, 1.065 and 0.89).
- The names over the Felynes in the Kitchen now go with a turn. Its fourth wall is not there: from the front one sees the sky and a black panel, as before.
- With `save_test` the Farm's west is still shut; `PSPRECOMP_MHFU_PUT` sets the hunter down there.

**The mouse, up to the moment a picture is drawn.** The main loop (0x088590B0) waits for the GE, shows the last picture, sleeps to the next even vblank and sends
the list built in the pass before (0x08859728); then the pad, the logic and the next list. So a list is drawn two vblanks after its camera took the mouse. At the
send the picture is now turned on by what the mouse did since: on a hunt what is still waiting for the game's yaw, in town the change of the orbit's turn and
tilt. The game's next picture has that turn in it, so nothing is turned twice. MHFU bakes its camera into every world matrix, so it is one rotation as those
arrive at the GE (the village's old picture turn), about the upright line through the hunter, not through the look point: beside a wall that is past him.
- Checked by pictures in a steady turn: each is the control's of two vblanks later (mean difference 0.6 of 255, against 14.5 for the same vblank), on a hunt, in
  Pokke with a tilt, and at 275 degrees a second. 33 ms nearer to the hand.
- What a picture is turned by is settled at the send, for the whole list. Before, the tilt was read while the list was drawn, and could change half way.
- What stood outside the view a list was built for is not in it, so no list is sent turned on by more than 10 degrees. Pokke's people are left out of a list by the
  camera before it: their cone is as wide as the picture (44 degrees, 40 before) and wider by all that the picture may be turned from there. The host's own names in the hall use the camera block, which took the mouse just after the shown picture was sent: nothing to add there.
- Not for an aim, a scene, a fixed camera, or the glide (mouse_smooth).

**A picture between each two of the game's** (`smooth_camera`, on). The game makes a picture every second vblank. In the other one the host draws the picture on
screen once more with its 3D scene turned on by the mouse since, so a turn has 60 steps a second; bodies keep the game's 30. And the game's own pictures are turned
on a last time where their commands are recorded, so each picture has the mouse of its own moment.
- The kept draws go to a surface of their own (`draw_picture_between` in vcs_profile.cpp, `ge_gpu_backend_draw_between`): the game's buffers, snapshots and what it
  draws aside are not touched. Drawn again without a turn it is the same to the pixel, in Pokke and on a hunt (`PSPRECOMP_MHFU_BETWEEN=2`): no list there builds on
  what was in the buffer before.
- When: 16.7 ms after the picture on screen, or sooner if 4.5 ms before the next vblank is earlier; none where that leaves no time or the GPU is not done. The other
  way, holding the game's pictures to fixed times, was worse than 30 wherever the game needs over 20 ms (a simulation of both; nothing is ever moved for it now).
- Measured at the game's speed, in a steady turn: crowded Pokke 548 between for 585 of the game's, 17.3 ms apart, 0.56 to 0.65 mrad a ms, 1.2 ms of work more for
  each of the game's; a hunt 345 for 345, 14.9 to 17.9 ms apart; the lower lane 360 for 385. The game's own come as evenly as without, and no time is lost. In 5,300 pictures (Pokke, hall, lower lane, a hunt) none was drawn ahead of its flip, so one kept picture is enough.
- Only what the mouse turns: the swing behind a runner and the ease after an aim stay at 30. None in menus, aims, scenes, with the glide, or with the mouse still.
- A picture goes no further than 15 degrees from the camera its list was built with (8 up or down), as nothing stands far beside that view. In a flick the game's
  own picture stops a step short of it, so the one between has its room and the steps stay even; the rest comes with the next list. Even steps up to about 290 degrees a second; with one limit
  of 10 degrees for all of it they were uneven from 130, and from 165 there was no picture between.
- A sign over a head stands nearer to the camera than it looks, and is made for the camera the list was built with: in a fast turn it is a few pixels off, and by
  another few in the picture between.

**Soft walls** (2026-12-26, `mhfu_camera_walls.cpp`, tried without the game in `tests/camera_walls_test.cpp`). The game sweeps a ball of 28 from the hunter to the eye it wants
(0x09C3ABA8) and brings the eye in in one step. The host makes the same sweep over the same wall triangles for the next ten updates, as the view is turning and he
is moving, and starts in early: half the way left an update in, 0.08 of it out, never further out than the game has it.
- The walls: the block at [0x09D19A90] ("HITS" 8 before it, its size 4 before), triangles of 56 bytes from [block + 0x1C] on: flags u16 at +2 (0x8009 set: not for
  the camera), corners at +4, normal at +0x28; from behind they are not felt. 194 in the snowy camp, read once a map.
- Biggest step of the eye in a turn past the tent: 349 before, 42 now; at the distance 1.4, 517 and 57. Along walls 470, 362 and 203 are now 139, spread over four
  updates (a wall that comes up right at his back gives no more time), and less.
- Beside a wall the side the view turns to is felt too (10 degrees), but only as much as the turn is quick: a run along a cliff with the mouse hardly moving stays out.
- What the player does himself is not held back: when the wanted distance grows (zoom, sprint) the shown one grows with it. The first version eased the zoom twice.
- The "reach" of the log is to the look point, which the game puts further ahead when it is pulled in: it jumps without the eye moving. Compare eyes, and the tilt.
  There the tilt goes 10 degrees in an update at most, 28 before.
- Not for an aim. The camera's "pulled in" (+0x8C) is always set while these are on, but for the states in which the game recentres such a view: without it the game
  sweeps from the last eye first, which is not where the picture was drawn from. Where nothing is in the way the game clears it itself (0x08887F18).
- The game pushes the eye out of monsters' bodies (0x09C36D30, after its walls), often further out than wanted. That is not eased: the first version did, and drew
  from inside a Giadrome for a second after it (the "game" of the log well over the "of", "shown" under it). In the scene `bigmonster` that was so in 117 of 122 pushed updates, now in 16 of 91, where a
  wall is there too or the eye still far in.

**Things in the way, see-through** (2026-12-26; `fade_for_picture` in mhfu_camera.cpp, `GeViewFade` in host/psp/ge_gpu_backend.hpp). Within an ellipse on the screen
round the hunter (115 by 150 units each way), what is over 100 nearer than he is and over 20 above his feet is drawn with 15 percent of its samples. Leaving out samples needs
no sorting, and depth goes with them.
- Only over his feet on the screen: the ground of a stair or slope he comes down is nearer and higher than he is, but shows below him and hides nothing.
- What fades: the solid draws (they test and write depth: tent, posts, trees, monsters, people), and the layers over them, which do not write it but let alpha pass by >= (7).
  Smoke, shadows and signs have > (6), the sky compares nothing (1). Level ground is spared by its height over his feet.
- His own draws are marked in the display list with a NOP, whose data the hardware ignores (0x4D4600 + mark). A character's draw is method +0xC of its table, and differs by
  class (in town 0x088CEC84, on a quest 0x09A92028, a villager 0x09AB84B0); all of them call 0x08860EC0 (a1 is the character) before and 0x08860C54 after, so the marks go
  there. Only the hunter the camera follows is marked: another one in the way does fade.
- Not in aims, scenes and menus, nor in a village view the player has not turned; and not with the eye under 200 to 300 from him.
- Cost on the GPU, the snowy camp at 1440x816 with 4 samples: 1.48 ms a picture without, 2.00 with SV_Coverage written over the whole screen, 1.55 with whole pixels left out
  (but dots to see), 1.70 as it is: such a draw is made twice, once all but the ellipse's box, once clipped to it with SV_Coverage. The box is on whole pixels, so the two meet.
- Without a mark written, or off, the pictures are the same to the pixel as before it.

Regressions `fade_stair` (the picture at 6800: solid steps under him), `fade_in_way` (control `PSPRECOMP_MHFU_FADE=0`), `smooth_camera` (control `PSPRECOMP_MHFU_BETWEEN=0`), `mouse_late` (control `PSPRECOMP_MHFU_CAMERA_LATE=0`), `wide_view` (control `PSPRECOMP_MHFU_CAMERA_FOV=0`), `farm_orbit` and `kitchen_orbit` (control `PSPRECOMP_MHFU_FARM_ORBIT=0`), `hunt_zoom` (controls `PSPRECOMP_MHFU_CAMERA_DISTANCE=1`, `PSPRECOMP_MHFU_CAMERA_SPRINT=0`), `camera_corner` (controls `PSPRECOMP_MHFU_CAMERA_SOFT_WALLS=0`, `PSPRECOMP_MHFU_CAMERA_ZONES=1`, `PSPRECOMP_MHFU_CAMERA_EASE_OUT=0`).

## 2026-12-26: Hunters on more maps

The guild's hunters went to the Snowy Mountains and the Desert only, six monsters in all. Now also to
the Jungle, the Swamp, the Volcano and Forest and Hills, and after nine more: Velocidrome, Congalala, Gendrome, Iodrome, Yian Kut-Ku, Basarios, Gravios, Rathian, Rathalos.

- **One table of the maps**, `mods/living_world/mhfu_maps.cpp`: areas by day and by night, the ways between them, the camp, where a hunt may start. From the game's own exit
  lists (`tools/world_navigation.js --field`). Night areas are other stages with the same exits, but for the Volcano's 169, which has no way in by night;
  120 (Jungle) is in both. Forest and Hills is the same by day and by night. What is not in the table:
  the old maps (the Great Forest came on 2026-12-28, below).
- **One row a monster**, `guild_targets()`: name, armour, species number, maps, level, minutes, advice. The save has the row's number, so new rows go at the end only.
- **The save.** `party` has the area, and the area says the map. What a hunter remembers has a line `where <hunter> <map>`, only when that is not the monster's first map. A `sets`
  line may have fewer numbers than there are monsters now. A build from before this day reads the file as long as no new monster is in it.
- **The dice.** One more roll shifts all that comes after, in every scene with a seed. So a map is rolled for only when there is a choice, and `PSPRECOMP_MHFU_GUILD_MORE=0` is the
  guild as it was: the first six monsters, each on its first map, the same after 40 hours to the byte (`same_as_ever` in guild_test).
- **Where they are**, of 55 hours each of twelve guilds, in percent of the time some party is there: Snowy Mountains 36, Desert 26, Jungle 24, Swamp 27, Volcano 29, Forest and
  Hills 40 (before: Snowy Mountains 81, Desert 55). About 2.1 of the four parties are out, as before. **The price:** a party after the very monster of the player's quest is
  rarer, 5 to 19 percent of the time by monster (before 14 to 43).
- **A new monster needs** its row, a girth in mhfu_field.cpp, a scene, and its attacks: long runs with the scene's quest, then its lines of `LivingWorld/moves.txt` through
  `moves_to_inc.js` with the book there is. Its body, its weak parts and its fight are the game's own; all nine worked at once.
- **Those that fly** (Kut-Ku, the Raths) needed nothing of their own: the hunters run after them on the ground and strike when they are down. Such fights are slower.
- **1 is the Rathian and 11 the Rathalos**, seen on screen (green and red).
- **A roll, a hop or a lunge** ends only where one can walk (`ground_for`; `PSPRECOMP_MHFU_FIELD_SAFE=0`: any floor). It was rare: once in 390 looks at them in the Swamp, never
  in the Jungle.
- **Going home, and coming back from the camp,** they take the exit on the shortest way between it and them. Before, one straight to the camp or else the farthest from the
  player. The Desert's camp leads to 141 and 144, but only 141 leads back. Nobody comes out of a map's secret place (`others`).
- **Those who only pass** (their monster is not on the player's quest) come in at one exit and leave by another, if there is a path between the two; else nobody is seen
  (Forest and Hills 41 and 43 have one exit). Before, both could be the same exit, and they were gone after 12 vblanks. Regression `field_passing`.
- **Scenes that need one course of events from a seed** (cottages, the Elder's news, talk and seats in the hall, new gear) set `PSPRECOMP_MHFU_GUILD_MORE=0`.

Scenes: `field_jungle`, `field_swamp`, `field_velocidrome`, `field_congalala`, `field_gendrome`, `field_iodrome`, `field_volcano`, `field_kutku`,
`field_basarios`, `field_gravios`, `field_rathian`, `field_rathalos` (control: the build before, a26ef5b, where nobody is there), `field_return`.

**The scene list outgrew its reader.** Import-PowerShellDataFile refuses a file of more than about 5000 values with a message about "dynamic expressions", and then no scene
runs at all. `tools/test/read_scenes.ps1` reads it instead, still without running any command in it.

**`field_capture` again.** On 12 starts each (new: 13): the build before 10 caught, the new one 7, with `FIELD_SAFE=0` 9, with `GUILD_MORE=0` 8. No single change explains it, and the 24 of
37 are the two in three known since 2026-12-24; a small effect cannot be ruled out with so few.

## 2026-12-28: The dining room was a black hole from the hall

Found while taking before-and-after pictures: from inside the Guild Hall, the way into the dining room showed nothing but its lamps. `hall_doorway`.

- **The balls round our own pieces were not in the game's units.** `piece_bounds` (what the camera cannot see is left out, `out_of_view`) read the positions kept as floats without the model's scale,
  so every such ball lay by the map's corner (0, 0, 0). Whether a piece was drawn hung on whether the camera looked away from that corner. From the hall that took 38 of 57 pieces at one step of the
  camera. In the village it changed next to nothing (one picture of 52, and that by 0.3%, on a walk to the hot springs with the view turning).
- **A sign of such a fault:** many pieces go at one step. With the right balls they come and go one by one, and fewer are drawn where they are truly out of view (17 for 55 on coming in).
- **Kept so: the camera's walls depend on what is in view.** `stage_blocks` (`mhfu_camera.cpp`) reads the stage's triangles from the model in memory, where a piece left out has no triangles: 36,804 of 165,095
  in the lane. The camera so goes through most of the lane's houses, which then turn see-through, where it would stop at them. With all of them (`PSPRECOMP_MHFU_MAP_CULL=0`) it was pushed close to the hunter
  in several of the same 52 pictures. The owner chose to leave it (2026-12-28).

## 2026-12-28: The Great Forest

The seventh map of the guild and of Pokke's gate, by the recipe above. Seen in the running game unless it says otherwise.

- **The areas** are 247 (camp) to 256 by day and 257 to 266 by night. The camp leads to 248 and 253. 256 has no way in (from the exit lists, not visited), so no hunt starts there.
  254 and 255 are the caves; 255 is the Shakalakas' (three at once), and single ones stand in 249, 250 and 251, by the quest.
- **An area is a halfword.** At +0x29A of a monster the game reads and writes 16 bits (21 `lhu`, 5 `sh`). As a byte the night's 261 is 5. The hunters' code had it right but for one test for 255; the
  test bot, the world module and a log line did not. And **255 is an area here**, not "none": the lighting went out in it (`light_great`), and the mark for "kept out of the field" is asked for on
  the Snowy Mountains only.
- **Its monsters begin at high rank.** No quest of the game has Hypnocatrice (82) or Nargacuga (81) at low rank, so a row of `guild_targets()` may have a lowest rank (`least`). Few of Pokke's hunters
  are of high rank: at even chances a party was there 4% of the time. They are offered these two four times as often now, which makes 13% (`guild_test` prints it).
- **No road, errand or request comes from there**: the Elder has no quest in the Great Forest, so the lane's prices do not follow it. What hunters carve there does pay them, and a high rank
  Hypnocatrice's Sleep Sac may lie on their stall. The tables of roads, errands and requests stay at six maps (`market::kMaps`), and what is
  read from a save is held against that number, not against the table of the maps.
- **The gate's quest underneath** is 11005 or 11201 (day) or, once that is done, 11102 (night, two Hypnocatrices). 11005 is the first of Nekoht's there by the game's own order, so nobody meets
  a Hypnocatrice at the gate before the game shows one. There is no gathering quest of the village's there, so a monster is always about. The place opens with the first
  of Nekoht's quests there.
- **Moves:** 13 of Nargacuga's and 19 of Hypnocatrice's from twelve fights. The same four fights with Nargacuga had 62 hits on the hunters while they learnt and 40 with the book.
- **Light:** a row of its own by day, caves and night as elsewhere. No sun: tried in each area but 255 and 256, it only made a dark forest darker.
- **A new map changes every seeded history.** The guild draws its hunts from one row of random numbers, so with two more monsters on offer the same seed sends other parties elsewhere. After adding one,
  expect the scenes that name a monster, an item or a price to fail (here `village_prices`, `village_talk`, `village_counter`, `village_wanted`, `village_money`), look at what happened in each instead, and
  only then change the scene: a price test must still buy what is cheaper (seed 37: thirteen Herbs at 19z leave 10z of 257z, at 20z it would be 17z). `ask_party`'s fight took longer and needed a later stop.

## 2026-12-26: Roaming without a quest

Out of Pokke's gate with no quest accepted, about any of six hunting maps for as long as one likes, and home with what was found
(`mods/living_world/mhfu_roam.cpp`). Underneath is one of the village's own quests, changed in memory as it is set up. A field cannot
be loaded from the village as such: the village's program and the quest's lie in the same memory, and monsters, gathering and weapons
are the quest's. Read from the code and then run, unless it says otherwise.

- **A quest is a small program** in its file (offset at +0x10), 8 bytes a step, run by 0x0886E9F4; the step is the halfword at +0x1C of the
  quest object ([0x08A62D9C]). Op 3 waits for the goal, 0x27 waits for ever, 0x1B sets where time over leads and prints the time limit, 0x2F
  sets it without a word. Holding the step at -1 (the first try) also stops the clock, by which the regions and the hunters live: so it is
  op 3 that becomes 0x27, and the clock gets five minutes whenever it is below 45.
- **The file** is at 0x08A5C560 when 0x08869904 sets the quest up, 0x6800 bytes at most. The card (offset at +0): fee +4, reward +8, cost of a
  faint +0xC, time +0x10 (30 a second), text tables by language +0x14, the two goals +0x20 and +0x28.
- **The gate.** 0x09A7C0A8 says whether a quest is accepted, for the prompt (from 0x08836900) and for the gate (from 0x09AADAB4); 0x09A7B910 leaves.
  The gate asks nothing itself, and the key that talks to people is the same one: so the answer is no, and a page asks where to (`mhfu_roam_page.cpp`).
  Once chosen, the mod calls 0x09A7B910 as the gate does: the village's work, and the exit's number from +0x16 of the zone (s2 where the gate asks).
- **The page** is on the game's own quest paper, taken out of memory (`mhfu_paper.cpp`, shared with the Guild's list), with the player's keys as signs.
  Test shots leave it out, like all that is drawn over the picture: look at the window (docs/TESTING.md).
- **The states** (byte +0x2E of the game object, [0x089CC558]): 2 on, 3 cleared, 5 failed, 7 abandoned. For 7, 0x08874DB8 puts pouch, money and points
  back from copies: the pouch at +0x568 of the hunter's record, money and points at +0x104 and +0x108 of [0x08A62DD4]. Those are made anew just before
  (hook on 0x08855410, called for every ending). Supplies lent for the quest are left out, and what is sold on return is paid, as after any other quest.
- **State 7 also skips** the hunter's records (0x08879198 adds what was slain, +0x29C of the quest object, to +0x46E8 of the game object, and what was
  caught, +0x350 to +0x44CC; 0x08874454 keeps the largest and smallest of each kind, +0x134 and +0x1E8 against +0x4580 and +0x4634): added by the mod. And it counts one abandoned quest (+0x6A5EA), writes the hunting log, and uses up the log's note of
  every hundredth hour (+0x6ADD0): undone, and the log is not written.
- **A faint** goes through 0x0886B064, which takes its cost off the reward and answers 0 while some is left. Answering 0 always keeps the trip going; 0x0886D28C
  would then say "Reward decreased by 0z" and is kept quiet.
- **Large monsters:** quests 10104, 10105, 10203, 10302 and 10401 bring a Giadrome, a Bulldrome, a Khezu, a Blangonga and a Tigrex to the same place (the Tigrex by night: map 21, not 11).
  Which one is underneath: what a party from the village is hunting there, else one the region has, else by chance another or none. Never one whose own
  quest the player has not done (0x0899C1C8 lists the numbers, +0x4428 of the game object has a bit for each), and none that died there with no
  newcomer since.
- **The other maps** work the same: gathering quests 10102 (Jungle), 10103 (Desert), 10201 (Swamp), 10202 (Forest and Hills), 10301 (Volcano), all with the same
  program as 10101, and 28 quests that bring a monster (`places()`). Each was run once: the right kind on the right map, by day or by night. A map is on the
  page once any of the village's quests there is done, also one that brings no large monster. The page says what a party is after only if it would be there: no
  village quest brings a Gravios to the Swamp or a Velocidrome to Forest and Hills, where the guild's hunters do go after them.
  (A single quest marked done for a test: `PSPRECOMP_MHFU_POKE`, the bit at +0x4428 of GameSys by its place in the list.) Forcing a quest the save has not done makes the game announce its gallery movie at the end: the test's doing.
- **The regions' own life:** a monster of the player's region that the quest did not bring stood still, wounds and all. It lives on now, but takes nothing from
  the herd in sight (the unit test caught that one). Bodies of the village's hunters were kept until the quest was over: on a trip without end they are freed
  ten seconds after the party has gone home, so all nine can be met, in what they wear by then.
- **Trips between regions with no quest to end:** a carcass, or a monster caught and asleep, stays listed for as long as the quest runs, and the next region's living one was put
  into it. It stays behind now (`livingworld_carcass`). And one last seen by night (areas 101 to 109) was put there by day too, where the map has no such area (`livingworld_night`).
  Both older than roaming, and found by reading for it; reproduced on the build before.
- **In other languages the gate stays shut**: the menu's own words would say that everything is taken back.
- **Costs, as after any quest:** used items stay used, the meal is over. The shops and the farm do not renew, as after an abandoned quest.
- **Tests:** `roam_gate` (out, a Popo, carved, home with it), `roam_once` (the page closed again: one stays), `roam_jungle`, `_desert`, `_swamp`, `_forest`, `_volcano` (there, the monster, home), `roam_monster` (a Giadrome hunted, on the records, no quest ended),
  `roam_faint` (faints do not end it), `roam_hold` (every quest made such a trip). Controls: `PSPRECOMP_MHFU_ROAM=0`, the gate does nothing;
  `PSPRECOMP_MHFU_ROAM_KEEP=0`, all is taken back and one abandoned quest counted; `PSPRECOMP_MHFU_ROAM_QUEST=10101`, no Giadrome; `PSPRECOMP_MHFU_ROAM_PLACES=0`, no other map; `cart`, failed at the third faint.

## 2026-12-26: The hunters' shelf

First piece of an economy: the village's hunters sell a few of their own hides, scales and claws at the keepsakes by the bridge (stall 1 of
the lane), in the game's own Buy list, above what the stall has anyway (`mhfu_market.cpp` the rules, `mhfu_shelf.cpp` the game's side).

- **What may lie there** comes out of the game's tables: a thing on a body's carve list with 15% or more, rarity 3 at most (RARE-4 on the screen, which counts from one),
  no flags (+4 of the item), 10,000z at most, and in none of the 22 lists the shops have (8 at 0x09B070A8, 5 at 0x09B070D0, 9 at 0x09B070F8). 36 kinds are left (37 with the Great Forest).
  The original never sells monster materials; so it is few, two of a kind, and only what the player's hunter has held before (0x0885C5CC: a bit an item,
  +0x6AC54 of the game's data). The price is the game's own, ten times what selling brings.
- **Carve lists:** a row of 52 bytes a monster at 0x09CD90B0 (kind - 1), its first seven halfwords the body's list by rank (village low 1, high 2, G 5); the lists' addresses at
  0x09CD7FB0; (percent, item) pairs up to 0xFFFF, each adding up to 100.
- **The shop's object** (lobby_task): +0x10 the rows, +0x14 the list, +0x24 what it does (0 buy, 1 sell, 2 buy to the box), +0x40 the row, +0x44 how many, +0x48 rows in all;
  a row is 16 bytes: price, name, state (1 grey), item at +0xC. 0x09A7FA60 (shop, item, number) says whether so many may be bought, for each row and each time the number goes
  up: a 0 there makes a sold row grey and stops the number. 0x09A7FE08 is the sale, 0x09A7F038 makes the rows anew right after it, 0x09A80660 draws.
- **Hooks do their part before the game's function**, never after: one that calls another hooked function comes back at that call. So a sale is noted in 0x09A7FE08 and settled in
  0x09A7F038, if the money fell by just that price.
- **Whose shop it is** is told by the list it sells from, the one the mod wrote. The first try asked whether the list was in RAM as the game sees it; the mod's memory is not, and nothing was counted.
- **Goods are laid out when lobby_task loads:** at the start and after each hunt or trip, not on the way back from the hall or the farm. A hunter who died is not taken off
  before the village knows: the empty place would tell.
- **The hunts are the same** with the shelf and without, as long as nobody buys (its own dice; `market_test`, 20 guilds, 500 hours). What is paid goes to who brought it, 1 coin for 100z.
- **A new guild wiped the switch** (`guild_found` starts from an empty Guild): the shelf would have stayed empty for every new player, while a test save worked. The unit test caught it.

Regression `village_shelf` (one bought, none left, the keeper names who gets the money). Controls: `PSPRECOMP_MHFU_MARKET=0`, the stall's own thirteen things only; with 257z nothing is sold;
`=1`, a new hunter sees the two small things only, `=2` knows all. By hand: two at once and no third, Buy (to Box), Sell, a trip to the Jungle with and without hunts meanwhile.

## 2026-12-26: The hunters' notes

The other way round: up to three hunters who save for a monster's armour ask for a piece of it, on a page of the Guild's list in the hall ("Wanted in Pokke"), and the keeper
by the bridge buys it for them at twice what a shop pays (`ask()` and `market_buy()` in `mhfu_market.cpp`, the Sell list in `mhfu_shelf.cpp`).

- **What armour is made of:** 0x0893B938, 2156 rows of 26 bytes up to kind 0xFF: kind (0 legs, 1 head, 2 chest, 3 arms, 4 waist), id at +2, then four times item and number.
  The pieces for blades and for guns stand there one after the other with the same materials. A note asks only for what is in the recipes of the set the hunter would wear at that rank
  and also on that monster's carve list (15% or more, in no shop): 44 of the 45 sets a hunter can earn have such a thing.
- **The Sell list** (+0x24 = 1) shows the pouch's 24 places; a row's price is written by 0x09A7F038 and is both shown and paid (0x09A7FFD0). Written again before each drawing, it is enough:
  the item's own record stays as it was, so no other shop pays more. 0x09A7FA60 is asked for each number here too, and stops at as many as the note wants.
- **The village has its own pouch**, at GameSys+0x43C8 (24 times item and number); the one at +0x6AEA6 is the quest's. `PSPRECOMP_MHFU_POUCH` fills only the second. In the village: `PSPRECOMP_MHFU_POKE=0x43C8:a0020500`
  (item 672, five).
- **A purse counts in coins of 100z.** Rounded down, a purse could pay for one piece more than it held; rounded up now.
- **What it does to the hunters:** a filled note counts as one more hunt of the three an armour takes. After 500 hours, 20 guilds: 11.1 sets with no player, 11.4 when the player buys all their goods, 12.1 when it also fills every note.
- **The village goes on while a list is open.** A party comes home, spends its money, a note is worth nothing: the row's price was only ever raised, and a stack of 99 would have gone at the double
  price with nobody paying. Now it is set at each picture, falls at once, and does not rise while a number is being chosen (+0x21 of the shop: 6 the list, 7 how many, 8 are you sure).
- **News not told yet** (a third kill, a death) takes no note down: it would tell. News that is told takes it down at once, not at the next load (`still_wants()`).
- Items' names are up to 16 letters ("MonoblosCarapace"): beside a name and a number they do not fit a row of the hall's paper. Two rows a note.

Regression `village_wanted` (three sold at 2600z, 257z to 8057z, a fourth not taken, then the shop's 1300z again). Control `PSPRECOMP_MHFU_MARKET=0`: 1300z each and all five go, 257z to 6757z.
`hall_list` turns the pages.

## 2026-12-26: The hunters' own money

Before, a hunter got the Guild's fee and paid for nothing but gear. Now a hunt costs supplies and brings carves, at the game's own prices, and hunters buy from each other
(`earn()` and `guild_supplies()` in `mhfu_guild.cpp`, `deal()` and `market_take()` in `mhfu_market.cpp`, `read_prices()` in `mhfu_shelf.cpp`).

- **Setting off:** potions up to ten (item 7, 66z), a whetstone for blades (153, 80z), a hot drink for the mountains (22, 250z), a cool one for the desert and the volcano (21, 300z). The prices are read from the
  item table (0x0899D2B8, 24 bytes an item, what it costs at +0xC, what it brings at +0x10), so none is written down here. An empty purse: the Guild pays, and the hunter says so.
- **Coming home:** the carves are rolled from the monster's own list (how many: byte +42 of its row at 0x09CD90B0) and sold at what a shop gives; one is kept for the armour or the counter.
  The Guild's fee is less by 45% of what carves usually bring. The share was found by counting, not by taste: over 60 guilds for 500 hours the hunters win as often (73.6% against 72.8%) and wear armour as
  good (10.05 levels against 10.07) as before. At 50% they fell behind, 0.3 levels.
- **They buy at the counter too**, one deal an hour at most, what they need for the set they save for. And what the player sells there at the shop's price no longer vanishes: two of it lie on the counter, for
  hunters or to be bought back at the full price.
- **A hook that works after the game's function must run it to its end** (`run_whole()` in `mhfu_village.cpp`). The one that swaps the stall's list called the original plainly and then read its result. The original calls
  into another piece of code, and depending on the timing the call came back there, half done, with no list yet; when it went on, it put the store's own list back. In one run of eight the keeper then sold none of the
  hunters', and a sale at the note's price was the shop's. It looked like a flaky test. The same cure for the two shopkeepers' stories and for the "Next" of a talk.
- **Without prices nothing changes:** the same dice, the same 500 hours, checked by the recorded sums of `guild_test` and `market_test`.

Regressions `village_counter` (five hides sold, two of them on the counter afterwards) and `village_money` (a day passes during a quest: supplies, carves and a deal in the books).
Control `PSPRECOMP_MHFU_PURSES=0`: sold and gone, no prices, no books, no deal. Rules: `purse_test`.

## 2026-12-26: Prices on the lane

The Lower Lane's stalls ask less for what comes from a map where hunts were won of late; the village's own shops keep the game's prices
(`market_road()`, `ways()`, `percent_of()` in `mhfu_market.cpp`, `stall_from()` in `mhfu_stalls.cpp`, `shelf_shown()` and `pay_hook()` in `mhfu_shelf.cpp`).

- **The rule was counted, not guessed.** The first idea, "cheaper the longer nothing went wrong there", gave the Jungle its best price on 75% of the looks and the Snowy Mountains on 37%, because the hunters go to the one
  half as often. Counting the hunts *won* there since the last one lost, 150 minutes back at most (0, 1, 2, 3 or more: nothing, 5, 10, 20% off), gives each of the six maps each price on 17 to 34% of the looks (`prices_test`).
- **News first, price after.** A result counts from the moment the village has been told (`Pass::home`), dated by when the hunt ended: news can come in another order than it happened. The prices are settled as the village is
  loaded and stay until the next load. Worked out live, a price would have moved while the party was still walking up to the Elder.
- **What comes from where** is the game's own: gathering points and their lists in the quest files, fish in each area's overlay, what the small ones leave, and the table of combinations. Each thing is given one of its maps, spread so that
  every stall draws on several. Six things grow nowhere (a BBQ Spit, Binoculars); they never get cheaper.
- **The price in a shop's row is what is shown, multiplied and paid**, but whether the money is enough is asked of the item table again (0x09A80100, called only from 0x09A7FA60: grey rows, the highest number, the sale). So both have
  to be answered. The sale does not check again, and money stops at 0: a price that rose while the list was open would have been a gift.
- **The smith's shop is the same object** and leaves the list's address (+0x14) as it was: without a look at +0x23 (0 in shops for things) our prices could go into the smith's rows after a visit to a stall.
- **On the trader's half-price days** (day byte GameSys+0x44BD at 3 or 4) everything in the trader's list of that day costs half, and the lane goes along. A keeper is not the trader to the game, so before this they asked the full price for it.
- **The counter:** 85% where two of a thing lie, 125% for the last one somebody saves for, and a hunter pays what the player would. Armour and hunts stay as they were (`purse_test`).
- **The player's own quest** is worth two hunts won, and nothing on top of the hunters'. Whose a monster was is not to be read off the party after the fact (its links to the quest are gone the moment it is slain, and a party that *lost* to it keeps them): it is
  a party's if one of them remembers winning against that kind, on that map, since the quest began (`market_players_own()`).
- **Reading the quest:** the byte at +0x2E of the game's data is 2 while a quest runs, 3 and 4 once it is cleared, 5 to 7 when it is not, and keeps its last value in the village. What fell is counted by kind at +0x29C
  of the quest's object, what was caught at +0x350.

Regressions `village_prices` (257z buy fourteen Herbs at 18z; control `PSPRECOMP_MHFU_LANE_PRICES=0`: twelve at 20z), `village_sale` (a Herb for 10z) and `road_player` (control `field_return`: with a party there it is the party's to tell). Rules: `prices_test`.

## 2026-12-26: A pack left in the snow

Hunters who lose in the Snowy Mountains leave a pack there, and the player can open it
(`mhfu_pack.cpp` the rules, `mhfu_pack_host.cpp` the game).

- **It is a gathering point, one more in the quest's own file.** The game then has the button, the kneeling, "... obtained." and the question a full pouch asks. The file is at [0x08A62D9C]+0x50. Its lists of things are
  found through the word at +0x24, the points of an area through the table at +0x1C (one entry for each stage of the map, 0x09CE4808). Everything is looked up again at each use, so two words changed are enough, at any time during the
  quest. They point to longer copies in memory of ours, and are put back after it.
- **A point is 24 bytes:** x, y, z, how near, the list, the uses, the kind, and at +0x16 how many of the uses are certain. Both numbers must be set: with the uses alone, a skill or the dice decide how often one may kneel. The
  list must never be empty, the game divides by the sum of its chances.
- **A use is gone before the pouch is asked.** So one thing at a time is in the list, and the next only when the pouch has more of the last. What did not fit is offered again.
- **What a quest lets one keep** is in the state byte (0x2E of the game's data): cleared (3, 4) and failed (5, 6) keep, given up (7) puts the pouch back. State 6 and 7 were measured, with a trip's own exception.
- **Its look is put together from what every quest has loaded** (DATA.BIN 0x17CE, 153 models; two calls of the game's draw one: 0x08862354 for where, 0x0886171C for which). A white lump stretched and tinted is the sack,
  its straps and the bedroll: the colour of a model is read as it is drawn, so it is changed for that call and put back. The lump that looked like canvas in a list of pictures was glass in the game.
- **The area numbers** people say come from the game's map with the Map in the pouch, and from which stage leads to which (`live_landmarks.js --inventory`): 99, 95, 94, 92, 93, 100, 96, 97 are areas 1 to 8. Four of them had been
  seen; the rest were right as guessed, but a guess would have sent players to the wrong cave.
- **A place to lie** is looked for beside the area's gathering points, level, with a way there from where the player stands. If the hunt was lost before the player's eyes it is where the last hunter fell.
- **Test the second time.** The game frees its objects as the player leaves the village too, not only at a quest's end. A flag set there was cleared only at the end of a trip, so from the second trip of a session on no pack was
  there. Every scene made one trip. The review found it, by reading; `pack_again` goes out twice and fails on the build before.
- **The village talk finds its next line by the text of the last one,** so the same line twice in a list is where it gets stuck. `talk_lines()` gives each line once now.
- **Practice quests** lie on the same maps but belong to the school (0x6AF14, bit 4): no pack there. A test that used one looked like a fault for a while.

Regressions `pack_found`, `pack_given` (its control), `pack_again`, `pack_failed`, `pack_lost`. Control `PSPRECOMP_MHFU_PACKS=0`. Rules: `pack_test`.

## 2026-12-26: The hunters' request on the Elder's list

A card of our own among the Elder's quests (`mhfu_asks.cpp` the rules, `mhfu_asks_host.cpp` the game). Nothing is drawn by us.

- **The quest board** is the object at [0x09B23920]: mode +0x69 (0 the Elder, 1 Nekoht, 2 to 4 the Guild), thirteen lists of 80 quest numbers from
  +0x80 (0xA0 bytes each), how many in each at +0x8BA, the CLEAR signs at +0x8A0. 0x09A87528 (board) runs once when the lists are made and gives the signs: a number it does not know counts as not done.
- **A card is made by 0x09A87E18** (board, quest) into 0x09B04040, its six texts through the pointers at +0x14. For ours the game makes the card of the quest underneath, and three texts and the number (59001) are put over it.
- **The number stands in the game's data at +0x6AF12** from the moment the quest is taken, also after it is given back: whether one is taken is the byte +0x12D91 of the village's work, [0x09B22E70]. At the gate (0x09A7B910) ours becomes the quest
  underneath; 59001 must never reach the field, where it would load some other quest's file.
- **The hunting log takes the title out of the quest's file** and prints with it as a format, so the file's texts are changed too, and a title has no '%'.
- **The list is made anew each time the Elder is spoken to,** also with a quest already taken; only the next step asks for that. The first build forgot what was taken when the request had ended meanwhile, and the gate led to a gathering
  quest. Three reviewers found it by reading. `ask_over` plays it, and fails on that build.
- **Talk by who asked, not by the last hunt.** A hunter's memory holds one hunt, and the next begins minutes later: by it almost nobody was left to say thanks, and some thanked who had lost to such a monster since.
- A trip without a quest opens the road now like a quest does, when a big monster falls to the player.

Regressions `ask_cleared`, `ask_party`, `ask_given`, `ask_over`, `ask_failed`, `ask_undone`, `ask_dead`. Rules: `asks_test`. Tests have requests off (`run_game.ps1`), or the first card of a level would shift.

## 2026-12-26: Cinematic lighting, one pass over the 3D scene

`host/psp/ge_picture_look_dx12.inl` (the pass), `mhfu_lighting_rules.cpp` (the numbers by place), `mhfu_lighting.cpp` (where the player is).

- **Where it goes:** a picture of MHFU's is one clear, then all 3D, then all that is flat. The pass runs at the first flat draw after 3D, once. The game's own
  dark veil over the lower screen is the first flat draw, so it lies over the lit scene as before. A picture that begins with something flat (pages with a figure on them) is left alone.
- **At the scene's own surface, not at the window:** at the window the HUD would be lit too, and screenshots would not show it.
- **Alpha is the PSP's stencil,** so the pass writes red, green and blue only.
- **Warm light makes snow look dirty.** The tint fades out above 0.8 brightness.
- **Before and after of the same moment:** `PSPRECOMP_MHFU_BETWEEN=2`, `PSPRECOMP_MHFU_LIGHTING_PAIR=1`, `PSPRECOMP_WINDOW=1`, several `PSPRECOMP_SHOT_BETWEEN` two vblanks apart. Shot v goes with
  between v or v+2: run it once with the lighting off and take the two that are the same to the pixel.
- **Only some scenes repeat to the pixel** from run to run: `roam_desert` does, the village and the hall do not (people). Compare builds there.
- Try numbers without a build: `tools/test/look_sheet.js` puts the same formula on pictures.
- **The glow is made 204 lines high at every resolution.** Made at a quarter of the picture it was as many pixels wide everywhere, so a thin rim at 8x and a pale mist at 1x. The review found it.
- **Lava is dark:** about 150 of 255 in red, next to nothing in the rest, so no threshold that spares the rocks finds it. In the Volcano red counts extra (`glow_warm`). Everywhere would be wrong: the orange rug in the Guild Hall lit up like a lamp.
- **A thing in the Desert camp's sky in some runs only is the Guild's balloon.** The game decides by itself whether it flies. Two pictures of `roam_desert` that differ in about 5000 pixels at (842..1052, 38..256) differ by it: run again.

Regression `lighting`. Switches: DIAGNOSTICS.md.

**Tried and dropped: more haze** (2026-12-27). The game's own distance fog, steeper from where it begins, sky and additive draws left out. At 1.1 times nobody would see it; at 1.5 to 2 times Pokke's far mountains lose their edge against the sky and the Forest's greens go grey, since the fog's colour is a flat grey or white and not the sky's. A better one would take its colour from the sky.

## One world per save slot (2026-12-26)

Files: `mods/living_world/mhfu_slots.cpp` (the moment), `mhfu_slot_file.cpp` (the files, no game in it).

**How the game keeps its three characters**

- The save object is at [0x09A44DA0]. +0x97C is the slot being played (0 to 2, -1 none), +0x08 the cursor of its lists. It is **not** cleared on the way back to the title, only when a menu for loading or for choosing a slot opens.
- +0x980 is an 8 byte mark of the last save, +0x988 the next one. A save makes a new mark at +0x988 and copies it to +0x980 when the file is on the disk; a load does so after the character is in place (0x088BB60C, 0x088BC620, 0x088BD540, 0x088BD2D8). So "slot 0 to 2, mark not 0, both the same, and not the pair seen last" is one event per load and per save, and needs no hook. The task says which: `cont_task` a load, `edit_task` and the village or a quest a save.
- **"MHP2NDG.BIN was written" is not that event:** options, gallery, install and downloads write the file too, and it is read before each write.
- The character is at [0x089CC558]+0x4A0, 0x6A938 bytes: name (18 bytes, UTF-16), sex at +0x13, seconds played at +0x3FC8. In the file slot n is at 0x1000 + n * 0x6B100.
- Three places save a character: the bed, a quest's end, the character maker. The game has no way to copy or delete one, only to make a new one in its place.

**What bit, or would have**

- **The game saves while the quest is still on for us.** `game_task` goes only after the save. What the end of a quest settles (the pack that came home, the region that is left) must be in the text made at the save, else a pack's things are in the pouch *and* in the snow again after a reload.
- **The hunters were read before the title,** at the first vblank. Now nobody has hunters until a character is loaded or made, and `guild_live()` is null until then.
- **The regions were read again as each quest began.** With writes only at the game's saves that would have thrown away every unsaved quest. Memory is what counts; the file is read when a character is loaded.
- **Slot and name do not tell two characters apart** (a new "Hunter" over an old one). The world in memory knows whether it is the one in the file; if not, the file is set aside as `.bak`, whatever the names.
- **Which world goes with a character is not a question of nearness.** The first version took the one whose hunter had played most nearly as long. With the usual same name, a hunter's world from before (`.bak`) then wins as soon as the character has played some hours without the mod. Now the slot's file is the answer, unless another one is of the very time of the save (5 s: an older save was put back) or the file is lost.
- **At the bed the game's file is on the disk six seconds before the game says so:** it waits for the music (0x088BC5E8). +0x980 is copied only then. So the world is written when the savedata program is done with it (+0x970 back at 0 after it was not, result +0x34 0, step +0x0C 5 or, from the list of slots, 8), and with the seconds the character had when +0x988 changed. Reading "not busy" alone comes some frames too early: the step begins before the program does. Seen in play for step 5 and for a new character's first save; step 8 at the bed (first save declined) only read.
- **A file that cannot be replaced** (a read-only one, another program's): the world goes beside it as `slotN.txt.new` and is found there at the next Continue. A file held while the character is loaded is read once more as the village loads.
- **A road only the player had opened was not saved** (no hunter had won or lost there yet): an older fault, but now every new character starts like that.
- Test switches that make a world (`GUILD_SEED`, `PACK`, `WORLD_QUEST`, `GUILD_TEST=0:`) act on the first character of a run only, so a second reading shows what was saved.

Bed by script, from Continue: walk `4000@10300,11150;10270,11420;u4800;b32768;u5500;1830,945;2340,640`, Square 7200; Cross 7500 saves, then Left and Cross at 8110 leave for the title; or Circle 7450, Cross, Right, Cross leave without saving.

Regressions `slot_two`, `slot_unsaved`, `slot_saved`, `slot_new`, `slot_quick` (the game ends 60 pictures after its file is written; from `runs/save_two`, local), unit test `mhfu_slot_file`.

## 2026-12-27: Errands for the lane's keepers

Files: `mods/living_world/mhfu_errand.cpp` (the rules, no game in it); the selling is in `mhfu_shelf.cpp`, on the same Sell list as the hunters' notes.

- **What to ask for** came from the game's own tables: what the village's gathering quests (10101 to 10301) give at their spots, less everything any shop of
  the village or the Guild Hall sells. Seven things are left that a beginner finds three or more of on one trip. So nobody can buy an errand's goods and
  sell them on at a profit.
- **Eight stalls, five kinds of wares.** Keepsakes, eggs and the cook's food are each sold at two stalls. The first build called a stall by its wares, and the hall's page sent
  everyone to the bridge: goods sold at the wrong stall go for a third of the price and the errand stays open. Two reviewers found it by reading.
  A stall is named by its place now (`errand_stall`; `errand_sign` for the paper, where about 31 letters fit).
- **Thanks last longer (150 minutes) than the pause between two errands (60),** so one record of thanks was not enough: the next errand took the first keeper's away.
- **A road can open while an errand hangs:** the keeper then says that a wagon came but had none, or the same mouth says both things.
- **A village without a past asked the same first errand every time,** whoever played: the choice went by the village's clock alone, which is 0 then. The hunts' dice are looked at too now (not thrown, so
  the hunters' lives stay the same with errands on or off).
- **A test pouch in the village** is `PSPRECOMP_MHFU_POKE` at 0x43C8 (item and number, two bytes each, low first): `ca000500` is five Iron Ore. Selling reads that one.
- `field_iodrome` depended on luck: the player's autopilot and the party's monster sometimes kept missing each other until the end (also on the build before; more time did not cure it). The hunter waits in area 158 now, where the monster comes by (`PSPRECOMP_HUNT_WAIT_AREA`): 5 of 5. Not enough: sweep w52 failed on it once more, the hunter was knocked or ran out of the area by one of its ways out. It stands in the middle now (10000, 7500): 9 of 9, 18 to 39 hits each.
- `elderquest` failed in about one run of six, on the build before too (3 of 15, against 2 of 13): two Popos out of reach used up the time. It may take 30,000 vblanks now; 12 of 12, though none of those needed them.

Regressions `errand_iron`, `errand_seeds`, `hall_list`. Control: `PSPRECOMP_MHFU_ERRANDS=0`, as the test runner sets it for all other scenes.

## 2026-12-27: Soft shadows where things touch

`host/psp/ge_picture_shade_dx12.inl` (the pass), `mhfu_lighting_rules.cpp` (how much, by place).

- **What a picture is made of,** the same in seven places looked at: sky (depth function 1), map and characters (write depth; leaves blend with an alpha test at 0x80), then water and glass (alpha test at 0),
  blob shadows, fire, smoke (no depth write), name signs, then all that is flat. So the pass goes after the last draw that is solid (`solid_in_the_scene`): smoke, water and names are not darkened.
- **Distance from depth:** w = row2[3] / (d + row2[2]) of `make_transform_constants` with view_to_clip. No normals are needed, they come from the distances (1/w is even on a plane).
- **With the modern camera the see-through feature is always on,** so any pixel may lack samples. The farthest sample is taken.
- **Dark dashes on the sand** (Volcano, Jungle) were pebbles about 5 units high: one sample right beside a point took all its light. The samples begin two points away and raise the horizon by half each.
- **At the picture's border there is nothing,** not the border's row again: repeated, it was a wall facing the eye and a dark strip of 12 lines along the top (found by the review with numbers, not seen by eye).
- **Once a sample costs twice as much as it needs.** Samples on one surface are drawn together (SV_Coverage), the others in a second draw: 1.35 ms became 0.9 ms (village, 1440x816, 4 samples, RX 6800M;
  the whole picture about 2.0 ms without, 3.0 with; most 4.7).
- **Not everything solid belongs to the scene.** At the smith's, the helmet one looks at is drawn solid over the flat windows, with a camera of its own. "After the last solid thing" was then after the look, and the village
  behind the window lost its shadows as long as the model was shown (a review found it by reading). `scene_batches` ends at the first flat thing after the scene; shade, lights and sun look no further. Regression `key_caps`: as many pictures shaded as lit.
- **Tune it on still pictures:** depth out of the game once, then the same formula in a script takes seconds a try.

Switch `PSPRECOMP_MHFU_SHADE`; regression `lighting` (shaded pictures are counted), unit test `mhfu_lighting`.

## 2026-12-27: Light from fires and lamps

`host/psp/ge_picture_lights_dx12.inl` finds the lights in the picture's own draws and follows them; the pass of the soft shadows lights each point from the eight that count most.

- **What glows** is added to the picture (source alpha, destination fixed ffffff), tested against the depth: flames, halos, sparks, balls of fire, lava's haze. Warm ones only (red at least 1.2 times blue):
  windows, steam and spells are not lamps. A sheet of more than 2.5 million square units is haze, not a fire; a pool of lava has up to 2.1 million.
- **These draws are still in the game's own points** (`b.skin`, unpacked on the GPU), so the finder unpacks them itself (`skin_corner`). The first try skipped them and found nothing in the hall, only a sun in the lane.
- **MHFU leaves the GE's view matrix empty**: the camera is in each mesh's own matrix. How the view moved comes from the map: the same mesh in two successive pictures, and the ground and walls outvote what walks (99% agree while the
  camera goes round). Taking the heaviest draw's matrix as the place did not work: another draw was heaviest a moment later, and the lights gathered at the eye.
- **A lamp out of sight still shines, a burst does not:** only what stayed in one place for 45 pictures is kept beside and behind the camera.
- **An `RGBA` target needs its alpha written:** the write mask left it out, and the openness kept there was 0: a black picture.
- **Time a function without its own printing:** 11.6 ms with the diagnostic's lines, 0.15 to 0.3 ms without. The graphics card pays 0.2 ms (Guild Hall, 1440x816, RX 6800M).
- **Eight places, not the eight first of a sorted list:** the first build dimmed all eight by the ninth, so a spark could make the room jump. A light keeps its place, fades out when clearly weaker, and only then another comes in.
- **Root constants must not be an array read by a counter** (`dynamicIndexed` in the disassembly): it worked on this card, the rules of Direct3D 12 do not promise it. Each light has its name in the shader.
- Limits: walls do not stop the light (so its reach is short), at most eight lights, and what is multiplied stays dark where the texture is black. A game that uses the reprojected pictures of the renderer as well (Coded Arms does, MHFU not) would see the lights stay behind in them: they are not turned there.

Switches `PSPRECOMP_MHFU_FIRES`, `PSPRECOMP_GE_LIGHT_DIAG`; regression `fire_light`.

## 2026-12-27: Shadows of the sun

`host/psp/ge_picture_sun_dx12.inl` draws the scene from the sun into two depth maps; the pass of the soft shadows darkens what the sun does not reach.

- **The game has a sun already:** the first light on people comes from one direction of the place, wherever they stand: (1, 1, -1) in Pokke, (0, 1, -1) on the farm. Ground painted dark in the plaza agrees with it. While the camera
  turns, that light is a picture behind the map (3 degrees in the test), so the direction is not read from the draws (it is in the game's own lights of the place, below).
- **The game draws only what the camera sees**, so a house behind the camera would lose its shadow. The place's pieces (the draws with the matrix of the place) are kept when first seen and drawn again only for a new piece or after a
  long walk. What moves is drawn each picture of the game's, into a map of its own.
- **The place is found by its matrix:** the camera times one size shared by the map's draws. People have the identity there (their points are already in the camera's space).
- **A matrix's size is not the thing's size.** All meshes of one model share the scale of its packed points (64011 x 39204 x 83113 for the farm's props), so "larger than 20000 is the sky" threw out the gate, the carts and Pokke's lift:
  on the farm only the hunter had a shadow, and every test passed. A review found it. Now the box of the points is measured: the ring of clouds over the farm is 12312 across, the largest real prop 1192.
- **What has a matrix of its own is followed:** 15 pictures in one spot make it a piece of the place, a small step from one picture to the next marks its mesh as moving (the lift's gondolas, the farm's swaying flowers). Two flowers of one
  kind side by side are not one that moved: the old spot must be empty.
- **The village editor rebuilds the model** at another address, and the old houses went on casting (217 pieces instead of 55). The place's number rises with the model's generation now.
- The painted mountains are not shaded: the effect ends between 3000 and 4500 units (6000 and 8000 until the hunting maps: the Jungle's waterfalls are only some 5000 from the camp, turned grey, and the box of the sky showed an edge).
- **Pictures between two of the game's use the same maps:** only the view turns, 0.1 ms each.
- **A wall that faces away from the sun gets 0.6 of the shade.** All of it was too dark for the village's mood.
- Limits: a house or person not yet seen casts nothing; people and monsters more than about 4500 away have only the game's round shadow; ground that is painted dark gets darker still; water, smoke and glass neither cast nor receive.

Switches `PSPRECOMP_MHFU_SUN`, `PSPRECOMP_GE_SUN_DIAG`; regressions `sun_shadows`, `sun_farm`, `sun_hunt`, unit test `mhfu_lighting`.

### On the hunting maps

- **The lights of the place are one object**, pointer at 0x08A62D78: three lights of 0x30 bytes, the first one's direction (towards the light, not of length 1) at +0xE0, the number of the place (u16) at +0x15C. 0x08860A04 fills it from the place's own data; 0x08860A78, 0x08860B24 and 0x08860C54 change its colours later, never its directions. So no table is needed, and each area has a sun of its own: (-1, 1, 0.5) in the Desert's camp, (1, 1, -1) on the sands beside it. It agrees with the first light on people in every area seen.
- **Not every area by day has a sun to speak of.** With one in all of them, areas under leaves, between cliffs, in the Swamp's rain and under the Volcano's smoke only became darker: 15 to 25% of the light gone and hardly an edge of a shadow in sight. Measured in pairs of pictures of one moment: how much of the ground lies in the sun, how much in the shade, how much light is kept. The list is in `mhfu_lighting_rules.cpp` (`sun_of`): 0.38 under an open sky, 0.20 where half lies in the shade, else none.
- **A wyvern is no villager.** The near map reached 2600 ahead, enough for people in Pokke; a monster a little way off had its shadow cut off along a line, or none. Twice as wide (3000 to each side of its middle, 5250 ahead) at the same fineness needs 4096 points instead of 2048 and costs nothing that can be measured.
- Left as it is: in the few seconds of the Jungle camp's opening flight the camera passes close to the waterfalls, and they are a little greyer.
- **Dunes have flat faces.** The shade by the way a wall faces drew triangles on the Desert's sand, where a face lay at a low angle to the sun. It now begins at 0.2 (the cosine) instead of 0.35.
- **Counters that run from the start prove nothing about a later place.** The first `sun_hunt` looked for "shaded" above 0 on the hunt, and the village had filled it already. It now wants the counts to rise within the area.
- **For pairs of pictures take the sun from the one picture that is kept**, not from every second one in the window: that flickers for whoever sits in front of it.
- Test hunter: `PSPRECOMP_HUNT_WAIT_AREA` also leads there without a target, and a warp to an exit goes to the ground there, not to the hunter's own height (the way from the Desert's 144 to 145 lies on a ledge 540 up).

### By night (2026-12-30)

- **Two maps have a night sky one can see:** the Desert (a moon) and the Snowy Mountains (stars, no moon). It pours in the Jungle, the Swamp lies in fog, the Great Forest has leaves overhead: pairs of pictures showed only less light there.
  The moon's shade is weaker (0.34, or 0.18 where most lies in the shade) and bluish.
- **By night the game lights people from somewhere else than where its moon hangs**, up to 136 degrees round (the Desert's 48). Shadows by that light fell across the moon's own. The area's object, `*(*(0x09A4F1A0))`, has at +0x3A4
  where the sky's glare is, far out (0x088CC24C fills it from the place's file, 0x088CB474 brightens the picture by it when one looks that way). In the Desert it is the painted moon. That hangs at 11 degrees, so the shadows take its
  side and never less than 40 degrees of height.
- **A glare is no proof of a moon.** The byte at +0x330 is 2 in every area, caves too, with a made-up place in some. In four of the snow's six night areas it is the day's sun, number for number, and their skies
  have no moon in any picture. The first version took it for one; a second reading looked into the files. The snow goes by the game's own light, as by day.
- **Every area with a shade by night has been looked at** (2026-12-31, the last four in pairs with the final numbers: the Desert's 49, the snow's 105, 106 and 109). How much of the lower half of the picture gets darker: 2 to 43% in the snow, 72 to 82% at the
  Desert 49's entrance, which lies under cliffs. In its middle the sand is lit and the great rock's shadow has an edge there, so it keeps its 0.18. One view of a place is not the place: judge it from its middle too.
- **The purple ring round the Desert's moon, over the cliffs too, is not ours:** it is there with the game's own look and with `PSPRECOMP_GE_BLEND=0`, and that picture has none but the usual blend factors. (Not compared with a PSP.)
- To get there: `PSPRECOMP_HUNT_WAIT_AREA=49,10500,300,11000` with `PSPRECOMP_HUNT_WARP=1`. Leave `PSPRECOMP_MHFU_SUN` unset to see an area's own strength; `:all` overrides it.

Regression `moon_shadows`. The log says of each place where its light and its glare are (`[lighting] stage …`).

## 2026-12-27: Hunters who fought with the weapon on the back

The owner saw it. All blows and hits were right; only the drawing was not.

- **The core's hunter class (table 0x089BAF48) draws the weapon as in town:** its method +0x78, 0x088D3F68, always hangs it on the back, whatever the motion and the drawn bit. On a quest the player has another table, 0x089BB3CC (in game_task), with 0x09A933C0 there.
- **That one goes by +0x7F2:** 0 or 1 in the hand, 2 on the back. The player's step sets it each picture with 0x09A92228 (object, 0), from class, motion (+0x324), how far the motion is, and the drawn bit; 0x09A70598 (object, place) sets the state of the weapon's own parts (+0x612; attacking with act +0x298 = 1).
- So the weapon changes place in the middle of 1002 and 1003, as the player's does, and hangs on the back while a hunter is thrown (208): the game has that rule itself.
- +0x7F4, the weapon's record, had been looked up with the player's model at set-up (`kWeaponRest`); it is looked up again for each hunter.
- **Compare the memory of the player and of one of ours at the same moment.** That gave the table and the field in one look; pictures of a fight had not.

Control `PSPRECOMP_MHFU_FIELD_WEAPON=0`; the 27 field scenes forbid `strikes with the weapon on the back`.

## 2026-12-27: Hunters who walked through the tables

The owner saw one in the Guild Hall. Logged with `PSPRECOMP_MHFU_VILLAGE_LOG=6`: four times in one `hall_lively`, each a hunter getting up from a bench, up to the table's middle.

- **A path leaves out the node it starts at** (`graph_route`). Someone on a bench is not at that node yet, so the first leg went from the bench to the second node: across the table. They walk to the first one now (`get_up`).
- **The short cut at the start of a path** (a first point that lies behind is left out) did not ask what was in between. It looks for walls and tables now (`way_clear`), in the village too.
- **Walkers are placed by the mod,** so the game's walls do not stop them, and steering round people knew nothing of tables. `out_of_table` keeps them out whatever the reason.
  That alone was not enough: with only the tables solid, two hunters stood walking on the spot against them.
- The way along the back wall of the dining room brushed the fire bowl by the door; it goes round it now.

Three seeds: nobody in a table, a bowl or a post, nobody stuck at one. `hall_lively` forbids it; control `PSPRECOMP_MHFU_VILLAGE_TABLES=0`.

## 2026-12-28: Daylight where the Guild Hall's old way out was

The owner: "The og lighting on the guild hall entrance still exist, that should be removed". A white sheet lay on the floor between the hall and the dining room, where the open door used to let the day in.

- **What it was:** 15 corners of mesh 0 of the hall's *second* model (record 0x09D63C60, size 0x3750), at height 17, x 4124 to 4553, z 5802 to 6110, added to the picture. The other half of that mesh is a window's light and stays. The hall's own model has daylight in its corners' colours there too (179 of them).
- **The model in memory is not what is drawn.** The record's second word points to a copy of its data in video memory (0x0418B500), and the game draws from that. Changes to the model alone changed nothing in the picture. The corners are blackened in the copy now: black adds nothing.
- The hall's own corners there are no brighter than the fires make them (`canteen_shade`).
- **How it was found:** `PSPRECOMP_DX12_SKIP_BATCHES` leaves draws out of the picture; halving the range five times gave one draw. Two guesses made before that, from positions alone, were wrong (one was the carpet).
- With `PSPRECOMP_MHFU_HALL_ROOM=0`, the hall as the game has it, the light stays: there the door is open.

Regression `hall_doorway`; control `PSPRECOMP_MHFU_HALL_ROOM=0`.

## 2026-12-28: Six more of the old village hunter

The owner, of the Guild Hall: "a bunch of basic looking hunters ... They look exactly like the village hunter".

- Our hunters and the lane's guests are made from the village's record 8, the old village hunter, and wear a body of their own over him. There was room for 40 bodies a visit. With the lane's guests and the dining room it takes 47, and whoever came after the fortieth went about as him.
- There is room for 60 now (12.4 MB of the 15 MB with all 47 and their changes of clothes). Should a body still fail, no one is drawn there: that model is his alone.
- **A limit that is reached should say so.** The log had 40 bodies and 46 people for days, and no line that put the two side by side. It has one now: `47 of 47 are dressed`.

Regression `hall_seats`; control `PSPRECOMP_MHFU_VILLAGE_BODIES=40` (40 of 47).

## 2026-12-28: The cave with the great sword

The owner asked whether it had been tried since the Farm's crash. It had not. By its door at (13000, 10273) on the Farm one comes to stage017; the way back is at (15200, 3600). In, the view once round before the sword, out, and home by the lift, with every mod on: no crash, no hole in its walls. Regression `farm_cave` (no switch makes it fail).

## 2026-12-28: The Felyne Kitchen's fourth wall

The Kitchen (stage013; model record 0x09D63D60, size 0x34400, 7 meshes) was made for a camera that stands at (4803, 212, 6329) and looks one way. The front (+z) was open: no wall, the roof ending at z 6195 and the side walls at 6100 and 6208, the floor at 6290.

- `kitchen_front` builds it at z 6291 from the room's own planks, timber and roof: a door where one comes in, two windows (both gone since 2026-12-29, see "What lies behind a wall"), and the roof, the sills and the side windows' awnings carried on to it. Some of the food that hangs on the left wall hangs here too.
- **Through the new windows it was black.** The sky is a ring of eight sides with one left out, just behind this wall: (60946, 50138) to (-46893, 43864). It has that side now, in its neighbours' picture.
- **Two edges that only meet show the sky in a dotted line.** The added roof starts 24 units inside the game's and 4 over it, and the wall runs 12 up behind the roof.
- In the game's own view nothing of it is drawn (0 of 25 pieces): the eye stands outside.

Regression `kitchen_orbit`; control `PSPRECOMP_MHFU_MAP_LOOK=0`.

## 2026-12-28: The dining room's carpet

What lay by the window as a rug was a square of the hall's bare earth floor. It is a piece of the hall's own carpet now ((4185, 5725) to (4510, 5990) in the hall's model).

## 2026-12-28: The music has never played (fixed the same day)

Found when the village's theme was recorded for a video: two minutes in Pokke gave wind and a Felyne, no music.

- The game does its part: it loads a track for each place (village 2,436,624 bytes, Guild Hall 1,392,144, Farm 1,306,128, Kitchen 1,081,104) and asks for it to be decoded. `PSPRECOMP_ATRAC_DIAG=1` shows the answer: `decode id=0 samples=0 ... finish=1`, once, and the game gives up.
- All 132 tracks loaded in our runs so far are ATRAC3 (format tag 0x0270). The FFmpeg we ship was built with `atrac3p` (ATRAC3+, which the movies use) and without `atrac3`. The full ffmpeg plays the same files.
- **"Sounds like the PSP" was said of a recording without music.** The checks of 12-10 and 12-15 looked at loudness and at the movies' sound; nobody asked whether there was a tune. The host said nothing either. It does now, once a track and without a switch: `[atrac] cannot decode ... (ATRAC3): it stays silent`.
- **The fix:** the same FFmpeg 7.1 built again with `--enable-decoder=atrac3`; only `avcodec-61.dll` changed ([BUILD.md](../vcs/third_party/ffmpeg/BUILD.md)). The old one decodes 0 of the 132 tracks, the new one 132 without an error. The pictures of all 22 movies of both games are the same bytes with both.
- **Then the loop was wrong as well.** The host counted from the file's first sample. The PSP does not (uOFW, libatrac3plus): the encoder's lead-in (second number of the `fact` chunk) and the codec's delay (69 samples for ATRAC3, 368 for ATRAC3+) come before the music, and loop points are counted with the delay added. The first and last call give a part of a block; the jump back comes after the block that holds the loop's last sample. `host/psp/atrac_timeline.hpp`, test `host_atrac_timeline`.
- The proof that 69 is right came from the tracks: counted that way, the loop of all 106 looping tracks ends exactly with a block. One sample off and none would.
- `av_seek_frame` cannot be used for the jump: it works from the file's rounded byte rate and can miss by a block. The blocks are all the same size, so the host seeks to the byte, four blocks early, and drops what those give. The result is sample for sample what playing on gives.
- A second reading against uOFW found cases MHFU never reaches, now fixed as well: a counted loop said "finished" one round early; ATRAC3+ files with small blocks were taken for ATRAC3; a lead-in of 0 means "one block"; a reset forgets the loops. MHFU asks for 0x7FFFFFFF loops, or 0 to let the track end. **Known limit:** a loop streamed through a small buffer is not read again from its start as the PSP does; the host has the whole file and tells the game that no more is needed (-3). No game here streams one, and Coded Arms does not use this library at all.
- **Music moves the game's clock a little.** The pictures (30 a second) come on odd vblanks where they came on even ones, and a hunt's luck runs differently. Full sweep: 165 of 171 passed; the other six had one exact vblank or one lucky hit in their expectations (five of them pass with the old library, on the same build). In Pokke the crowd's random start can shift it too, from run to run. Expect `vblank=1379[01]`, not `vblank=13790`; all such checks do now.
- A copy of the exe in a folder of its own needs `MHFUNative.ini` beside it. Without it the game draws in software and is so slow that it looks frozen.
- Cost: 0.06 ms a block, 1 ms at worst. The short stall in the sound at 60 s of the recording is the village loading.

## Films without the player (2026-12-28)

- `PSPRECOMP_MHFU_HIDE_PLAYER=1` leaves his body and weapon out: the mark round his draws (0x08860EC0 to 0x08860C54, made for the see-through posts) gets the value 0xFF, and the renderer skips draws marked so. The game does not know.
- **His round shadow is not between those marks.** It is a draw with a matrix of its own, up to 31 units aside of his feet; what stands within 40 is moved out of sight. (It was 70, and a villager who ran past him lost their body for a moment.)
- **An empty lane was blamed on the switch, wrongly.** The control (Living World on, switch off) was as empty. Counted over a run, 5 people are about there on average and 9 or 10 at the busiest (near vblank 6,240); the film had caught a quiet moment. The people come and go; the test before the claim was missing.
- **A poke of overlay code is written again after each area change.** The one that hides the names in the village lands in other code on the Farm, where the camera then no longer turns. To hide only the player's name, blank the name: `PSPRECOMP_MHFU_POKE=0x4A0:0000`.
- **`fade_in_way` could fail by chance:** its log line came on even vblanks only, and with music the pictures may fall on odd ones. It is written once per step now, whichever vblank that is.
- **Who the game's own camera does not see was missing from our views** (a monster gone, its shadow still there). One function decides it: 0x088160E8 (camera, middle, radius) answers 0 for what is outside the view or too far. Its two callers, 0x0884C9B8 and 0x0884CB24, then do not put the character into the layers to draw; 0x0884CBD8, which does, also refuses what is 1600 or more behind the camera, by the depth row of the view matrix (camera +0xB88, step 0x10). While a test view (`PSPRECOMP_MHFU_VIEWS`) is on, all are seen and the depth is that view's. Without such a view nothing is hooked.
- **A fight is filmed best from above, by a camera that goes with it:** a line `V follow far down yaw turn` in the file of `PSPRECOMP_MHFU_VIEWS` hangs over the middle of a party and its monster (`field_middle`), springs after it, pulls out as they spread, and climbs over a wall that stands between. Still cameras lost a Tigrex at its first charge.
- **The party does not wait for the film.** While the player walked up to area 97, about four minutes, hunters with gear of level 14 took a Blangonga from 1,359 health to 57. With level 6 there was a fight left to see.
- The dark patch under a large monster on a slope (the Blangonga in 97) ended in a straight edge on one side. The game's own does the same; repaired in "A large monster's round shadow on a slope" below.
- **A line that slides shows a change better than a dissolve** (the owner's choice): both pictures are sharp all the time, and the eye can follow the line. Two runs of one script with one views file match well enough for it, as only people and smoke move.
- **Whoever stands still long enough gets talked to:** from about vblank 9,980 in `village_crowd` a talk box opens over the picture. Films there start again earlier.
- **Open:** in `field_hypnoc` from a test view the Hypnocatrice, shadow and all, is gone for 40 vblanks (17,358 to 17,396), before that change and after it. Films of the same vblanks with the game's own camera show it all the time (a fight that ran differently, though). The films leave the moment out.

## The far side of Pokke Farm (2026-12-28)

The Farm (stage046) is an island in a lake, and its fixed cameras look north. Turned round, there was a sky like night with hard seams, and nothing under it.

- **Two models, two records:** 0x09D64F60 (0x28D40 bytes, 9 meshes: sky, mountains, shore, ground) and 0x09D650E0 (0x254A0 bytes, 73 meshes: clouds, water, everything that moves). The cave of the great sword is stage017 with models of its own; it was complete already.
- **The dark is only paint.** The sky's columns on that side have the same picture as the others and vertex colours near black (4 of 15 at the horizon, where the bright side has 12). The same triangles go over them, 0.8% nearer, in the bright side's colours by height. The game's own triangles stay.
- **The clouds are a ring with a rhythm:** 18 columns, 20 degrees apart, the picture round every six. Four of the columns are missing on that side. Columns turned by 240 degrees fit there with their own UVs, and the ends take the game's own corners, so there is no seam and the clouds drift through it.
- **The land is the north's own,** mirrored and turned, the mountains at 0.52 of their distance and height (the same size to the eye): this side's sky is only 33000 away, the north's 77000.
- The water's surface is one flat mesh at y -33. It goes on round the south from the edges of the game's, in the same mesh, so its waves move alike. Its texture's scale and turn were read off the game's triangles.
- All of it is added, 3 ms and 8 ms at load, off with `PSPRECOMP_MHFU_MAP_LOOK=0`.
- **Open:** the pale beams that hang in the air there from the steps are the game's own: the light shafts of the cave, whose rock is not drawn on the Farm.
- **Slits in the hunter's house:** the sky shone in beside the new corner and behind the pillar by the item box. Rays cast through the model from three places in the room, a quarter of a degree apart, named both to a few units. Looking at pictures had only said "about there".

## A fight from the hunters' side (2026-12-28)

- The owner found the fights from above "not cool enough". `V face far down side turn` puts the camera low behind the hunters, looking past them at the monster, with springs. Five settings in turn, 5 seconds each, over a whole fight; the best moments are cut from that.
- **A hunter who blinked in the film** was our switch, not the game: whatever stood within 40 of the hidden player's feet was moved away with his round shadow, parts of a fighting hunter too. A log of the matrices caught there told them apart: a body's has size 1, a shadow's its model's (thousands). Only the second kind goes now.

## Potions, and films in 1080p (2026-12-28)

- **Hunters of the village rubbed their bellies in a fight.** The owner saw it in the film. Motion 402 is what follows a meal, not a drink. The player's potion is 406 for 82 vblanks, then 407 for 130, and it heals at the change. Ours do the same now, at the same moment.
- **The green light and its glints** come from 0x09C60DA0 (hunter, 0, which, bone, 0; size in f12). The potion calls it from 0x09AAC8A0 with which = 0, bone 10, size 4.0; 1, 2, 3, 5, 6, 7 and 9 are other items' lights. It takes any hunter object, ours too. Seen beside the player drinking in the same picture: the same rings.
- **A fight filmed before a fix has the fault still in it.** The first hunt in the trailer was older than the repair of `PSPRECOMP_MHFU_HIDE_PLAYER`, and its hunters blinked. The other two had been filmed again, that one had not.
- **The picture's size for a film** comes only from the settings file: `PSPRECOMP_CONFIG` names one with `InternalScale=4` (1920 x 1088, cropped by 8 lines). `PSPRECOMP_INTERNAL_WIDTH` and `_HEIGHT` change nothing in the renderer.
- **The same script does not give the same hunt twice** (music and other threads move its luck), so a moment seen in a first run is not there in the second. Film the whole fight, cut afterwards. A minute of 1920 x 1088 pictures is 11 GB: make them into video a hundred at a time while the game runs.
- **A fight needs long shots.** The first cut of two of them changed the view every one to two seconds: the camera file changed it every four, whoever drank got a cut of their own, and the film was cut inside those again. The owner: "Cuts happened too quickly". One `follow` camera, low (10 degrees) and near (470 for a Blangonga, 680 for a Tigrex), turning 2 or 3 degrees a second, shows who does what to whom; two pieces of 5 to 13 seconds are enough. Where its circle meets a cliff it films the cliff: choose the yaw where the ground is open.
- `V drink far down side` in a views file cuts to whoever drinks, their monster behind them, and back. Its first version left the picture at 0, 0, 0 while nobody drank; two fights were filmed black before anyone looked.

## What lies behind a wall (2026-12-29)

The owner saw the trailer: "Back of the house kitchen shows windows towards outside... it should be just walls considering it's the entrance to your house". The wall had been designed from inside its own room.

- **House and Kitchen are one building in two models.** The house's west wall (x about 1600, white plaster) has a dark passage with two blue cloths, z 882 to 1016; the prompt for the Kitchen is there. One comes into the Kitchen at its front, so its front wall (z 6291) is the other side of that wall. The Kitchen's +x is the house's -z, and both have the game's own windows there.
- So: no windows; the passage's other end, dark, with the two cloths (the Kitchen has them itself by its way in: mesh 5, material 1); and on each side a shelf of jars, tubs and gourds, copies of two of the back wall's, turned round. All of it is taken from the room's own model at run time.
- **Before building a wall, ask what the game has on its other side,** and look at the models of both places.

## Hair in plain clothes (2026-12-29)

- "Everyone has the same hair color of grey?": hair files are grey and a routine lays the colour on (see "Weapons, hair and helmets in town"), but bodies in the game's plain clothes took another way through `mhfu_bodies.cpp` that never called it. Colours go round in turn now, so nobody beside a neighbour has theirs, and the bare heads go through all 20 styles.
- The test had asked for hair colours of *hunters*. `village_bath` asks for the bathers' now.

## Filming fights and the village, once more (2026-12-29)

Ten agents looked at every clip of the trailer picture by picture; about eighty faults, most of them real.

- **`V head far down side turn`** stands before the monster, so many degrees off the way it looks, on the side without hunters; it goes higher when something or somebody is within 230 of the eye. `face` stands behind the hunters, and a monster that turns to one of them shows its back there: a third of the old film was tails.
- **Weapons and people:** the three films had the same party (guild seed 7: lance, gunlance, gun). `PSPRECOMP_MHFU_GUILD_SEED` gives others, `PSPRECOMP_MHFU_FIELD_CLASS="7,2,10"` their weapons in turn.
- **Two who fight hand to hand stood in each other** when they chose the same side. Each has a side of their own now (`own_side`).
- **The talk marks** (yellow bubbles, the red arrow) are quads in the frame's own display list and a small shared model. Films leave them out with `PSPRECOMP_GE_SKIP_PCS=0A400000-0A4FFFFF,0A500000-0A5DFFFF,095A0000-095C3000` (the switch takes ranges now). Skipping only the addresses a texture watch names is not enough: lists in a row are folded into one draw, known by its first, and the second is drawn when the first is left out.
- **A build could not link while a copied game ran:** the step after it copies FFmpeg's DLLs, which that game holds. Only files that differ are copied now.

## What a slow camera shows (2026-12-29)

The review's faults were repaired by one agent for each area, and each repair looked at by another who had to find what was still wrong. Not quite half needed a second round, so the second pair of eyes paid for itself.

- **The game's fir texture holds a body and a tip as two pictures** in one sheet. Stretched over a whole tree it is smeared, with a square top; ours are drawn in two pieces now. **Coordinates must stay a little inside each piece** (0.495, not 0.5): right on the edge the filter mixes the clear texels beside it in, and a line of sky runs down every tree.
- **On a steep face the texture must run down the slope,** not along x and z: seen from above that is fine, from the side it is stretched into bands. The rock's picture is moss at both ends and bare only in its middle; repeated whole it drew moss in level stripes across the cliffs.
- **Hot water without a new texture:** the green water of the game's own pool can only get darker by multiplying. With TFUNC set to *add* the corner's colour (and set back after the piece), the same picture becomes a milky turquoise. Three coats, a deep one, a middle and a thin top, let an arm go on under water and hide what is deeper; the game draws them after the people.
- **Steam** as bent sheets folds over itself from the side, and the fold is a hard edge. Flat sheets, thin (0.24 to 0.3 at most) and faded to all four sides, many at different turns, show none.
- **Shadow patches on a snowy roof:** its faces lie at a very low angle to the sun, where the shadow map cannot say light or shade, so whole triangles went dark. How deep a shadow may be goes by the angle now (0.6 at a cosine of 0.15 to 1.0 at 0.55); whether the sun reaches a face stays as it was, which the dunes need. Flat ground is at 0.577: nothing changed there.
- **A place outside a door is seen through the windows too.** The snow laid outside the house's new door showed as a floating rectangle in the game's own window until it was cut to what the door shows.
- **Somebody who begins outdoors must be there from the first vblank.** Visitors were given a first place on the great steps but kept the staggered times made for coming out of a door, so they appeared on the stones in full view, bent for one picture. Only a camera on the spot at that moment showed it.
- **A row of hunters needs room for what is on their backs:** 80 apart is enough for people and too little for a hunting horn. Three armed hunters stand two and one, 115 apart.
- **Three games and several video encoders at once starve each other:** a village scene took 487 s beside eight encoders, a like one 72 after they ended. Encode at low priority, or after the runs. Watch the disk as well: 181 old copies of the game had filled 18 GB.
- **The Farm Lift's crates** come over the cliff from the west at z 11,640 to 11,900, sink from about y -450 to -600 (their bottoms), turn at x 13,740 and go back; with the mod off one sees all of it. The hollow's lawn lay at -480, with a Felyne home, a fir and the stair in their way. Its north-west corner is a rocky gully now, floor at -690, with a rail along its rim; the stair is 225 further east, the home behind the bunkhouse. **Before land is laid out, film the empty place with the mod off for a whole round of whatever moves there:** the pictures of one moment showed a crate or none. Measured from two eyes, one from above and one from the side: a unit is distance / 437 of a picture 644 wide.
- A height field makes such a cut by itself: two of its lines are drawn to the bank's edges, and squares with more than 110 between their corners get the rock's picture down the slope in place of grass.

## A large monster's round shadow on a slope (2026-12-29)

- **What it is:** one flat, level card, 552 corners, 1272 by 1101 at half size, blended over everything solid (no depth write, not lit, one colour). On a slope one half of it is under the ground, and the ground cuts it in a straight line. The original does so as well (`PSPRECOMP_MHFU_LIGHTING=original`). People's shadows are another mesh of 6 corners, small enough not to show it.
- **What we do** (`host/psp/ge_picture_ground_dx12.inl`, with the Living World's lighting): the card's own picture is laid on the depth of the place, point by point: full up to 0.55 of its reach above and below, gone at 0.9, and only on ground that is upright enough, not on cliffs. The game's draw is left out. On level ground both look the same.
- **Three steps:** before the first body, how far away the place is; after the last one, the same again; where the game's first card comes, the shadows. What the bodies changed is a body and gets none; what comes later (the game lays patches of snow, moss and lava over the ground *after* the bodies) is ground. The first build drew all of it before the bodies, and such patches would have covered the shadow. The second had only the first record and guessed "still about that far away", and that guess painted feet a good way off. Reviewers found both, the first one in old frame traces.
- **On a slope the samples of one pixel are not equally far away.** The third build asked whether a sample was *as far away as* the nearest or the farthest one of before; on a slope most lie between the two, so bare snow counted as a body and hardly a shadow was left. The log's count of shadows was the same as ever; the pairs of pictures showed it at once. It asks for "outside the range" now.
- **Each sample for itself:** a tree that is see-through before the hunter leaves single samples of a pixel out, and one answer for the whole pixel would show as a grid of dots. By the same reviewers, as was the row along the picture's edge, where a neighbour outside the picture gave a wrong slope.
- When anything does not fit (another mesh, a place drawn after its people) the game's card stays.
- **Both pictures of one moment:** `PSPRECOMP_MHFU_BETWEEN=2`, `PSPRECOMP_MHFU_LIGHTING_PAIR=ground`, `PSPRECOMP_WINDOW=1` and `PSPRECOMP_SHOT_BETWEEN`; since today with a test's own views too. Not on the vblank where a view changes: the picture between belongs to the old one.
- Cost: about 0.25 ms of a picture on the graphics card in a fight with a Blangonga on the snow (2.80 ms without, 3.05 with; the middle of some 100 pictures each, in one run each, nothing else running). Less where no large monster is near: then none of it runs.
- Looked at: snow, the Great Forest, the Desert, the grass and snow patches of the Snowy Mountains, the Volcano. Not looked at: a see-through tree right before such a shadow.

## Packs on every map, and who is asked at a counter (2026-12-29)

- **Seven maps from tables, not code.** What lies in a pack comes from the game's own lists: what the player gathers on that map, and what its small monsters give. No rarity above 3, nothing that quests ask for; most sell for well under 1500z in all, and nothing holds them to it. One loss in three leaves one: the player then finds one about every 1.6 to 3.5 hours, as with every loss on the Snowy Mountains alone.
- **The numbers of the areas** are painted on the game's map; no table was found. One picture of each map with the Map in the pouch, matched to which stage leads to which. A test asks for a number of its own for each area; it cannot tell a swapped pair.
- **A tour finds what the rules cannot:** the pack goes along to every area the test hunter comes to. In area 4 of the Swamp and area 8 of Forest and Hills it had no place for whoever came in on one side: the way in does not lead to the rest of the area without a climb the mesh does not know. It is looked for by the other ways in now, and once more when the player comes back. The tour's own switch had hidden half of this, as it cleared the mark that said "nowhere"; a reviewer read it in the log.
- **A place found is not a place reached.** (Seen when a test hunter was sent to fetch each pack, not only to look for it.) The usual route map leaves long walls out, as they close narrow ways; the Volcano's pack lay behind one, and in the Jungle another behind a row of trunks. With every wall in, the Jungle's area fell apart. The reason was older than packs: **the game's own mover (0x09C417E0, game_sub) does not feel every wall.** The upper half of a wall's flags is met with a mask: a hunter goes through walls with a bit of 0x8004 (0x4000 too while the game's +0x6AF14 has bit 2), the camera through 0x8009. Characters with 1 at +0x1E9 bring a mask of their own (+0x27C); those with 0xC at +0x1E8 have 0x8086 on 14 stages. While 0x088DA324 says yes (a few motions of the player's hunter), a wall with 0x8000 is felt after all. Those a hunter does not feel are left out of the walls now, for every route (`mhfu_adapter.cpp`): of that area 28871 cells can be walked with every wall in, 16113 before.
- So a place is looked for with every wall and no ledge up or down (the grid drops through walls: 88 such links in the Forest's area 39), then with ledges, and only then as a rule; and each time first within a few steps' walk of a plant, as one in the Forest lay in a pocket that only the map thought open. Checked by going there: `PSPRECOMP_GATHER_ROAM=1` on a map without a quest, things in the pouch at home.
- **With one pack at a time, order was no question.** With seven maps a party can have two, and said "now we've left another" of the older one; two brought home before the counter was laid out left only one's goods on it. Both have a test that fails on the build before.
- **A test that compared lines after they had been made unique** could not fail.
- **Who is asked when the player presses the button:** lobby_task's 0x09A79EF0 (talk, hunter, person, best; f12 = 400, or 250) is called for each of the first 20. Within 60 degrees and that far, it takes who is most in front, then who is nearest; +0x2FC of a person is the place in that order (0xFFFF none), +0x2F8 how far, and byte +0x482 = 1 leaves them out. So a villager who walked between the player and a counter was asked instead of the keeper. While the player stands before a stall and faces its keeper, everybody else of ours is left out, customers too: letting those who stand there be asked brought the fault back (`village_counter` caught it).
- That fault had been there since people walk in the lane. It showed when the crates' gully, far from there, moved everybody's walk a little: `village_counter` failed. A scene that fails after a change elsewhere is not "drift" until one has looked.
- **Overlay code in the files under `overlays/`:** address = offset + the file's own load address (header +8; 0x09A5F300 for the tasks, 0x09C19100 for `game_sub`), its header of 0x40 bytes counted in. Sixty-four bytes off, everything still reads like code.
- **PowerShell's short names win over functions:** a helper called `Rd` ran Remove-Item instead. It found nothing to remove. Give helpers full names.

Regressions `village_counter`, `pack_lost` (with `PSPRECOMP_MHFU_PACK_CHANCE=100`), the other `pack_` scenes; controls `PSPRECOMP_MHFU_VILLAGE_COUNTER=0`, `PSPRECOMP_MHFU_PACKS=0`.

## A roar is no blow, and parties that gather on their way (2026-12-29)

- **What was wrong:** the owner saw our hunters thrown about by the Tigrex's roar, "unlike when the player gets shouted at". We took every attack that touched one for a wound. A roar is an attack too, with power 0: all three were on their backs and had lost 80 to 218 health.
- **The game's own table.** An attack has its power at +0x1E, its kind at +0x1F and its weight at +0x24. When it lands (0x09C43000), kind and weight go to the hunter's +0x3CA and +0x3CC; the hunter's step in `game_task` jumps by the kind through the table at 0x09C0C270 and starts an action through the object's +0x6C.

| Kind | What it does | Motions of the player (vblanks) |
| --- | --- | --- |
| 0x16 to 0x19, 0x1A to 0x1E | A roar, and a stronger one (ear plugs 0x5A, 0x5B stop them) | 211 for 94, 138, 182 or 226, then 212 for 120 |
| 5, 6, 7 | Wind of wings | 218 then 226; 7: 227 for 170 |
| 0x13, 0x14 | The ground shakes | 26 for 160 or 80 |
| 2, 0x1F | Thrown | front 205, 206, 207; behind 208, 209, 216 |
| 3, 4 | Flung up, some 265 high | front 213, 214, 215, 216; behind 219, 220, 215, 216 |
| others, by weight | under 11 a stagger, else knocked down | 201; front 202, 216; behind 204, 207 |

- **How the times were read:** `PSPRECOMP_MHFU_PLAYER_ACT` tells the player's own hunter to do an action (group, number) at a vblank, and `PSPRECOMP_MHFU_FIELD_SHOTS=1` writes each motion as it begins. No monster is needed, so every row is one short run.
- The table is in `mhfu_answers.hpp`, without a type of the game's, so `moves_test` runs it alone. Control `PSPRECOMP_MHFU_FIELD_ANSWERS=0`: every touch is a wound again.
- **A roar that reaches nobody proves nothing.** In the first two hunts the Tigrex roared from 1300 away. Several seeds were needed until a log said "covers its ears"; no scene of the regression counts on it, the unit test does.
- **Parties that only pass** used to run straight through. Now they stop at one or two plants near their way, from the quest's own list of what grows where, stand round each with room for what they carry, pick with the player's motion (405, 248 vblanks, again after 22), and wait for the last of them. What they find is not counted, and the player's plants stay whole. Ore and insects need a tool in the hand; how they got it is further down.
- **A path ends within 30 of its goal.** Asked to come within 25, all but one stood beside the plant until their time ran out.
- **75 apart is not apart** for people with a lance or a heavy bowgun on the back: bodies clear of each other, weapons through each other. Those who pass keep 150 and go slower behind another.

- **What a second reading found** (all mended before this was committed): a thrown hunter slid through thin walls, as only the floor was asked and no wall; a roar in the middle of a climb left them between two floors; a party knelt down beside the player's own large monster; the lost pack's point is one of kind 0 as well, so they would have picked at it; a hurt hunter whom a roar reached drew the weapon only to put it away again to drink. The scene that had shown the gathering had a Velocidrome in it.

Regressions `field_gathering` (all three gather; control `PSPRECOMP_MHFU_FIELD_STOPS=0`) and `field_passing` (a large monster is there: nobody does).

## A party walks as a group, and rails where one could fall (2026-12-29)

- **What was wrong:** the owner saw a party run through the forest in a file, evenly spaced: "should be more like a group, beside each other", and walking "where it makes sense".
- **How they go now:** the one nearest to where they are bound leads; the others have a place to its left and right, a little behind, that drifts by some 25. No room there: closer in; none at all: behind. They walk (1.9 a vblank) unless there is far to go or a large monster is about. Control `PSPRECOMP_MHFU_FIELD_GROUP=0`.
- **A motion's speed is at +0x14 of its channel** (object + 0x80 + channel * 64), not +0x18. 0x088637C4 adds +0x14 to the time at +0x10; +0x18 is where a motion that repeats begins again. Playing a motion sets +0x14 to 2.0 (0x08864274), easing into one leaves it, so whoever changes it must set it at every vblank. The first version scaled +0x18: nothing looked broken, but the feet did not keep up with the ground. A second reader found it in the game's code.
- **What else the second reading found**, all in the first version: whoever led was the lowest number, so those in front turned round and came back; with no room beside the leader two of three switched between standing and running some 40 times a second (a stop distance and a "run" distance that crossed); a step beside the leader was checked against the paths and not the walls; a monster that appeared cut their time limit from 6000 to 1800 vblanks and a party that had walked for 30 s was gone at once.
- **A test camera far from the player loses ground.** The game asks two questions about what is in view: 0x088160E8 (people, monsters) and 0x08816060 (is it ahead, and not too far), which decides about pieces of a map with a matrix of their own. A view that stands far off the player failed the second: a piece of the Desert's floor was missing, the backdrop's sand showed 6800 lower, and our sun shadows lay down there, away from the feet. We looked for the fault in the shadows for a while; it was the camera. Test views answer yes to that question now. The player's own camera never had this.
- **A hunt has no walk.** Which motions exist depends on where one is: 0x088D6108 (person, number) gives 0 for the village's walk, 2 and 102, on a hunting map, and the mod had played that 0: the channel stayed empty and three hunters slid over the sand with still legs. Every check passed, for they looked at places and paces and not at feet; in the film it took a row of frames a fifteenth of a second apart to see it. The slow pace a hunt does have, 49, is the crouched one. So the walk is kept: a motion is one block without an address in it (20 bytes, then its parts, each with its size at +8; 0x0886025C), and the first hunter who stands in the village, the player's too, has 2 and 102 copied into the mod's own memory, 7 KB, never into a file. Without a copy they run, as before. "has no motion" in a log fails every field scene now.
- **Try the rules without the game.** A small simulation of three walkers on the maps' own path grids, forty starts at a time, showed at once what a film shows only by luck: who dithers between walk and halt. In 20 to 40 of 40 runs somebody changed their feet three times a second or more, at walls, at the end of a path, under a ledge; after the repairs 0 to 3 on most of the starts, up to 17 where a party sets off again from a plant.
- The film camera glides over to a hunter who drinks and back (55 vblanks each way, and stays 50 after): the owner found the cut there and back too sudden.
- New test view: `lead far down side` goes ahead of a party and looks back at their faces.
- **Rails, by counting.** The owner: "we need more guard rails". Rather than look for edges by eye, `profiles/mhfu/tools/open_edges.js` walks over all the floor one can reach, and asks at each end of it whether the ground is gone within 240 and anything is drawn between knee and shoulder. The first count gave 505, most of them behind walls: it had slipped through gaps no hunter fits through. With half a hunter's width it gave 120, in eight places; 34 are left after the new rails, all at the hollow's stairs (railed at both sides), where one boards the lift, and at the lane's last corner, closed since.
- New rails: the mound over the road, the lift's pit and its plank walk, the landing over the pond, the way up to the houses, a gap by the pond, the lane's end. Each stands just outside where one can walk, so none is in anybody's way. The Farm has the game's own fence along the shore, and its pier has to stay open.

Regressions `field_gathering` (three abreast, at a walk), `village_lane`, `village_crowd`.

## Hunters mine and swing a net (2026-12-29)

- **What it is:** a party on its way stops at ore and insects as well as at plants. The points come from the same list of the quest (kind at +0x14: 0 plants, 3 ore, 4 insects). They play the player's motions: 415 for the pickaxe (148 vblanks at 2.2 a frame), 418 for the net (168). Control `PSPRECOMP_MHFU_FIELD_TOOLS=0`: plants only.
- **The tool in the hand** is drawn by 0x088D168C (hunter), which looks at the motion at +0x324: 415 is mesh 70 on bone 14, 418 is mesh 71 on bone 18. The game calls it for its own hunters only, so ours swung empty hands. We call it with the weapon's own drawing.
- **The sounds of a motion**, swing by swing, are in 0x09C48C78 (hunter), once a frame. It first walks the record of the weapon at rest, at +0x7F4, which ours have only once a weapon was in the hand: reading it ended the game with an address of 0x10, and the message named an audio call, only because our hook ran while the game waited there. For the length of the call the pointer goes to an empty table.
- **The sparks** are made by 0x09C59358 (place, 7, facing), from the player's own mining code and not from the motion's. To find it we wrapped the 210 functions of `game_sub` that other code calls and logged only between 36 and 56 of the motion: one call came twice in two swings, at 48. The place is 120 before the hunter, so they stand 125 to 180 from the ore itself (not from the floor beside it, which can be 150 off).
- **A test that passes can still be blind.** The first build passed `field_gathering` and ended the game in a posed scene. The scene now asks for "pickaxe lands, sparks fly".
- **A new way every 40 vblanks can lead nowhere.** Above the ore in the Jungle a hunter turned round and round at the edge for 3,000 vblanks. A way over an edge begins at a cell of the grid behind it and ends 200 further on; at a walk that takes over 100 vblanks, and each new way began behind the hunter again. It had been so since they walk (earlier the same day), only shorter. The way is kept now while the next place is more than 100 above or below, for 240 at most. All three mine within 210 vblanks of the first; it had been 370, or never.
- **What the second reading found:** the net's motion was cut off (184 long, not 162), points that are not on the quest (+0x16 is 0xFF) were counted, and the tools' faster step stayed on in the control without the group.
- Fishing was left out here and came the day after (below).
- Seen in the field: ore in the Jungle (area 111) and the Desert (147). The net at that time only on a posed hunter; in the field since 2026-12-30 (below). In the Volcano (163) a party passed without a stop.

Regression `field_gathering` (they gather, then mine).

## Legs that were not there, a door on the village, and feet that slid (2026-12-29)

The owner watched the trailer and named each of these.

- **A hunter in the Guild Hall had no legs, in the game too and not only in the film.** The renderer asked "is this texture a picture drawn before?" by the low 2 MB of its address, as video memory repeats every 2 MB. The leg's texture lay in main memory at 0x0B800000, a multiple of 2 MB, so it was taken for the screen. Any object could be hit, whenever its texture landed on such an address. `ge_texture_may_be_target` asks for an address in video memory first. A second reading found three of the nine places still asking the old way: such a texture would have kept an old picture. (`profiles/vcs` has a copy of its own of the renderer, with the fault still in it; not touched, as it cannot be tested here.)
- **No test had seen it, because the tests run without the player's mods folder:** with it the mod memory lies 0x980 higher, and only then did a texture land there. `PSPRECOMP_MOD_MEMORY_SHIFT=1F7020` puts the same leg's texture on 0x0BA00000 in `hall_seat`. There `dx12_gpu_feedback` counts 2772 with the rule taken out and 0 with it.
- **How it was found:** two dumps of the memory, legs and no legs, were alike in every byte of the object. A watch on the texture's address showed the only difference: 0x0B800000 and 0x0B7FF670.
- **The house's door opened on an invented field of snow.** The village and the house's room are one model, so the village's own pieces lie outside the room once more, turned so that its front door is the room's (10240, 11397 there; the house looks 10.5 degrees south of east). Each piece is cut off at the room's walls. The mountains (mesh 15) stand only before the windows, from the west to the north; they go on past their end, mirrored so that they meet.
- The game's own view of the room has the windows by the bed in it, and the house next door would have stood in one of them. What only the windows show comes with the turned camera (`kMarkTurned`).
- **Small holes, counted:** the finished room's triangles, a depth picture to all six sides from forty places, and every ray that leaves the room's box where there is neither door nor window. It found a slit along the ridge beam, hairlines between the roof's pieces and the sky over the cloths of the way to the Kitchen: 255 places. A dark shell just behind the roof, the walls and the floor closes them. What the count still names is the corner of a window and of the door.
- **Feet that slid.** On the bones, a planted foot goes back 2.6 under a hunter for each unit of the walk's time, and at the game's step a unit is a vblank. Field hunters moved 1.9 with legs for 2.5: they slipped backwards by 0.8 a vblank. They walk 2.6 now.
- **In the village it was the other way round, and a fault of ours since people walk there.** A frame of the game is two vblanks. The mod moves people whom the game has stopped moving, far from the hunter, and took each second vblank for that: everybody near the hunter got its 1.5 on top of the game's 5.7. They went 3.57 a vblank on feet for 2.8. It waits for more than four vblanks without a move now, and near ones go 2.82, the game's own.
- **Three hunters at one plant knelt inside each other.** Their places round it were 160 apart, but whoever walked by pushed the one who knelt already, from 125 to 50 from the plant, and each stopped up to 40 short of its place. Who kneels is not moved now (the walker goes round), the last steps are walked too, places are 140 apart, and one who finds none keeps watch a few steps off with its back to the others. (Party 4 in the desert, area 141: 100, 106 and 151 apart before, 160, 160 and 200 after.)

## Hunters fish (2026-12-30)

- **What it is:** a party that passes a lake stops there. Two cast a line side by side, 150 apart, the third keeps watch. The code is `mhfu_fishing.cpp`; where they stand is in `mhfu_field.cpp` (`shore`, `waters`). Control `PSPRECOMP_MHFU_FIELD_FISH=0`.
- **The motions:** 805 casts (196 vblanks), 806 waits (it repeats), 807 has a fish on the line, 808 lands it (232), 809 pulls in an empty line (244). 0x088D168C draws the rod for them, as it does the pickaxe and the net.
- **The float and the fish are the game's own.** 0x09C92470 (hunter, 0) in `game_sub` makes the float. The fish take a float only if its hunter's number (+0x1E6) is the player's own (0x09C95110). Ours have 0, the same, so they come: do not change it. A bite counts down at +0x5F0 of the hunter, which only the player's own code does: we do it for ours. The fish then writes its item at +0x692. The player's own fishing actions are never called for them: waiting (0x09AA1C20), casting (0x09AA1D50), and 0x09AA1EA0 and 0x09AA2378, which give the item and the message and take the bait.
- **Where:** spots of type 23 in the area's list, each with a facing (+0x14), the way the game turns the player. The Volcano has none.
- **The middle of a spot is not the shore.** In two lakes a wall which our grid does not know holds the player back from it (Desert 144, 180 back; Swamp 154, 270 back). In the Desert by night (50) a floor lies over the whole lake: nobody fishes there. In four night areas (1, 50, 259, 261) the game knows no height of the water for a float: we give it for all but 50.
- **A lake below a ledge has no way back up.** The first build asked for a way to the lake and back to where they came in. At Desert 144 there is none: nobody fished, and nine searches went through the whole area in one vblank. It asks for the way on now, and stops after three failures of the way there. Failures of the way on are not counted: they are the first steps, out on the water.
- **Found by a second reading, not by the tests:** those two, and somebody on the first place. A walker is pushed off the player and off others, so a hunter would have walked on the spot beside them for up to a minute. It looks on now.
- **Found by looking at the pictures:** insects bit two of three in the Swamp, those ran, and the third went on fishing alone. When one is struck and runs, all of them drop what they do and run. The first build of that rule had a fault of its own: whoever was struck once stayed in fright for the rest of the area, so the party would have started at each plant and run off again. The fright ends after 600 vblanks.
- **The player's float, line and bait are not touched.** The fish are shared: one that a hunter lands comes back after 30 to 600 game frames. The same script with and without hunters at the lake, the player's float, line and ten worms alike in both. In a third run all three had a bite: the player got the fish, the message and nine worms left, and each of the hunters a fish of its own.
- **When:** the lake must be at most 3500 out of their way, with no large monster about. Seen so in the Snowy Mountains (99). Jungle 114, Desert 144, Swamp 154 and Great Forest 249 were seen with `PSPRECOMP_MHFU_FIELD_FISH=2`, which lifts the limit; the last three have other ways through that are near enough. Two side by side: 99 and 154. Not seen: 113 and 116 (Jungle), 142 (Desert, too far from every way through), 251 (Great Forest), 42 (Forest and Hills), and any lake by night.

Regression `field_fishing` (a plant, then the lake).

## Parties nobody could see, and nets that were never swung (2026-12-30)

- **The net was built but out of reach.** No party of ours used it by itself. The gathering code left out every spot wider than 500, and the Swamp's and the Jungle's meadows are 800 to 1000 wide. Insects can be caught anywhere in their meadow, so the hunters now go to the place in it nearest to their way (`meadow`).
- **The nearest plants always won.** A party that stops twice now does two different things if there are any. `PSPRECOMP_MHFU_FIELD_TOOLS=2` (test): insects only, however far.
- **An exit's centre can lie on a scrap of ground.** Behind an unseen edge there is a small piece of floor, 117 cells in Forest and Hills 42, cut off from the 1,701 of the area. Our landing point was on it, so the grid said there was no way through, and a party there was never shown. `NavGrid::snap_main` takes the nearest ground of a large connected piece instead (a quarter of the largest or more). In area 42 parties walk through and fish now; before, "0 of them".
- **Where there is still no way across**, as in the Swamp's first area (152), a party comes in, gathers, and leaves by the exit it came by, but only if there is something to gather. Control `PSPRECOMP_MHFU_FIELD_BACK=0`. In a dead end that exit is the player's own, so they wait until the player is 1800 from it; the first build would have put three hunters round the player at the door (found by a second reading; seen right in Great Forest 255).
- **Two more lakes with a shore set back:** Forest and Hills 42 (300) and Great Forest 251 (240). In 42 they stood on the pond with the fish under their feet: the log looked right, the picture did not.
- **A Vespoid hit as hard as a Tigrex.** Every blow on a hunter took the same share of its health. A small monster's takes a quarter now (608 to 573, where it had been 478 to 307). Large or small goes by the game's own list of kinds (`large_kind`), not by the health it has left: a Gypceros starts at 1200 and would have turned weak halfway through a fight.
- **By night:** seen in the Great Forest (259), two lines out, one fish landed. In 251 by day they came to the shore and cast, then a small monster drove them off.
- **`PSPRECOMP_WALK_WARP=1`** puts the player at the exit of each `xN` step, then walks the last bit. Forest and Hills 42 is about 30 seconds of game from the camp that way; on foot the walker never got there. One exit did not answer to it, Jungle 112 to 113: the walker says so after 660 vblanks and goes on to the next step.

Regression `field_back` (in, plants, insects, out the same way).

## A party fights off small monsters (2026-12-30)

- **Before:** one Conga struck one of three, and all three ran out of the area. At the lake of the Great Forest (251) they never got to fish because of it.
- **Now** a party on its way turns on the small monster that struck one of them, then on others of its kind within 900, puts the weapons away and goes on with what it had yet to look at (`skirmish` in `mhfu_field.cpp`). It is only after a blow: they start nothing.
- **They still run** from a large monster, when one of them is under a quarter of its health with no potion left, and after a minute of fighting. Control `PSPRECOMP_MHFU_FIELD_SMALL=0`: they run at once.
- **What a blow takes** is not the hunt's share of a large monster but 20 and 8 for each level of the weapon, give or take 40 %. The game takes its own part off for the hide. No part of it counts for their hunt.
- **A blade never caught one at first.** They went for a place on its side, as with a large monster, and it had jumped away. They strike now from wherever it comes within reach.
- **Large is a matter of kind only.** The old rule also called anything over 1000 health large.
- **Found by a second reading, not by the tests:** the next one was picked by its flat distance, so one on top of a cliff would have had them put up there at once (`climb`, meant for a large monster's perch). They take only one that somebody can walk to within 1600, and back from (a drop is a way down only), and let go of one they cannot follow. And after a fight those already at a plant had one stop less than those still on their way, so the party could part: all go on to the same stop.

Regression `field_small` (struck, felled, on to the lake).

## The equipment box, the sets and the smithy's info with the mouse (2026-12-30)

- **The item grid went deaf to the pointer once somebody had been at the equipment.** Its cursor was read as a word;
  the equipment's cursor is the upper half of it. Both are halfwords: 0x09B1A988 the items, 0x09B1A98A the equipment.
  The step after them (0x09B1A980) also keeps a 1 in its top byte from the first change of gear on, so three bytes of it count.
- **The box's screens** share one block, 0x09B1A948. +0x30 says which: 1 items, 2 equipment, bit 4 the sets (with 2 beside it only
  until the first step back: "6 is the sets" was wrong), bit 8 a piece's info beside the list. +0x36 is the line of the box's menu. +0x37 for the sets: 1 put one on, 2 change one, 3 keep what is worn. +0x3A is the step. +0x47 Yes (0) or No,
  +0x5D the skills are up, +0x7F the set, +0x80 the part (6 is "Register"), +0x82 the row of its list, seven to a page.
- **How long that list is** the game keeps nowhere: 0x09AEA658 counts the box's pieces of that kind each time, and so do we,
  so a blank row takes no click. The parts are kinds 5 and 6, then 1, 2, 3, 4, 0 (table 0x09B0AEB0).
- **A click used to be worse than nothing there.** The picture has no highlight the navigator knows, or the wrong one: a click on
  the arrow for the next set opened "Register current equipment here?".
- **The smithy's and the shops' info** is the byte 0x62 of the shop (0x09B22E70): 1 the piece, 2 the skills. Its pages turn
  with left and right, not L and R as in the box. While "OK?" is asked over it, the byte before is 8, not 6, and the click is
  the navigator's: the first version of this swallowed it.
- **One block, many screens that look alike to it.** A second reading found what the first tests had not: "Sort?" (+0x5F) lies
  over a grid that goes on reading as open, so a click on No did nothing and one on a square said Yes; the armour's colours (+0x37
  is 4 or 5) read as the equipment's grid; the skills page of a set (+0x54 is 2) lies over its parts; and the two lines under
  "Arrange Items" and "Sell Item" read as the items' grid. Each has its own test now.
- **Selling, arranging, and how many.** Lines 4 and 5 of the menu show the items' grid for equipment too, with the equipment's
  cursor. +0x38, three bytes: selling 0x101 the grid, 0x10101 how many, 0x20101 Yes or No; arranging 0x101 and 0x10101, both the
  grid; taking out 0x201 how many (0x10201 when the slot in the bag was asked first, and that 1 stays when the grid comes back); combining 0x101 the first thing, 0x201 the second; putting in 0x10001 how many (its number stands at the bottom right). At equipment for
  sale +0x5D is 2 while its info hides the grid, and left and right turn that, not L and R. +0x5C is
  the notice that a worn piece cannot be sold (0xFF: none); it hears cross only.
- **The smithy's own grid**, to improve a piece or put decorations on and off (+0x69 is 4), is in the shop's block: page at +0x7A, square at +0x7C, and both as one
  number at +0x80, which is the one acted on. All three have to be written, and
  not between a click and the cross it sends: a pointer still moving would choose the neighbour.
  Its info box shows one piece and stands lower than a list's two. Which decoration is tab 10 (on) or 14 (off).
- **Skills have pages too**, five lines each in the box and nine at the smithy, and only a hunter in odd pieces fills more than
  one: `PSPRECOMP_MHFU_GEAR=0:2,1:1,2:229,3:4,4:23` wears 22 kinds. The smithy takes decorations from the box, not the bag.
- **Not reached, so not done:** the equipment counter's own Sell grid (a Felyne's shop), and the armour's colours, which this save has not unlocked; there
  the pointer is the navigator's, as before.

Regressions `equip_mouse`, `set_mouse`, `sell_mouse`, `sort_mouse`, `take_mouse`, `combine_mouse` (control `PSPRECOMP_MHFU_BOX_MOUSE=0`) and `info_mouse`, `jewel_mouse`, `improve_mouse`, `skill_mouse` (control
`PSPRECOMP_MHFU_MENU_MOUSE=0`).

## Light that was drawn as black shapes, and mist that ended too soon (2026-12-30)

- **In the Desert's gorge (area 7) a black spike hung before the camera**, by day too. It is the shaft of light from above: a model that
  goes with the camera, laid on top of the picture with the GE's factors FIX and FIX (0x111111 to 0xB2B2B2 of it, all of the
  picture). The DX12 renderer knew five ways of blending and drew every other one solid, without a word. It has all of them
  now, except those with twice the alpha and the difference without its sign, which D3D12 cannot do in one step and which are
  drawn as near as it can; so are two fixed colours that have nothing to do with each other. A line `[ge-blend]` names a rarer way
  when it is first set up. The software renderer had them all.
- **How it was found:** a ray through the place's own triangles at that point of the picture hit the wall, whole, 7000 behind; so
  the shape was no hole but the one draw in front, whose factors a frame trace shows.
- **Sheets of mist before the eye** (the Swamp by night, two): at the eye itself, never turned, as large as the game's view of 50
  degrees. With ours of 58 a strip at the right and lower edge had no mist. They grow with the view now, and stay put when the
  picture is turned between two of the game's. Bodies are at the eye as well (their bones have the place), but at size 1.

Regressions `light_shaft` (control `PSPRECOMP_GE_BLEND=0`) and `mist_sheets` (control `PSPRECOMP_MHFU_SHEETS=0`).

## Hillsides that were drawn out into streaks, and a line down the clouds (2026-12-31)

- **Rock with stripes** on our own hills round Pokke. Where both directions of a picture follow the same direction on the
  surface (say distance outward for one and height for the other, on a slope that sinks as it goes out), it is drawn out into
  streaks: up to 55,000 units for one width of the picture. One rule for all of them now (`mhfu_map_parts.hpp`): down the
  picture by height, across it by the way the face looks, with bends that are gentle beside both. The hill behind the bell
  tower was five flat strips, and is one uneven hillside with more firs.
- **A picture folded every 290 units of height** made bands on the lane's wooded slopes. The same rule there.
- **A grey line down the clouds, and a dark wedge beside it**, were our own soft shadows: the ring of cloud is ten flat panels, and
  where two of them meet the pass saw the corner of a room. How far away it is does not tell the ring from the village: its
  middle is far to the north, and on the south side it comes within 3000 units, nearer than our own houses and firs (seen
  with a build that paints distance as colour).
  Tried first: clouds that write no depth. The line went, and the mist and slopes behind them came through the mountains. Now the
  pass is told where the wall stands (`GePictureLook::sky_wall`) and shades nothing at it or beyond. The wall leans outward going
  down, so three homes of the hollow stand farther out than its top; the limit leans as well. With the sun's shadows
  switched off (`sun = 0`) the place is not known and the line is back.
- **What is left at the joint is the game's:** its two strips of cloud are cut a pixel short. It stays, as the game's own.
- **The dining room's door** showed a hill beside its own mirror image: a picture whose sides do not join is laid to and fro, and
  one turn lay in sight. It lies once across the doorway now, with the turns behind the door frame.
- `hall_orbit` still asked for the 24 pieces the hunter's house had before the village was laid outside its door.

## The skies of the other maps (2026-12-31)

- **The question:** did our soft shadows draw a line in other skies, as they did in Pokke's clouds? Every place a roaming trip reaches was
  photographed in six directions, each moment with the shadows and without (`PSPRECOMP_MHFU_LIGHTING_PAIR`, `PSPRECOMP_SHOT_BETWEEN` and the new
  test view `V round up step every`), and the difference drawn sixteen times stronger.
- **Most skies cannot have one:** they write no depth, and the pass leaves those points alone. The clouds of the Forest and Hills, the
  Tower, the Town and the Old Jungle's camp do write depth, and show no line.
- **The Swamp had one**, by day and by night, in its camp and three more open areas: a thin arc round the top of its dome of cloud, 1 to 3 %
  darker. By day it could just be seen in the bright cloud.
- **The rule now:** beyond 3000 units (whole from 6000) the faintest shading, under 8 % of the sky hidden, fades out. A corner as good as flat
  gives no more than that. Real shade that faint goes as well, far off, with the soft edge of a deeper one; from 8 % on nothing changes. No numbers for a place are needed, so areas nobody has photographed
  are covered too. What is left of the arc is one step of 255 at most points, two or three at a few.
  Tried first: more allowance for everything far off (1.06 for 1.04). It did as much for the arc and made the real shade of far hills lighter.
- **Pokke's wall of clouds still needs its own limit** (`sky_wall`): its panels meet at a sharper corner.
- **Not photographed:** Desert 145, 146 and 148 to 150, Snowy Mountains 100 by day, Forest and Hills 32, 37 and 38, Jungle 117 and 119.
- **A whitish see-through card on the ground of the Forest and Hills' camp** (stage 21) is the game's own: a strip that fades downward, its
  picture among the map's own, and the software renderer draws it the same.

## Sharper textures (2026-12-31)

- **What the game has:** its 3D textures are 64x64 or 128x128, some 32x32, with 16 or 256 colours. Of 224 seen on trips through the village and
  the Forest and Hills one was larger. They ask for smooth filtering between levels and carry only one level: smeared close by, restless far off.
- **What is done:** each texture drawn in the scene is copied once on the graphics card, four times as wide and high, with all its smaller levels
  (`host/psp/ge_texture_sharp_dx12.inl`). The original stays for menus, shadows and tests. No art is stored or shipped: the copy is worked out from
  the texture itself at run time.
- **Four ways were written and compared** on the same 18 pictures by two readers: detail borrowed from the picture's own smaller copy,
  edges followed, noise added by a rule, and a mixture. The first won narrowly. Its fault was that it turned grain into shards, so grain and
  structure are parted first (does a 5x5 patch come back near by?) and only structure is copied; grain is laid over at its own strength.
- **What keeps it the game's own picture:** shrunk again a copy is within 2 to 5 of 255 of its source, and no colour may leave the range of the nine
  source texels round it (a tenth more allowed, or sand and grass go flat).
- **Leaves:** a cut-out edge is a height whose level line moves until every texel keeps its coverage. In the smaller levels alpha is raised so that as
  many texels pass one half as in the source: averaged leaves would thin out with distance.
- **Not touched:** menus and letters (pixel art, drawn unfiltered), textures the game rewrites (one must stay the same for three pictures), render
  targets, and any with levels of its own.
- **Cost** (RX 6800M): 3 to 4.6 ms for a 128x128 texture, one a picture (or four of 64x64), for about a second after an area loads; afterwards
  nothing measurable (forest 1.3 ms a picture with, 1.5 without). 43 MB for the village; at most a quarter of the video memory that is
  free, and 512 MB. The work is timed on the card: a slower one gets pauses in between, one that needs more than 12 ms makes no copies.
- **Found by the review, not by eye:** colour for clear texels was also given to half-clear ones, so the red rim of every flame turned the yellow of
  its middle; the check "shrunk again it is the same" had left those texels out. And a picture that is faint all over (alpha under 32) would have
  been taken for a cut-out and vanished; none is known, the rule counts what shows now. Copies also have heaps of their own: in the shared
  one they would have pushed out the reserve that keeps area loads short.
- **A measuring trap:** the wait for the GPU said 10 ms a picture, and the patch search was blamed and rewritten to no effect. Timestamps round each
  pass showed a third of that, spread over some eighty passes, a third of it plain enlarging: no single step to blame. What the wait adds is not the passes.
- **Shimmer** (camera moved by a hair, eight pictures, mean change): top and middle of the picture 7 % less, the bottom 2 % more.

## Haze without steps: all the shades of a colour (2026-12-31)

- **Seen while looking at the new textures** on five more maps (Volcano, Jungle, Swamp, Snowy Mountains, Great Forest): the
  Swamp's sky went dark in 25 even steps, one every 32.5 lines at 3x, right across the picture. It was there with every part of our
  lighting off, and with the old textures.
- **What it is:** one draw over the whole picture, four corners and no texture, a fade from light to dark. The game draws into a 16-bit
  framebuffer (32 shades of a colour, 64 of green). The PSP blends in full colours, rounds when it writes and can lay a pattern of dots
  over the edges. Our DX12 shader rounded each draw's colour *before* it was blended, into a target that has 8 bits a colour in
  any case: the few shades were bought for nothing, and every haze, sky and soft light had them.
- **Now:** `FullColor` keeps all of them (`[Rendering]`, on for MHFU, off in the parity presets and for Coded Arms, where nobody has
  looked yet). Steps in the Swamp: 15 before, none after. It costs nothing.
- **"It rained that day" was wrong.** The Jungle's sky had fine streaks with the sharper textures and none without. The first guess was
  the weather, which differs between two trips; the same pair walked again gave the same. The sky there is one row of a cloud, drawn out upwards:
  the grain we add to that row, small as it is, moved the edges of the 32 shades up and down.
- **Rounding is not grain.** The textures' own colours go in steps of 8, which alone varies by 2 to 3 where nothing is. The sharper copies took
  that for grain and laid more of it over the sky. What varies by less than 4 is left alone now. Streaks in that sky (pixel against its
  neighbours, shades of 255): 0.29 in the original, 0.41 with the copies, 0.29 with all colours, 0.24 with both.
- **Found by the review:** the game keeps some finished pictures and draws them again behind a menu (the rewards). Our copy into its memory cut
  the shades off (`r >> 3`), which was exact only as long as the shader had rounded them before. It takes the nearest shade now.
- **The other maps:** nothing else found. Cut-outs and soft pictures are told apart with room to spare on all of them (cut-outs up to 0.10 partly
  clear, soft from 0.14, the line at 0.11).

Regression `full_color` (control `PSPRECOMP_DX12_FULL_COLOR=0`).

## Every hunting map remembers its monsters (2027-01-01)

The regions of the Living World (2026-12-19) for the other six maps. `mods/living_world/mhfu_world.cpp`; what it does is in LIVING_WORLD.md, milestone 11.

- **Kinds by name, not by health.** Until now all was "large" that was not on a short list and had 100 health or more. That list took the Yian Kut-Ku
  (6) for small, and the test let in a Felyne of the camp (kind 10, 200 health, in the Jungle) and every elder dragon. Now there are two lists: the large
  ones that are somebody, and the herds. In neither: Felynes, ice blocks, and those of which there is one.
- **The mark for "out of the field" is an area number of another map.** 255 does it everywhere but in the Great Forest, where it is a cave. There it is 98,
  the camp of the Snowy Mountains: `lasting_great`, seven areas walked without an error and without the monster.
- **Two of a kind (quest 11102):** one alive and one dead on record. The dead one's body was kept out, and a vblank later the search for a newcomer found
  the living one, which the first body already was: two bodies, one record, 3291 lines of "wounded" in 3400 vblanks. Three reviewers found it by reading; the
  run showed it. The search had been there since milestone 03, where no quest has two.
- **Places learned on one map must not be offered on another:** a Khezu lives in the Snowy Mountains and the Swamp. The places are kept with their map now, and
  saved under a name an older build skips (`spot_on`), or that build would send its Khezu into the Swamp's areas.
- **A monster met first after a trip** had the highest health of its kind in any region; with seven maps that would have been the Desert's. It has this quest's.
- **What people say must hold for the whole map.** "So quiet without that Giadrome" was decided region by region, and the Snowy Mountains are
  four: found by a second review, before anybody heard it. The same review: a monster left to the village's hunters may be dead since, and only they know.
- **Two cornered monsters stayed half dead for good:** in one area, with no other known to either, they fought down to 40%, healed a step and fought again.
  The rule is from 2026-12-20; one region for a whole map makes it likelier. If neither can leave, they keep apart now (CTest `mhfu_ecology`).
- **A test that looks for "is back" does not test the wounds.** The line is printed for a whole one too. `lasting_jungle` and `lasting_pair` want less than full health now.

## One wild for the village's hunters and the player (2027-01-01)

The background hunts take their monsters from the regions. `mods/living_world/mhfu_ecology.cpp`, `mhfu_guild.cpp`; what it does is in LIVING_WORLD.md, milestone 12.

- **Two clocks, one animal.** Hunts go by play time, regions by expedition time, which stands still in the village. What comes of a hunt (the newcomer, the
  healing, how old a word is) has to go by play time too, or a stay at home freezes it: the villagers would have told of the same newcomer for hours.
- **How long a place stays empty was measured, not guessed.** With an hour of play 22% of all monsters were gone at a time, 46% at worst; with 40 minutes it
  is 16% and 33% (CTest `mhfu_wild`).
- **A hook set before `g = Guild{}` is gone after it.** A guild founded anew lost its tie to the wild, and the whole thing was off until the next load. The unit
  test had set the hook afterwards and passed; the two scenes in the game failed. Set up a test in the game's own order.
- **A list of things still to be done is a second truth.** A monster slain in a region the player had left was first kept alive, with a note that it was to
  fall on his return. A review found four ways for note and animal to part. Now it dies at once, and only "the player had met it" is kept, on the animal.
- **"One of that kind" is not "that one".** Of a pair, or after a newcomer, the field felled the wrong animal when the player came back. It keeps the animal's number now.
- **Whose kill it was decides whether another comes,** so the mark is cleared as the game takes an animal over, not as it dies.
