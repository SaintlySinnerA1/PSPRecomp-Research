# Testing every game the same way

All games share one test harness (in the PSP host) and one set of scripts
(`tools/test/`). A run is **headless and deterministic**: the same build and
the same script reach the same frame at the same vblank, so a test is a
script plus what it must see.

## The pieces

| Piece | Where | What it does |
|---|---|---|
| Scripted input | `PSPRECOMP_CTRL_SCRIPT` | buttons and stick at given vblanks |
| Screenshots | `PSPRECOMP_SHOT_DIR` + `_VBLANKS` / `_EVERY` | the DX12 frame as a picture, at full speed |
| Autopilot | `PSPRECOMP_WALK` (+ `_CAMERA`, `_DETOUR_FROM`) | walks the player through world waypoints |
| Memory watch | `PSPRECOMP_WATCH` | logs floats at a pointer each N vblanks |
| RAM dumps | `PSPRECOMP_RAM_DUMP_DIR` | snapshots to diff (how addresses are found) |
| Pad log | `PSPRECOMP_CTRL_DIAG` | proves the game reads the input |
| One run | `tools/test/run_game.ps1` | runs a game with a script, collects logs, shots, a contact sheet |
| Before and after | `tools/test/before_after.js` | two pictures of one place as a moving one, a line sliding from the first to the second (needs ffmpeg) |
| Before and after, moving | `tools/test/before_after_film.js` | the same of two films of one camera path (`PSPRECOMP_MHFU_VIEWS`), for a place that has to be seen from all round |
| Regression | `tools/test/regress.ps1` | runs `profiles/<game>/test/regress.psd1` (read by `read_scenes.ps1`: PowerShell's own reader stops at about 5000 values), PASS/FAIL per scenario |
| On a computer that runs hot | `tools/test/cool_run.ps1` | the same scenarios one at a time: waits for it to cool, runs the game in Windows' efficiency mode, stops it at 95 °C, writes each result down at once |
| Find a variable | `tools/ram_dumps.js` | which places in the RAM dumps held these values at these vblanks, and what a stretch of memory held at each |
| Read the game's code | `tools/mips_text.js` | an overlay as text, who calls a function, who uses a field (your own files; the output stays on your computer) |
| Links in the notes | `tools/check_links.js` | files and headings that Markdown links to and that are not there |

Details of every switch: [DIAGNOSTICS.md](DIAGNOSTICS.md).

## Differential verification

Use this before and after a change to the decoder, code generator or
runtime. It needs a native C++20 build and Node 18 or newer. No game,
profile, display or save files are involved.

```sh
cmake -S . -B build/ref -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_BUILD_TESTS=ON
cmake --build build/ref --target differential
ctest --test-dir build/ref -R "^differential" --output-on-failure --no-tests=error
```

Keep that runner. Build the changed revision in a second directory
with the same guest fixture. For a local comparison of build modes,
use the same revision and change only the production option.

```sh
cmake -S . -B build/next -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_BUILD_TESTS=ON -DPSPRECOMP_AOT_PRODUCTION_FASTPATHS=ON
cmake --build build/next --target differential
node tools/test/differential.js --baseline build/ref/differential build/next/differential
node tools/test/differential.js --watched --seed 25 --json --baseline build/ref/differential build/next/differential
```

Use the actual runner paths, with `.exe` on Windows. Omit `--baseline`
to check one build. Both runners must support the same protocol and
synthetic program. The script checks a program ID and requires exactly
one complete, ordered result per input. A missing or stale runner,
malformed trace, runtime error or timeout fails verification.

**Reading the report.** Both builds receive identical input bits.
Each must also agree with the independent JS expectations. Exit 0
means all comparisons passed, 1 means differences, and 2 means the
comparison could not be completed. `changed` lists functions differing
between builds. It can be empty when both have the same defect.
Each failing case identifies its function, entry PC, region and vector.
`candidate` and `baseline` show the first difference from the reference
for each build. `change` compares the two builds directly, with the
baseline as expected. Use `--json` for every failing case. Reuse the
same unsigned 32-bit seed to reproduce the inputs. The default is 25.

**Coverage.** The [fixture](../tests/differential_cases.js) builds a
synthetic ELF. The actual `psp_recomp --auto` generates two units.
The [runner](../tests/differential.cpp) executes 11 entries × 16 inputs
× RAM and VRAM. They exercise integer wrap and signed comparison,
signed multiply, subword memory access, delay slots and annulment,
overwritten stores, a cross-unit call and return, scalar float math,
a VFPU dot product and an in-place VSOCP with a pending prefix.

Compare the return PC, HI, LO, FCR31, all 32 GPRs including return
values, 32 FPRs, 128 VFPU lanes, 16 VFPU controls and eight words
starting eight bytes before the data pointer. The comparison uses
raw bits, including signed zero. In normal mode the memory check
covers only the final window. `--watched` also checks the sequence of
address, width, old value and new value for writes logged by the
existing guest watch over the two test regions. Fixture setup is
excluded. Omit that mode if either build uses
`PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=ON`.

**Adding cases.** Add an aligned entry with its own PC, instruction
words and reference calculation. Keep the calculation independent of
the recompiler. Set up inputs in `cases()`, update the ELF size and
CMake unit list if the program grows, then rebuild both runners.
`differential_controls` checks a deliberately changed operand, common
failures, altered state, reordered writes and incomplete reports.
These tests cover the listed synthetic inputs. They do not establish
equivalence for arbitrary game functions or validate hardware accuracy.

## Differential verification of game functions

The optional game tests run selected functions from a local main
executable on controlled data. They compare three results per case.

- `game_corpus` registers the same compiled main library as the game.
- `game_differential` uses this build's `psp_recomp --auto` on the
  selected entries in the local BOOT.BIN, with their original PCs
  and relocations. It builds one separate unit under a private prefix.
- A profile test calculates expected effects from the inputs. Both
  compiled results must agree with it, even when they match each other.

### Running the game tests

Start with a native profile build configured with its usual generated
sources and Node 18 or newer. Use the matching local BOOT.BIN. Here
`build/mhfu` stands for an existing MHFU build directory.

```sh
cmake -S . -B build/mhfu -DPSPRECOMP_DIFFERENTIAL_BOOT="/path/to/PSP_GAME/SYSDIR/BOOT.BIN"
cmake --build build/mhfu --target game_differential
ctest --test-dir build/mhfu -R "^game_differential" --output-on-failure --no-tests=error
node tools/test/differential.js --game mhfu --seed 25 --watched --json --baseline build/mhfu/game_corpus build/mhfu/game_differential
```

Use `codedarms` and its own build directory and image for Coded Arms.
Use the actual executable paths on Windows, including `.exe` and any
configuration subdirectory. With a multi-config generator specify
`--config Release` when building and `-C Release` for CTest.
The watched test requires write watching in both builds. For cross-revision
checks, pass the older runner from the same game as `--baseline`.

The option defaults to empty. Set `-DPSPRECOMP_DIFFERENTIAL_BOOT=`
to turn it off again. The default `game_reference` test checks input
generation and replays the reference writes without running game code.
Keep the image, generated files, linked executables and detailed output
local. Never commit the build directory.

### Coverage and limits

| Profile | Functions | Cases per seed and mode |
| --- | --- | ---: |
| [MHFU ULUS-10391](../profiles/mhfu/tests/differential.js) | Set and clear bits, copy bytes, store a pair, split a halfword, bounded lookup and member pointer test | 224 |
| [Coded Arms ULUS-10019](../profiles/codedarms/tests/differential.js) | Member pointer test, grid address, vector store, quaternion and VFPU matrix identity, motion control update, firing, reloading, reload eligibility and two hit-history operations | 352 |

Each entry has 16 inputs in RAM and VRAM. The tests compare the
[register banks and ordered writes](#differential-verification) and
20 memory words starting eight bytes before the scratch address.
Examples include negative bit indices, lookup boundaries, signed
zero, a NaN payload and stores in return delay slots.

The generator checks the SHA-256 of the entire BOOT.BIN against the
profile fixture before generating any code. A different revision
needs a separate review of its addresses, ranges and expected effects.
The runner checks the fixture ID and accepts only listed entry PCs.
This identifies the test plan. It does not authenticate the provenance
of a previously generated main library. Use the matching corpus.

These main-image tests use isolated calls and controlled inputs.
Normal mode can miss a transient write inside the window. Use
watched mode as well when available.

### Gameplay sequences and overlays

The Coded Arms [sequence test](../profiles/codedarms/tests/gameplay.js)
runs against both main runners. It passes observed memory into the
next call, with fresh register arguments, and checks each step. A
three-round clip runs empty, reloads its single remaining round, then
runs dry. Firing again must preserve the empty state. A separate case
adds a hit ID and checks that the ten-entry history drops the oldest.
The per-function tests also cover unlimited ammunition, no reserve
pointer, weapon ID 15 and signed clip values.

For MHFU use a matching main build, the normal overlay library and
the private `images` folder produced by `prepare_recomp.js`. Keep
`PSPRECOMP_DIFFERENTIAL_BOOT` set as above. Rebuild existing runners
for this fixture revision. Use the platform-specific paths and
configuration flags described above.

```sh
ctest --test-dir build/codedarms -R "^game_sequences$" --output-on-failure --no-tests=error
cmake -S . -B build/mhfu -DPSPRECOMP_DIFFERENTIAL_OVERLAYS="/path/to/work/images"
cmake --build build/mhfu --target overlay_differential
ctest --test-dir build/mhfu -R "^overlay_(differential|controls)" --output-on-failure --no-tests=error
node tools/test/differential.js --game mhfu --overlays --watched --seed 25 --json --baseline build/mhfu/overlay_corpus build/mhfu/overlay_differential
```

The [overlay fixtures](../profiles/mhfu/tests/overlays.js) add six
entries and 192 cases per seed and mode. The generator checks all five
prepared ELF fingerprints before compiling with BOOT.BIN as context.
Turn off `PSPRECOMP_DIFFERENTIAL_OVERLAYS` by setting it to an empty
value when disabling the main tests.

| Overlay | Expected effect |
| --- | --- |
| game_task | Two conditional flag updates, including paths that must leave memory alone |
| lobby_task | Accept a low byte in the range 0 through 4 |
| stage066 and stage139 | At the same PC 0x09D63360, return 0x09D636C0 and 0x09D63630 respectively |
| stage210 | Adjust a halfword by 182 in either direction, including wraparound |

The two runners use the real MHFU registration manager. One links
the existing overlay library. The other registers fresh translations
of just these entries. Each keeps one runtime across the batch. The
fixture supplies the identifying header words and selects the task
and stage images in turn. A second sync must leave the resident
unchanged. Each entry must belong to the selected image. The tests
also track four scratch words beyond the usual window, at offsets
0x480, 0x564, 0x688 and 0x111C from the data pointer.

`overlay_controls` holds the other inputs fixed for stage066 →
stage139 → stage066. Using stage066 for all three must produce exactly
one return-register difference. A task ID paired with the stage PC
must be rejected. This exercises dispatch and selected functions.
Overlay file streaming, constructors, full scenes, saves and PSP
hardware behaviour remain outside this check.

## Full scenes and overlay streaming

Use [scene_differential.js](../tools/test/scene_differential.js) for a
headless DX12 comparison between two native builds. Each run must
independently complete the scenario. The tool compares the selected
log records and all requested RGB captures. This complements the
register and memory checks above. Two native builds may share a bug.

| Game | Scenario | Local scratch seed | Evidence |
| --- | --- | --- | --- |
| mhfu | quest1 | save_village | Village, training camp, area 99, camp, scratch save write, village. 14 swaps, 203 hunter samples, nine shots |
| mhfu | hall | save_cleared1 | Village through stage066 to stage085. Eight swaps, 28 samples, two shots |
| codedarms | training | save_main | Level entry and health, two enemies, console response, 32.5 units walked, four shots |

Use the [local game list](#setting-up-a-machine) and the same seed,
script and renderer settings for both builds. Keep the matching INI
and DLLs beside each executable. A bare executable can default to
software rendering. Choose fresh tags and keep all outputs private.
For MHFU configure the overlay tests above and build the replay tool.
The example assumes a single-configuration build and PowerShell.

```powershell
cmake --build build/mhfu --target overlay_stream
ctest --test-dir build/mhfu -R '^(overlay_stream|scene_differential)$' --output-on-failure --no-tests=error
$env:RECOMP_LOCAL = 'C:\local\games.psd1'
$game = 'mhfu'
$scene = 'quest1'
$before = 'C:\local\before\MHFUNative.exe'
$after = 'C:\local\after\MHFUNative.exe'
$runs = (Import-PowerShellDataFile $env:RECOMP_LOCAL)[$game].Runs
$settings = @{ PSPRECOMP_WINDOW = '0' }
$options = @()
if ($game -eq 'mhfu') {
    $settings.PSPRECOMP_MHFU_LOG_POS = '120'
    $options = @('--runner','build/mhfu/overlay_stream.exe','--images','C:\local\work\images')
}
foreach ($tag in 'base','repeat','candidate') {
    $exe = if ($tag -eq 'candidate') { $after } else { $before }
    ./tools/test/regress.ps1 -Game $game -Only $scene -Exe $exe -Tag $tag -Env $settings
}
node tools/test/scene_differential.js $game $scene $runs base candidate --repeat repeat @options
```

Check each regression result too. For Coded Arms set the game, scene
and both executable paths accordingly. The harness uses its training
Lua probe. Keep the repeat for a same-build control or omit both the
repeat run and `--repeat repeat`.

- Exit 0 means exact agreement by default. Exit 1 reports differences
  in selected records or captures, including any baseline repeat drift.
  JSON includes the first record difference, peak hunter distance in
  game units and changed pixel counts and bounds per capture.
- `--checkpoints-only` allows these differences and still reports them
  with `exact: false`. Use it to check scene completion separately.
  A noisy baseline does not establish the cause of a candidate difference.
- Exit 2 means the comparison failed a required check in either mode.
  Examples include missing shots, wrong boot hash, incomplete frames,
  wrong area timeline, missed landmarks, stale owner or failed replay.
  The profile expectations are specific to the listed routes and seeds.

During play the game streams its own overlays. The MHFU profile checks
every logged transition against the previous owner, route events and
the order of area changes. Once the streams agree, a separate process
replays their common order once, loading the twelve possible prepared
ELFs as needed. Each file must match the expected SHA-256 and header.
After each swap, every aligned dispatch slot in all four regions must
match direct registration of the current images in a fresh runtime.
A second sync must be a no-op. The control reinstalls the evicted
stage and must fail. This checks the linked corpus and manager. It does
not capture live RAM, independently verify constructors or compare
against PSP hardware.

## Cross-image function mapping

The [mapper](../tools/function_map.js) finds similar seeded MIPS code
ranges in separate images. The [MHFU reader](../profiles/mhfu/tools/map_functions.js)
uses the private work directory produced by `prepare_recomp.js`. It reads
`jobs.tsv`, `overlay_table.inc`, `images` and `seeds`. It never edits symbols,
changes dispatch or runs a candidate. Keep reports in the private workspace.

```sh
node profiles/mhfu/tools/map_functions.js /path/to/work
node profiles/mhfu/tools/map_functions.js /path/to/work --exact
node profiles/mhfu/tools/map_functions.js /path/to/work --from stage139:0x09d63360 --json
node profiles/mhfu/tools/map_functions.js /path/to/work --symbols /path/to/names.json --from lobby_task:0x09af0bb0
node profiles/mhfu/tools/map_functions.js /path/to/work --against /path/to/other/work --from a.lobby_task:0x09af0bb0
```

A local symbol file such as `{"lobby_task:0x09af0bb0":"example_label"}`
shows how a label could transfer to a 456-byte match in game_sub.
The label is illustrative. For two work directories use `a.` and `b.`
before the image names, including in the symbol file. Only groups
spanning both sets appear. Both sets must use this prepared format.
Tested with synthetic shifted addresses and a same-corpus control.
A second commercial revision remains untested.

**Reading a match.** Seeds can mark individual blocks. The scanner
uses primary text only and keeps ranges ending in a return and its
delay slot. It skips many complex functions, including tail jumps.
The JSON groups members by signature. Each member includes its image,
PC, byte count, original digest, number of alternatives in that image
and any normalized references. Check those targets before using a name.

| Confidence | Meaning |
| --- | --- |
| exact | At least 24 bytes and the same bytes in each image |
| relocated | At least 24 bytes and the same shape after normalizing addresses |
| short | Fewer than 24 bytes. No name suggested |
| ambiguous | Repeated within an image or competing labels. No name suggested |

Ambiguity takes priority. The 24-byte cutoff is a review heuristic.
The scanner considers direct calls to local seeds and register-matched
address pairs pointing into the image after primary text. It preserves
repeated references, field offsets and unrecognized constants. A numeric
constant could still resemble a pointer. Use `--exact` as a control.
Identical instructions can also operate on different data.

**Stage landmarks.** One pointer-returning pattern has 568 members.
For stage images the tool checks the returned table against the
[adapter's layout](../profiles/mhfu/host/mhfu_adapter.cpp) for spots and
exits. It reports a hint only for a unique plausible nonempty table.
The counts describe the explicit lists in the file. The adapter can
also find implicit exits at runtime. Before using a hint for gameplay,
check the live stage object's method at vtable offset 40. A good
control is stage066 versus stage139. Their likely landmark getters
have different PCs even though both return 0x09D63630.

**Differential verification.** Configure the main and overlay tests as
above, then enable the optional full-corpus check. Keep the standard
`work/images` layout. Rebuild after any change to the private corpus.

```sh
cmake -S . -B build/mhfu -DPSPRECOMP_TEST_MAPPED_OVERLAYS=ON
cmake --build build/mhfu --target mapped_differential
ctest --test-dir build/mhfu -R '^(function_map|mapped_differential.*)$' --output-on-failure --no-tests=error
```

The [driver](../profiles/mhfu/tests/mapped.js) pins the prepared US
v1.01 corpus, checks the three instructions independently, then runs
the registered functions through the existing differential harness.
It checks each entry's returned pointer, the other registers and
scratch memory in RAM and VRAM. Watched mode checks writes too.
Selecting the wrong owner at the same PC must fail. This verifies
pointer returns. For runtime evidence, see [Live stage landmarks](#live-stage-landmarks).

**Credit.** The cross-version matching workflow in
[psx-bios-decomp](https://github.com/gage-marshall/psx-bios-decomp/blob/main/tools/xmap.py)
inspired the experiment. The implementation is independent. No code,
BIOS contents or toolchain from that project are included.

## Live stage landmarks

[Verify the landmark hints](../profiles/mhfu/tools/live_landmarks.js)
in private MHFU US v1.01 RAM captures. Use a scratch game list with
`mhfu.Runs` set to an absolute `CAPTURE_ROOT/mhfu` and the regression
saves there. Keep snapshots, logs and reports out of Git. Each dump
takes 64 MiB. The following small control uses the standard hall route.

```powershell
$root = Split-Path (Import-PowerShellDataFile $env:RECOMP_LOCAL).mhfu.Runs
$settings = @{
    PSPRECOMP_WINDOW='0'
    PSPRECOMP_AUDIO='0'
    PSPRECOMP_HOST_INPUT='0'
    PSPRECOMP_MHFU_LOG_POS='60'
    PSPRECOMP_RAM_DUMP_DIR=(Join-Path $root 'hall_pilot')
    PSPRECOMP_RAM_DUMP_START_VBLANK='4200'
    PSPRECOMP_RAM_DUMP_END_VBLANK='6600'
    PSPRECOMP_RAM_DUMP_INTERVAL='400'
}
./tools/test/regress.ps1 -Game mhfu -Only hall -Tag pilot -Env $settings
node profiles/mhfu/tools/live_landmarks.js $work $root hall_pilot --partial
```

Set `$work` to the prepared overlay directory used by the mapper.
For multiple routes pass their run names together. Keep logs at
`CAPTURE_ROOT/mhfu/NAME.out` and `.err` and RAM in `CAPTURE_ROOT/NAME/`
at the paths recorded in the log. Triggered dumps work too. Use a
fresh name each time. The verifier expects position logging at least
every 60 VBlanks, an active candidate at each dump and a clean headless
diagnostic stop. Exit 1 means missing coverage, unless `--partial`
was requested. Exit 2 means unusable evidence or a failed comparison.
Use `--json` for individual run names, frames and observed area ages.

By default the checker regenerates the 223 hints and extracts each stage's vtable
from its constructor. It checks the load log and resident overlay header,
camera target's area, active object's vtable, slot +40 and the live
getter instructions. It compares the entire 64-byte header and every
explicit 24-byte spot and 52-byte exit against the prepared image.
The previous area can linger while loading. Such samples are listed
separately and earn no coverage. `entryOnly` flags areas without a
match at least 120 VBlanks after their first logged position in that
visit. This is a sampling threshold. It does not establish stability.

For the broad sweep, the test bot redirected existing exits on a scratch
quest and moved the hunter onto a departure pad. It captured each
destination before changing that area's exit. Lobby rooms used lobby
routes. These are artificial visits. They establish which records the
active object exposes. Normal reachability, implicit exits, observed
calls to each getter and PSP hardware behavior need separate evidence.
Run `ctest --test-dir build/mhfu -R '^live_landmarks$' --no-tests=error`
for synthetic controls without a game image.

### All stage tables and quest-specific exits

For US v1.01, supply the private main executable to include stages
that lack a unique nonempty hint. With the same `$work` and scratch
capture setup, set `$boot` to the path of the matching BOOT.BIN.

```powershell
node profiles/mhfu/tools/live_landmarks.js $work --boot $boot --inventory
node profiles/mhfu/tools/live_landmarks.js $work $root hall_pilot --boot $boot --partial --json
```

The [inventory](../profiles/mhfu/tools/stage_exits.js) uses the pinned
main image and prepared corpus. It reads the vtable pointed to by each
constructor, then follows slot +40 to identify all 267 table getters.
`hint` marks the original 223 layout matches. The other 44 include
11 tables containing flagged exit records, four with selector methods
and 29 with no listed spots or exits. A zero count makes the pointer
irrelevant, even if it appears to reference valid data.

Inventory arrays separate unflagged destinations from `flagged`
records with upper halfword 1. Live reports count all explicit records
in `exits` and show how many are flagged. Neither count includes
selector alternatives. The optional full-corpus differential tests
exercise 568 pointer getters and 12 additional methods from slots
+44 (exit list) and +48 (count). Using a deliberately wrong selector
must fail at the returned pointer.

The quest wrappers pass the word at quest +0x284 as the second
argument. For stages 008, 089 and 127–130, the live checker verifies
both method slots and every alternative's bytes. The per-sample
`selectedExits` are predictions from the observed `selector`.
An unmatched selector yields an empty list. Check actual transitions
before using those predictions for routing. A forced visit under an
unrelated quest can supply a valid stage and the wrong selector.
A loaded overlay alone never qualifies as a gameplay match.

### Stage usage and unused slots

The [stage usage checker](../profiles/mhfu/tools/stage_usage.js) compares
the main executable, prepared overlays and matching US v1.01 archive.
Set `$data` to the local DATA.BIN. Keep the detailed report private.

```powershell
node profiles/mhfu/tools/stage_usage.js $work $boot $data
node profiles/mhfu/tools/stage_usage.js $work $boot $data --json
node profiles/mhfu/tests/stage_usage.js $work $boot $data
ctest --test-dir build/mhfu -R '^stage_usage$' --no-tests=error
```

The first command summarizes the evidence. The JSON adds one row per
stage with map membership, packaged quest count, Gallery scene IDs,
incoming exit references, scenery matches and the code comparison.
The last two commands exercise the private corpus and synthetic
fixtures respectively. The tool checks the exact input versions.
It uses the profile's existing archive reader and writes no assets.

A quest counts when its map lists the stage, even if that quest
only uses part of the map. The Gallery has two possible stage fields
per in-engine entry. Zero padding and prerecorded films contribute
no stage references. Incoming references include flagged exits
and selector alternatives as a conservative check.

The checker compares stage code after masking only the address
operands of two vtable loads and a table getter. It reports a
placeholder only for the minimal template with no listed landmarks,
incoming references, maps or Gallery scenes and corroborating
resource evidence. The archive index uses the standard field loader.
Other paths can choose different resources. The labels describe the
packaged US game. They cannot exclude custom content, downloads or
other code paths. Keep all overlays in the build.

### Automatic world navigation

The [MHFU route planner](../profiles/mhfu/tools/world_navigation.js)
reads the same prepared US v1.01 overlays and BOOT.BIN as the stage
inventory. It runs offline. The first command summarizes all quest maps.
Add `--json` for the full local report with exit pads and arrival points.
Keep this output private.

```powershell
node profiles/mhfu/tools/world_navigation.js $work $boot
node profiles/mhfu/tools/world_navigation.js $work $boot --map 6 --to 120
node profiles/mhfu/tools/world_navigation.js $work $boot --map 5 --to 169 --avoid 162-163
node profiles/mhfu/tools/world_navigation.js $work $boot --map 3 --field
node profiles/mhfu/tools/world_navigation.js $work $boot --map 15 --from 128 --to 127
node profiles/mhfu/tests/world_navigation.js $work $boot
ctest --test-dir build/mhfu -R '^world_navigation$' --no-tests=error
```

Use the quest selector as the map number. The planner selects the
appropriate exit list before checking membership. It groups pads by
destination within one source area, keeps one-way links and reports
flagged or out-of-map records separately. Empty rows and the lobby are
outside field routing. The summary counts links and pads per selector.
`unreached` means no path from camp through the listed exits. Scripts,
alternate spawns and special access could still place a hunter there.

With `--to`, breadth-first search minimizes area changes. The start
defaults to camp. `--field` keeps only camp-reachable rooms and removes
camp before routing, so supply `--from` for field routes. Repeat
`--avoid A-B` to omit specific directed crossings for this search.
An unreachable member returns a null path and exit code 1. Unknown
maps, endpoints outside the selected graph and bad input return 2.

The Jungle example yields `x114;x113;x120`. Append the walk tokens
to a `PSPRECOMP_WALK` script once the hunter is in the starting area.
For the private cleared-11 regression save, elder card 12, we used
`;u13000;x114;x113;x120;x113` after the quest departure script.
Require the actual overlay changes and settled hunter areas in order.
A failed waypoint can advance the script without crossing. Exit lists
cannot establish that the walker can traverse the terrain inside a room.
See research queue #33 for the Volcano failures and night controls.

### Navigation regression reports

Use [navigation.ps1](../profiles/mhfu/test/navigation.ps1) in a child
PowerShell with the usual private `RECOMP_LOCAL` configuration. It runs
headless DX12 with copied saves, controller scripts and the HP diagnostic.
No position edits or RAM captures are needed. Supply the build to test
with `-Exe` or it uses the executable in the game list. Use a fresh tag.
The examples assume `$runs` is the configured MHFU runs directory.

```powershell
$probe = 'profiles/mhfu/test/navigation.ps1'
$cases = 'jungshort,walkv,voleast,nojump'
pwsh -NoProfile -File $probe -Tag before -Cases $cases -Exe $beforeExe
pwsh -NoProfile -File $probe -Tag after -Baseline before -Cases $cases -Exe $afterExe
node profiles/mhfu/tools/navigation_report.js $runs --tag after --baseline before --case voleast --json
ctest --test-dir build/mhfu -R '^navigation_report$' --no-tests=error
```

Omit `-Cases` to run all eleven cases sequentially. The four above cover
a completed Jungle round trip, two known Volcano stalls and an intentionally
absent night exit. See [case definitions](../profiles/mhfu/test/navigation_cases.js)
for detours and climb controls. Day Jungle uses save_cleared11 card 12.
Day Volcano uses save_cleared36 card 1. Night uses card 10 on each save.
The map number describes the chosen quest. The reporter verifies the
starting camp but cannot read the live quest selector from these logs.

The Node command reads existing log pairs and their input records. Repeat
`--case` to select several. Without tags it reads the original #33 files
by case name for inspection only. Comparisons require two distinct tags,
matching controller scripts, settings, starting save hashes and render
configuration. Both runs must pass the scene harness checks for the boot
image, exact stop, presents and completed GE work.

The test starts at the hunter sample just before VBlank 13000. It checks
every 30th VBlank through the stop. Each crossing needs a chained overlay
load, two consecutive hunter samples in the destination and a corresponding
walker message from 30 VBlanks before the first sample through 180 after.
The overlay may lead the hunter by up to 90 VBlanks from the next sample.
A denial control must reach the source, report the requested exit missing
and stay there. An unexpected return also fails. These bounds apply to
these scripts and logging intervals.

Read the confirmed prefix and first failed crossing before interpreting
later messages. A stalled walker may already be aiming for a subsequent
waypoint. JSON includes arrival and last positions, diagnostic frames and
unconfirmed claims. The failure frame for a stall is the observation
deadline. `advanced` means a longer confirmed prefix. Only completing a
previously failing case yields `fixed`. Repeat to check variability.
Exit 0 means every selected candidate case passed, 1 means at least one
route failed even if unchanged, and 2 from the Node tool means invalid or
incomparable evidence. Keep logs, input records and reports private.

### Camera regression and projection coverage

Use the MHFU [camera probes](../profiles/mhfu/test/camera_probes.ps1)
from a child PowerShell. Set up the private `RECOMP_LOCAL` game list as for
other regressions. Set `$runs` to its MHFU runs directory and `$work` to
the matching prepared US v1.01 workspace. Use a fresh tag per case. Pass
`-Exe` to select a build or use the executable in the game list.

```powershell
$probe = 'profiles/mhfu/test/camera_probes.ps1'
pwsh -NoProfile -File $probe -Case corner -Tag check
pwsh -NoProfile -File $probe -Case wide -Tag check
pwsh -NoProfile -File $probe -Case moon -Tag check -Work $work -Trace
pwsh -NoProfile -File $probe -Case moon -Tag original -Work $work -Trace -Control
node profiles/mhfu/tools/camera_report.js $runs --corner check-camera_corner --wide check-wide_view
node profiles/mhfu/tools/projection_coverage.js $work $runs check-field_monoblos original-field_monoblos
ctest --test-dir build/mhfu -R 'camera_report|projection_coverage' --no-tests=error
```

The runner copies the test saves, disables the window, audio and real
input, and reuses the profile scenarios. Corner and wide need
`save_trained`. For the bow it replaces the window-only key script with
Triangle and R at the same times, so use the original windowed regression
to exercise PC bindings. Moon uses `save_cleared36` and the field_monoblos
hunt bot with its existing movement assists. These are camera tests.
The runner does not evaluate the original combat assertions. Keep all
logs and reports private, especially PC traces with guest memory strings.

**Reading the camera report.** Either tag can be used alone. Both the
windowed and headless DX12 log pairs must have a matching US boot hash,
exact stop, full present count and complete GE work. Exit 0 means pass,
1 means a camera check failed and 2 means invalid evidence or arguments.
The thresholds below are regression tolerances for these specific shots.

- Corner requires a stationary hunter by the tent in area 98 and paired
  yaw and drawn samples every two VBlanks from 14390 through 14758.
  Unwrap the 16-bit angles over the scripted turn from 14400 to 14714.
  Flag camera takeover, three nearly still steps in a row, over 10°
  of net mismatch, any heading step over 6° or an outward eye move
  over 100 world units. Classify inward motion by horizontal distance
  to the hunter and measure the full 3D step. Fast inward moves can
  keep the wall out of view. The `release` field is the step at 14710.
- Wide checks every ten VBlanks from 13700 through 14390. The hunt
  should start at 65°, settle to 50° during aim and return to 65°.
  Use `--fov 58` for a 58° recording. Check the stable intervals within
  0.2°, transition direction, at least 50 units of eye travel during aim,
  and return within ten units and 1° of the original view. `-Control`
  disables the wider angle or, for corner, disables easing. Those two
  controls should fail their respective checks.

The camera log describes the previous game update. It can catch a frozen
drawn heading behind a changing yaw. It cannot establish final pixel
placement, crosshair alignment, presentation-time turns or input latency.

**Reading the coverage report.** Pass just `$work` for a static inventory
or append a runs directory and one or more log names without extensions.
The tool checks the 298 prepared images and finds direct calls to the
projection builder. Reports separate a loaded image, an observed caller
and a logged FOV override. An absent marker cannot rule out execution.
The projection hook logs only the first override per return address.

For dispatch evidence, `-Trace` sets `PSPRECOMP_TRACE_PC` and
`PSPRECOMP_COUNT_PC` to `0x088144B4` and `PSPRECOMP_COUNT_PC_ARGS` to
100000. This is slower. `trace` counts ordinary dispatch records and
`chain` counts chained attempts. One call can appear in both. The main
executable's usual projection is separate. `unattributed` is the counter
remainder without caller records, or null without a counter. Same-unit
jumps can be invisible. Stage names are the overlays resident at the
event. An observed address does not establish how the effect looked.
The default command reports gaps with exit 0. Use `--require-all` for
exit 1 when any overlay caller is still unobserved. Invalid evidence
returns 2. See research queue #35 and #36 for controls and limitations.

### Projection triggers

Use the same private harness with the local test saves. These cases
require an observed return address even with the camera override disabled.

```powershell
pwsh -NoProfile -File $probe -Case smoke -Work $work -Tag wide
pwsh -NoProfile -File $probe -Case smoke -Work $work -Tag stock -Control
pwsh -NoProfile -File $probe -Case flowers -Work $work -Tag kitchen
node profiles/mhfu/tools/projection_coverage.js $work $runs kitchen-flowers --require-site 0x09AF9374
node profiles/mhfu/tools/projection_routes.js $work
node profiles/mhfu/tests/projection_routes.js $work
```

- `smoke` reuses the item script on `save_trained` with five Smoke Bombs
  (item 70). Expect 0x09C6CF9C on stage098 in both recordings. Only
  the wider view should log an override.
- `flowers` starts from a copy of `save_comrade`, enters the Kitchen
  Board's dismissal scene and answers **No**. Expect 0x09AF9374 on
  stage013. This happens outside a hunt. Both cases enable argument
  logging for the builder. Add `-Trace` for ordinary dispatch records.
- `--require-site` accepts one exact return address from the inventory.
  Exit 1 means the selected site was absent from the supplied runs.
  An unknown address or invalid evidence returns 2.

The route report lists direct stage calls to four effect constructors.
It follows the stage argument and layer flags for type 13. Use the
stage lists to target captures. Visibility, timing and other gates
still affect execution. It cannot rule out runtime changes or indirect
callers. Keep runs with edited flags separate from ordinary coverage.
See research queue #36a for controls and diagnostic routes.

## Compiled branch and delay-slot tests

The `branches` target needs a native C++20 build and Node on PATH at
configure time. It builds a synthetic ELF with the real `psp_recomp --auto`
generator, compiles two translation units and runs them through the
runtime. No game files or profile are needed.

```sh
cmake -S . -B build/branch-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_BUILD_TESTS=ON
cmake --build build/branch-tests --target branches
ctest --test-dir build/branch-tests -R "^branches(_watched)?$" --output-on-failure --no-tests=error
```

Run the same commands in a second build directory with
`-DPSPRECOMP_AOT_PRODUCTION_FASTPATHS=ON` to check the production path.

Each run executes [13 cases](../tests/branches.cpp) against both RAM and
VRAM. The cases check the exit PC, all 32 general registers, the data
word and its two neighbours. They cover both branch outcomes, an annulled
branch-likely slot, loads that overwrite a condition or a jump target,
a backward countdown, local and cross-unit calls and a JALR with a
nonstandard link register. The callee reads back the link written in
the slot, so a store after the call also fails.

- `branches` clears the write watch so RAM stores use their normal path.
- `branches_watched` counts guest writes separately from setup. The
  untaken BEQL must skip its store, a normal BEQ must store once even
  on fallthrough, and the countdown must store three times, including
  the final zero. Two identical stores leave the same data but fail the
  count. This test is omitted with `PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=ON`.

## Shared host tests

Four native CTest targets use synthetic inputs. They need no profile,
game files, Node, display or GPU. From the repository root, with a C++20
compiler on PATH, run

```sh
cmake -S . -B build/host-tests -G Ninja -DPSPRECOMP_BUILD_TESTS=ON
cmake --build build/host-tests --target host_adapter host_navigation host_collision host_transforms
ctest --test-dir build/host-tests -R "^host_" --output-on-failure
```

| Target | Checks |
|---|---|
| `host_adapter` | Profile selection, capability names, optional queries and the difference between callable and hookable addresses |
| `host_navigation` | Routes around obstacles, clearance, overlapping floors, water, ledges, climbable strips and rebuilding an empty area |
| `host_collision` | Two-sided segment hits, ordering and limits, shared edges, tangent spheres and clearing old geometry |
| `host_transforms` | Model placement, local pitch, hierarchy order and interpolation between equivalent quaternion keys |

### Shared PSP self-test

In an existing native MHFU or Coded Arms build, enable both test options
and rebuild the game target. The example uses MHFU. Substitute the local
build path and `CodedArmsNative` as appropriate.

```sh
cmake -S . -B build/mhfu -DPSPRECOMP_BUILD_TESTS=ON -DPSPRECOMP_BUILD_PROFILE_TESTS=ON
cmake --build build/mhfu --target MHFUNative
ctest --test-dir build/mhfu -R "^host_psp$" --output-on-failure --no-tests=error
```

`host_psp` runs the linked host with `--host-self-test` before game startup.
Building the profile still requires its generated sources. Running the
test uses synthetic guest memory and virtual media, with desktop input,
audio output and the window off. It exercises the scheduler, semaphore
handoff, virtual disc reads, callbacks, graphics context and media HLE.
The command-line switch is compiled only for native test-enabled profile
builds. Run both games' full regressions after shared code changes.

### Indexed texture decoding

For a native Windows build with the DirectX 12 development libraries,
enable the optional GE tests. No game, display or GPU is needed to run
the two T8 comparisons.

```sh
cmake -S . -B build/host-tests -DPSPRECOMP_BUILD_TESTS=ON -DPSPRECOMP_TEST_GE=ON
cmake --build build/host-tests --target texture_reuse
ctest --test-dir build/host-tests -R "^texture_t8" --output-on-failure --no-tests=error
```

`texture_t8` enables parallel decode and `texture_t8_serial` disables it.
Both call the shared mip setup and RGBA decoder, then compare every byte
with the generic sampler. Each run checks 240 combinations of two palette
contents at one address, four CLUT formats, three index transforms, two
layouts and five source shapes. Cases include padded rows, a partial
swizzled block, checked palette reads, small mips, overlapping rows and
a source near the end of VRAM. A final 1024 × 2048 texture reaches the
worker threshold on hosts with multiple workers. The comparison helper
is compiled only into the test executable.

### DX12 skin record reuse

Use the Windows GE build above and run
`ctest --test-dir build/host-tests -R "^skin_dx12" --output-on-failure --no-tests=error`.
The tests run offscreen on the real DX12 shader with synthetic data.

- `skin_dx12` expands indices and exercises default reuse.
  `skin_dx12_indexed` enables native indices. Both check each vertex's
  record offset and raw data offset against known bytes. Fresh vertices
  must follow every draw, including a run of three identical records.
- Change a bone translation, material, record length and light. Reject
  an invalid final index and require the previous record to stay usable.
  Follow the indexed geometry with direct triangles.
- Check known colors and the entire 480 × 272 readback after frame
  reset, identity reprojection and a repeat with sharing disabled.
  `skin_dx12_off` requires independent storage for every draw. Reversing
  either expected setting must fail the storage checks even when the
  pictures match.

### DX12 texture reserve

Use the Windows GE build above and run
`ctest --test-dir build/host-tests -R "^texture_dx12" --output-on-failure --no-tests=error`.
These cases need a working DX12 adapter but no game or visible window.

- `texture_dx12_reserve` fills both sizes to their limits and rejects
  a rectangle, a mip chain and a different square size. It withholds
  the remaining free ranges to simulate pressure. Speculation must
  fail while a required allocation can reclaim space without adding
  a heap. Returning all ranges must restore the original free map.
- The test then refills, draws from each size, changes the source and
  checks four pixels in GPU readback. Both lists must shrink and shutdown
  must release unused images.
- `texture_dx12_reserve_off` repeats the pixel checks with ordinary
  placed allocations. `texture_dx12_committed` disables shared heaps.
  Neither control may prepare any spare images.

## Setting up a machine

1. Build the games (`build_all.sh` or CMake per profile, see the profile READMEs).
2. Copy `tools/test/local.games.example.psd1` to `C:\dev\recomp\local.games.psd1`
   (or anywhere, and set `RECOMP_LOCAL`) and fill in where your executable,
   disc files and test output live. This file is yours: it is never committed.
3. Saves used as starting points (for example MHFU's `save_village`) go in the
   game's `Runs` folder. They are made by playing or by a scripted run; never
   commit them.

## Running

```powershell
.\tools\test\regress.ps1 -Game mhfu
.\tools\test\regress.ps1 -Game codedarms -Only boot
.\tools\test\run_game.ps1 -Game mhfu -Name look -Stop 4000 -FromSave save_village -ShotEvery 200
```

A scenario requires exactly one `Runtime stopped: VBlank diagnostic stop at N`
line in stdout, where N equals the scenario's `Stop`. Every `Expect` pattern
must appear, with no guest error or `Forbid` match. `run_game.ps1` reports
this exact target check in `Stopped` and returns the reason in `StopReason`.
Missing, duplicate and early stops fail even if all expected events and
screenshots are present. A failed scenario cannot replace its golden shots.

Rebuild the game executables when updating the runner. Older hosts can
report a scheduler deadlock after reaching the target and will fail the
strict check. For a negative control, run the MHFU `abandon` scenario
with `-Tag early -Env @{ PSPRECOMP_STOP_VBLANK = '16450' }`. Its declared
target is 16500, so the runner must report a mismatch even though the last
screenshot is at 16400. The `regression_stop` CTest covers log parsing
without game files when PowerShell is installed.

**Golden screenshots.** `regress.ps1 -MakeGolden` stores the shots of a known
good build in `<Runs>\golden\`; later runs report pictures that changed. They
are pictures of the game, so they stay on the machine.

### Comparing local captures

```sh
node tools/test/compare_shots.js baseline/shots_hall candidate/shots_hall
node tools/test/compare_shots.js baseline/mhfu candidate/mhfu --repeat second-baseline/mhfu --json
```

Use a pair of scenario folders or two clean runs directories containing
`shots_*` folders. Match the same scenario names and vblanks. A tagged
run has a different folder name, so compare its scenario folder directly.
A baseline repeat should use the same build, inputs and display settings.
The checker reports both comparisons independently. A moving baseline
needs investigation even if the new build matches one of its captures.

The checker accepts the RGB PNGs emitted by `ppm2png.js`. It checks
dimensions and every pixel. A changed row reports the number of pixels
affected, total pixels, peak absolute channel difference (0 to 255) and
the smallest inclusive rectangle [left, top, right, bottom] from the
top left. A missing or extra shot fails too. Exit 0 means exact agreement,
1 means differences in either comparison, and 2 means bad input, an empty
reference, or a missing requested vblank under `--expected 100,200`.
The golden workflow checks requested vblanks before replacing a baseline.
A picture that cannot be read fails its own scenario, and the sweep goes on.
Keep captures and reports private. Use the command directly for full
details if the scenario summary truncates a difference.

## Claiming a result

- **Control run.** A change to game behaviour counts as working only when
  the same script, run with the change off (or the input left out), gives a
  visibly different result in the expected way. Compare the logs or shots
  of both before saying so; otherwise say "not verified". Several things
  that looked fixed were not: a camera "turn" whose pictures matched the
  run without it, an address called "the camera" that the drawing never
  read.
  - Run a scenario's control with
    `regress.ps1 -Game <game> -Only <name> -Env @{ <switch> = '0' } -Tag ctl`.
    A switch set in the calling shell never reaches the game: run_game.ps1
    clears every `PSPRECOMP_` variable it inherits, so such a "control" is
    the same run again (an MHFU camera control was, 2026-12-20).
- **Naming an address.** Call memory "the camera", "the X" only after a
  change to it was shown to change what is drawn or done.
- **New content only.** For quest-by-quest testing, only a new monster, map
  or quest type gets a full natural run. Repeats are cleared with test
  switches, by marking them cleared in a test save, or with the test warp;
  a warp onto an exit zone lets the game do its own area change.

## Timing runs

- **Log lines cost nothing only through cmd.** run_game.ps1 starts the game
  through `cmd`'s redirection, as play_mhfu.cmd does. It used
  Start-Process -RedirectStandardError, which wrote each piece of every log
  line straight to the disk: one line cost about 20 ms (against 0.3 ms),
  so each logged line was a hitch. Every timing run before 2026-12-21
  carries one every 20th vblank from the position log
  (`PSPRECOMP_MHFU_LOG_POS=20`, which vrun-style village runs set) and one
  wherever else the game logged.
- **The frame limiter is off in tests** (`PSPRECOMP_FRAME_LIMIT=0`): pictures
  come as fast as the host makes them, so "over 33.3 ms" counts real misses
  and an average under 33.3 ms means the game can hold full speed.
- **A copied exe goes next to the built one.** `-Exe` with a copy (to keep
  a build for profiling while the next one builds) must sit in the build
  folder: the video DLLs are there, and a copy elsewhere stops at a hidden
  missing-DLL message with empty logs until the timeout.
- **A change that makes the game faster changes what the game does.** The
  village's birds, villagers' poses and a hunt's course follow the host's
  speed, so two runs at different speeds differ in pictures with no drawing
  fault. To judge a drawing change, compare change-on against change-on as
  well as against change-off, and look only at pictures where on-vs-off
  differs and on-vs-on does not (MHFU LEARNINGS, "Testing GPU skinning").
- **A picture can follow the build, not the change.** Some pictures
  repeat exactly across runs of one build and still flip between builds
  with no change in what the game runs (timing, most likely). Before calling such a change real,
  rebuild with an inert change (a print that never runs) and see whether
  it flips back (MHFU LEARNINGS, "a picture that follows the build").
- **Counting hitches.** A slow picture next to a file read is loading;
  `ge_calls=0` is not (half of all vblanks draw nothing). The harness's
  screenshots cost about 50 ms each, two vblanks after every `ShotAt`
  point: leave those windows out (MHFU LEARNINGS, "Hitches, and textures
  placed in shared heaps").
- **Other games running change the times.** Compare runs made side by side
  in one session, never runs from different hours.

### Frame pacing and texture reserve logs

Run a scenario with `PSPRECOMP_FRAME_TIME_DIAG=1` passed through
`run_game.ps1 -Env`. Omit screenshots. For attribution add
`PSPRECOMP_GE_PHASE_DIAG=1`, `PSPRECOMP_GPU_TIMING_DIAG=1` and
`PSPRECOMP_DX12_TEXTURE_RESERVE=2` in a separate run. Leave phase
timers off for performance comparisons. Compare the same executable,
route and save with the reserve set to 0 and 1. Check the stop and
scenario expectations independently before accepting a run.

```sh
node tools/test/frame_pacing.js --span 2 --start 3651 --end 3790 village.err
node tools/test/frame_pacing.js --span 3 --start 4500 --end 11999 --budget 33333 training.err
node tools/test/frame_pacing.js --reserve-only field_ledge.err
node tools/test/frame_pacing.js --ge --span 2 --start 3701 --end 3844 village.err
node tools/test/frame_pacing.js --workload --span 2 --start 3901 --end 4200 village.err
```

The JSON report gives microseconds. `--span` is the observed number
of vblanks per picture (1, 2 or 3). Check the spacing of nonzero
`ge_calls` in the chosen window. Cadence can change during loading.
The default span is one. Groups start at `--start` (default 1) and
must fit inside the inclusive end. Missing vblanks invalidate that
group without shifting the next. The default budget is the span times
one sixtieth of a second, rounded down to whole microseconds.
Percentiles use nearest rank. Use `--top N` to change the number of
slowest groups shown per file (default five).

Wall time is the sum of `frame_us` in each group. Other counters
overlap, especially with asynchronous GE work. Reserve counts refer to
events in the selected range. Pass the complete log so the tool can
infer consumption by size from the previous inventory. It suppresses
that split if counts do not reconcile. Remaining counts are from the
last observed event. A missing trace yields `null` and cannot establish
that the reserve was disabled. `within_budget_if_subtracted` counts
overruns no larger than the measured preparation time, a screening
test only. Use a control run to establish an effect.

Add `--workload` to compare per-picture host hook, GE, wait and present
times from frame timing alone. With `PSPRECOMP_GPU_TIMING_DIAG=1` it
also reports game draws, triangles, texture uploads and evictions.
Each counter has its own complete-picture count or `null` if absent.
These timings overlap. Draw and triangle counts describe the work
sent to the backend. They do not measure GPU time or batch count.

Add `--ge` to summarize draw counts, vertex counts, command words and
phase timings across complete pictures. Enable frame timing and GE
phase diagnostics together. The tool excludes pictures with missing
phase data from the GE summary and reports their count. Only complete
GPU timing records establish that a picture had zero uploads. The
`draws` counter counts renderer calls with nonempty primitives, after
any list folding. For the number of actual DX12 batches, check
`gpu_batches` on the final `GE GPU backend` line in stdout. That line
covers the entire run, even when the analyzer selects a smaller window.

The host derives `list_us` by subtracting the named phases from GE
time. The GE summary calls this `unaccounted_us` because it includes
work inside draws, for example skin record construction. See the
[draw timing experiment](FRAMEWORK_RESEARCH.md#ge-draws-and-display-lists).

## Running several things at once

- Up to three game instances may run at once for **independent** tests
  (each run gets its own save copy, shots and logs by `-Name`). Tests that
  chain saves stay serial.
- Nothing is built or linked while a run uses that executable (the link
  fails with "Permission denied").
- Each worktree builds into its own folder: run `build_all.sh` from inside
  the worktree (`build_all.sh where` prints the source and build folders);
  it builds into `<worktree>/build`. `run_game.ps1` and `regress.ps1` from
  that worktree then run that build, and put the worktree's folder name in
  front of each run name, so two worktrees' runs never share a save copy,
  shots or logs. The main checkout keeps the build in the local game list.
  Files a scenario writes into `{runs}` are still shared: do not run the
  same such scenario from two worktrees at once.

## When to run what

| Change | Run |
|---|---|
| Recompiler, runtime, PSP HLE, GE renderer (shared code) | every game's full regression |
| Mod SDK, Lua | every game's regression + the mod scenarios |
| One game's adapter or profile | that game's regression |
| Docs only | nothing |

Before and after an architecture change, run the regressions on the **old**
and the **new** executable (`-Exe` and `-Tag`) and compare: results, run
seconds, and the frame-time line the host prints at exit.

## Writing a scenario

```powershell
@{
    Name   = 'boot'                 # also the folder for its shots
    Stop   = 3000                   # vblank to stop at (60 per second)
    Script = '@boot_buttons.txt'    # or literal "200:0x4000;..." ; pieces joined with '|'
    Walk   = '@route.txt'           # optional autopilot route
    Env    = @{ NAME = 'value' }    # extra switches ({repo}: the repository, {runs}: <Runs>)
    Files  = @{ '{runs}\x.txt' = 'text' }  # optional: files written fresh before the run
    FromSave = 'save_village'       # optional starting save, from <Runs>
    ShotAt = @(1000, 2990)
    Expect = @('regex in the log')
    Forbid = @('Missing HLE import')
}
```

Script button masks: Select 0x1, Start 0x8, Up 0x10, Right 0x20, Down 0x40,
Left 0x80, L 0x100, R 0x200, Triangle 0x1000, Circle 0x2000, Cross 0x4000,
Square 0x8000. An entry is `vblank:buttons[:frames[:lx:ly]]`.

**Finding timings.** Run with `-ShotEvery 100` and read the contact sheet
(`montage_<name>.png`). Move a press until the shot after it shows the
expected screen. Tutorials and pop-ups often need a dismiss press before
walking.

## What the harness cannot check yet

- Audio (only that it runs).
- The player's own mods (the `mods` folder beside the game): a test run reads
  none (`PSPRECOMP_MHFU_MODS_DIR=0`), only the switches it sets.
- Host-drawn overlays (mod HUD text and panels): they are drawn over the
  presented picture, after the frame the test shots copy. To see one, run
  with `PSPRECOMP_WINDOW=1` and capture the game window (PrintWindow with
  PW_RENDERFULLCONTENT works on the DX12 window) while it is up. Make the
  capturing thread DPI aware first (SetThreadDpiAwarenessContext, per-monitor
  v2): with display scaling the capture is otherwise only the top-left part.
- Feel: input latency, frame pacing under real play (people test those).
- Long play sessions; tests are minutes of game time.
- Real keyboard / mouse paths (`PSPRECOMP_HOST_INPUT=0` turns them off on purpose).
