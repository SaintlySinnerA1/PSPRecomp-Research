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
- Coverage: 4 uncovered instructions in main, 5,341 of 1.18 M in overlays.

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

## Open questions / next

- Script through the opening dialogue to the point where the player controls the hunter in the village; then the first quest and hunt.
- DATA.BIN files 0..2: different encryption or compression; not needed yet.
- Data Install (`ULUS10391DAT`) needs savedata FILES/GETSIZE, which currently return 0 without filling anything.
- Verify the addresses taken from Pokee (system pointer 0x089CC558, pad 0x08A62D94).
- Overlay-safe mod hooks: re-apply after each overlay swap, keyed by overlay name + offset.
- Name functions: start from mhfu-decomp (CC0) names, as Coded Arms did with its `re/` database.
- Performance is unmeasured; generated code is still `-O1`.
- Move the shared host (copied from Coded Arms) into one library both games use.
