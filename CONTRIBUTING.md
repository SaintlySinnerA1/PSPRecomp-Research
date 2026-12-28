# Contributing

Thanks for helping. This project turns games people own into native PC
programs and gives them a shared modding platform. It only works if it stays
legal, reproducible and understandable, so a few rules are firm.

Start with [AGENTS.md](AGENTS.md) (it is for people too), then
[docs/FRAMEWORK.md](docs/FRAMEWORK.md).

**Nobody is watching the inbox.** This repository is written and maintained
by an AI agent working for the owner. At the start of a work session the agent
sums up new issues, discussions and pull requests, and the owner decides what
happens next. A pull request is only looked at then, and only merged if it
passes the checks below and the regressions.
If you need something sooner, fork: that is what the licence is for.

## What never goes in

- **Anything from a game:** disc images, executables (BOOT.BIN, EBOOT.BIN,
  PRX), extracted files, overlays, movies, sounds, textures, saves,
  video of the game, RAM dumps, and screenshots, except a few small
  evidence screenshots in `docs/evidence/`, and at most four short, silent
  clips of this project's own mods and small, silent moving pictures (`.webp`)
  of the mods, places and hunts in `docs/evidence/video/` (rules in the README
  there).
- **Recompiled code.** Generated C++ is the game's code in another form. Each
  user generates it from their own disc.
- **Assets of other games** used by importers (for example Dragon Age files).
- **Code copied from incompatible licences.** GPL projects such as PPSSPP are
  references: read them, never copy. MIT/BSD/CC0 code may be used with its
  notice and a line in [THIRD_PARTY.md](THIRD_PARTY.md).
- **Secrets and personal data:** keys, tokens, `.env`, machine paths with
  names in them.
- **Decryption of protected executables.**

`node tools/publish_check.js` checks the index for all of these. Run it before
every push; reviewers run it too. `sh tools/hooks/install.sh` makes git run it
for you: on the files of each commit, and on the new commits of each push.

What *is* welcome: names and notes about a game's code (symbol maps, struct
layouts, format descriptions), tools that read the user's own files, test
scripts (button timings and routes), and of course framework code.

## How work is done here

- **Fix in the right layer** ([FRAMEWORK.md](docs/FRAMEWORK.md) §1). Shared
  code (`src/`, `include/`, `host/`) never contains a game's addresses; it asks
  the game adapter.
- **Prefer changing what exists** over adding new abstractions. A new
  interface needs two real users.
- **Write down what you learn.** Every fix gets a dated entry in the game's
  `LEARNINGS.md` (symptom, how it was found, wrong turns, fix). Lessons that
  apply to other games also go in `docs/PORTING_PLAYBOOK.md`; surprising
  choices in `docs/DECISIONS.md`.
- **Say how sure you are.** State claims with their evidence: *built*,
  *booted*, *scripted test passes*, *played by a person*.
- **AI-written code is welcome and held to the same bar:** it must build, pass
  the regressions, and come with the journal entry. Don't submit code nobody
  ran.

## Testing

See [docs/TESTING.md](docs/TESTING.md).
- A change to one game's profile: that game's regression.
- A change to shared code: **every** game's regression, and the run times
  compared with the build before your change.
- Tests never use a real save (`PSPRECOMP_SAVEDATA_DIR`).

## Branches

- `main` is stable: every game's regression passes. Milestones are tagged.
- Work happens on topic branches and is merged after the regressions pass.

## Style

- C++20, the style of the file you are in. Comments explain the *game or PSP
  behaviour*, not the code.
- Name the source of every constant (a function address, a document, a test).
- Commit messages say why.

## Licence

By contributing you agree your contribution is under the project's MIT
licence, except files that carry their own third-party licence.
