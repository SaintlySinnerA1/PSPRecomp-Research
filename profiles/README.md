# Profiles

Profiles contain everything PSPRecomp needs for a particular title without contaminating the reusable framework with game-specific addresses or behavior.

A profile is selected at configure time:

```bash
cmake -S . -B out/<profile> -DPSPRECOMP_PROFILE=<profile>
```

| Profile | Game | Notes |
|---|---|---|
| `vcs` | GTA: Vice City Stories | The original profile; its host is the ancestor of the others |
| `codedarms` | Coded Arms (ULUS-10019) | Playable; Lua mod platform (`MODDING.md`, `CONSOLE.md`); RE database in `re/`; journal `LEARNINGS.md` |
| `mhfu` | Monster Hunter Freedom Unite (ULUS-10391 v1.01) | 298 code overlays, encrypted `DATA.BIN`; facts in `mhfu/README.md`, journal `mhfu/LEARNINGS.md` |

Before adding another title, read `docs/PROFILE_GUIDE.md` (layout) and `docs/PORTING_PLAYBOOK.md` (what will break and how we fixed it).
