# PSPRecomp Research: old games as native PC programs, and a sandbox to mod them

**In plain words:** this project takes PlayStation Portable games and turns
them into real Windows programs, without an emulator. The games keep their
original engines and gameplay, but run at PC resolutions with mouse and
keyboard, and you can mod them with Lua scripts, including bringing in models,
levels and sounds from *other* games.

The long-term dream is a **cross-game sandbox in the spirit of Garry's Mod**,
except that it spans several original game engines instead of one.

> **No game is included.** You need your own copy. This repository holds
> tools, code and knowledge only: no disc images, executables, extracted
> files, recompiled game code, saves or screenshots. See
> [CONTRIBUTING.md](CONTRIBUTING.md).

---

## What works today, what is being built, what is a dream

### Works today

| Game | What you can do | How we know |
|---|---|---|
| **Coded Arms** (PSP, ULUS-10019) | Play it natively with mouse and keyboard; smooth mouse look; a developer console (god mode, spawn enemies, teleport...); Lua mods; import **Dragon Age: Origins** models, levels, sounds and animations into the game | played by a person; scripted tests |
| **Monster Hunter Freedom Unite** (PSP, ULUS-10391 v1.01) | New game, the village, and the first quest from start to finish (hunt, carve, deliver); all 298 code overlays run natively | scripted test runs |

- **One shared core.** Both games run on the same host (PSP system
  emulation, DirectX 12 renderer, audio, input, Lua, mod tools, test tools).
  Each game adds only a small adapter. A fix or feature in the core reaches
  every game.
- **Automated, repeatable testing.** Scripted runs drive each game through
  menus and gameplay and check the results. MHFU's new game and first quest
  pass on the shared core, reaching the same moments at the same frames as
  the earlier build.
  Coded Arms reaches its training level the same way.
- **Everything is written down:** journals of every discovery and dead end,
  a porting playbook, design decisions.

### Being built now

- A common modding interface, so one mod can ask any game "where is the
  player, what is the camera, how big is a metre here?" and work in every
  supported game ([STANDARDS.md](docs/STANDARDS.md)).
- Shared units, skeletons and animation retargeting so assets move between
  games at the right size and with the right bones.
- Test autopilots (navigation, auto-combat) and per-game test scenarios.

### Long-term ambitions (not built yet)

- A **universal, modular modding platform** for PSP, PS3 and native PC games.
- **Preserve original engines and gameplay** while removing the old
  hardware's limits (resolution, frame rate, draw distance, memory).
- **Cross-game compatibility** for assets, animations, environments, custom
  AI, combat systems and gameplay mechanics.
- **Every new game makes the others better:** each integration adds tools
  and knowledge that previously supported games can use.
- **Reusable tools for humans and AI agents** to build ambitious mods.
- **Public research:** our discoveries, failures, solutions and methods,
  shared, including with the community projects we learn from.

---

## About the creator

This is a personal hobby project. I'm building it for my own enjoyment,
experimentation and curiosity, with AI handling the technical
implementation.

I'm making the work public because others might find the discoveries, tools
and documentation useful for their own projects. It is not commercial and not
an attempt to compete with anyone. What gets worked on next follows my own
interests, not requests.

You're welcome to learn from it, contribute to it, fork it or build on it,
under the licences below.

### How this project is run (AI involvement)

The code, the documentation and this repository are written and maintained by
an AI agent (Claude, by Anthropic) working for me. I don't read issues, pull
requests, discussions or messages, so please don't expect a reply or a
review from a person. The agent may pick up issues and pull requests in later
work sessions, with no promise of when. Everything you need should be in the
docs; if it isn't, that's a bug in the docs. Forks are always welcome.

---

## Start here

| You are | Read |
|---|---|
| **A gamer or modder** | the game journals below, then [`profiles/codedarms/MODDING.md`](profiles/codedarms/MODDING.md) (Lua mods, the console, importing assets) |
| **An AI agent** | [`AGENTS.md`](AGENTS.md) first (map, rules, conventions), then [`llms.txt`](llms.txt) for the index |
| A developer who wants the design | [`docs/FRAMEWORK.md`](docs/FRAMEWORK.md), [`docs/STANDARDS.md`](docs/STANDARDS.md) |
| Porting a new game | [`docs/ADDING_A_GAME.md`](docs/ADDING_A_GAME.md), then [`docs/PORTING_PLAYBOOK.md`](docs/PORTING_PLAYBOOK.md) |
| Testing | [`docs/TESTING.md`](docs/TESTING.md) |
| Contributing | [`CONTRIBUTING.md`](CONTRIBUTING.md) |

Game journals: [Coded Arms](profiles/codedarms/LEARNINGS.md) ·
[Monster Hunter Freedom Unite](profiles/mhfu/LEARNINGS.md) ·
GTA: Vice City Stories ([upstream's profile](profiles/vcs/README.md), kept as
upstream left it).

## How it works (for developers)

**Static recompilation:** the game's MIPS code is translated ahead of time
into C++ and compiled into a normal program. A host runtime stands in for the
PSP's operating system (high-level emulation of its system calls), its GPU
(translated to DirectX 12), audio and input.

```text
recompiler (src/, include/, tools/)   MIPS -> C++; game-independent
shared host (host/)                   PSP OS (HLE), GE -> DirectX 12, audio, input, Lua, mod SDK, test harness
game adapter (profiles/<game>/host)   the only place that knows a game's addresses
```

Details: [`docs/FRAMEWORK.md`](docs/FRAMEWORK.md). Risks at scale and what
guards against them: [`docs/RISKS.md`](docs/RISKS.md).

Build the recompiler alone (what CI checks on every push):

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
- The sandbox idea is inspired by Garry's Mod (Facepunch Studios). This
  project is not affiliated with it.

## Licence

Our code is MIT ([`LICENSE`](LICENSE)). Files that came from others keep their
own licences, recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md); one of them
(CloudWorks, CC BY-NC-SA 3.0) is non-commercial.

This project is not affiliated with Sony, Konami, Capcom, Rockstar Games,
BioWare, Electronic Arts or Facepunch Studios. Game names are used only to
say what the code works with.
