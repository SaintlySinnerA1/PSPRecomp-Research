#pragma once
// Lively Pokke: villagers that walk, more people in the village.
// See mhfu_village.cpp and LEARNINGS (2026-12-19, "Pokke villagers").
#include <cstdint>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

// Runs right after the game loaded an overlay and ran its init (the overlay
// manager calls it; `base` is the overlay's load address).
void village_overlay_loaded(psprecomp::GuestMemory &memory, std::uint32_t base);
// Once per vblank.
void village_vblank(psprecomp::Runtime &runtime);
// At start-up, with PSPRECOMP_MHFU_VILLAGE: the hooks the armoured NPC hunters
// need (game heap allocations into mod memory while a body is built; bodies
// out of the object groups before the game frees them).
void install_village_hooks(psprecomp::Runtime &runtime);

} // namespace mhfu
