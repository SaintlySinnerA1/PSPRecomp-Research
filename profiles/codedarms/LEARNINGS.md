# Coded Arms: what we learned, in order

A running journal of porting Coded Arms (USA, ULUS-10019) and turning it into a mod platform. Current facts live elsewhere:

- [MODDING.md](MODDING.md) and [CONSOLE.md](CONSOLE.md): the mod API and console.
- [re/README.md](re/README.md) and [re/engine_notes.md](re/engine_notes.md): the code database and engine internals.
- [re/dao_formats.md](re/dao_formats.md): Dragon Age: Origins file formats.
- The workspace README (`C:/dev/coded-arms/README.md`): playing, controls, rebuilding.

This file is **how we got there**: what we tried, what was true, how we found out. Commit hashes refer to this repository (branch `dao-dragon`).

Lessons that apply to any game also go in `docs/PORTING_PLAYBOOK.md`, and choices in `docs/DECISIONS.md`. Those currently live on the `mhfu` branch (`C:/dev/mhfu/PSPRecomp`).

**Adding to it:** append a dated entry before "Open questions / next", which you should keep current. Say what you tried, what you learned (wrong turns too, briefly), and where it lives. Quote error messages verbatim.

---

## 2026-11-05: Starting point and first codegen (8557bbc, ebde6cb, d8aa42c)

- **The disc.** ISO SHA-1 `a6674bc7e62feaffcf75b6f318c26cc5d33056f4`.
  - `PSP_GAME/SYSDIR/BOOT.BIN` is an unencrypted PRX copy of the EBOOT, so no decryption was needed.
  - One code module, no overlays: 2.28 MB `.text`, about 6,000 functions, relocations kept, built with Metrowerks "MW MIPS C Compiler 2.4.1.01".
  - 201 imports across 24 libraries.
  - Data lives in KCEO "ARCDT 1.0" archives (`MAIN.ARC`, `DG.ARC`).
- **The plan.** PSPRecomp (MIT) was the obvious base: other PSP games got native ports through it in 2026.
- **`psp_recomp --auto` hung forever.** A `continue` instead of a `break` after a `JAL` to an import stub, plus quadratic text passes. Fixed: 4.7 s, output byte-identical.
- **6,433 `rt.unsupported` sites, of which 6,281 weren't code.** The analyser decoded the whole RWX segment, including `.data`, strings and module tables (classified with `tools/classify_unsupported.js`). Inside `.text`:
  - 149 × `break 7` (Metrowerks divide-by-zero trap);
  - 3 VFPU ops (`vsgn`, `vi2uc`), implemented in the framework with tests.
- **Generated code didn't link.** Sparse-dispatch units lacked declarations, and data words decoded as `J`/`JAL` produced chains to units that don't exist; codegen now checks `generated_unit_exists()`.
- **Build cost.** 21 units, the largest about 1.1 GB RAM and 78 s at `-O1`. The link check registers everything.

## 2026-11-05: Booting on a forked host (fef6bd6 → 1d6ea4e)

- **The fork.** The GTA: Vice City Stories host was copied verbatim, then the GTA hooks were removed. That's why every host since has `vcs_*` file names.
- **UMD check.** The UMD callback has to be notified with 0x22 on activate, not 0x32, and callback-enabled vblank waits must deliver callbacks.
- **Main loop stuck at 0x08837F74.** It waited for a frame counter that the game's vblank sub-interrupt handler advances. The host now runs vblank sub-interrupt handlers.
- **Crash inside a font copy (`memset` at 0x3B000000).** It looked like heap corruption; the heap was healthy.
  - The real cause was ordering. Font tasks are run by a task state machine. The first one built becomes the master font (`*0x09BE3180`), which allocates the buffers; the others copy the master's pointers.
  - A secondary task ran one frame before the master and copied its constructor default *floats* (0x3B000000) as pointers.
  - Async I/O completing instantly made that order possible. **Fix:** PPSSPP-like I/O latency (open about 4 ms UMD / 10 ms stick; read max(n/100, 100) µs); `PSPRECOMP_NO_IO_TIMING=1` reverts.
  - **Lesson:** "impossible" orderings mean the host is faster than the hardware somewhere.
- Konami logo (58b05df), then the title screen (1d6ea4e): memory-stick devctl through t0/t1, and PMF movies found by scanning for files that match the PSMF header.

## 2026-11-06: Playable (e2c2b6a → 25211a8)

- **Movies.** `sceMpegAvcDecode` frame width 0 means the default from `sceMpegCreate`. Movie frames must be presented through the DXGI swapchain: GDI drawing is invisible under the flip model.
- **Speed.** DirectX 12 GE backend (`Backend=dx12`, `DX12GEColor=true`) instead of the software rasteriser.
- **Level geometry was missing.** It is GE **BEZIER** (prim 0x05) 4×4 patches, now tessellated on the host. SPLINE (0x06) appears only in the linked GU library; the game never uses it.
- **DX12 fixes.**
  - Render targets sized by scissor, capped by stride.
  - Render-to-texture UVs rescaled.
  - Clear-mode depth writes need `DepthEnable`, otherwise the HUD vanished.
- **Verified end to end:** new game → name entry → Terminal (every menu) → training: move, turn, shoot, HUD, pause, 3D map, save and load.
- **Controls.** Default control type A uses Triangle = look up and Cross = look down.
  - Wrong turn: a key-config screenshot misled us once, because scripted presses had rebound the keys.
- **Aiming.** Found by diffing RAM dumps: player yaw is at +0x51C (radians, positive = left) and pitch at +0x524 (game clamps ±1.309). The host writes them from the mouse each vblank (c926965).
- **Menus.** Point-and-click works by finding the orange highlight row in a snapshot and pressing the D-pad toward the click (25211a8).

## 2026-12-03: Making the code readable (45a5d68)

- **The choice.** A full decompilation was judged unrealistic. Instead: make the recompiled port debuggable, then rewrite parts.
- **The `re/` database.**
  - `build_db.js` (about 5 s) writes annotated disassembly per function, call graph, strings, globals and OS objects.
  - `symbols.txt` holds names; `lookup.js` and `merge_proposals.js` work with them.
  - The host now prints named stack backtraces on errors.
- **Early facts.**
  - The C library is newlib, not MSL.
  - `operator new` is `Heap_Alloc` 0x0880412C, and deletes are deferred to once per frame.
  - The main loop is `Thread_Main` 0x0892E4E0; 0x0887D60C is `Task_Step`, not a task manager.
  - 0x09BC9074 is `Player*[4]`.

## 2026-12-03 – 12-04: Modernising without changing the game (e6f78f0, dcc9a73)

- **Forcing 60 FPS logic** (`System+0x10`) ran gameplay three times too fast. Kept only as the experiment `PSPRECOMP_GAME_FPS`; the game stays "OG".
- **Frame time.** Guest code is under 10% of it; GE translation is the main cost.
- **Smooth mouse look.** Between game frames the last frame is redrawn rotated by the new view. Verified to about 1e-5 against the game's own matrices.
- **Latency.** One frame of latency was removed by presenting on flip, not at draw time.
- **Everything glowed.** PSP destination alpha *is* the stencil: the game marks bloom with stencil ops and then reads alpha. Writing fragment alpha bloomed the whole scene; fixed with `stencil_alpha_write()`.
- **Frame interpolation** (the approach of RT64 / N64 PC ports): each 60 Hz refresh blends the last two 20 FPS game frames.
  - Draws are matched by vertex address, texture and count.
  - World and weapon matrices are decomposed and blended; skinned meshes are blended per vertex.
  - Result: even 60 Hz steps at no FPS cost.
- **Dev flags** at 0x09E566B0 unlock sector select and the level selector. Used to verify Sector 01 and Sector 02 levels load and play.

## 2026-12-05: Every level, and "when is the player in control?" (a8c0fa2 → e0fd95e)

- **Steady 60 Hz while moving.**
  - The bloom tiles caused 105 MSAA resolves per frame; it's now one.
  - A high-resolution sleep timer was added, and pacing now happens before present.
  - Table dispatch beat inlined direct chains about 4.5× here.
  - Gotcha: an inline timer inside every HLE call made the game exit silently; such code must stay in a `noinline` helper.
- **Level sweep.** `tools/live/sweep.ps1` played all 60 story levels plus Infinity 1/2/10/50/99. All load, render and stay alive at about 20 FPS.
- **A "control flag" that wasn't.** We had read word 0x08A8C710 bit 0x10000 as "input active". It is actually heap block 0xd's in-use bit, and it is clear in boss levels.
- **The real in-control rule** (`coded_arms_player_in_control`) requires all of these:
  - the player's state handler (+0x70) is `Player_StateMain` 0x0889C750 (or a network variant);
  - the pause slot 0x08A8A940 is active;
  - the radar task 0x09BE3434 is active;
  - the frozen mask `g_system+0x12` is 0;
  - none of the death or menu flags is set (`player+0x95D`, `+0x1A2`, `g_gameScene+0xF5`).
- **Pad config** is at `*(player+0x870)`, halfword-aligned (accel, sensitivity, control type, lock-on, invert Y). The host remaps keys per control type.
- **Ad-hoc multiplayer.** The game waits for *handler events*. The host queues the "WLAN off" event as a guest call that runs at the thread's next `*CB` wait, so the game says "WLAN switch is off" instead of hanging (be82994).
- **Opening movie sound** cut out after 26 s (a1907b3).

## 2026-12-06: Every function named; a console (d742c34, afd68d3, 40da253)

- **Naming.** All 6,224 functions were named in four waves of eight read-only subagents, each covering one 64 KB code region. Medium-confidence names are marked in `re/proposals/`.
- **The console** is a host-side overlay window. It can't use the game's font, because that buffer is reset before the vblank wait.
  - Commands run at the `Main_WaitFrames` vblank wait.
  - Spawning enemy type 08 (the player type) crashes.
  - Forward = (sin yaw, 0, cos yaw).

## 2026-12-07: Lua and the mod platform (f0f9302, f9f147d)

- **Lua 5.5.1**, compiled as C++, with a `game.*` API and events: `level_start`, `level_end`, `death`.
- **Incident.** A test window took focus and someone's real keystrokes drove the menus into writing the **real save**. Since then tests:
  - run on a save copy (`PSPRECOMP_SAVEDATA_DIR`);
  - ignore real input (`PSPRECOMP_HOST_INPUT=0`).
- **Hooks.** Codegen emits `rt.guest_hooked()` checks before same-unit calls and returns. A codegen change needs a full regenerate plus rebuild (about 28 min).
- **`game.call` runs synchronously** on its own guest stack at 0x0BEC0000. Running below the current thread's sp smashed memory.
- **Mod heap** is 0x0B000000–0x0BEBFFFF.
- `ObjMgr+0x14C` is a **pointer** to the hit list; treating it as inline corrupted the game.
- **Mod drawing** is injected before the weapon/depth clear; the HUD is drawn after present.
- **Loaders:** PNG, TGA, BMP, WAV, glTF and OBJ.

## 2026-12-07 – 12-08: Another game's assets inside Coded Arms (a5b3a24 → 1ed224c)

- **Dragon Age: Origins** models, levels, sounds and animations load straight from the player's own install. Formats are in `re/dao_formats.md`.
  - Hard-won detail: ANI rotation keys are "smallest three" quaternions with the dropped index in the **low** bits.
- **One scale for everything:** 8.557 units/m. That's Coded Arms' eye height (15 units) divided by the measured DAO eye height (1.753 m).
- **Falling through DAO levels.** DAO physics meshes have gaps, because it's a navmesh game. Terrain render triangles are now added to collision.
- **Teleports got snapped back.** The cause was `Level_GetCellAtPos` 0x088E8948; it's hooked while a mod arena is active.
- **Scale tests.**
  - CPU skinning capped crowds at about 20 soldiers at 60 FPS.
  - GPU skinning (compute shader) gives 150 soldiers at 58–60 FPS, 300 at about 49.
  - Melee crowds above about 180 units drop to 40–49 FPS.
  - Level raycasts cost about 0.1 ms each, so cache them.
- **`model.retarget`** shares animations between skeletons. Coded Arms characters export to glTF (`tools/ca_model_export.js`, into a folder outside the repo).
- **Attachment points.** Props hang off bones (sword on Prop01, quiver on Prop09).
  - Wrong turn: guessing the attachment by eye failed. Solving it from measured bone axes worked.
  - Bows were flat along the arm because a root Z-up turn was applied twice.
- **Arena camera jumping while firing.** A muzzle-flash sprite was picked as the reference camera; small batches are now ignored (f07859e).
- **Ammo display.** The game counts the clip within the total ammo; the HUD option shows only the rounds outside the gun.

---

## 2026-12-09: Coded Arms moves onto the shared host

MHFU's host was a copy of this one; both now build the same `host/` folder
(docs/FRAMEWORK.md, docs/DECISIONS.md). What changed for this game:

- Coded Arms code that sat in the shared `vcs_profile.cpp` behind
  `kCodedArmsGameHooks` (mouse look and smooth look, `PSPRECOMP_GAME_FPS`, the
  console tick at the vblank wait from 0x08837F94) moved, unchanged, into
  `host/codedarms_adapter.cpp` (+ `codedarms_adapter_moved.inc`). The shared
  file calls it through the adapter's `before_input` / `on_vblank` /
  `after_frame` / `on_wait_vblank`.
- `codedarms_hle.*` is now the shared `host/psp/psp_hle_extra.*`.
- The host now also carries everything MHFU added: every `*CB` wait runs
  callbacks, interrupt-deferred thread switches, timer interrupts, savedata
  size queries, and the test harness (`PSPRECOMP_SHOT_*`, `_WALK`, `_WATCH`).
  **Coded Arms had never run with these**, so the regression includes a save
  test (the real save copied, diffed after).
- Hooks are limited to the game's `.text` (to 0x08A30740; was 0x08A40000).
  No mod hooks the stubs in between.

**Tested after the move (2026-12-09, `tools/test/regress.ps1 -Game codedarms`):**
- `boot` (logo, title, New Game / Load Game) and `training` (Load Game ->
  Terminal -> Training -> tutorial -> free control) pass. A Lua probe
  (`test/lua`) checks the player, `god`, `spawn` (2 enemies), the shared
  console, and that a held stick moves the player. The real save is
  fingerprinted before and after: untouched.
- Same run time as the pre-merge build (115 s for 6,500 vblanks on both).
- The training start position was (340, 0, 620) in every run of the new
  build; the old build gave (420, 0, 780) once and (340, 0, 620) once. The
  shared host's scheduling (from MHFU) made this deterministic; nothing to fix.
- Menu timings, for scripts: New Game / Load Game at vblank 1200 (Down + Cross
  = Load Game), Single Player at 1500, Terminal from 1600, training loads
  ~2200, free control ~4500. The opening movie and the intro text crawl are
  software-presented: screenshots skip them.

## Open questions / next

- Escape-gate level exit was never reproduced live; a random walk can't reach a gate reliably.
- About 115 medium-confidence function names in `re/proposals/` are still unreviewed.
- **Verify the names.** All names (high included) are self-rated AI proposals; none is independently checked. Plan: Ghidra decompilation per function, a blind second naming pass, compare, mark agreed names verified and list disagreements.
- SPLINE (0x06) is unimplemented; not used by the game.
- Shared host: done (2026-12-09). Next: route the Lua `game.*` functions through the adapter so mods can ask what a game supports (docs/STANDARDS.md §5).
