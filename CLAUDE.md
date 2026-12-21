@AGENTS.md

Opus leads MHFU gameplay. Codex handles independent framework research
and verification. Read the handoff under **Now** in [STATUS.md](STATUS.md)
and the [research findings](docs/FRAMEWORK_RESEARCH.md) before taking up
framework work.

The owner's split (2026-12-20): Opus works on the game; research,
verification and tooling go to Codex through
[docs/RESEARCH_QUEUE.md](docs/RESEARCH_QUEUE.md), which says how items
are taken, where they are worked on (Codex's own branch, never
`framework`) and how results come back. Opus adds items there instead of
leaving the game for them, and reviews each result before merging it.

## Technical reference library

Whenever a task touches PSP behaviour (a system call, kernel object, GE
command, VFPU instruction, file format, module loading, audio/video codec,
save data, hardware register), consult [docs/REFERENCES.md](docs/REFERENCES.md)
before guessing: it says which file in the local library answers which
question, and how each source may be used.

- The library lives outside the repo at `$PSPRECOMP_REFS` (default
  `C:/dev/refs/sources/`). If it is missing or stale, run
  `sh tools/refs/fetch_refs.sh`.
- Search it directly, e.g. `grep -rn "sceKernelWaitSema" C:/dev/refs/sources/ppsspp/Core/HLE`
  or `grep -n "vrot" C:/dev/refs/sources/vfpu-docs-site/vfpu.txt`.
- It is third-party material: never commit it, never copy GPL code
  (PPSSPP, vfpu-docs) into ours; BSD/MIT code (pspsdk, uOFW) only with credit
  in THIRD_PARTY.md.
- When a reference settles a question, cite the file in the game journal
  entry. When a new kind of work starts (PS3, a native PC game), add its
  sources to the fetch script and a section to REFERENCES.md.
