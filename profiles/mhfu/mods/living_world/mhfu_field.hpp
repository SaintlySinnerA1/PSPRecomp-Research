#pragma once
// Hunters met on a quest (Living World, milestone 04): the village's parties
// (mhfu_guild.hpp) as hunters of their own in the area the player is in.

namespace psprecomp { class Runtime; class GuestMemory; }

namespace mhfu {

struct WorldFrame;
void install_field_hooks(psprecomp::Runtime &rt);
// Once per vblank, after the world module.
// Test: whether the camera is on one of them, and which way it is to look.
bool field_watch(float &yaw);
// Test: the middle of a party and its monster in this area, on the hunters'
// ground, and how far the furthest of them is from it. False: nobody is here.
bool field_middle(const psprecomp::GuestMemory &m, float at[3], float &spread);
// Where the which-th of them on screen is (from 0), the same one from then
// on (`who`: 0 at first).
bool field_one(int which, int &who, float at[3]);
// Test: where that monster stands, and the middle of the hunters; and which way
// it looks. False without either.
bool field_sides(const psprecomp::GuestMemory &m, float monster[3], float hunters[3], float *facing = nullptr);
// Test: how far the nearest of the hunters here is from a point.
float field_nearest(const float at[3]);
// Test: a hunter with a potion, and their monster; from the first swallow until
// it is done, the same one all that time. 0: nobody, or their number.
int field_drinker(const psprecomp::GuestMemory &m, float hunter[3], float monster[3]);
// Test: whether the place stands between the two.
bool field_blocked(const float from[3], const float to[3]);
void field_vblank(psprecomp::Runtime &rt, const WorldFrame &frame);

}  // namespace mhfu
