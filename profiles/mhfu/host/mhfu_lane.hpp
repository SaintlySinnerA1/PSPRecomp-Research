#pragma once
// The lower lane (LEARNINGS 2026-12-22, "The lower lane"): a street of homes
// on land of its own, south-east of Pokke Village. The village itself is not
// touched, but for the one wall that closes the ledge beside the Farm Lift
// (the owner's decision), where a bridge starts. Everything is made here from
// numbers; only the textures are the village's.

#include "mhfu_ground.hpp"

#include <cstdint>
#include <vector>

namespace mhfu {

struct Lane {
    std::vector<ExtraGroup> groups;
    std::vector<HitsTriangle> floor, walls;
    // The box round it, for the camera's zone.
    float lo[3]{}, hi[3]{};
    int houses = 0, triangles = 0;
};

// East of this x is the lane's; the village's own floor (its invisible skirt)
// is cut off there, so that the lane can lie lower.
constexpr float kLaneFrom = 13000.0f;
// The camera's zone is the village's own until the hunter is past here.
constexpr float kLaneCameraFrom = 12900.0f;

// The wall at the end of the ledge, which opens for the bridge.
bool lane_opens(const float *corners);

// A place on the lane: along it from the bridge, and off its middle (north,
// uphill, is positive).
struct LanePlace { float x, y, z; };
LanePlace lane_place(float along, float off);
float lane_length();
// Up the first (0) or second (1) stair to the upper street: 0 on the lane
// before it, 1 on the street above.
LanePlace lane_stair(int stair, float up);
// In front of a house's door (0 the family's, 1 the hunters' cottage), out
// from its wall.
LanePlace lane_door(int house, float out);

bool make_lane(const std::vector<std::uint8_t> &pmo, Lane &out);

} // namespace mhfu
