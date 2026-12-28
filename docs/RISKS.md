# Risks at scale, and what guards against them

Picture 50+ games on several architectures, hundreds of mods, many people and
AI agents contributing. This is the list of what breaks first, what the
architecture already does about it, and what we will build *when the trigger
happens*, not before. Review it when a trigger fires or every few months.

| # | Risk | How it shows up | Guard now | Build when |
|---|---|---|---|---|
| 1 | **Different CPU architectures** (MIPS, PowerPC/Cell, x86 natively) | PSP assumptions leak into shared code | Layers (FRAMEWORK.md §1); adapter queries use no PSP types; harness and SDK talk to the adapter only | first PS3 or PC game: split `host/psp` into a platform plugin behind an interface |
| 2 | **Host OS other than Windows** | DX12, Win32 window, `msacm32` | platform code lives in `host/platform` and the DX12 backend; the core and SDK are portable C++ | someone ships a Linux/Steam Deck build: add a Vulkan backend (the upstream had one) and SDL window |
| 3 | **Incompatible engines and renderers** | mod drawing assumes our GE backend | mod rendering goes through `mod_render.hpp` | first native PC game: implement `mod_render` on the game's own D3D device |
| 4 | **Skeletons don't match** | animations look broken between games | canonical joint names + retargeting with rest-pose correction (STANDARDS §3) | third skeleton source: per-source joint maps in files, not code |
| 5 | **Units, axes, physics differ** | a mod's dragon is ant-sized in another game | adapter declares units per metre and axes, measured; SDK functions convert; new Lua in metres | a mod is written for 2+ games: add the `world.*` metre API and deprecate raw units |
| 6 | **Dynamic code** (overlays, PRX, JIT-like loaders) | hooks land on the wrong code after a swap | MHFU's overlay manager swaps registrations; hooks addressed by code address only inside `code_range()` | first overlay-game mod: hooks keyed by (overlay, offset) and re-applied on load |
| 7 | **Threads and synchronisation** | mods racing the game thread; deadlocks | Lua and mod hooks run on the guest thread between frames; the host renderer has its own thread with explicit hand-off | mods need background work: a job API with results delivered on the game thread |
| 8 | **Performance overhead, bloat** | every game carries every module | importers and Lua start only when used; capabilities skip work a game can't do; regressions record run time and frame time | link time or binary size hurts: build features as optional CMake components per game |
| 9 | **Save corruption** | a test or mod overwrites the player's save | tests always use `PSPRECOMP_SAVEDATA_DIR` copies; the runner deletes test saves, never real ones; a save is written beside the old one, then takes its place, and the one before stays as `.old` | mods write save data: mod data in its own side file, never inside the game's save |
| 10 | **Mod dependencies and conflicts** | two mods hook the same function, or need different SDK versions | hook chains run every mod's hook (a version check, `game.sdk_version()`, is planned, not in Lua yet) | 20+ mods: a manifest per mod (id, version, needs, conflicts) and a load order resolver |
| 11 | **Breaking API changes** | old mods stop working | adapter interface has a version number; STANDARDS marks "standard" vs "planned" | first breaking change: semantic versioning of the SDK, a deprecation period, a changelog |
| 12 | **Untrusted mods** | a mod reads files, runs programs | Lua is the host's own build; `os.execute`, `os.exit` and `io.popen` are removed and a watchdog stops runaway loops. **Not yet limited:** `io.open`, `os.remove`, `os.rename` can touch any file the user can (checked 2026-12-09) | before any mod is shared: give each mod a sandboxed `io` limited to its own folder and the game's assets, remove `os.remove`/`os.rename`, then hashes or signatures for mod packs |
| 13 | **Licensing and copyright** | game code or assets end up in the repo or a release | .gitignore + a publish check (FRAMEWORK §6) for generated code, disc files, saves, captures; GPL references read but never copied; licence of every borrowed piece recorded | before going public: a full audit and `THIRD_PARTY.md` up to date |
| 14 | **Maintenance load** | shared code changes break games nobody tests | per-game regressions; "run all games after a shared change" (TESTING.md) | 5+ games: CI runners with the users' own game files (self-hosted), nightly |
| 15 | **Abandoned modules** | an importer or game profile rots | each profile owns its README "Status" and regression; shared code has no game knowledge to rot | a profile fails for months: mark it unmaintained, exclude from "all games" runs |
| 16 | **Single points of failure** | one person/agent knows how X works; one machine has the game files | journals and playbook in the repo; tools rebuild everything from the user's disc | a second contributor: they rebuild from scratch using only the docs, and we fix what was missing |
| 17 | **AI-generated code and debt** | plausible code that nobody verified; copies instead of shared code | evidence levels for claims (built / booted / scripted / played); regressions before merge; "move code up into shared, never copy" | many agents: CODEOWNERS-style review of shared code, size and duplication checks |
| 18 | **Game revisions and regions** | addresses differ between v1.00 and v1.01, US and EU | profiles name the exact disc (serial, version, SHA-1) and refuse others (required files) | a second revision of a supported game: adapters keyed by disc hash |
| 19 | **Toolchain drift** | a new compiler changes generated-code behaviour | the toolchain version is recorded in the build notes | a contributor builds with another compiler: pin versions in a toolchain file and test both |
| 20 | **Determinism of tests** | timing-based tests flake | vblank-timed scripts, virtual guest time; screenshots compared only locally | a flaky scenario: record the input log and replay instead of timings |

## Branches and rollback

- `main`: stable. Every game's regression passes. Tagged at milestones
  (`milestone-YYYY-MM-DD-<what>`).
- `framework` / feature branches: experimental. Merge to `main` only after all
  regressions pass on the new build and the old one is recorded for comparison.
- A game can stay on an older framework: its profile builds against a tag
  (`git worktree add ... <tag>`) until it is ported forward.
- Rollback: every milestone tag builds as is; baselines (exe + regression
  results) are kept per milestone on the build machine.
