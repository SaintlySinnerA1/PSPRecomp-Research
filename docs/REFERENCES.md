# Technical reference library

Outside knowledge we rely on, organised by subject. **Consult it before
guessing how the PSP behaves**: when a system call, GE command, VFPU
instruction, file format or kernel behaviour is unclear, look it up here
first, then check our own notes (PORTING_PLAYBOOK, the game journals).

## The library

The sources are third-party and live **outside this repository** in a local
library folder (`$PSPRECOMP_REFS`, default `C:/dev/refs`). Build or update it
with:

```sh
sh tools/refs/fetch_refs.sh            # ~110 MB; shallow clones + the VFPU manual
```

Paths below are relative to `<library>/sources/`. `<library>/PROVENANCE.tsv`
records the exact commit of each source. Nothing from the library is
committed or published from here.

| Source | What it is | Licence | How we may use it |
|---|---|---|---|
| `psp-re` ([psp-re.github.io](https://psp-re.github.io/quickstart/)) | PSP reverse-engineering quick start: Ghidra + allegrex plugin, NID resolving, type archives | none stated | read; link, don't copy |
| `pspsdk` ([pspdev/pspsdk](https://github.com/pspdev/pspsdk)) | The homebrew SDK: headers for every user library, with structs, flags and NIDs | BSD-3 (most files) | read; borrow with credit |
| `uofw` ([uofw/uofw](https://github.com/uofw/uofw)) | Reverse-engineered PSP kernel (firmware 6.60) in C: what the real OS does | MIT | read; borrow with credit |
| `vfpu-docs`, `vfpu-docs-site` ([pspdev.github.io/vfpu-docs](https://pspdev.github.io/vfpu-docs/)) | The most complete VFPU manual: every instruction, encoding, prefixes, hardware bugs, timings | GPL-3.0 | read only |
| `upspd`, `upspd-wiki` ([uofw.github.io/upspd/docs](https://uofw.github.io/upspd/docs/)) | Collected hardware docs: MIPS manuals, memory map, hardware registers, boot, KIRK, UMD spec | none stated (mixed, many third-party PDFs) | read only |
| `ppsspp` ([hrydgard/ppsspp](https://github.com/hrydgard/ppsspp), sparse: Core/HLE, MIPS, ELF, FileSystems, Dialog, GPU) | The reference emulator: how each system call and GPU feature behaves in practice | GPL-2.0+ | **read only, never copy code** (AGENTS.md hard rule); names, NIDs and hardware facts are fine |

Which to trust: for *what the real OS does*, uOFW; for *what games depend on
in practice*, PPSSPP (it is tested against thousands of games); for *names,
structs and flags*, pspsdk; for *VFPU*, vfpu-docs; for *hardware*, upspd.
Where they disagree, note it in the game journal.

## By subject

### Getting started / reverse engineering
- `psp-re/content/quickstart/_index.md`: Ghidra setup, ghidra-allegrex,
  psp-ghidra-scripts (NID resolving), pspsdk/uOFW type archives.
- `psp-re/content/blog/nid-cracking.md`: how NIDs are derived and cracked.
- Ours: `configs/nids.csv`, `profiles/codedarms/re/` (RE database tools).

### CPU: Allegrex (MIPS32 R2 subset + extensions)
- `upspd/docs/MIPS/`: MIPS32 instruction set (MIPS32-IS.pdf, quick
  reference MIPS32-IS-QR.pdf), architecture (MIPS32-ItA.pdf), privileged
  resources (MIPS32-PRA.pdf), R4000 manual.
- `upspd-wiki/CPU.mediawiki`: Allegrex specifics.
- `ppsspp/Core/MIPS/MIPSTables.cpp` (opcode table), `MIPSDis.cpp`
  (disassembler), `Interpreter.cpp`, `InterpreterDispatch.cpp` (semantics, e.g. `ext`,
  `ins`, `madd`, `min`/`max`, `bitrev`), `MIPSAnalyst.cpp` (function detection).
- Ours: `src/` (the recompiler), `docs/PORTING_PLAYBOOK.md`.

### VFPU (vector unit)
- `vfpu-docs-site/vfpu.txt` (grep this; same as `index.html` / `docs.pdf`):
  per-instruction encoding, operation, prefixes, register layout.
- `vfpu-docs/docs/bugs.md` (hardware quirks to reproduce),
  `vfpu-docs/docs/reference-outputs/` (measured results), `inst-vfpu-desc.yaml`
  (machine-readable instruction list).
- `ppsspp/Core/MIPS/InterpreterVFPU.cpp`, `MIPSVFPUUtils.cpp` (sin/cos/rsqrt
  accuracy tables), `MIPSDisVFPU.cpp`.
- `pspsdk/src/vfpu/pspvfpu.h` (context save/restore).

### Memory map and hardware registers
- `upspd-wiki/Memory-map.md`, `Hardware-registers.mediawiki`, `ME.mediawiki`.
- `upspd/docs/hardware/` (motherboard, cache how-to, `psp_doc.pdf`).
- `uofw/include/lowio_*.h`, `uofw/src/kd/sysmem/` (partitions, allocation).
- `ppsspp/Core/MemMap.h`.

### Kernel: threads, sync, timers, interrupts, callbacks
- `uofw/src/kd/threadman/threadman.c` (incomplete in places),
  `uofw/include/threadman_user.h`, `threadman_kernel.h`, `uofw/src/kd/interruptman/`, `systimer/`.
- `pspsdk/src/user/pspthreadman.h` (every call, attributes, error codes).
- `ppsspp/Core/HLE/sceKernelThread.cpp`, `sceKernelSemaphore.cpp`,
  `sceKernelEventFlag.cpp`, `sceKernelMutex.cpp`, `sceKernelMbx.cpp`,
  `sceKernelMsgPipe.cpp`, `sceKernelAlarm.cpp`, `sceKernelVTimer.cpp`,
  `sceKernelInterrupt.cpp`, `sceKernelTime.cpp`, `sceKernelMemory.cpp` (FPL/VPL).
- Ours: `host/psp/` (HLE), `docs/DECISIONS.md` (scheduling choices).

### Modules, ELF/PRX loading, imports, NIDs, overlays
- `uofw/src/kd/loadcore/`, `modulemgr/`, `loadexec/`; `uofw/include/loadcore.h`.
- `pspsdk/src/user/pspmoduleinfo.h`, `pspmoduleexport.h`, `pspsdk/src/kernel/psploadcore.h`.
- `ppsspp/Core/ELF/` (ElfReader, PrxDecrypter, ParamSFO, PBPReader),
  `ppsspp/Core/HLE/sceKernelModule.cpp`, `HLETables.cpp` (NID -> function).
- `upspd-wiki/Modules-list.mediawiki`, `PBP.md`.
- Ours: `profiles/mhfu/README.md` (298 code overlays).

### File I/O, UMD, ISO, memory stick
- `uofw/src/kd/iofilemgr/`, `isofs/`, `umdman/`, `lfatfs/`.
- `pspsdk/src/user/pspiofilemgr*.h`, `pspsdk/src/umd/`.
- `ppsspp/Core/FileSystems/` (ISOFileSystem, DirectoryFileSystem, MetaFileSystem),
  `ppsspp/Core/HLE/sceIo.cpp` (async I/O, devctl), `sceUmd.cpp`.
- `upspd/docs/miscellaneous/ECMA-365(UMD-Spec).pdf`.

### Graphics: GE command list, vertices, textures
- `ppsspp/GPU/ge_constants.h` (every GE command and enum),
  `GPU/GPUState.h` (register layout), `GPU/GPUCommon.cpp` (list processing,
  signals, stall, finish/sync), `GPU/Common/VertexDecoderCommon.cpp` (vertex
  formats, morph, skinning), `TextureDecoder.cpp` (swizzle, CLUT, DXT),
  `SplineCommon.cpp` (bezier/spline), `GPU/Software/` (reference rasteriser:
  depth, blending, stencil exactly as hardware).
- `pspsdk/src/ge/pspge.h` (sceGe calls), `pspsdk/src/gu/` (the GU library:
  shows how games build lists), `pspsdk/src/gum/` (matrix stack).
- `uofw/src/kd/ge/ge.c`, `uofw/include/ge_user.h`, `ge_kernel.h`.
- Ours: `host/` GE -> DirectX 12, `docs/ARCHITECTURE.md`.

### Display, vblank, frame pacing
- `ppsspp/Core/HLE/sceDisplay.cpp`, `uofw/src/kd/display/`, `pspsdk/src/display/pspdisplay.h`.

### Audio: output, SAS, ATRAC3+, MP3, AAC
- `ppsspp/Core/HLE/sceAudio.cpp`, `__sceAudio.cpp`, `sceSas.cpp`,
  `sceAtrac.cpp`, `AtracCtx*.cpp`, `sceMp3.cpp`, `sceAac.cpp`, `sceAudiocodec.cpp`.
- `uofw/src/kd/audio/`, `libatrac3plus/`, `libaac/`, `codec/`.
- `pspsdk/src/audio/pspaudio.h`, `sascore/`, `atrac3/`, `mp3/`.

### Video: MPEG, PSMF
- `ppsspp/Core/HLE/sceMpeg.cpp`, `scePsmf.cpp`, `sceVideocodec.cpp`;
  `uofw/src/kd/avcodec/`; `pspsdk/src/mpeg/`, `video/`.

### Input
- `ppsspp/Core/HLE/sceCtrl.cpp` (sampling, latch, idle), `uofw/src/kd/ctrl/`,
  `pspsdk/src/ctrl/pspctrl.h`.

### Utility dialogs and save data
- `ppsspp/Core/HLE/sceUtility.cpp`, `ppsspp/Core/Dialog/` (SavedataParam,
  PSPSaveDialog, message/OSK dialogs), `pspsdk/src/utility/psputility_savedata.h`.
- `uofw/src/kd/chnnlsv/` (save data encryption).

### Power, clock, RTC, system parameters
- `ppsspp/Core/HLE/scePower.cpp`, `sceRtc.cpp`, `sceImpose.cpp`;
  `uofw/src/kd/power/`, `rtc/`, `clockgen/`.

### Networking and ad hoc (multiplayer)
- `ppsspp/Core/HLE/sceNetAdhoc.cpp`, `sceNetAdhocMatching.cpp`,
  `proAdhoc.cpp` (ad hoc over the internet), `sceNet*.cpp`.

### Security, encryption, boot
- `upspd-wiki/KIRK*.mediawiki`, `BootROM`, `IPL`, `Firmware-boot`;
  `uofw/src/kd/memlmd/`, `amctrl/`, `npdrm/`, `uofw/src/kirk/`;
  `ppsspp/Core/ELF/PrxDecrypter.cpp`. (Our two games ship an unencrypted
  BOOT.BIN; this matters for games that don't.)

## PS3 and PC (to add as the project grows)

Nothing is fetched yet. When work on a PS3 or native PC game starts, add its
sources to `tools/refs/fetch_refs.sh` and a section here, with licence and
"how we may use it" in the table. Likely candidates, to be checked first:
PS3 developer wiki (psdevwiki), RPCS3 (GPL: read only), Cell/SPU and RSX
documentation; for PC games, the engine's own modding docs and toolsets
(e.g. the Dragon Age toolset documentation we already rely on), DirectX 12
and Vulkan specifications.

## Adding a source

1. Check its licence and record it in the table above (and in
   `THIRD_PARTY.md` if any of it is ever borrowed into our code).
2. Add it to `tools/refs/fetch_refs.sh` (shallow clone, or sparse checkout
   for large repositories).
3. Add pointers under the right subjects: specific files, not just the repo.
