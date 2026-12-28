# Porting playbook: bringing a PSP game up on PSPRecomp

This is the practical companion to [PROFILE_GUIDE.md](PROFILE_GUIDE.md). The guide says where things go; this file says what breaks, in the order it tends to break, and how we fixed it. Every entry comes from a real port:

- **CA**: Coded Arms, ULUS-10019. One module, no overlays. Playable start to finish, with a mod platform. See `profiles/codedarms`.
- **MHFU**: Monster Hunter Freedom Unite, ULUS-10391 v1.01. 298 code overlays and an encrypted data archive. Finished 2026-12-15: plays start to finish, with PC extras (higher resolution, widescreen, mouse camera). See `profiles/mhfu`.

Entries follow the pattern **symptom → cause → fix**, with the place in the code where the fix lives. When you hit something new, add it here in the same form. A future you, or someone else's AI, will search this file for the exact error text, so quote messages verbatim.

Related: [DIAGNOSTICS.md](DIAGNOSTICS.md) covers the switches used to find these problems, and [DECISIONS.md](DECISIONS.md) explains why things are built the way they are.

---

## 0. Before you start

- **Use your own disc and identify it exactly.** Record the game ID, `DISC_VERSION` (from `PARAM.SFO`) and the ISO SHA-1 in the profile README. Addresses only hold for one build of one region.
- **Check whether the executable is encrypted.** On both games `PSP_GAME/SYSDIR/BOOT.BIN` was a plain, unencrypted ELF:
  - CA: a relocatable PRX copy of the EBOOT.
  - MHFU: a fixed-address EXEC at 0x08804000 with no relocations.

  If yours is encrypted, decryption stays outside this repository (see [SOURCE_PROVENANCE.md](SOURCE_PROVENANCE.md)).
- **Look for other people's work first, and note each project's license.**
  - Reading a GPL project such as PPSSPP to learn hardware behaviour is fine. Copying its code is not: NID names and documented behaviour are facts, its source is not.
  - MIT projects (e.g. Pokee-MHFU_Recomp) may be borrowed from, with credit.
  - CC0 decomps (e.g. mhfu-decomp) are free for names.
  - Record what you read and its license in the profile README.
- **Never put game data in the repo:** discs, executables, generated C++, extracted files, movies, saves or captures. The generated C++ is a translation of the game's code, so it counts as game data too. Keep it in a workspace outside the repo (we use `C:/dev/<game>/`).

## 1. Extract and analyse

| Symptom | Cause | Fix |
|---|---|---|
| Thousands of `rt.unsupported` sites in generated code (CA: 6,281 of 6,433) | The analyser treated the whole RWX segment as code and decoded `.data`, strings and module tables | Restrict the code range to `.text` (MHFU: `--code-range` per image, `prepare_recomp.js`). The real leftovers in CA were 149 `break 7` (Metrowerks divide-by-zero trap) and 3 VFPU ops (`vsgn`, `vi2uc`), now implemented in the framework |
| Generated code calls an import but HLE never runs; or "All PSP threads completed" with pc 0 right after boot | `.sceStub.text` (the import stubs, MHFU 0x0890DF58..0x0890E7D8) was inside the code range, so calls chain into the stub bytes inside the unit | Keep `.sceStub.text` **out** of `--code-range`. Stubs must stay import wrappers |
| `No function at 0x089B93D8` (or similar, in `.data`) during startup | Metrowerks compiles static constructors **into `.data`**, just before the ctor table (MHFU main: 0x089B93D8..0x089BAB70, walked by `sub_0890C41C`). 271 of 298 MHFU overlays do it too | Add those spans as extra code ranges. `prepare_recomp.js` computes them per image (lowest ctor target past `.text` up to the ctor table, at most 0x240 bytes) |
| Data archive unreadable | Game-specific container. MHFU `DATA.BIN`: byte-substitution table + two LCG XOR streams, each file seeded with its start sector | Reverse the game's own reader (MHFU: `sub_0884EC3C` / `EA1C` / `ECAC`) and reimplement it in a profile tool (`profiles/mhfu/tools/databin.js`). Some content may not be encrypted at all: all 17 MHFU movies are plain PSMF |
| Code lives in overlays (MHFU: 298 overlays sharing 4 load regions) | PSPRecomp originally assumed one module | Overlay mode (commit e5f467c): each overlay is generated as its own corpus with `--prefix` and cross-image `--seeds`. The host swaps a region's registrations when the game initialises an overlay and on dispatch misses (`profiles/mhfu/host/mhfu_overlays.cpp`). Hooks on overlay code are lost on a swap (see DECISIONS) |

Useful early tools: `psp_analyze` (function report), the RE database scripts in `profiles/codedarms/re/` (annotated disassembly per function, call graph, strings, `symbols.txt`), and `tools/missing_imports.js` (below).

## 2. Generate and build

| Symptom | Cause | Fix |
|---|---|---|
| `psp_recomp --prefix must be a C identifier` from a script | Bash `IFS=$'\t' read` collapses an empty TSV column, shifting every later column | Write a placeholder (`-`) for empty columns and map it back (`run_codegen.sh`) |
| Tool exits instantly with no output, or exit code 0xC0000135, or "api-ms-win-crt-…dll missing" | llvm-mingw tools need the toolchain's `bin` on `PATH` for `libc++.dll` | `. /c/dev/coded-arms/env.sh` (bash) or prepend the toolchain bin in PowerShell. The game exe itself is standalone |
| Build runs the machine out of memory | Generated units are huge (about 0.7 GB RAM per compile job at `-O1`; CA's largest unit ~1.1 GB) | Cap parallelism (`-j5` on 15 GB RAM). Build generated code at `-O1` while porting (`PSPRECOMP_GENERATED_OPT_LEVEL`) |
| Garbage jump targets from data words break the link | Analyser followed `J`/`JAL` encodings found in data | Codegen guards direct chains with `generated_unit_exists()` |
| Windows blocks the build or game from writing (`cmake.exe` denied, saves missing) | Controlled Folder Access protects Documents/OneDrive | Build, run and save outside Documents (we use `C:/dev`) |

Check before the first boot:

- [Audit compatibility](COMPATIBILITY_AUDIT.md) before boot to find decoder
  gaps and explicit fallback handlers. For just the unresolved imports, run
  `node tools/missing_imports.js <generated dir> host profiles/<game>/host`.
  A NID in a name table used to hide missing bindings. Check the library
  and NID together at the registration site.
- The link check exe (`mhfu_link_check`) registers every function and overlay without running anything.

## 3. First boot: threads, interrupts, timing

| Symptom | Cause | Fix |
|---|---|---|
| `Missing HLE import <Lib>::<name>` | Not implemented yet | Implement it in the profile's HLE (`mhfu_hle.cpp`, `codedarms_hle.cpp`). Use PPSSPP as the behavioural reference: read it, don't copy it. Return what real firmware returns, including error codes |
| Main loop waits forever on a frame counter (CA) | The counter is advanced by the game's **vblank sub-interrupt handler**, which never ran | Run registered vblank sub-interrupt handlers each vblank (InterruptManager HLE) |
| Game never calls `sceDisplayWaitVblank*` and stalls (MHFU) | MHFU paces itself with a vblank sub-interrupt (int 30) plus two VTimers (`ChangeThreadVTimer`, sound `CsePspVTimer`; each handler returns its next delay) | Host-timed vblank and VTimers (`run_timer_interrupts`, called from the dispatch tick and the idle scheduler) |
| `... nested wait ...` / scheduler error raised inside an interrupt handler | A handler (MHFU's VTimer) calls `ChangeThreadPriority` or `StartThread`, which tried to reschedule from inside a nested guest call | Reschedule only when `host_call_depth == 0`; defer otherwise |
| `Runtime stopped: PSP scheduler deadlock while delaying thread` or a semaphore wait failure | Older hosts could overwrite a timer stop while unwinding a wait. Updated hosts preserve the first reason. | Rebuild and check for `VBlank diagnostic stop at N` at the exact target. If the wait failure persists, capture the thread, timer and semaphore trace with `PSPRECOMP_GE_ASYNC_TRACE=1`. |
| Fonts or objects corrupt only some of the time (CA font race: a secondary font copied the master's not-yet-initialised pointers) | Async I/O completed instantly, so tasks ran in an order real hardware never produces | Give I/O realistic latency (PPSSPP-like: open about 4 ms UMD / 10 ms memory stick; read max(n/100, 100) µs). `PSPRECOMP_NO_IO_TIMING=1` disables it |

## 4. Callbacks

PSP callbacks run **only on the thread that created them**, and only while it sits in a callback-enabled wait (`*CB` functions) or calls `sceKernelCheckCallback`.

| Symptom | Cause | Fix |
|---|---|---|
| UMD never "ready" (CA) | UMD callback not notified on activate | Notify with 0x22 on activate (not 0x32) |
| MHFU save aborts with "Memory Stick Duo™ found." and returns to the menu | The memory-stick callback (`MSSample`, `sub_088C0200`, registered through `sceIoDevctl("fatms0:", 0x02415821)`) was queued but never delivered. Only the vblank `*CB` wait ran callbacks; the owner thread slept in `sceKernelSleepThreadCB` | **Every** `*CB` wait (SleepThreadCB, DelayThreadCB, WaitSemaCB, WaitEventFlagCB, ...) first delivers a pending callback, then re-enters the wait (`with_callbacks` in `vcs_profile.cpp`). The callback sets `obj+0x978` (stick present), which the save state machine requires |
| A handler-driven feature (CA ad-hoc Host/Find Game) ignores events | The game expects events through its handler, delivered after the call that registered it returns | Queue the event as a guest call that runs at the thread's next `*CB` wait (`vcs::queue_guest_call`) |

Memory-stick and power devctls the games use:

- `0x02015804` / `0x02415821`: register a callback (notify 1 = inserted).
- `0x02015805` / `0x02415822`: unregister.
- `0x02025801`: returns 4.
- `0x02425818`: free space.

The power callback is notified with 0x1084 (from the Pokee notes).

## 5. Files, modules, disc

| Symptom | Cause | Fix |
|---|---|---|
| Reads from `disc0:/sce_lbn0x..._size0x...` fail (MHFU) | The game reads its archive as raw sectors. It gets the archive's base sector from `sceIoGetstat(...).st_private[0]` (stat+0x40) | Report a virtual start sector in getstat and serve `sce_lbn` paths from it |
| `sceKernelLoadModuleByID` rejects an fd | The fd is a virtual-disc handle, not an ordinary file | Accept `virtual_disc_handles` too |
| Game loads Sony PRXs from its archive | Firmware/SDK libraries bundled with the game | Pretend the load succeeded: all those libraries are already HLE'd |

## 6. Saves (sceUtilitySavedata)

| Symptom | Cause | Fix |
|---|---|---|
| New game insists a save exists, or the save flow loops | SIZES answered "OK" for a missing save | Return 0x801103C7 (no data) when the save is absent. Read `gameName` / `saveName` from the msData block (+0, +16), not only from params. LOAD of a missing save returns 0x80110307 |
| `filesystem error: create_directories ... ULUS10391<>` and the game dies on SAVE | `saveName` `"<>"` is the PSP placeholder for "no suffix", and `<>` is illegal on Windows | Treat `"<>"` as empty; strip `<>:"/\|?*` from path parts. A save that fails to write must return an error to the game, not crash (`write_guest_file`) |
| A scripted test overwrote the player's real save (CA incident, 2026-12-07) | Test runs used the real `SAVEDATA` | Tests always set `PSPRECOMP_SAVEDATA_DIR` to a copy |
| A crash or power cut during a save loses it | The host wrote the new save over the only copy | `write_file_safely` (`host/platform/safe_file.cpp`): beside it, to the disk, then in its place, the one before kept as `.old`. Use it for a mod's own files too (`write_kept`, `read_kept`) |
| The program stops at start in a folder with letters like Ł or 狩 | `path.string()` throws outside Windows' own code page | `host/platform/utf8_paths.rc`, linked by `host/host.cmake`; never build a path from another's `string()` |

Dialog lifecycle the game polls: INIT → VISIBLE → QUIT → FINISHED → NONE (from the Pokee notes). MHFU save layout: folder `ULUS10391`, file `MHP2NDG.BIN` (1.48 MB), plus `ICON0.PNG` / `PIC1.PNG`. On boot MHFU also probes `ULUS10266/MHP2ND.BIN`, a Freedom 2 save it can import.

## 7. Text, dialogs, network

- **sceLibFont:** the firmware fonts aren't available. MHFU draws them from Windows GDI Arial at 18 px with 16 grey levels (`profiles/mhfu/host/mhfu_font.cpp`). Report `max_width` as the widest printable ASCII glyph. The font's own maximum width spreads menu text far apart.
- **OSK (name entry):** auto-accepts with `MHFU_OSK_TEXT`, defaulting to "Hunter". A real on-screen keyboard is still to do.
- **WLAN:** MHFU reads the MAC address at character creation (hunter ID). `sceWlanGetEtherAddr` returns a fixed, locally administered MAC, and the WLAN switch reads "off".
- **Network:** the 61 HTTP / infrastructure / ad-hoc imports MHFU has but doesn't need yet return 0x80410001, so the game shows its own network error instead of the run stopping (`kUnavailableNetwork` in `mhfu_hle.cpp`).

## 8. Movies (sceMpeg / PSMF)

| Symptom | Cause | Fix |
|---|---|---|
| Black screen where a movie should play; the game keeps feeding the ring buffer but never decodes. MPEG diag shows `source=""` | The host decoder (FFmpeg) finds a movie by matching the PSMF header the game passes to `.PMF` files under the game root. MHFU keeps its movies inside `DATA.BIN` | Export them once: `node profiles/mhfu/tools/extract_movies.js <DATA.BIN> <BOOT.BIN> <game root>/PSP_GAME/USRDIR/movies` |
| `sceMpegAvcDecode` fails with frame width 0 (CA) | Width 0 means "use the default" | Use the width given to `sceMpegCreate` / `AvcDecodeMode`, else the stream width |
| Movie decodes but isn't visible (CA, DX12) | GDI drawing is invisible under the DXGI flip model | Present movie / CPU frames through the swapchain |

| Movies, voices and effects are heard, music never (MHFU) | The music is ATRAC3 (format tag 0x0270), the movies ATRAC3+ (0xFFFE); each needs its own decoder in FFmpeg | The log says `[atrac] cannot decode ...`. Build FFmpeg with both ([BUILD.md](../profiles/vcs/third_party/ffmpeg/BUILD.md)). Record a place and look for a tune, not for loudness |

How we found the MHFU case (the black movie):

1. The stall dump (`PSPRECOMP_EVENT_DIAG_STOP_POLLS`) showed the movie threads waiting on event flag "movie manager".
2. Disassembly showed the video thread waiting on bit 0x100, set once per frame by the movie state machine.
3. The MPEG diag showed AUs being read but zero `decoded frame` lines.

## 9. Rendering (GE)

- **Backends.** DX12 draws on the GPU, so the guest framebuffer stays empty and `PSPRECOMP_FRAME_DUMP_DIR` shows black. For screenshots in automated runs use the software backend (`Backend=Software` in an ini passed through `PSPRECOMP_CONFIG`). The backend is chosen from the ini. `vcs_config.cpp` only *exports* `PSPRECOMP_GE_BACKEND` from it, and setting that variable yourself did not switch backends when we tried (MHFU, 2026-12-09).
- **Bezier patches.** CA level geometry is GE BEZIER (prim 0x05) 4×4 patches, tessellated on the host. SPLINE (0x06) is still not implemented and logs once.
- **Destination alpha is the stencil.** CA marks bloom with stencil ops and then reads the framebuffer alpha. Writing the fragment alpha made the whole scene bloom (fix: `stencil_alpha_write()` in the DX12 backend).
- **Slow drawing: count the draws, not the triangles.** MHFU's models are hundreds of strips of about 7 vertices, 21,500 draws a picture in a full room. Nine in ten followed another with no command between, and joining those runs (`host/psp/ge_join.hpp`, on by default) took the drawing from 29 to 7 ms. `PSPRECOMP_GE_PHASE_DIAG=1` gives the number of draws, `PSPRECOMP_GE_JOIN_CENSUS=<vblank>` what stands between them.
- **DX12 details:** size render targets by scissor capped by stride; clear-mode depth writes need DepthEnable, otherwise the HUD disappears.

## 10. Input and testing

- **Scripted input:** `PSPRECOMP_CTRL_SCRIPT="vblank:buttons[:frames];..."` (frames default 6). PSP masks: Select 0x1, Start 0x8, Up 0x10, Right 0x20, Down 0x40, Left 0x80, L 0x100, R 0x200, Triangle 0x1000, Circle 0x2000, Cross 0x4000, Square 0x8000.
  - Yes/No prompts usually default to **No**: press Left (or Up) first.
  - For interactive driving use `PSPRECOMP_CTRL_FILE` (re-read every 30 ms).
- **Fast logic runs:** DX12 with a vblank cap (`PSPRECOMP_STOP_VBLANK`): MHFU does about 10k vblanks in 2–4 minutes.
- **Pictures:** software backend plus `PSPRECOMP_FRAME_DUMP_DIR`. It is slow (about 15 minutes for a few thousand frames), so dump only a window (`_START`, `_LIMIT`).
- **Focus:** test windows can take keyboard focus from someone using the PC. Set `PSPRECOMP_HOST_INPUT=0` so a test ignores the real keyboard and mouse.

## 11. Finding the cause of a hang: the general method

1. **Where is everyone?** Use a stall dump (`PSPRECOMP_EVENT_DIAG` + `_STOP_POLLS`) or the scheduler diag. It lists every thread with state, pc and wait object, and prints a named stack backtrace (`[guest] sp+0x.. 0x... <sub_...+0x..>`).
2. **What is the waiter waiting for?** Disassemble the function at the waiting pc. Import stubs show up as `jal 0x0890E...`. Map stub addresses to NIDs from `generated_registry.cpp` (`register_function(0x0890E0D0u, ..., "ThreadManForUser::0x30FD48F0")`), then to names with `configs/nids.csv`.
3. **Who should wake it?** Search the disassembly for the other side: the same event bit set, the same semaphore signalled, the same callback registered. Game state machines are usually a byte state plus a jump table. Find the table and read each state's handler.
4. **Which host behaviour differs from hardware?** Turn on the matching diag (`CALLBACK`, `MPEG`, `SAVEDATA`, `IO`) and compare with PPSSPP's implementation as a reference.

The `[guest]` backtrace and the HLE logs print return addresses (`ra=`, `sp+0xC=`). Those identify the game function that called an HLE, even when tracing a pc doesn't hit because the call was chained inside a unit.
