#pragma once
// One Living World per save slot (owner, 2026-12-26). Each of the game's three
// characters has a world of its own: the hunters of Pokke and what they sell,
// left and ask for (mhfu_guild_host.hpp), and the monsters of the regions
// (mhfu_world.hpp). It is read when the character is loaded, new for a new
// character, and written when the game saves, so that leaving without saving
// takes back both. The files: mhfu_slot_file.hpp. On with the Living World.

#include <cstdint>

namespace psprecomp { class GuestMemory; }

namespace mhfu {

// Once per vblank, before anything that asks for the hunters.
void slots_vblank(psprecomp::GuestMemory &m);
// Every code overlay the game loads: the village is made up of the world that is in memory then.
void slots_overlay_loaded(psprecomp::GuestMemory &m, std::uint32_t base);

}  // namespace mhfu
