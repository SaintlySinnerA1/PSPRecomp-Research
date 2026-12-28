#pragma once
// The pack beaten hunters left (mhfu_pack.hpp), lying on the hunting map for the player to
// find: seen, picked up with the game's own action button, and brought home.

#include <cstdint>

namespace psprecomp { class Runtime; class GuestMemory; }

namespace mhfu {

struct WorldFrame;
// Once per vblank, before the counter is laid out.
void pack_vblank(psprecomp::Runtime &rt, const WorldFrame &frame);
// The game saves, on a quest's last pages: what was found is in the pouch it saves, so the pack is home now.
void pack_saving(psprecomp::GuestMemory &m);
void pack_forget();   // another character

}  // namespace mhfu
