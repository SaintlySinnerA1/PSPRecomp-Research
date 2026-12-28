# PSPRecomp Research: old games as native PC programs, and a sandbox to mod them

**In plain words:** this project takes PlayStation Portable games and turns
them into real Windows programs, without an emulator. The games keep their
original engines, gameplay and identity, but run at PC resolutions with mouse
and keyboard, and you can mod them with Lua scripts, including bringing in
models, levels and sounds from *other* games.

The long-term idea is a **cross-game sandbox in the spirit of Garry's Mod**,
spanning several original game engines instead of being tied to one.

> **No game is included.** You need your own, legally obtained copy. This
> repository holds tools, code and knowledge only: no disc images,
> executables, extracted files, recompiled game code or saves. The only game
> images are a few small screenshots kept as test evidence
> ([docs/evidence](docs/evidence/README.md)). See [CONTRIBUTING.md](CONTRIBUTING.md).

---

## What exists today

| Game | What you can do | How we know |
|---|---|---|
| **Coded Arms** (PSP, ULUS-10019) | Play it natively with mouse and keyboard; smooth mouse look; a developer console (god mode, spawn enemies, teleport...); Lua mods; import **Dragon Age: Origins** models, levels, sounds and animations into the game | played by a person; scripted tests |
| **Monster Hunter Freedom Unite** (PSP, ULUS-10391 v1.01) | Plays from boot to the ending and staff roll: village Elder quests, Guild Hall Low/High/G Rank up to Fatalis, Felyne Kitchen, Pokke Farm and treasure quests, in high resolution and widescreen with a mouse camera. Two mods, switched on the MODS page of the Game Menu: Living World (a livelier and bigger Pokke Village, hunters with lives of their own) and Modern controls; and a village editor. See [STATUS.md](STATUS.md) and the [checklist](profiles/mhfu/COMPLETION.md) | scripted test runs (an autopilot plays the quests) |

Proof, taken automatically by the test runs ([all evidence, with the frame
and build of each](docs/evidence/README.md)):

| Monster Hunter Freedom Unite | | |
|---|---|---|
| ![Raw Meat obtained](docs/evidence/mhfu/quest1_18270_carve.png) | ![Objective cleared](docs/evidence/mhfu/quest1_20700_objective_cleared.png) | ![Back at the Training School](docs/evidence/mhfu/quest1_25900_training_school.png) |
| Carving the first Popo | "Objective cleared!" | After results and saving, back at the Training School |

**Before and after.** Each picture is the same moment and the same view with
the mods off, then on (they play by themselves). The project's owner has not
play-tested the newest of these yet.

| The village, from sides the PSP's camera never showed | |
|---|---|
| ![The streets of the lower lane, before and after](docs/evidence/video/ba_pokke_streets.webp) | ![The hot springs, before and after](docs/evidence/video/ba_pokke_springs.webp) |
| The lower lane and its top street: new streets where the map ended | Hot springs on terraces, with a bathhouse and stalls |
| ![The hollow, before and after](docs/evidence/video/ba_pokke_hollow.webp) | ![The cliff by the Farm Lift, before and after](docs/evidence/video/ba_pokke_backs.webp) |
| The hollow: a bunkhouse and homes below the lane | The cliff by the Farm Lift: a bridge, guard rails and land behind it |
| ![The plaza, before and after](docs/evidence/video/ba_pokke_crowd.webp) | ![The Guild Hall, before and after](docs/evidence/video/ba_hall_room.webp) |
| More people about in the plaza | The Guild Hall's open side, now the way into a dining room |

| Light, hunts and controls | |
|---|---|
| ![Light in Pokke, before and after](docs/evidence/video/ba_light_pokke.webp) | ![Light in the Desert, before and after](docs/evidence/video/ba_light_desert.webp) |
| Warmer light and real shadows in Pokke | The same on a hunt in the Desert |
| ![Light in the Great Forest, before and after](docs/evidence/video/ba_light_forest.webp) | ![A fight on the Snowy Mountains, before and after](docs/evidence/video/ba_field_party.webp) |
| And in the Great Forest | The player alone against a Giadrome, and with hunters of the village there |
| ![Buttons in a menu, before and after](docs/evidence/video/ba_keys.webp) | ![A post before the hunter, before and after](docs/evidence/video/ba_see_through.webp) |
| The player's own keys where the game names PSP buttons | What stands before the hunter turns see-through |

| Modding Monster Hunter: a bigger Pokke Village (December 2026) | | |
|---|---|---|
| ![The hot springs](docs/evidence/mhfu/pokke_hot_springs.jpg) | ![The lower lane](docs/evidence/mhfu/pokke_lower_lane.jpg) | ![A livelier village](docs/evidence/mhfu/pokke_crowd.jpg) |
| Hot springs with a bathhouse, visitors and stalls | The lower lane, a new street beside the village | More villagers and hunters, who walk, talk, shop and take quests |
| ![A hunter talks about a new armour set](docs/evidence/mhfu/pokke_talk.jpg) | ![A hunter talks in the Guild Hall](docs/evidence/mhfu/hall_talk.jpg) | ![The great steps](docs/evidence/mhfu/pokke_great_steps.jpg) |
| They talk about what happened to them: this set cost 8000z | The same in the Guild Hall | The great steps down to the springs |

| In motion (previews; click, then "View raw", to download the whole clip) | |
|---|---|
| [![A walk through the lower lane](docs/evidence/video/lane_tour.webp)](docs/evidence/video/lane_tour.mp4) | [![The Guild Hall with a turning camera](docs/evidence/video/hall_camera.webp)](docs/evidence/video/hall_camera.mp4) |
| A walk through the lower lane: the stalls, a talk with a keeper, the great steps and the hot springs, with villagers and visitors about | The Guild Hall with the free camera (the original's view is fixed) and a livelier crowd |

| Coded Arms | |
|---|---|
| ![Training briefing](docs/evidence/codedarms/training_2000_menu.png) | ![In the training level](docs/evidence/codedarms/training_6400_in_level.png) |
| Save loaded, training briefing | In the level, native PC build |

Crossover experiment: **Dragon Age: Origins** content running inside Coded Arms
through the Lua mod layer (`profiles/codedarms/mods/`). Models, animations,
levels and sounds are read at run time from your own installed copy of Dragon
Age; none of it is in this repository. These were captured in December 2026
while developing and with a film camera added to the mod; they are not
automated tests.

| Dragon Age in Coded Arms, in motion (previews; click, then "View raw", to download the whole clip) | |
|---|---|
| [![The High Dragon fights soldiers and the player](docs/evidence/video/dragon_fight.webp)](docs/evidence/video/dragon_fight.mp4) | [![Soldiers against a darkspawn horde](docs/evidence/video/horde_battle.webp)](docs/evidence/video/horde_battle.mp4) |
| The High Dragon fights a company of soldiers, then the player | Ferelden soldiers against a darkspawn horde, about 230 fighters |

| Dragon Age in Coded Arms | | |
|---|---|---|
| ![High Dragon with soldiers](docs/evidence/codedarms/dao_dragon_soldiers.jpg) | ![The dragon breathes fire](docs/evidence/codedarms/dao_dragon_fire.jpg) | ![Dragon War on the mountain](docs/evidence/codedarms/dao_dragon_war.jpg) |
| The High Dragon and Dragon Age soldiers in a Dragon Age level | Fire breath, with the Coded Arms HUD | "Dragon War": the dragon against a soldier army |
| ![Coded Arms soldiers playing Dragon Age animations](docs/evidence/codedarms/dao_puppets_retarget.jpg) | ![Darkspawn horde](docs/evidence/codedarms/dao_darkspawn_horde.jpg) | ![Archers with quivers](docs/evidence/codedarms/dao_archers.jpg) |
| Coded Arms soldiers playing Dragon Age animations (a Dragon Age soldier on the left for comparison) | Soldiers against a darkspawn horde | Archers with Dragon Age bows and quivers |

- **One shared core.** Both games run on the same host (PSP system
  emulation, DirectX 12 renderer, audio, input, Lua, mod tools, test tools).
  Each game adds only a small adapter, so a fix in the core reaches every
  game.
- **Repeatable testing.** Scripted runs drive each game through menus and
  gameplay and check the results. MHFU's new game and first quest (up to
  "Objective cleared!") pass on the shared core, reaching the same moments at the same frames as the earlier
  build; Coded Arms reaches its training level the same way.
- **Rebuild it from your own disc.** Each game's README lists the steps that
  turn your copy into a native build. You don't have to repeat the reverse
  engineering, though the steps are still manual and technical.
- **Everything is written down:** dated journals of every discovery and dead
  end, a porting playbook, and the reasons behind design decisions.

## Being worked on

- A common modding interface: one mod can ask any game "where is the player,
  where is the camera, how big is a metre here?" and work in every supported
  game ([STANDARDS.md](docs/STANDARDS.md)). The interface exists; few
  functions use it yet.
- Shared units, skeletons and animation retargeting, so assets move between
  games at the right size with the right bones.
- Test autopilots (navigation, auto-combat) and more test scenarios per game.

## Long-term goals (not built yet)

- A **universal, modular modding platform** for PSP, PS3 and native PC games.
- **Preserve older games** and keep them playable beyond their original
  hardware's lifespan.
- **Keep each game's own engine, gameplay and identity**, while removing the
  old hardware's limits (resolution, frame rate, draw distance, memory).
- **Cross-game compatibility** for models, animations, environments, custom
  AI, combat systems, quests and other gameplay mechanics.
- **Each new game expands the others:** an integration adds systems that
  previously supported games can use too.
- **Reusable systems that don't force a game to give up its native ones.**
  Shared parts are optional; a game keeps its own implementation where that
  works better.
- **Modding tools that people without much programming knowledge can use**,
  working together with AI.
- **Reproducible builds from your own game files**, as simple as possible.
- **Public research:** discoveries, failures, solutions and methods, shared
  with the community projects we learn from, not in competition with them.

Ideas of what that could mean one day, none of which exists yet: Monster
Hunter quests in GTA: Vice City Stories, Dragon Age monsters in Coded Arms,
or new world-simulation systems added to older games.

## The plan, and how realistic it is

**What the creator wants, in order:**

1. **Finish Monster Hunter Freedom Unite**: done on 2026-12-15, the whole
   game playable natively, start to finish
   ([checklist](profiles/mhfu/COMPLETION.md)). Modding it is under way.
2. **A shared mod interface** that both games answer to, designed against
   two complete games rather than one and a half.
3. **A third PSP game**, likely GTA: Vice City Stories (upstream already
   supports it).
4. **One real cross-game demo**, such as a Dragon Age monster with its own AI
   fighting in Coded Arms.
5. Then a native PC game, and PS3 last.

**The AI agent's own assessment** of what it can and can't do here:

| Goal | Assessment |
|---|---|
| More PSP games | Done twice, so the method is repeatable. Each game is still weeks of work; Monster Hunter took far more than Coded Arms. |
| Moving assets between games (models, animations, levels, sounds) | Realistic. Dragon Age content already runs in Coded Arms. |
| Moving *gameplay* between games (quests, AI, combat) | The hard part. "Monster Hunter quests in GTA" would not mean running MHFU's quest code inside GTA. It means building quest, AI and combat systems once in the shared mod layer and connecting each game to them. Simple versions are within reach; faithful ports of another game's systems are not. |
| Native PC games | A different technique (hooking a running game instead of recompiling), but the same adapter idea fits. |
| PS3 | A much bigger jump: far more complex hardware and much larger games. Last, once the PSP side is solid. |
| Making it usable without programming | Partly. Lua mods and the console are simple; anything new still needs an AI agent or a programmer to build it. |

**The agent's limits:** it remembers nothing between work sessions except
what is written down (which is why everything is documented); it needs the
creator for game copies, decisions, and playing things to judge whether they
feel right; it can be wrong, and says so in the journals when it was; and it
makes no promises about timescales.

---

## What you might get out of it

- **Players:** native PC versions of games you own, with modern controls.
- **Modders:** a Lua console and mod API, asset importers, and a growing
  shared interface meant to work across games.
- **Porters and reverse engineers:** a recompiler and host that already run
  two very different games, a playbook of what breaks and how it was fixed,
  and symbol maps (Coded Arms: every function has a proposed name; the
  names are AI-proposed and not yet independently verified).
- **People working with AI agents:** documentation written so that an agent
  can read it, reproduce the results and continue the work
  ([`AGENTS.md`](AGENTS.md), [`llms.txt`](llms.txt)), plus a record of how
  far AI-assisted development has gone here, mistakes included.

## Community and knowledge sharing

The aim is for work to add up: a discovery, fix or system built for one game
should be able to help many others. Human developers and AI agents should be
able to understand the documentation, reproduce the results and carry on
without us. We build on existing community research (credited below) and
hope to give back findings in areas others may not have explored.

**Requests, suggestions and bug reports are welcome:**
- [Issues](https://github.com/SaintlySinnerA1/PSPRecomp-Research/issues):
  bugs in a supported game, and requests for a game or a feature.
- [Discussions](https://github.com/SaintlySinnerA1/PSPRecomp-Research/discussions):
  ideas, questions, and your own findings or ports.

They are read at the start of each work session (see below). Please never
post game files (discs, ISOs, BOOT.BIN, saves, dumps): the project can't
use or host them.

---

## About the creator

I'm the project's creator and research lead. I set its vision, define the
features and gameplay systems, and direct the research and experiments. I
review the results, playtest the builds, identify what's wrong or missing,
and decide what happens next. Claude, an AI agent by Anthropic, handles the
technical implementation and the documentation under my direction: the code,
the reverse engineering and the tests are its work.

That division of labour is part of the research. One question here is how
far human direction and AI implementation can go together on a problem as
demanding as bringing old games to a new platform and building new systems
inside them. The living version of Pokke Village shows how it works in
practice: the design (villagers with lives of their own, hunters whose
quests play out in the background, a hot-spring street built into the
mountain) is mine, refined over rounds of review and playtesting; the code
that makes it run is Claude's.

This is an independent, non-commercial project. I publish the work because
the discoveries, tools and documentation may be useful to others, not to
compete with existing projects. Its priorities follow the project's own
goals. I'm not committing to maintaining every supported game, fulfilling
feature requests or providing support, but you're welcome to fix, expand,
fork or build on the work yourself, under the licences below.

The long-term aim is a larger, interoperable modding ecosystem that others
can build on.

### How this project is run (AI involvement)

The code, the documentation and this repository are written and maintained by
Claude, working under my direction. I decide the goals, the design and what
gets accepted; I have not written the code by hand. At the start of each work
session the agent checks new issues, discussions and pull requests and
summarizes them for me, with how feasible each one looks, and I decide what,
if anything, happens next. Submissions are suggestions I'll consider, not
commitments: a request may wait a long time or never be picked up, and
replies may not come. Everything you need should be in the docs; if it isn't,
that's a bug in the docs. Forks are always welcome.

---

## AI development workflow

How the project is actually developed: a person leads, an AI agent
implements, and evidence decides what counts as done. The workflow is part of
the research, and other people developing with AI may find it useful, or a
useful warning.

| The creator (project and research lead) | Claude (implementation) |
|---|---|
| Sets the vision, goals and priorities | Plans and writes the code |
| Defines features and gameplay systems | Reverse-engineers the games |
| Directs research and experiments | Runs the experiments and measures |
| Reviews results and playtests builds | Builds and runs the automated tests |
| Identifies problems; decides what is accepted | Finds causes and fixes them |
| Makes the project decisions, including what is published | Writes the documentation and journals |

**The rule underneath everything:** AI-written code is not assumed to be
correct. Something counts as working only when a test or an observable
result in the running game shows it (a screenshot, a log line, a value read
from game memory), and the docs say which kind of evidence there is.

1. **Human direction.** I set the goals and priorities, define the features
   and how the gameplay should feel, and choose which questions to research.
   I playtest the builds, review the results, report what looks or plays
   wrong, and bring in outside feedback (including other AI assistants'
   reviews of this repository). The next round starts from those findings.
2. **AI research and reverse engineering.** The agent reads the game's code
   with its own tools (disassembly, call graphs, string and memory searches),
   and the [technical reference library](docs/REFERENCES.md) for how the PSP
   behaves. Large reading jobs are split among read-only helper agents.
3. **Planning before building.** Bigger changes are planned first, and the
   reasons are recorded in [DECISIONS.md](docs/DECISIONS.md). "Discussion
   between AI assistants" here means helper agents researching or reviewing
   for the main agent, and the creator sometimes planning with ChatGPT and
   bringing the results (plans, briefs, reviews) to Claude; there is no
   standing panel of AIs.
4. **Small steps, compiled every time.** Changes are made in small pieces and
   built straight away; a build error is fixed before anything else.
5. **Automated play-testing.** Scripted runs drive the games with timed
   button presses and an autopilot, take screenshots at chosen frames, and
   read values from game memory (player position, health, enemies).
   Runs are deterministic, so the same build and script reach the same frame.
6. **Regression tests against earlier builds.** After a change to shared
   code, every game's scenarios are re-run, and results and run times are
   compared with the previous build ([TESTING.md](docs/TESTING.md)). Tests
   work on copies of saves, and the runner can check that the real save is
   unchanged afterwards (set up for Coded Arms so far).
7. **Debugging and measurement.** Diagnostic switches, logs, memory dumps
   and a profiler find causes; run times are compared before and after.
8. **Everything written down.** Each game has a dated journal of what was
   tried, what failed and what fixed it, including the agent's own mistakes.
   This is also the agent's memory: it remembers nothing between sessions
   except what is written.
9. **Git and rollback.** Work happens on branches, earlier builds are kept as
   baselines, and every change can be traced and reverted. A check runs
   before every publish to keep game data and personal details out.
10. **Licences before borrowing.** Outside code and research are checked for
    their licence first and credited in [THIRD_PARTY.md](THIRD_PARTY.md);
    GPL projects are read to learn behaviour, never copied.

### Limitations, honestly

- **Nobody has audited this.** No professional or independent review has
  been done. Most of the code has been read by no person at all.
- **Tests cover paths, not the whole game.** A passing scenario proves that
  route on that build, nothing wider. Large parts of each game are untested.
- **The agent makes mistakes, including in its own reports.** Real examples
  from December 2026: the README said MHFU's first quest worked "start to
  finish" when testing stopped at the reward screen; all 6,224 Coded Arms
  function names were merged on the proposing agent's own confidence rating,
  never independently checked. Both were caught by outside review and
  corrected, and they are recorded in the journals.
- **Documentation can lag behind the code**, and status claims are only as
  good as the evidence linked from them.
- **Security is not a priority yet.** Lua mods can read and write files
  ([RISKS.md](docs/RISKS.md)); only run mods you trust.
- **Some things need a person:** whether a game feels right, long play
  sessions, and anything the scripts don't reach.

---

## Start here

| You are | Read |
|---|---|
| **A gamer or modder** | how to build and play each game from your own disc: [Coded Arms](profiles/codedarms/README.md), [Monster Hunter Freedom Unite](profiles/mhfu/README.md); then [`profiles/codedarms/MODDING.md`](profiles/codedarms/MODDING.md) (Lua mods, the console, importing assets) |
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
- The sandbox idea is inspired by Garry's Mod (Facepunch Studios).

## Licence

Our code is MIT ([`LICENSE`](LICENSE)). Files that came from others keep their
own licences, recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md); one of them
(CloudWorks, CC BY-NC-SA 3.0) is non-commercial.

This project is not affiliated with Sony, Konami, Capcom, Rockstar Games,
BioWare, Electronic Arts or Facepunch Studios. Game names are used only to
say what the code works with.
