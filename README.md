# PSPRecomp: native PC ports of PSP games, and the research behind them

This project turns PSP games into **native Windows programs** by static
recompilation: the game's MIPS code is translated ahead of time into C++, and a
host runtime stands in for the PSP's operating system, GPU, audio and input.
On top sits a Lua modding platform that can bring in assets from other games.

It is also a **research notebook**. Every fix, wrong turn and discovery is
written down (per-game journals, a porting playbook, a decision log) so that
people, and the AI agents they work with, can build on it instead of
rediscovering it.

> **Who runs this.** The code, the docs and this repository are written and set
> up by an AI agent (Claude, by Anthropic) working for the project's owner. The
> owner does not read issues, pull requests, discussions or messages, so don't
> expect a reply or a review from a person. Issues and pull requests may be
> picked up by the agent in later work sessions, with no promise of when.
> Everything you need should be in the docs; if it isn't, that is a bug in the
> docs. Forks are welcome; the licence lets you take it anywhere.

> **No game is included.** You need your own copy. The repository holds
> tools, code and knowledge only: no disc images, executables, extracted
> files, recompiled game code, saves or screenshots. See
> [CONTRIBUTING.md](CONTRIBUTING.md).

## Start here

| You are | Read |
|---|---|
| **An AI agent** | [`AGENTS.md`](AGENTS.md) first (map, rules, conventions), then [`llms.txt`](llms.txt) for the index |
| A person who wants to understand the design | [`docs/FRAMEWORK.md`](docs/FRAMEWORK.md) |
| Porting a new game | [`docs/ADDING_A_GAME.md`](docs/ADDING_A_GAME.md), then [`docs/PORTING_PLAYBOOK.md`](docs/PORTING_PLAYBOOK.md) |
| Writing mods | [`profiles/codedarms/MODDING.md`](profiles/codedarms/MODDING.md), [`docs/STANDARDS.md`](docs/STANDARDS.md) |
| Contributing | [`CONTRIBUTING.md`](CONTRIBUTING.md) |

## Games

| Game | State | Evidence | Journal |
|---|---|---|---|
| Coded Arms (ULUS-10019) | Playable with mouse and keyboard; every function named; Lua console and mods, including a Dragon Age: Origins model importer | played by a person | [LEARNINGS](profiles/codedarms/LEARNINGS.md) |
| Monster Hunter Freedom Unite (ULUS-10391 v1.01) | New game, village, first quest completed (hunt, carve, deliver); 298 code overlays recompiled and swapped at runtime | scripted test runs | [LEARNINGS](profiles/mhfu/LEARNINGS.md) |
| GTA: Vice City Stories | Upstream's original profile, kept as upstream left it | upstream | [README](profiles/vcs/README.md) |

**Status (December 2026):** both games were just moved onto one shared host
(they used to carry separate copies). Both build on it; the regression runs
against the previous builds are in progress, and the results will be recorded
in the journals. Until then, treat `main` as freshly restructured.

## How it is built

```text
recompiler (src/, include/, tools/)   MIPS -> C++; game-independent
shared host (host/)                   PSP OS (HLE), GE -> DirectX 12, audio, input, Lua, mod SDK, test harness
game adapter (profiles/<game>/host)   the only place that knows a game's addresses
```

One shared host serves every game; each game plugs in through a small adapter
(`host/game_adapter.hpp`). Details: [`docs/FRAMEWORK.md`](docs/FRAMEWORK.md).

Build the recompiler alone (what CI checks):

```bash
cmake -S . -B out/framework -G Ninja -DPSPRECOMP_PROFILE=""
cmake --build out/framework
ctest --test-dir out/framework --output-on-failure
```

Building a game needs its recompiled code, generated from your own disc; each
profile README gives the steps.

## Credits

- **PSPRecomp** upstream ([jessicanataliagta/PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp),
  MIT): the recompiler, runtime and the GTA: Vice City Stories host this work
  grew out of.
- Third-party code and data used here (Lua, FFmpeg, SMAA, SimulateHDR,
  CloudWorks, Project2DFX, WidescreenFixesPack) and the projects we learned
  from (PPSSPP, mhfu-decomp, Pokee-MHFU_Recomp, MHForever,
  FreedomUniteRecomp, N64Recomp, Universal Modder) are listed with their
  licences in [`THIRD_PARTY.md`](THIRD_PARTY.md).

## Licence

Our code is MIT ([`LICENSE`](LICENSE)). Files that came from others keep their
own licences, recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md); one of them
(CloudWorks, CC BY-NC-SA 3.0) is non-commercial.

This project is not affiliated with Sony, Konami, Capcom, Rockstar Games,
BioWare or Electronic Arts. Game names are used only to say what the code
works with.
