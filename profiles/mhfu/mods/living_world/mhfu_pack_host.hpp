#pragma once
// The pack beaten hunters left (mhfu_pack.hpp), lying on the hunting map for the player to
// find: seen, picked up with the game's own action button, and brought home.

#include <cstdint>

namespace psprecomp { class Runtime; }

namespace mhfu {

struct WorldFrame;
// Once per vblank, before the guild is saved and the counter laid out.
void pack_vblank(psprecomp::Runtime &rt, const WorldFrame &frame);

}  // namespace mhfu
