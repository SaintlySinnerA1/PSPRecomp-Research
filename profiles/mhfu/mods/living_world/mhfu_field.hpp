#pragma once
// Hunters met on a quest (Living World, milestone 04): the village's parties
// (mhfu_guild.hpp) as hunters of their own in the area the player is in.

namespace psprecomp { class Runtime; }

namespace mhfu {

struct WorldFrame;
void install_field_hooks(psprecomp::Runtime &rt);
// Once per vblank, after the world module.
// Test: whether the camera is on one of them, and which way it is to look.
bool field_watch(float &yaw);
void field_vblank(psprecomp::Runtime &rt, const WorldFrame &frame);

}  // namespace mhfu
