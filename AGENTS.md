# AGENTS.md: start here (for people and AI assistants)

PSPRecomp turns PSP games into native PC programs by **static recompilation**. Game code is translated ahead of time into C++, and a host runtime stands in for the PSP OS (HLE), GPU (GE → software or DirectX 12), audio and input. On top sits a Lua mod platform.

The framework is generic. Everything about one game lives in a **profile**.

**This repository is run by an AI agent, not a person.** The owner does not
read issues, pull requests or messages. Don't wait for a human answer: the
docs are meant to be complete, and when they are not, fix them in the same
change that needed them.

Since December 2026 there is **one shared host** (`host/`) for every game; each
game plugs in through a **game adapter** (`host/game_adapter.hpp`,
`profiles/<game>/host/<game>_adapter.cpp`). Shared code asks the adapter for
anything game-specific and never contains a game's addresses.

## Where the knowledge is

**First, [STATUS.md](STATUS.md):** where the project stands, what changed in
the last two weeks, what is next and what is waiting on a person. Read it at
the start of every session and again after any context summary or reset, and
update it in the same commit as any change of state.

Then read in this order:

0. [docs/FRAMEWORK.md](docs/FRAMEWORK.md): the layers, the adapter, what is shared and what is per game. Then [docs/STANDARDS.md](docs/STANDARDS.md) (units, axes, assets, skeletons, capability names), [docs/TESTING.md](docs/TESTING.md) (one test harness for all games), [docs/ADDING_A_GAME.md](docs/ADDING_A_GAME.md), [docs/RISKS.md](docs/RISKS.md).
1. [docs/PORTING_PLAYBOOK.md](docs/PORTING_PLAYBOOK.md): what breaks when bringing up a game, and the fix (symptom → cause → fix). **Search it for the exact error text first.**
2. [docs/DIAGNOSTICS.md](docs/DIAGNOSTICS.md): the `PSPRECOMP_*` switches for testing and debugging. All 187 are listed in [docs/env_switches.tsv](docs/env_switches.tsv).
2b. [docs/REFERENCES.md](docs/REFERENCES.md): outside PSP knowledge (pspsdk, uOFW, VFPU manual, hardware docs, PPSSPP) by subject, kept in a local library built by `tools/refs/fetch_refs.sh`. **Look things up there before guessing how the PSP behaves.**
3. [docs/DECISIONS.md](docs/DECISIONS.md): why things are the way they are. Check it before "fixing" something that looks odd.
4. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [docs/PROFILE_GUIDE.md](docs/PROFILE_GUIDE.md), [docs/SOURCE_PROVENANCE.md](docs/SOURCE_PROVENANCE.md): framework structure and rules.
5. Each game has two files of its own:
   - a **README** with the facts as they stand (memory map, file formats, threads, save flow, build steps);
   - a **LEARNINGS.md** journal: how those facts were found, wrong turns included, in date order, ending with the open questions. To pick up work on a game, read its journal's last entries and its "Open questions / next".

| Profile | Game | State | Docs |
|---|---|---|---|
| `profiles/vcs` | GTA: Vice City Stories | Upstream's original profile | [README](profiles/vcs/README.md) |
| `profiles/codedarms` | Coded Arms (ULUS-10019) | Playable; mod platform; every function has a proposed name (unverified, see re/README) | [LEARNINGS](profiles/codedarms/LEARNINGS.md), [MODDING](profiles/codedarms/MODDING.md), [CONSOLE](profiles/codedarms/CONSOLE.md), [re/README](profiles/codedarms/re/README.md) |
| `profiles/mhfu` | Monster Hunter Freedom Unite (ULUS-10391 v1.01) | Plays from boot to the ending; village, Guild Hall (Low/High/G), Kitchen, Farm, treasure quests checked; 298 overlays | [README](profiles/mhfu/README.md), [COMPLETION](profiles/mhfu/COMPLETION.md), [LEARNINGS](profiles/mhfu/LEARNINGS.md) |

Machine-readable data:

| File | Contents |
|---|---|
| `configs/nids.csv` | Every import name we know (library, NID, name) |
| `profiles/codedarms/re/symbols.txt` | Coded Arms function and global names (6,960). MHFU's naming has not started; its `symbols.txt` is still in the workspace |
| `profiles/codedarms/re/out/*.tsv` | RE database (functions, call graph, strings, globals). Built locally by `re/build_db.js` from your disc and git-ignored, because it contains disassembly |

## Hard rules

- **Never commit game data:** discs, BOOT.BIN, generated C++ (it is a translation of the game's code), extracted files, overlays, movies, saves, screenshots of the game (except small evidence shots in `docs/evidence/`, listed in its README), RAM dumps. Workspaces live outside the repo (we use `C:/dev/<game>/`).
- **Third-party code:**
  - GPL projects (PPSSPP, MHForever, FreedomUniteRecomp) are **references only**: read them to learn behaviour, never copy code. NID names and hardware facts are fine.
  - MIT code may be borrowed with credit in the profile's third-party notes.
- **Tests never touch a real save:** set `PSPRECOMP_SAVEDATA_DIR` to a scratch folder, and `PSPRECOMP_HOST_INPUT=0` when someone may be using the PC.
- Commit only when asked. Commit messages say *why*.
- **Before any push:** `node tools/publish_check.js` must pass (game data, secrets, personal strings, unlisted binaries). Nothing becomes public without the owner's review.
- **After a change to shared code** (`src/`, `include/`, `host/`): run every game's regression (`tools/test/regress.ps1 -Game <game>`), not just the one you were working on. Licences of anything third-party: [THIRD_PARTY.md](THIRD_PARTY.md).

## Build and run (Windows)

The toolchain is portable llvm-mingw + CMake + Ninja.

```bash
. /c/dev/coded-arms/env.sh        # puts clang/cmake/ninja on PATH; tools built with it need this to run
cmake -S . -B <ws>/build/<profile> -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE=<profile> ...
cmake --build <ws>/build/<profile> --target <ProfileExe> -j5
```

Each profile README has the full steps, including generating the C++ from your own disc.

Practical limits:
- A generated unit needs about 0.7 GB RAM per compile job.
- Keep builds and runs out of Documents/OneDrive: Windows Controlled Folder Access blocks writes there.

## Working conventions

- **Fix in the right layer.** Game addresses go in the profile, never in `src/` or `tools/` (framework).
- **Comments explain PSP behaviour,** not the code. Example: "PSP callbacks run only on their owner thread in a *CB wait", not "loop over callbacks".
- **Name the source** when a constant comes from somewhere: a disassembled function (`sub_0884EC3C`), PPSSPP behaviour, or another port's notes.
- **Write down what you learn, as you go:**
  - **Every fix** gets a dated entry in that game's `LEARNINGS.md`: what happened, how it was found, the fix, where it lives.
  - **If the lesson applies to other games too,** it also gets a playbook entry in the same symptom → cause → fix form. Quote error text verbatim in both.
  - **Surprising choices** go in DECISIONS.
  - **Facts that are now true** (addresses, formats) go in the profile README.
  - **Keep each journal's "Open questions / next" current.**
- **Missing imports:** check them all at once with `node tools/missing_imports.js <generated dir> <host dir>` instead of one crash at a time.
- **One host.** Coded Arms and MHFU build the shared `host/` (`host/host.cmake`, `psprecomp_add_game`). File names like `vcs_profile.cpp` are from the upstream GTA VCS host it grew out of; `profiles/vcs/host` is still upstream's own fork. Game code that is needed in shared files goes behind the adapter (a hook or a query), never into the shared file. When code in a profile would help other games, move it up into `host/` and make it ask the adapter.
- **Line endings.** Some large host files (`vcs_profile.cpp`) use CRLF. When patching with scripts, match the file's line endings and don't let a shell turn `\n` inside C++ string literals into real newlines.
