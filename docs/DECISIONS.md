# Decisions

Choices that look odd until you know why they were made. Newest first. Add an entry whenever a choice would surprise someone reading the code later. If a decision is reversed, say so in a new entry rather than deleting the old one.

Format: **decision**, then *why*, then *consequences*.

---

### 2026-12-09: One shared host; each game plugs in through a game adapter
*Why:* Coded Arms and MHFU each carried a copy of the same ~88 host files (79 identical), so every fix had to be made twice and the copies were drifting. A third game would have made it three. (Reverses "MHFU's host is a copy of Coded Arms' host" below.)
*Consequences:*
- `host/` (platform, psp, lua, mod, test) is built once per game by `psprecomp_add_game` in `host/host.cmake`; the profile adds only its adapter and game-only files.
- Everything game-specific the shared code needs goes through `host::GameAdapter` (`host/game_adapter.hpp`): names, required files, code and hook ranges, world units, capabilities, and lifecycle hooks (`install_early`, `install`, `before_input`, `on_vblank`, `after_frame`, `on_wait_vblank`, mod-change notifications).
- Coded Arms' gameplay code that lived in the shared `vcs_profile.cpp` behind `kCodedArmsGameHooks` (mouse look, smooth look, the console tick, game FPS) moved to `profiles/codedarms/host/codedarms_adapter.cpp`. The switch is gone.
- `codedarms_hle.*` became `host/psp/psp_hle_extra.*` (`psphle::install_extra_hle`): those imports are PSP behaviour any game may call.
- Side effects that are fixes: MHFU's window title and diagnostics no longer use Coded Arms' name and code range.
- File names such as `vcs_profile.cpp` stay for now (history and upstream merges); rename later in one dedicated commit.

### 2026-12-09: Hook range and code range are separate adapter queries
*Why:* "Where code may be" (script calls, symbol lookups) includes overlay regions; "where a hook may go" must not, or a hook vanishes on the next overlay swap (see the MHFU hooks entry below).
*Consequences:* `code_range()` and `hook_range()` (defaults to `code_range()`). MHFU: code to 0x09D65580, hooks to 0x08A40000. Coded Arms: both end at 0x08A30740, the end of its `.text` (hooks were allowed to 0x08A40000 before; only import stubs lie between).

### 2026-12-09: The GitHub copy strips upstream's recompiled GTA code from history
*Why:* Upstream committed `profiles/vcs/generated` (recompiled Vice City Stories code). It must not be in our repository, even a private one, but our 60+ commits of history are worth keeping.
*Consequences:* `tools/export_for_github.sh` builds a separate clone with those paths removed from every commit, then runs `tools/publish_check.js --history`. The local repository keeps its full history. The framework branch no longer tracks the files.

### 2026-12-09: Movies are exported from the game's archive, not streamed from guest memory (MHFU)
*Why:* The host decoder (FFmpeg) already finds a movie by matching the PSMF header against `.PMF` files. Exporting MHFU's 17 unencrypted movies once (`profiles/mhfu/tools/extract_movies.js`) made every movie work with no decoder change.
*Consequences:* Every machine runs the export once after extracting the disc. A game that builds or encrypts movies at runtime would need a decoder fed from the ring buffer instead.

### 2026-12-09: Unimplemented network imports return an error instead of stopping the run (MHFU)
*Why:* MHFU imports 61 HTTP / infrastructure / ad-hoc functions for menus a player may simply open. A "not available" error (0x80410001) makes the game show its own network message, like a PSP with WLAN switched off.
*Consequences:* Real networking (ad-hoc over the internet) replaces these per NID later. The table is `kUnavailableNetwork` in `profiles/mhfu/host/mhfu_hle.cpp`, registered first so anything implemented later overrides it.

### 2026-12-09: Every `*CB` wait runs pending callbacks, then re-enters the wait
*Why:* That is PSP behaviour. Coded Arms only needed it for the vblank wait. MHFU's memory-stick callback is delivered while its main thread sleeps in `sceKernelSleepThreadCB`, and saving breaks without it.
*Consequences:* The callback runs as a nested guest call on the waiting thread, then the wait is re-entered at the import stub, so its result is computed afresh (`with_callbacks` in `vcs_profile.cpp`).

### 2026-12-09: sceLibFont is drawn from a Windows system font (MHFU)
*Why:* The PSP firmware fonts aren't ours to ship, and the game only needs glyph bitmaps and metrics. GDI Arial looks close at the PSP's size.
*Consequences:* Windows-only for now; a portable build would swap in a bundled open font. Metrics are reported in PSP units (26.6 fixed point).

### 2026-12-09: Hooks only on main-module code for overlay games (MHFU)
*Why:* Overlay registrations are swapped whenever the game loads another overlay into a region, so a hook installed on overlay code silently disappears.
*Consequences:* `install_hook` in `mod_hooks.cpp` accepts only 0x08804000..0x08A40000 (a range inherited from Coded Arms; it holds MHFU's main `.text` and none of the overlay regions). Overlay-safe hooks (re-applied after each swap, keyed by overlay name + offset) are planned work, not done.

### 2026-12-09: MHFU's host is a copy of Coded Arms' host, file names and all
*Why:* It was the fastest way to a booting game. The CA host already had threads, I/O, savedata, MPEG, the GE renderer, DX12, audio, input, Lua and mods. Game-specific CA code is switched off by `kCodedArmsGameHooks = false`.
*Consequences:* Names like `vcs_profile.cpp` and `codedarms_hle.cpp` appear in the MHFU profile. Upstream PSPRecomp's first profile was GTA: Vice City Stories (`vcs`), and CA was forked from it. Fixes must currently be applied to each copy. **Planned:** extract one shared host runtime (HLE, scheduler, GE, audio, input, mod layer) with thin per-game profiles.

### 2026-12-09: Overlays get their own generated corpus each, swapped at runtime
*Why:* MHFU loads 298 overlays into 4 shared regions, so the same address means different code at different times. Generating each overlay separately (`--prefix`, cross-image `--seeds`) and swapping region registrations keeps generated code static and fast.
*Consequences:* The host must know when an overlay becomes resident. MHFU's overlay init (0x0890DEBC) is hooked and dispatch misses are a fallback (`mhfu_overlays.cpp`). Pokee-MHFU_Recomp solved the same problem differently (per-slot shared libraries identified by hashing memory).

### 2026-12-09: Build on our own stack; other MHFU ports are references only
*Why:* The goal is a moddable platform (Lua, hooks, model/sound import), and none of the other ports have a scripting API.
*Consequences:*
- Pokee-MHFU_Recomp (MIT): read and credited; small pieces may be borrowed.
- mhfu-decomp (CC0): names are free to use.
- MHForever and FreedomUniteRecomp (GPL-3): not copied; don't bulk-import their symbol names.
- PPSSPP (GPL): behaviour reference for HLE, never copied.

### 2026-12-04: Coded Arms keeps its original game logic and speed
*Why:* The player wants the original game ("OG"), with modern controls. Forcing 60 FPS logic ran gameplay three times too fast.
*Consequences:* Smoothness comes from presentation only: frame interpolation between the game's own 20 FPS frames, and smooth mouse look redrawn at 60 Hz. `PSPRECOMP_GAME_FPS` exists only as an experiment.

### 2026-11: Generated code, game files and captures never go in the repository
*Why:* Generated C++ is a translation of the game's executable, so it is the game's code. The project publishes tools and knowledge; each player builds from their own disc.
*Consequences:*
- Every profile documents how to regenerate its corpus.
- Workspaces live outside the repo (`C:/dev/<game>/`).
- Saves and test captures stay local.

### 2026-11: Generated code builds at -O1 during porting
*Why:* Full -O2 builds of a whole game take about an hour and several GB of RAM. Iteration speed matters more than frame time while the game is still being brought up.
*Consequences:* Switch to -O2 for release builds (`PSPRECOMP_GENERATED_OPT_LEVEL`).

### 2026-11: Builds, runs and saves live outside Documents
*Why:* Windows Controlled Folder Access blocked unknown executables (`cmake.exe`, the game) from writing to Documents and OneDrive.
*Consequences:* Workspaces are under `C:/dev`. Never default a save path into Documents.
