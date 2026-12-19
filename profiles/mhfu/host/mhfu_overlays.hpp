#pragma once
// MHFU code overlays: 298 Metrowerks overlays ("MWo3") recompiled one corpus
// each, sharing four load regions. Only the overlay resident in a region may
// have functions registered there; this swaps registrations when the game
// loads a new one.
#include <cstdint>

namespace psprecomp { class Runtime; class GuestMemory; }

namespace mhfu {

struct OverlayRegion {
    const char *name;
    std::uint32_t lo, hi;  // [lo, hi)
};
inline constexpr OverlayRegion kOverlayRegions[] = {
    {"task", 0x09A5F300u, 0x09C19100u},
    {"sub", 0x09C19100u, 0x09D1A280u},
    {"em", 0x09D1A280u, 0x09D63100u},
    {"stage", 0x09D63100u, 0x09D65500u},
};
// Overlay init (sub_0890DEBC, a0 = overlay base): runs right after the game
// loads an overlay -- clears its BSS (+0x14) and runs its ctors (+0x18..+0x1C).
inline constexpr std::uint32_t kOverlayInitPc = 0x0890DEBCu;

// Registers the main-EXE side: the overlay-init hook and the missing-function
// fallback. Call after the generated functions are registered.
void install_overlay_manager(psprecomp::Runtime &runtime);
// Makes the registrations in the region holding `address` match the overlay
// now in guest memory. Returns true if anything changed.
bool sync_overlay_region(psprecomp::Runtime &runtime, std::uint32_t address);
// Overlay resident in region 0..3 per our registrations ("" if none).
const char *resident_overlay(int region);
// Total overlay corpora linked in.
int overlay_count();
// Bumped on every overlay swap (any region): a new stage or task.
std::uint32_t overlay_changes();
// Called after every overlay load, once the overlay's own init has run (its
// data is fresh from the file then): `base` is its load address.
void set_overlay_loaded_callback(void (*callback)(psprecomp::GuestMemory &, std::uint32_t base));

} // namespace mhfu
