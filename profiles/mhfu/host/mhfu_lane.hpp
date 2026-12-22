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
// A stall's counter (0 to 2), this far out from its middle, towards the lane.
constexpr int kLaneStalls = 5;
LanePlace lane_stall(int stall, float out);
float lane_stall_at(int stall);   // along the lane
float lane_stall_off(int stall);
// Whether a home's walls stand between two points.
bool lane_house_between(float ax, float ay, float az, float bx, float by, float bz);
// The hot springs: a pool's middle along the lane and off it, and half its size.
struct LanePool { float at, off, along, across; };
constexpr int kLanePools = 3;
LanePool lane_pool(int pool);
// The basins that step down beside each stair: the lowest (0) by its front,
// where one sits, the others by their middle.
constexpr int kLaneCascades = 2;
LanePool lane_cascade(int cascade, int tier);
float lane_cascade_floor(int cascade, int tier);   // what one sits on in it
// Where one sits at the foot bath, its feet in it: along the lane, off it.
constexpr float kLaneFootBathAt = 5010.0f, kLaneFootBathOff = -215.0f;
// The benches under the parasols, which look south.
struct LaneSeat { float at, off; };
constexpr LaneSeat kLaneSeats[] = {{3620.0f, -1010.0f}, {4900.0f, -1070.0f}};
// In front of a house's door (0 the family's, 1 the hunters' cottage, 9 the
// bathhouse), out from its wall.
LanePlace lane_door(int house, float out);

bool make_lane(const std::vector<std::uint8_t> &pmo, Lane &out);
// The hot spring's water and steam, to add to the village's second model.
std::vector<ExtraGroup> spring_groups(const std::vector<std::uint8_t> &second);

} // namespace mhfu
