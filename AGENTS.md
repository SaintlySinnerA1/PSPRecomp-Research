# AGENTS.md: start here (for people and AI assistants)

PSPRecomp turns PSP games into native PC programs by **static recompilation**. Game code is translated ahead of time into C++, and a host runtime stands in for the PSP OS (HLE), GPU (GE → software or DirectX 12), audio and input. On top sits a Lua mod platform.

The framework is generic. Everything about one game lives in a **profile**.

## Where the knowledge is

Read in this order:

1. [docs/PORTING_PLAYBOOK.md](docs/PORTING_PLAYBOOK.md): what breaks when bringing up a game, and the fix (symptom → cause → fix). **Search it for the exact error text first.**
2. [docs/DIAGNOSTICS.md](docs/DIAGNOSTICS.md): the `PSPRECOMP_*` switches for testing and debugging. All 187 are listed in [docs/env_switches.tsv](docs/env_switches.tsv).
3. [docs/DECISIONS.md](docs/DECISIONS.md): why things are the way they are. Check it before "fixing" something that looks odd.
4. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [docs/PROFILE_GUIDE.md](docs/PROFILE_GUIDE.md), [docs/SOURCE_PROVENANCE.md](docs/SOURCE_PROVENANCE.md): framework structure and rules.
5. Each game has two files of its own:
   - a **README** with the facts as they stand (memory map, file formats, threads, save flow, build steps);
   - a **LEARNINGS.md** journal: how those facts were found, wrong turns included, in date order, ending with the open questions. To pick up work on a game, read its journal's last entries and its "Open questions / next".

| Profile | Game | State | Docs |
|---|---|---|---|
| `profiles/vcs` | GTA: Vice City Stories | Upstream's original profile | [README](profiles/vcs/README.md) |
| `profiles/codedarms` | Coded Arms (ULUS-10019) | Playable; mod platform; every function named | [LEARNINGS](profiles/codedarms/LEARNINGS.md), [MODDING](profiles/codedarms/MODDING.md), [CONSOLE](profiles/codedarms/CONSOLE.md), [re/README](profiles/codedarms/re/README.md) |
| `profiles/mhfu` | Monster Hunter Freedom Unite (ULUS-10391 v1.01) | Boots into the village; 298 overlays | [README](profiles/mhfu/README.md), [LEARNINGS](profiles/mhfu/LEARNINGS.md) |

Machine-readable data:

| File | Contents |
|---|---|
| `configs/nids.csv` | Every import name we know (library, NID, name) |
| `profiles/codedarms/re/symbols.txt` | Coded Arms function and global names (6,960). MHFU's naming has not started; its `symbols.txt` is still in the workspace |
| `profiles/codedarms/re/out/*.tsv` | RE database (functions, call graph, strings, globals). Built locally by `re/build_db.js` from your disc and git-ignored, because it contains disassembly |

## Hard rules

- **Never commit game data:** discs, BOOT.BIN, generated C++ (it is a translation of the game's code), extracted files, overlays, movies, saves, screenshots of the game, RAM dumps. Workspaces live outside the repo (we use `C:/dev/<game>/`).
- **Third-party code:**
  - GPL projects (PPSSPP, MHForever, FreedomUniteRecomp) are **references only**: read them to learn behaviour, never copy code. NID names and hardware facts are fine.
  - MIT code may be borrowed with credit in the profile's third-party notes.
- **Tests never touch a real save:** set `PSPRECOMP_SAVEDATA_DIR` to a scratch folder, and `PSPRECOMP_HOST_INPUT=0` when someone may be using the PC.
- Commit only when asked. Commit messages say *why*.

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
- **Hosts are forks.** `profiles/mhfu/host` is a copy of `profiles/codedarms/host`, which forked `profiles/vcs/host`, hence file names like `vcs_profile.cpp` in every profile. A fix in one host may be needed in the others until a shared host library exists.
- **Line endings.** Some large host files (`vcs_profile.cpp`) use CRLF. When patching with scripts, match the file's line endings and don't let a shell turn `\n` inside C++ string literals into real newlines.
