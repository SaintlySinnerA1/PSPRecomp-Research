# Coded Arms reverse-engineering database

Readable, greppable view of the game's code, built from your own `BOOT.BIN`.
Nothing here is game data except what the builder generates into `out/`
(git-ignored, never commit or share it).

```
node re/build_db.js            # ~5 s; rebuild after editing symbols.txt
node re/lookup.js 0x088FBB04   # -> FontTask_Update+0xBC  re/out/funcs/088FBA48.s
node re/lookup.js g_player     # -> 0x09BC9074 data ; comment
node re/lookup.js --annotate log.txt > log_named.txt   # name every address in a log/trace
```

Run from `profiles/codedarms/`. Node only, no other dependencies.

## Files

| File | What it is |
|---|---|
| `symbols.txt` | **Hand-maintained names.** The one file to edit. Format is at its top. |
| `build_db.js` | Builder: loads + relocates BOOT.BIN, finds functions, disassembles, cross-references. |
| `lookup.js` | Address <-> name lookup, and log annotation. |
| `merge_proposals.js` | Merges `proposals/*.txt` (names with `high:`/`medium:` evidence) into symbols.txt. |
| `host_profile.js` | Symbolizes host-side samples from the guest profiler (`PSPRECOMP_GUEST_PROFILE_FILE` → `.host.txt`). |
| `lib/` | ELF loader/relocator, Allegrex+VFPU disassembler, symbols parser. |
| `out/funcs/<ADDR>.s` | One annotated disassembly per function, named by start address. |
| `out/functions.tsv` | Every function: start, end, size, name, how it was found, frame size, caller/callee counts, first string. |
| `out/callgraph.tsv` | caller, call site, callee. |
| `out/globals.tsv` | Every global accessed at a constant address: readers, writers, who takes its address. |
| `out/strings.tsv` | Strings used by code or by data tables, with their users. |
| `out/all_strings.tsv` | Every C string in the image, referenced or not. |
| `out/imports.tsv` | PSP firmware imports (stub address, library, NID, name) and their callers. |
| `out/code_pointer_tables.tsv` | Runs of function pointers in data: C++ vtables, task/state tables, callbacks. |
| `out/SUMMARY.txt` | Counts from the last build. |

## Reading a function file

```
;==============================================================================
; FontTask_Update   (sub_088FBA48)          <- name from symbols.txt (+ auto name)
; note: font task state 1 handler           <- the symbols.txt comment
; range 0x088FBA48..0x088FBC58  131 insns  frame 0x30  found-by symbol
; callers (2): TaskManager_Run+0x64, data D_08A5CD10   <- "data X" = pointer stored in data at X
; calls (5): ...
; strings: "..."
; globals: R g_font_master_task, W D_09BE3184, & D_08A5CD00   <- R read, W write, & address taken
; switches: D_08A3316C[30]                  <- jump tables
;==============================================================================
088FBB00  3C0209BE  lui      v0, 0x9BE
088FBB04  8C423180  lw       v0, 0x3180(v0)       ; load g_font_master_task
.L088FBB08:                                        <- branch target
088FBB08  10400003  beqz     v0, .L088FBB18
088FBB0C  00000000   nop                           <- delay slot (indented one space)
```

Address columns are always 8 hex digits, so `grep -rn 09BC9074 re/out/funcs` finds
every use of an address even before it has a name.

Comments the builder adds: resolved addresses (`&D_...`, `load X`, `store X`),
the string at an address, float constants moved into the FPU (`1.5f`), call
targets of `jalr` when known, `switch: N cases`, and firmware import names.

## Naming things

Add a line to `symbols.txt`, run `node re/build_db.js`. Names then appear in
every function file, every table, `lookup.js`, and in the game's own crash /
error output (the exe reads `re/symbols.txt` and `re/out/functions.tsv` at
startup; set `PSPRECOMP_SYMBOLS_DIR` to point somewhere else).

Auto names: `sub_XXXXXXXX` functions (same names as the generated C++),
`D_XXXXXXXX` data. A function's file never changes name, so links stay valid.

## In the game

* Startup prints `[symbols] N functions, M names from ...`.
* Abnormal stops and guest exceptions print `[guest]` lines: every register
  with names, and return addresses found on the guest stack (a best-effort
  backtrace).
* `CodedArmsNative_crash.txt` (host crashes) gets `guest_dispatch_function=`.
* Other diagnostic logs: pipe through `lookup.js --annotate`.
* The developer console (` or F1; see `../CONSOLE.md`) takes these names:
  `peek g_players 4`, `call Sd_PlayChecked 0x40D 1`, `sym Player_`.

## How functions are found

1. Every `jal` target, the entry point, `symbols.txt` funcs, and `j` targets
   that open a stack frame (tail-call-only functions).
2. Function pointers in data (R_MIPS_32 relocations into .text), excluding
   switch jump tables, which are detected first from `lui/addu/lw/jr` patterns
   bounded by `sltiu`.
3. Code addresses built with `lui/addiu` (callbacks passed as arguments).
4. Any leftover code between functions (unreferenced functions).

Each function's extent is found by following its branches, so multiple-return
functions and switch cases are covered. Current result: ~6,200 functions,
99.97% of .text. Known limits: 13 functions contain a `jr` the builder can't
resolve (unusual switch shapes), and 6 functions overlap a neighbour for that
reason.

## Naming status

Every function the builder finds has a name (6,224 functions, ~6,960
symbols with globals, tables and vtables, December 2026). About 2,900 are
"medium" (good inference, marked `medium:` in the comment); treat those as
a strong hint, not a proof, and fix them when the code says otherwise.

**None of the names is independently verified yet.** They were proposed by
AI subagents reading disassembly, each rating its own confidence;
`merge_proposals.js` merged "high" ones on that self-rating alone. It checks
duplicate names and addresses, not whether a name describes what the
function does. A "high" name is therefore one agent's confident guess.
Names that were used to build working features (the console commands, mod
hooks, the DAO importer) have been exercised in the game; the rest have not.
Planned: decompile with Ghidra, have a separate agent name each function
blind, and mark names `verified` where both agree (open question in
LEARNINGS.md).

The proposal files keep the names together with longer notes. The most
useful notes for modding are at the top of these files and in their
`# ----` group headers:

| Topic | File |
|---|---|
| Object manager, spawning, object fields | `proposals/w1_088E.txt`, `w1_0888.txt` |
| Player, weapons, ammo tables | `proposals/w1_0889.txt`, `w2_0892.txt` |
| Enemy AI scripts (ActSeq opcodes) | `proposals/w1_0888.txt`, `w3_089D.txt`, `w3_089F.txt` |
| Boss base class; Boss1, Boss2, Boss3 | `proposals/w3_089C.txt`; `w3_0894.txt`; `w3_089A.txt`, `w3_089B.txt`; `w3_089D.txt`, `w4_boss3.txt` |
| Scene flow: level entry, end reasons, retry, checkpoints | `proposals/w2_0890.txt` |
| On-screen text (`Font_Printf`), message windows | `proposals/w2_088F.txt` |
| Menu framework, menu text, pad repeat | `proposals/w3_0895.txt`, `w3_0896.txt` |
| Dialogs (message box, yes/no, loadout menu) | `proposals/w3_089A.txt`, `w3_08A1.txt`, `w3_08A2.txt` |
| Sound driver: playing sounds by code, SeData.bin | `proposals/w3_0898.txt` |
| Save file CODED.ARM layout and checksum | `proposals/w3_089F.txt` (header) |
| Rendering layers, camera, fog, models, LZSS | `proposals/w2_0887.txt`, `w2_0892.txt` |
| Random level generator (RLV) | `proposals/w1_0882.txt`, `w2_0880.txt`, `w4_misc.txt` |
| Ad hoc multiplayer session and packets | `proposals/w2_0891.txt`, `w2_0893.txt`, `w3_089F.txt` |
