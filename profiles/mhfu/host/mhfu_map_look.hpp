#pragma once
// The town maps seen from the free camera (LEARNINGS 2026-12-21, "The town
// maps all the way round"): the sides the game's fixed cameras never faced
// were never built. This adds them to the stage's model as it is loaded: the
// rest of the village's sky, the backs of its houses (mhfu_house_backs.cpp),
// and the open walls of the hunter's house and the Guild Hall. Nothing of the game's own is changed or moved, and the
// rooms' new pieces are drawn only while the eye is inside, in front of them,
// so its own cameras (outside, looking in) see what they always did. PSPRECOMP_MHFU_MAP_LOOK=0 turns it off.

#include "mhfu_ground.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace psprecomp { class Runtime; }

namespace mhfu {

// Once per vblank, after stage_edit_vblank. eye: the camera's, null if none.
void map_look_vblank(psprecomp::Runtime &runtime, const float eye[3], const float target[3], const float hunter[3]);

// The groups to add to a town PMO (its own bytes); empty when it is not one
// of the known maps or the switch is off. house: the record the hunter's
// house is drawn from (its walls are left out of the village outdoors).
std::vector<ExtraGroup> map_look_groups(const std::vector<std::uint8_t> &pmo, bool house = false);

// The triangles of the houses' backs in the village model in use (9 floats
// each), for the free camera to stop at; empty when there are none.
const std::vector<float> &map_look_walls();

// The wall Pokke's clouds are painted on, as GePictureLook::sky_wall has it; all 0
// when it is not known.
std::array<float, 4> map_look_clouds();

} // namespace mhfu
