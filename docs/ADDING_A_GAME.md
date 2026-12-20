# Adding a game

How to bring a new PSP game into the framework so that it reuses everything
already built and adds to it. Two games went through this: Coded Arms (single
module) and MHFU (298 code overlays). Their journals,
`profiles/codedarms/LEARNINGS.md` and `profiles/mhfu/LEARNINGS.md`, show every
step with the wrong turns. Read [FRAMEWORK.md](FRAMEWORK.md) first; for
symptoms and fixes, [PORTING_PLAYBOOK.md](PORTING_PLAYBOOK.md).

Other platforms (PS3, native PC) follow the same shape with a different bottom
half; see FRAMEWORK.md §5.

## 0. Before you start

- You need your own copy of the game. Nothing from the disc goes into git:
  not the disc, the extracted files, generated C++, RE databases with game
  bytes, saves or screenshots.
- Make a workspace outside the repo: `C:\dev\<game>\` with `extracted\`,
  `generated\`, `runs\`, and an `re\` folder if you build an RE database.
- Look for prior art (other ports, decompilations, symbol maps) and note their
  licences in the profile README: MIT / CC0 can be borrowed with credit, GPL is
  reference only.

## 1. Profile skeleton

```
profiles/<game>/
  CMakeLists.txt        generated-code libraries + psprecomp_add_game(...)
  README.md             facts: disc, memory map, addresses, controls, how to build
  LEARNINGS.md          dated journal: what happened, how it was found, wrong turns
  config/<Exe>.ini      default settings
  host/<game>_adapter.cpp
  test/regress.psd1     regression scenarios (+ their button scripts and routes)
  tools/                game-specific extraction tools (formats, archives)
```

Copy `profiles/mhfu/CMakeLists.txt` (overlays) or
`profiles/codedarms/CMakeLists.txt` (one module) and rename.

## 2. Recompile

1. Extract the disc (`tools/extract_iso.js` style) and find the code:
   `PSP_GAME/SYSDIR/BOOT.BIN` (often an unencrypted PRX/EXEC), plus any
   modules or overlays in data archives.
2. [Audit imports and instructions](COMPATIBILITY_AUDIT.md) on the executable.
   Run `psp_analyze`, then `psp_recomp` into `C:\dev\<game>\generated`. Overlays:
   see MHFU's `tools/prepare_recomp.js` and `run_codegen.sh`.
3. Build the link check (`<game>_link_check`) first: it registers every
   generated unit and finds codegen problems without the host.

## 3. The adapter (minimum)

```cpp
class MyGameAdapter final : public host::GameAdapter {
    const char *id() const override { return "mygame"; }          // profile folder
    const char *title() const override { return "My Game"; }
    const char *exe_name() const override { return "MyGameNative"; }
    std::vector<std::string> required_game_files() const override { return {"PSP_GAME/SYSDIR/BOOT.BIN"}; }
    host::AddressRange code_range() const override { return {0x08804000u, 0x08A00000u}; }
    void install(psprecomp::Runtime &rt) override { runtime_ = &rt; /* game-only HLE */ }
    psprecomp::Runtime *runtime_{};
};
host::GameAdapter &host::profile_game_adapter() { static MyGameAdapter a; return a; }
```

That is enough to boot. Add capabilities as you find the addresses
(docs/STANDARDS.md §5): player position, camera, health. Each one you add
lets every existing mod and test feature work in your game.

## 4. Boot to gameplay

Iterate with the harness ([TESTING.md](TESTING.md)):

1. `run_game.ps1 -Game mygame -Stop 2000 -ShotEvery 100` and look at the
   contact sheet.
2. A missing import prints `Missing HLE import`: add it to your adapter's
   `install` (game-only) or, if any PSP game could call it, to the shared
   `host/psp/psp_hle_extra.cpp`.
3. A hang: `PSPRECOMP_EVENT_DIAG` / `_STOP_POLLS` dump every thread
   ([DIAGNOSTICS.md](DIAGNOSTICS.md)).
4. Script the menus with `PSPRECOMP_CTRL_SCRIPT`; save a starting point once
   you reach free control.

Write a LEARNINGS entry for every fix (symptom, investigation, wrong turns,
fix, where it lives) and a PORTING_PLAYBOOK entry if it applies to other games.

## 5. Find the game's world

RAM-diff to find the player and camera:
1. dump RAM while standing, walking, stopped (`PSPRECOMP_RAM_DUMP_DIR`);
2. search for floats that change only while walking;
3. follow pointers into that block (MHFU: `0x089CBD04` → camera; Coded Arms:
   `g_players`);
4. confirm with `PSPRECOMP_WATCH`.

Measure the game's **units per metre** (a character's eye height, a door) and
record it in the adapter's `world()` with how you measured it.

## 6. Regression scenarios

Add `test/regress.psd1` with at least: boot to title, a new game or load,
reaching free control. Run it before sending changes:
`.\tools\test\regress.ps1 -Game mygame`.

## 7. Moving code into shared

When something you wrote for your game would help another (an HLE function, a
format importer, a test feature), move it into `host/` and make it ask the
adapter for any game knowledge. That is how the framework grows. Never the
other way round: shared code does not learn one game's addresses.
