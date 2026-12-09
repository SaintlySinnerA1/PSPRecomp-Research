# Diagnostics and test switches

The runtime and the hosts are controlled by `PSPRECOMP_*` environment variables. This page explains the ones we actually reach for.

[env_switches.tsv](env_switches.tsv) lists **all** of them: name, where each is read, and the comment beside it. Regenerate it after adding a switch:

```bash
node tools/list_env_switches.js . > docs/env_switches.tsv
```

Names marked *(MHFU)* or *(CA)* exist only in that profile's host. The two hosts are forks of each other, so most switches work in both.

## Running a test

| Switch | What it does |
|---|---|
| `PSPRECOMP_STOP_VBLANK=N` | Stop after N vblanks (60 per second of game time). The stop message reads "PSP scheduler deadlock while delaying thread"; that is normal |
| `PSPRECOMP_CTRL_SCRIPT="v:buttons[:frames];..."` | Press PSP buttons at given vblanks (mask values in [PORTING_PLAYBOOK.md §10](PORTING_PLAYBOOK.md#10-input-and-testing)) |
| `PSPRECOMP_CTRL_FILE=path` | Interactive driving: a file holding `buttons [lx ly]`, re-read every 30 ms |
| `PSPRECOMP_CONFIG=path.ini` | Use this ini instead of the one beside the exe, e.g. `Backend=Software` for frame dumps |
| `PSPRECOMP_SAVEDATA_DIR=dir` | Saves go here. **Always set this in tests** so a run can't overwrite a real save |
| `PSPRECOMP_HOST_INPUT=0` | Ignore the real keyboard and mouse (tests while someone is using the PC) |
| `PSPRECOMP_WINDOW_HOLD=0` | Don't keep the window open after the run stops |
| `MHFU_OSK_TEXT=name` *(MHFU)* | Text the on-screen keyboard returns at once (default "Hunter") |

## Seeing what's on screen

| Switch | What it does |
|---|---|
| `PSPRECOMP_FRAME_DUMP_DIR=dir` (+ `_START`, `_LIMIT`, `_DUPLICATES`) | Write the guest framebuffer each frame as PPM. **Software backend only**: DX12 renders on the GPU and the dump stays black |
| `PSPRECOMP_MPEG_FRAME_DUMP_DIR=dir` | Write some decoded movie frames, to tell decoder output apart from presentation |
| `PSPRECOMP_DX12_FRAME_TRACE_FILE=path` | Creating that file traces the next DX12 frame's batches |
| `PSPRECOMP_CLICK_FILE` / `_HOVER_FILE` / `_KEY_FILE` *(CA)* | Inject a click, pointer move or key presses from a file (menu and UI tests) |

## Why is it stuck?

| Switch | What it does |
|---|---|
| *(always on)* guest error report | On a guest error or abnormal stop the host prints registers and a **named stack backtrace** (`[guest] sp+0xC 0x08859124 <sub_088590B0+0x74>`). Names come from the profile's `re/symbols.txt` (`PSPRECOMP_SYMBOLS_DIR`) |
| `PSPRECOMP_EVENT_DIAG=1` (+ `_FILTER=name`, `_STOP_POLLS=N`) | Log event-flag polls; after N polls of a matching flag, stop and dump **every thread** (state, pc, ra, wait) plus the ready queue. The best first look at a hang |
| `PSPRECOMP_SCHED_DIAG=1`, `PSPRECOMP_THREAD_DIAG=1` | Scheduler and thread lifecycle |
| `PSPRECOMP_CALLBACK_DIAG=1` *(MHFU)* | Callback notify and deliver (uid, function, owner thread). "notify" without a later "deliver" means the owner never reached a `*CB` wait that runs callbacks |
| `PSPRECOMP_HLE_HISTOGRAM=1` | At exit, the most-called imports. Shows what a loop is doing |
| `PSPRECOMP_HLE_TIME=1` | Time spent per HLE |
| `PSPRECOMP_TRACE_PC=0x...`, `PSPRECOMP_COUNT_PC` | Report when a guest pc is dispatched. Misses calls chained inside a unit: log `ra` from the HLE side instead |
| `PSPRECOMP_NO_CHAIN=1` + `PSPRECOMP_TRACE=1` | Full dispatch trace (large). Use with a low `PSPRECOMP_MAX_DISPATCHES` |
| `PSPRECOMP_WATCH_WRITE=0x...` (+ `_SIZE`) | Report writes to a guest address range |
| `PSPRECOMP_RAM_DUMP_ON_ERROR=file`, `PSPRECOMP_RAM_DUMP_TRIGGER=path` | Dump user RAM on an error, or when a file appears (diff two dumps to find a variable) |
| `PSPRECOMP_POKE_FILE=path` | Write "address value" lines into guest memory (try a fix live) |

## Subsystems

| Switch | Logs |
|---|---|
| `PSPRECOMP_IO_DIAG=1`, `PSPRECOMP_ASYNC_IO_DIAG=1`, `PSPRECOMP_DISC_READ_DIAG=1`, `PSPRECOMP_UMD_DIAG=1` | File and disc I/O, devctl commands (`[io] devctl <device> cmd=`) |
| `PSPRECOMP_NO_IO_TIMING=1` | Make I/O complete instantly (to test whether a bug is timing-related) |
| `PSPRECOMP_SAVEDATA_DIAG=1` *(MHFU)* | Savedata mode, names and result codes |
| `PSPRECOMP_MPEG_DIAG=1` | PSMF header, source file, ring buffer, AUs, decoded frames |
| `PSPRECOMP_AUDIO_DIAG`, `PSPRECOMP_SAS_DIAG`, `PSPRECOMP_ATRAC_DIAG`, `PSPRECOMP_AUDIO_WAV=file` | Audio paths; the last records output to a WAV |
| `PSPRECOMP_GE_DIAG`, `PSPRECOMP_GE_RENDER_TRACE` (+ vblank window) | GE command processing |
| `PSPRECOMP_INPUT_DIAG=1` | Pad state the game reads |

## Performance

| Switch | What it does |
|---|---|
| `PSPRECOMP_FPS_LOG=1` *(CA)* | Game frames per real second |
| `PSPRECOMP_GUEST_PROFILE=1` (+ `_FILE`) | Sample which guest functions take host time (`re/host_profile.js` summarises) |
| `PSPRECOMP_GPU_DRAIN_DIAG=1`, `PSPRECOMP_GPU_TIMING_DIAG=1` | GPU-side timing |
| `PSPRECOMP_CHAIN_DIRECT=1` *(CA)* | Inline direct chains instead of the unit table (slower here; kept for comparison) |

## Tools beside the switches

- `tools/missing_imports.js <generated> <host dir>`: imports without HLE.
- `tools/list_env_switches.js`: regenerate `env_switches.tsv`.
- `configs/nids.csv`: every import name we know (library, NID, name).
- `profiles/codedarms/re/`: RE database (`build_db.js`, `lookup.js`, `symbols.txt`); see its README.
- Profile tools: `profiles/mhfu/tools/` (ISO, `DATA.BIN`, overlays, movies, codegen).
