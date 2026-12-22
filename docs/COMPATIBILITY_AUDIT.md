# Compatibility auditor

Run this before the first boot of a new profile. It reads local files and
prints a static report to stdout. It never launches the game. Keep reports
outside the repository. They can contain addresses, filenames and local paths.

## Quick start

Use Node.js 20 or newer. From the repository root, pass the shared host
and **only** the profile you are checking. To check generated imports alone,
no compiler or game build is required.

```sh
node tools/compatibility_audit.js --generated C:/dev/mhfu/generated --host host --host profiles/mhfu/host
```

For a decrypted executable or overlays, build the scanner with the normal
C++20 toolchain. It uses the same ELF loader, relocation code, import reader
and Allegrex decoder as the recompiler.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target psp_audit_image
node tools/compatibility_audit.js --elf C:/dev/coded-arms/gameroot/PSP_GAME/SYSDIR/BOOT.BIN --host host --host profiles/codedarms/host
node tools/compatibility_audit.js --jobs C:/dev/mhfu/work/jobs.tsv --root C:/dev/mhfu --host host --host profiles/mhfu/host
```

The default scanner is `build/psp_audit_image` (`.exe` on Windows). For
a multi-config or separate build, add e.g.
`--scanner build/Release/psp_audit_image.exe`. Use only a trusted local build.

## Reading the report

Each distinct **library and NID pair** gets one status.

| Status | Evidence |
|---|---|
| `registered` | A handler registration is present in the supplied sources. Its behaviour can still be incomplete or a no-op. |
| `stub` | A registration loop binds an explicitly named `kUnavailable*` or `kStub*` table. |
| `missing` | A name is known but there is no matching registration. |
| `unknown` | Neither a name nor a registration was found. |

The scanner recognises literal `register_hle` calls, range-for lists of
hexadecimal NIDs, and same-file arrays of library/NID pairs with a
matching registration loop. A regular registration takes precedence over
a fallback. The NID CSV, registry names and profile name tables only supply
names. The scanner ignores comments and example strings. It does not
evaluate the preprocessor, dynamic expressions, build selection or runtime
registration order. Inspect the source location before claiming support.

`--generated` reads nested `generated_registry.cpp` files. The old
`node tools/missing_imports.js <generated> host <profile-host>` produces
the same missing and unknown rows as TSV and keeps its existing exit policy.
Pass both host directories now that the games share a host.

### Generated traps

Add `--codegen` to the generated-import command to inspect calls to
`rt.unsupported` in the emitted C++. Use `--sites` with `--generated`
to include each address, word, reason and copy count. Only use a clean
tree from a single generation. No game or compiler is needed.

```sh
node tools/compatibility_audit.js --generated path/to/generated --host host --host profiles/mhfu/host --sites --json
```

- `codegen.calls` counts fixed-address calls. `codegen.pcs` counts each
  address once in each image. Images are named relative to the supplied
  directory. Two overlays may own the same address.
- `codegen.reasons` counts each reason once per address and image.
  One address can trap for different reasons in different contexts.
  For example, a control transfer reached in a delay slot gets its own
  diagnostic. An unsupported CFC1 or CTC1 register can pass decoding.
- `codegen.guards` counts dynamic checks on entry to a generated unit.
  They have no fixed guest instruction and do not fail `--strict`.
  Any fixed trap fails strict mode when the generated scan is enabled.
- The parser targets the current generator's literal call format.
  It checks named units against their registry and accepts explicitly
  empty overlays. Review stale or conflicting inputs before retrying.
  An imports-only scan still needs no units.

Generated traps can include embedded data and unreachable paths.
Conversely an instruction missing from generated control flow has no
trap to count. Compare with an ELF scan and use a runtime probe to
establish which traps execute. The generated JSON uses `codegen.images`
and cannot replace the ELF input to the decoder probe.

### Decoder findings

- `--elf` scans allocated executable sections, excluding `.sceStub.text`.
  Without sections it falls back to executable file-backed segments with
  a warning. PRX images use the framework's default load base.
- With `--elf`, use `--segments` to scan every executable file-backed
  load segment even if the ELF has sections. This matches the default
  automatic generator's range choice. A segment may contain data and
  import stubs. Use this mode to investigate discrepancies with generated
  traps. It emits a warning and is mutually exclusive with `--range`.
- Use repeated `--range LO:HI` to override the ranges. Addresses are hex,
  end-exclusive, word-aligned, disjoint and inside a file-backed load segment.
- `--jobs` consumes the TSV from [prepare_recomp.js](../profiles/mhfu/tools/prepare_recomp.js).
  Required columns are `name`, `elf`, `code_lo`, `code_hi`. Optional
  `extra_ranges` is a comma-separated list of `LO:HI` spans. Relative
  image paths resolve from `--root` or the current directory. Each image
  has its own address space. Only images with PSP module metadata contribute
  imports. Inspect `images[].module` in JSON for stripped images.
- A gap is a scanned word classified as `Unsupported` or generic `Vfpu`.
  The report groups these by decoder family and major opcode. Each group
  gives a count and first PC per image. Syscalls have a separate count.
  The [VFPU product tests](FRAMEWORK_RESEARCH.md) check that valid
  `vcrs.t` and `vdet.p` no longer count as gaps.
  Ranges can include padding, tables and unreachable code. Check the PC
  against traces before treating a hit as a gameplay blocker. Loading and
  decoding alone do not prove that the code generator handles a word.

Use `--json` for all imports, evidence locations and per-image results.
An import-only report has `instructions: null`. A completed scan exits 0.
With `--strict`, any explicit stub, missing or unknown import, decoder gap,
fixed generated trap (when requested), syscall or warning sets exit 1. Bad arguments, unreadable inputs, an empty
registry set or a failed image scan exit 2 without a partial report.

### Separating likely text from other candidates

Rebuild `psp_audit_image` with the matching JS tool. For a mixed image,
compare the default report with the same command plus `--segments`.
Add `--sites --json` for individual classifications.

| JSON field | Meaning |
|---|---|
| `instructions.gaps` | All decoder candidates, including likely text. |
| `instructions.likelyText` | Candidates with four printable ASCII bytes and no known directly called owner. |
| `instructions.review` | Remaining candidates, including undecided data and code. |
| `images[].gaps[]` | Each group keeps its original count and first PC, plus both subtotals and `firstReview` (null if none). |
| `images[].sites[].likelyText` | Boolean hint for each PC when `--sites` is set. |

The [scanner](../tools/audit_image.cpp) runs the framework's function
analysis only when it sees a candidate with all bytes in 0x20–0x7E.
A likely text site must belong to a discovered function body or its
delay slots. Any owner that is the ELF entry, a direct call target,
a known tail-call target or a truncated function keeps the site in
review. So does a word with no known owner. The check is per image
and uses the selected ranges. It cannot rule out callbacks, indirect
calls or entry points supplied by other images or external seed files.
Both groups still count for `--strict` and remain available to probes.

For a control, the synthetic fixture adds a direct call to an otherwise
uncalled function without changing the printable words. Both words
move from likely text to review. The tests also cover a delay slot
shared with an entry path and a word containing a nonprintable byte.

## Verification

Build all targets with Node on PATH at configure time, then run
`ctest --test-dir build -C Release --output-on-failure`. The
[synthetic tests](../tests/compatibility_audit.js) use temporary files
and require no game data. They invoke both `psp_audit_image` and
`psp_recomp` on a small ELF. CFC1 reads of FCR0 and FCR31 both pass the
decoder. Only the FCR0 case should produce a generated trap.
For an import control, remove only the binding loop from
a fixture while retaining its name table. The affected rows should change
from `stub` to `missing`.

## Checking which decoder gaps run

Add `--sites --json` to an ELF or jobs scan above and save stdout as
UTF-8 in private scratch space. Each image lists the PC, mnemonic, major
opcode and selector (SPECIAL function or bits 25–16) for each candidate.
Use the same input revision and address ranges as the generated code.
The tool checks selectors at matching traps, which cannot verify the
entire image. Keep all generated files and logs private.

For example, with a Coded Arms report and a fresh destination under an
existing directory, run

```sh
node tools/probe_decoder_gaps.js scratch/report.json BOOT.BIN path/to/generated scratch/probed
```

This copies the registry, header and generated units for one image. It
adds a stderr marker immediately before each matching `rt.unsupported`
call, preserving conditional execution. Check the count and inspect
`gap-sites.json` for sites with zero copies. Use a separate build tree
with `CODEDARMS_GENERATED_DIR` pointing to the copy. For MHFU, select
`main`, put the copy in a new tree's `main` folder, copy the matching
overlay table and overlay directories alongside it, and set
`MHFU_GENERATED_DIR` to that tree. Leave the ordinary build untouched.

Run the resulting executable with separate test saves. Verify each
scenario's assertions and stop frame, then pass its stderr files to

```sh
node tools/probe_decoder_gaps.js --summarize scratch/probed/gap-sites.json scratch/boot.err scratch/training.err
```

Use logs from that build only. Unit names can repeat across images.
Each log needs a unit marker. Labels within 32 bytes show nearby activity.
Only `hit` identifies an executed trap. The summary lists distinct PCs.
Zero hits applies only to the tested paths. A site with zero copies has
no direct probe. Check for earlier translation stops, omitted blocks
and interpreter paths before drawing conclusions.
