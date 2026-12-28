#pragma once
// Lively Pokke: villagers that walk, more people in the village.
// See mhfu_village.cpp and LEARNINGS (2026-12-19, "Pokke villagers").
#include <cstdint>
#include <string>
#include <vector>

#include "psprecomp/runtime.hpp"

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

// For a hook that works on what the game's function leaves: runs it to its end. False: this
// is that run's own call, and the hook does nothing more.
bool run_game_whole(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t at, psprecomp::Runtime::RecompiledFunction original);

// The hunters to be seen in the Guild Hall: their names, their feet, and how
// far above those the head is (less for one who sits).
struct HallName { std::string name; float x, y, z, tall; };
std::vector<HallName> village_hall_names(const psprecomp::GuestMemory &m);

// Who stands near a spot, for a photo's text: place, facing, what they do.
std::string village_people_note(const psprecomp::GuestMemory &m, const float at[3]);

} // namespace mhfu
