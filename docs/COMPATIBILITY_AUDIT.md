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

### Decoder findings

- `--elf` scans allocated executable sections, excluding `.sceStub.text`.
  Without sections it falls back to executable file-backed segments with
  a warning. PRX images use the framework's default load base.
- Use repeated `--range LO:HI` to override the ranges. Addresses are hex,
  end-exclusive, word-aligned, disjoint and inside a file-backed load segment.
- `--jobs` consumes the TSV from [prepare_recomp.js](../profiles/mhfu/tools/prepare_recomp.js).
  Required columns are `name`, `elf`, `code_lo`, `code_hi`. Optional
  `extra_ranges` is a comma-separated list of `LO:HI` spans. Relative
  image paths resolve from `--root` or the current directory. Each image
  has its own address space. Only images with PSP module metadata contribute
  imports. Inspect `images[].module` in JSON for stripped images.
- A gap is a scanned word classified as `Unsupported` or generic `Vfpu`.
  The report groups these by decoder family and major opcode, with separate
  labels for the two [verified VFPU gaps](FRAMEWORK_RESEARCH.md). Each group
  gives a count and first PC per image. Syscalls have a separate count.
  Ranges can include padding, tables and unreachable code. Check the PC
  against traces before treating a hit as a gameplay blocker. Loading and
  decoding alone do not prove that the code generator handles a word.

Use `--json` for all imports, evidence locations and per-image results.
An import-only report has `instructions: null`. A completed scan exits 0.
With `--strict`, any explicit stub, missing or unknown import, decoder gap,
syscall or warning sets exit 1. Bad arguments, unreadable inputs, an empty
registry set or a failed image scan exit 2 without a partial report.

## Verification

Build all targets with Node on PATH at configure time, then run
`ctest --test-dir build -C Release --output-on-failure`. The
[synthetic tests](../tests/compatibility_audit.js) use temporary files
and require no game data. For a control, remove only the binding loop from
a fixture while retaining its name table. The affected rows should change
from `stub` to `missing`.
