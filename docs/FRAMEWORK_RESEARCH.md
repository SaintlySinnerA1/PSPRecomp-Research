# Framework research from Work Time Fun

On 2026-12-20 we compared PSPRecomp-Research [df9b1e2](https://github.com/SaintlySinnerA1/PSPRecomp-Research/commit/df9b1e28bfad84136991c3b1823ff9c0fe063328)
with [VFansss/hell2k, feature/poc at 6c7f040](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/README.md#L158).
That project credits our NID tables, HLE work and publication checks.
Its port of *Work Time Fun* gives us a second example of MWo3 overlays
and a way to test our decoder without any game files.

## VFPU products verified on 2026-12-21

The [hell2k journal](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/LEARNINGS.md#L109)
reports a problem with `vcrs.t`. We checked that instruction and `vdet.p`
against the [VFPU manual](https://pspdev.github.io/vfpu-docs/) and ran
a standalone probe against our own [decoder](../src/decoder.cpp).

The original probe on df9b1e2 returned `vfpu1` for both. The current
decoder recognises the following synthetic words (zero register fields).
Only the documented widths of the two new operations are accepted.

| Word | Instruction | Current mnemonic | Generic `OpcodeKind::Vfpu` |
|---|---|---|---|
| `0x66808000` | `vcrs.t` (partial cross product) | `vcrs.t` | no |
| `0x67000080` | `vdet.p` (determinant) | `vdet.p` | no |
| `0xF2808000` | `vcrsp.t` (full cross product) | `vcrsp` | no |
| `0x64800080` | `vdot.p` (dot product) | `vdot` | no |

The shared and legacy generators use the existing multiply with S.yzx
and T.zxy for `vcrs.t`. For `vdet.p` they swap the first two T lanes and
invert the second S lane's sign before the dot product. This preserves
source modifiers, destination masking and saturation. See
[codegen_policy.hpp](../include/psprecomp/codegen_policy.hpp).

With Node available at configure time in a native test build, build
`vfpu_products` and run `ctest --test-dir build -C Release -R vfpu_products`.
The [fixture](../tests/vfpu_products.js) generates a small ELF and the
[test](../tests/vfpu_products.cpp) runs the recompiled functions. With
(1, 2, 3) and (4, 5, 6), the partial product is (12, 12, 5) and the
full product is (−3, 6, −3). Using the first two components gives −3 for
the determinant and 14 for the dot product. The fixture also checks
overlapping registers and prefix consumption. Neither instruction was
found in the 300 locally audited game images.

## Open question — what identifies an MWo3 overlay?

[MHFU](../profiles/mhfu/host/mhfu_overlays.cpp) uses the word at offset
`+0x04` as an index and checks the load region. The [Work Time Fun format
notes](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/RPK_FORMAT.md#L30-L36)
call it a version and report 1 across 50 overlays sharing one address.
The [extractor](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/tools/recomp_overlays.py#L165)
reads the field without using it for dispatch. The
[runtime](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/src/host/overlay_dispatch.cpp#L32-L55)
identifies code by a fingerprint.

Keep identity in the profile until the field's meaning is verified per
title. Test a swap between synthetic images A and B with the same address
and header word, then reload A. Check that only the resident image's
functions can run after each swap. Include an unknown image to check
that stale registrations cannot survive.

## Open question — do reused textures stay fresh?

[hell2k reports](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/docs/LEARNINGS.md#L128)
stale pixels after overwriting texture data at the same address. Our
renderer uses a different cache. No failure has been reproduced here.

Draw a red texture, overwrite it with blue at the same address, issue
`TEXFLUSH` (`0xCB`) and draw again in a different rectangle. Check both
rectangles in the same frame on software and DX12. Repeat with unchanged
bytes as a control, then with the flush omitted to isolate its effect.
Check RAM and VRAM separately before proposing a cache change.

## Source use

hell2k [declares AGPL-3.0-only](https://github.com/VFansss/hell2k/blob/6c7f0409e4a7121b83943fa39de0f6d75351de18/THIRD_PARTY_LICENSES.md)
for the project. The linked format notes, extractor and overlay dispatcher
each carry an MIT identifier. Check the individual file and its notices
before reuse. This review uses independent tests and source references.
No external implementation or game data is included.
