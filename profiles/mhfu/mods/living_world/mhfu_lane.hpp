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
// Up the first (0) or second (1) stair to the upper street, or the third (2)
// from there to the top one: 0 before it, 1 on the street above.
LanePlace lane_stair(int stair, float up);
// On the top street, so far in from its edge; the third stair (2) goes up to it.
LanePlace lane_top(float along, float in);
constexpr float kLaneTopSeat = 2600.0f;   // a bench at its edge, 66 in, which looks out over the lane
// The great steps, down from the road to the springs: so far down them, and to
// their open side, where the pools are. A landing begins every 560.
LanePlace lane_way(float down, float aside);
constexpr int kLaneGreat = 3;
constexpr float kLaneTier = 560.0f;
LanePlace lane_way_bench(int tier, float along);   // where one sits by its stall, looking up the way
// A stall's counter, this far out from its middle and aside: five by the lane,
// then one on each of the great steps' landings.
constexpr int kLaneStalls = 5 + kLaneGreat;
constexpr int kLaneSmithy = kLaneStalls;   // the smithy by the bridge, kept like a stall
LanePlace lane_stall(int stall, float out, float aside = 0.0f);
int lane_wares(int stall);   // 0, 2 food, 1 keepsakes, 3 hot spring eggs, 4 cold milk, 5 the smith's work
// Whether a home's walls stand between two points.
bool lane_house_between(float ax, float ay, float az, float bx, float by, float bz);
// The hot springs: a pool's middle along the lane and off it, and half its size.
struct LanePool { float at, off, along, across; };
// Three old ones, then the great steps' three. A place in one, from its middle
// (-1 to 1 each way; 1 across is the side one steps in from).
constexpr int kLanePools = 3 + kLaneGreat;
LanePlace lane_in_pool(int pool, float along, float across);
// The basins that step down beside each stair: the lowest (0) by its front,
// where one sits, the others by their middle.
constexpr int kLaneCascades = 2;
LanePool lane_cascade(int cascade, int tier);
float lane_cascade_floor(int cascade, int tier);   // what one sits on in it
// Where one sits at the foot bath, its feet in it: along the lane, off it.
constexpr float kLaneFootBathAt = 5010.0f, kLaneFootBathOff = -195.0f;
// The benches under the parasols, which look south.
struct LaneSeat { float at, off; };
constexpr LaneSeat kLaneSeats[] = {{3480.0f, -2330.0f}, {4900.0f, -1070.0f}};
// The hollow under the lane's first stretch: a place in it by the map's own x
// and z, and along the stair down to it (0 its head, 1 its foot).
LanePlace lane_hollow(float x, float z);
LanePlace lane_down(float down);
// In front of a house's door (0 the family's, 1 the hunters' cottage, 9 the
// bathhouse, then the hollow's), out from its wall.
constexpr int kLaneBunkhouse = 10, kLaneGuesthouse = 11, kLaneHollowHome = 12;   // the last is the first of three
constexpr int kLaneTopHome[] = {19, 8}, kLaneTopFelyne = 22;   // on the top street
LanePlace lane_door(int house, float out);
// The two newer hunters' cottages, on the top street and at the upper street's
// east end: a place before one's front, so far along it and out from its wall.
constexpr int kLaneCottage[] = {20, 21};
constexpr float kLaneCottageGear[] = {-100.0f, 105.0f};   // the bench with their gear, along the front, 50 out
LanePlace lane_front(int house, float along, float out);

bool make_lane(const std::vector<std::uint8_t> &pmo, Lane &out);
// The hot spring's water and steam, to add to the village's second model.
std::vector<ExtraGroup> spring_groups(const std::vector<std::uint8_t> &second);

} // namespace mhfu
