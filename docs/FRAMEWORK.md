# The framework: one core, many games

This repository started as a static recompiler for one PSP game and grew a PC host
and a modding platform around Coded Arms. Monster Hunter Freedom Unite was then
started from a *copy* of that host. This document describes how the pieces fit
now that they are one framework, and the rules that keep it one.

**Goal:** adding a game should grow one modding ecosystem, not start another
isolated project. A model, an animation, an AI behaviour or a gameplay rule
written for one game should work in every other game that can support it.

Read [ADDING_A_GAME.md](ADDING_A_GAME.md) to bring up a new game,
[STANDARDS.md](STANDARDS.md) for units, assets and interfaces,
[DIAGNOSTICS.md](DIAGNOSTICS.md) for the test and debug switches, and
[PORTING_PLAYBOOK.md](PORTING_PLAYBOOK.md) for symptoms and fixes.

---

## 1. Layers

```
 +---------------------------------------------------------------+
 |  Mods (Lua + assets)        profiles/<game>/mods, lua/        |  portable
 +---------------------------------------------------------------+
 |  Mod SDK                    host/mod, host/lua                |  shared
 |  assets, animation, retarget, mod rendering, collision world, |
 |  sound, sky, UI, importers (Dragon Age: Origins, glTF, OBJ)   |
 +-------------------------------+-------------------------------+
 |  Game adapter (per game)      |  Test harness (shared)        |
 |  profiles/<game>/host/*_adapter.cpp   tools/test              |
 +-------------------------------+-------------------------------+
 |  Platform host (per console family, shared by its games)      |
 |  PSP: HLE (threads, files, saves, audio, ctrl, media),        |
 |  GE renderer + DX12 backend, window, audio out, config        |
 +---------------------------------------------------------------+
 |  Recompiler + runtime       src/, include/, tools/            |  shared
 +---------------------------------------------------------------+
 |  Game data (never in git)   the user's own disc, extracted    |
 +---------------------------------------------------------------+
```

| Layer | Knows about | Must not know about |
|---|---|---|
| Recompiler + runtime | MIPS/Allegrex, ELF/PRX, overlays | any game, any host |
| Platform host | the PSP's OS and GPU | any game's memory layout |
| Game adapter | one game's addresses, structs, overlays, units | other games |
| Test harness | the adapter interface | game addresses |
| Mod SDK | the adapter interface, standard units | game addresses |
| Mods | the Lua SDK | game addresses (except in a game's own `game.*` extras) |

The single most important rule: **game knowledge lives only in the game's
adapter and profile.** When shared code needs something from the game (where
the player is, whether input is in gameplay, which text range is code), it
asks the adapter. A game that cannot answer says so (see capabilities below),
and the feature degrades instead of reading the wrong memory.

## 2. Repository layout

```
PSPRecomp/
  src/ include/ tools/        recompiler, runtime, codegen (shared)
  host/                       shared PC host sources, built into each game
    platform/                 window, DX12 presenter, audio out, config, timers
    psp/                      PSP HLE, GE renderer, DX12 GE backend, media
    mod/                      mod SDK: assets, anim, retarget, render, collision ...
    lua/                      Lua host, console, menus, Lua API bindings
    game_adapter.hpp          the adapter interface every game implements
  tools/test/                 run games, check regressions, compare screenshots
  profiles/
    codedarms/                Coded Arms: adapter, extra HLE, hooks, re/, mods/
    mhfu/                     MHFU: adapter, overlays, extra HLE, font, tools/
    vcs/                      upstream GTA Vice City Stories profile (kept as is)
  docs/                       this file, standards, playbook, diagnostics
```

Per game, outside git (one workspace per game, e.g. `C:\dev\<game>`): the
disc image, the extracted files, generated C++, RE databases with game bytes,
saves, captures, RAM dumps. Profiles point at them with CMake cache variables
(`CODEDARMS_GENERATED_DIR`, `MHFU_GENERATED_DIR`, `MHFU_RE_DIR`).

## 3. The game adapter

`host/game_adapter.hpp` defines one interface. Each profile implements it and
registers it before the runtime starts. It has three parts:

1. **Identity and conventions:** id (`codedarms`), title, the game's world
   units per metre, its up axis and handedness, its code ranges (for symbol
   lookup and call checks).
2. **Lifecycle:** install the game's extra HLE and hooks, a per-vblank tick,
   overlay loaded/unloaded, gameplay started/stopped.
3. **Queries and commands** for the SDK and the test harness, each optional and
   announced through a capability bit: player position and facing, camera,
   health, area, in-gameplay, teleport, damage. Plus `register_lua()` for the
   game's own `game.*` extras.

Coded Arms implements most of it already (its addresses were found in the
port); MHFU starts with camera, player position and overlays. A capability a
game does not have yet is simply absent: mods will check `game.has("health")` (planned, not in Lua yet).

## 4. What is shared and what is per game

| Shared (one copy) | Per game |
|---|---|
| Recompiler, runtime, overlay support | Generated C++ (from the user's disc, never committed) |
| PSP HLE (~12k lines), GE renderer, DX12 backend | Extra HLE a game needs first (moves to shared once a second game needs it) |
| Window, audio, movies, config, saves | Adapter: addresses, structs, overlays, units |
| Lua host, console, menus, mod SDK, importers | `game.*` Lua extras, hooks into game functions |
| Test harness (script, shots, walk, watch) | Routes, button scripts, test saves |
| Docs: framework, standards, playbook, diagnostics | `README.md` (facts), `LEARNINGS.md` (journal), `re/` |

Rule of thumb: code moves *up* into shared the moment a second game needs it,
and nothing in shared reads a fixed game address.

## 5. Platforms beyond the PSP

The layers above "platform host" do not depend on the PSP. A future platform
adds a new bottom half and reuses the top:

| Platform | Bottom half | Notes |
|---|---|---|
| PSP | PSPRecomp + PSP host (here) | done for 2 games |
| PS3 | a PPU/SPU recompiler (an XenonRecomp/N64Recomp-style project) + an RSX → DX12 host | the adapter, test harness and mod SDK apply unchanged |
| Native PC games | no recompiler: a loader DLL that hooks the game (as REFramework, SKSE, BepInEx do) | the adapter reads/writes the game's memory through hooks; mod rendering must hook the game's own D3D device instead of our GE backend |

The seams that make this possible, and are kept clean on purpose:
- the adapter interface (no PSP types in it: positions are floats, code
  addresses are 64-bit);
- mod rendering goes through `mod_render.hpp`, not straight to the GE backend;
- the [test runner](../tools/test/regress.ps1) uses per-game scenarios.
  The PSP host handles scripted input and frame capture in
  [vcs_profile.cpp](../host/psp/vcs_profile.cpp).

## 6. Prior art considered

- [hell2k and Work Time Fun](FRAMEWORK_RESEARCH.md) — a four-word VFPU
  decoder check, plus proposed tests for overlay swaps and texture reuse.

- **Universal Modder** (MIT, a Claude Code plugin with skills, a CLI and a
  knowledge base, for modding PC games) and its **mashup-mods** workflow, which
  merges two games by porting content, running both side by side
  ("passthrough"), or embedding a decompiled engine. It targets PC games and
  has no PSP or recompiler support, so there is no code to reuse. Ideas we
  adopt:
  - *contract first:* a written contract for ownership, units, lifecycle and
    versioning between two games (our adapter + [STANDARDS.md](STANDARDS.md));
  - *evidence levels:* a claim ("the dragon works in MHFU") states how it was
    verified (built, booted, screenshot, scripted run, played);
  - an in-game text bridge for agents (observe / act / step): our console
    command files and `PSPRECOMP_CTRL_SCRIPT` play that role;
  - a *publish check* that refuses to ship game files or generated code.
- **"Rewrite Bridge"**: we found no public project by that name (searched
  2026-12-09). If it exists under another name, add it here.
- **N64Recomp / Zelda64Recomp, Ship of Harkinian, RT64**: frame interpolation
  and "keep the game's logic, modernise the presentation" came from them
  (Coded Arms LEARNINGS).
- **Pokee-MHFU_Recomp** (MIT): reference for MHFU's HLE quirks.

## 7. Status

| Item | State |
|---|---|
| One source tree for both games | done 2026-12-09 (`framework` branch, `C:\dev\recomp`) |
| Shared host sources | Both games build the same sources via [psprecomp_add_game](../host/host.cmake). |
| [Game adapter](../host/game_adapter.hpp) | [Coded Arms](../profiles/codedarms/host/codedarms_adapter.cpp) and [MHFU](../profiles/mhfu/host/mhfu_adapter.cpp) each implement it. |
| [Regression runner](TESTING.md) | Both profiles supply scenarios to the same runner. |
| Standards (units, assets, animation, physics, gameplay) | written, see [STANDARDS.md](STANDARDS.md) |
| Cross-game mod (a Coded Arms mod running in MHFU) | not yet |
