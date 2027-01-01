# PSPRecomp Research: old games as native PC programs, and a sandbox to mod them

[![Trailer: moments from the PC builds, without sound](docs/evidence/video/trailer.webp)](docs/GALLERY.md)

This project turns PlayStation Portable games into real Windows programs,
without an emulator, and makes them moddable. Two games run today:
**Monster Hunter Freedom Unite** and **Coded Arms**.

The long-term idea is a **cross-game sandbox in the spirit of Garry's Mod**,
spanning several original game engines instead of being tied to one. It is not
built yet: see [the goals](docs/PROJECT.md#long-term-goals-not-built-yet).

> **On hiatus since 1 January 2027, for at least three months.** The project is
> paused, not abandoned: no updates before April 2027, and replies to issues
> may take that long too. Everything here stays up. Where it stopped is in
> [STATUS.md](STATUS.md#now).

> **No game is included.** You need your own, legally obtained copy. This
> repository holds tools, code and knowledge only: no disc images,
> executables, extracted files, recompiled game code or saves. The only game
> images are small screenshots and short, silent clips, kept as evidence of
> what the code does ([docs/evidence](docs/evidence/README.md)).

## What it looks like

| | |
|---|---|
| ![The lower lane of Pokke Village, before and after](docs/evidence/video/ba_pokke_streets.webp) | ![Light in the Great Forest, before and after](docs/evidence/video/ba_light_forest.webp) |
| **Before and after:** new streets beside Pokke Village, on a side the PSP's camera never showed | **Before and after:** the same moment of a hunt with the mod's light |
| ![Three hunters of the mod and a Hypnocatrice in the Great Forest](docs/evidence/mhfu/field_hypnoc.jpg) | ![A hunter in Pokke talks about a new armour set](docs/evidence/mhfu/pokke_talk.jpg) |
| Three hunters of the village, a Hypnocatrice coming down on them (a test switch placed them there) | They talk about what happened to them: this set cost 8000z |
| ![The High Dragon and soldiers in Coded Arms](docs/evidence/codedarms/dao_dragon_soldiers.jpg) | ![Soldiers against a darkspawn horde in Coded Arms](docs/evidence/codedarms/dao_darkspawn_horde.jpg) |
| Coded Arms with Dragon Age: Origins creatures, read from your own installed copy | Soldiers against a darkspawn horde, also in Coded Arms |

**[All pictures and clips are in the gallery](docs/GALLERY.md).** How each one
was made is in [docs/evidence](docs/evidence/README.md).

## Where it stands

| Game | What you can do | How we know |
|---|---|---|
| **Monster Hunter Freedom Unite** (USA, ULUS-10391 v1.01) | Play from boot to the staff roll, in high resolution and widescreen, with mouse and keyboard. Two mods: Living World (a bigger, livelier Pokke Village, and hunters with lives of their own) and Modern controls | Scripted test runs. An autopilot cleared the new monsters and maps, mostly with the monsters' health lowered. [Checklist](profiles/mhfu/COMPLETION.md) |
| **Coded Arms** (USA, ULUS-10019) | Play it start to finish with mouse and keyboard. A developer console, Lua mods, and Dragon Age: Origins models, levels and sounds in the game | Played by a person; scripted tests |

What to know before you spend time on it:

- **There is no ready-made download.** You build each game from your own disc.
- **Multiplayer does not work** in either game.
- **Monster Hunter's background music was silent until 2026-12-28.** It plays
  now, measured by tests; nobody has listened through all of it yet.
- **Tests cover paths, not the whole game.** Expect bugs.
- **The newest Monster Hunter mod work has not been play-tested** by the
  project's owner yet.
- Living World is off until you switch it on: Game Menu, MODS.

[STATUS.md](STATUS.md) is the working log: what changed lately and what is next.

## Who makes this

The project's owner directs it: sets the goals, designs the features, reviews
the results and playtests the builds. **Claude, an AI agent by Anthropic, writes
the code and the documentation.** The owner has not written the code by hand.
Nobody has audited it, and most of the code has been read by no person at all.

More, in full: [about the creator](docs/PROJECT.md#about-the-creator),
[how the work is done](docs/PROJECT.md#ai-development-workflow) and
[the limitations, honestly](docs/PROJECT.md#limitations-honestly).

## Start here

You need a Windows PC with DirectX 12, your own disc image of the USA version,
and these tools on your `PATH`: [Git for Windows](https://gitforwindows.org)
(type the commands in its Git Bash, not in WSL),
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (the C++ compiler;
the `ucrt-x86_64` zip is the one we use), [CMake](https://cmake.org/download/),
[Ninja](https://github.com/ninja-build/ninja/releases) and
[Node.js](https://nodejs.org). The steps are manual and technical, and compiling
a game can take an hour or more.
They are run from a workspace folder with this repository inside it as
`PSPRecomp`, so clone it there under that name:

```bash
git clone https://github.com/SaintlySinnerA1/PSPRecomp-Research PSPRecomp
```

| You want to | Read |
|---|---|
| Build and play Monster Hunter Freedom Unite | [profiles/mhfu/README.md](profiles/mhfu/README.md) |
| Build and play Coded Arms | [profiles/codedarms/README.md](profiles/codedarms/README.md) |
| Make your first mod | [YOUR_FIRST_MOD.md](docs/YOUR_FIRST_MOD.md), then [MODDING.md](profiles/codedarms/MODDING.md) (Coded Arms) |
| Port another PSP game | [ADDING_A_GAME.md](docs/ADDING_A_GAME.md), then [PORTING_PLAYBOOK.md](docs/PORTING_PLAYBOOK.md) |
| Understand the design | [FRAMEWORK.md](docs/FRAMEWORK.md) |
| Work on it with an AI agent | [AGENTS.md](AGENTS.md) first, then [llms.txt](llms.txt) |
| Contribute | [CONTRIBUTING.md](CONTRIBUTING.md), [TESTING.md](docs/TESTING.md) |
| Know the goals and the plan | [PROJECT.md](docs/PROJECT.md) |

**How it works, briefly.** The game's own code is translated ahead of time into
C++ and compiled into a normal program. A shared host stands in for the PSP's
system, graphics (DirectX 12), sound and input. Each game adds a small adapter.
Discoveries and dead ends are in the journals:
[Monster Hunter](profiles/mhfu/LEARNINGS.md), [Coded Arms](profiles/codedarms/LEARNINGS.md).

## Questions, bugs and ideas

Use [Issues](https://github.com/SaintlySinnerA1/PSPRecomp-Research/issues) for
bugs and requests, and
[Discussions](https://github.com/SaintlySinnerA1/PSPRecomp-Research/discussions)
for ideas, questions and your own findings. They are suggestions, not
commitments, and replies may not come. Please never post game files (discs,
ISOs, BOOT.BIN, saves, dumps).

## Credits and licence

- **PSPRecomp** upstream ([jessicanataliagta/PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp),
  MIT): the recompiler, runtime and the GTA: Vice City Stories host this work
  grew out of.
- Third-party code and data used here (Lua, FFmpeg, SMAA, SimulateHDR,
  CloudWorks, Project2DFX, WidescreenFixesPack) and the projects we learned
  from (PPSSPP, mhfu-decomp, Pokee-MHFU_Recomp, MHForever,
  FreedomUniteRecomp, N64Recomp, Universal Modder) are listed with their
  licences in [THIRD_PARTY.md](THIRD_PARTY.md).
- The sandbox idea is inspired by Garry's Mod (Facepunch Studios).

Our code is MIT ([LICENSE](LICENSE)). Files that came from others keep their
own licences, recorded in [THIRD_PARTY.md](THIRD_PARTY.md); one of them
(CloudWorks, CC BY-NC-SA 3.0) is non-commercial.

This project is not affiliated with Sony, Konami, Capcom, Rockstar Games,
BioWare, Electronic Arts or Facepunch Studios. Game names are used only to
say what the code works with.
