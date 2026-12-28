#pragma once
// The Guild Hall's dining room (the owner, 2026-12-23): the hall's south side,
// where the game has nothing and we had put up a wall, opens into a second
// room with tables, a kitchen and the way out. The hall itself, and what the
// game's own camera shows of it, stays as it is. On with the people of
// PSPRECOMP_MHFU_VILLAGE=1; PSPRECOMP_MHFU_HALL_ROOM=0 leaves it out.

#include "mhfu_canteen_wall.hpp"
#include "mhfu_ground.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp { class Runtime; }

namespace mhfu {

bool canteen_on();
// The hall's front with its openings, and the room behind it, for the hall's model.
void canteen_groups(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out);
// The light of a corner of the hall's own model (RGBA4444): what stands in the old way out had
// daylight fall on it, and has the light of the fires now.
std::uint16_t canteen_shade(const float at[3], std::uint16_t baked);
// Is someone who stands there in it?
inline bool canteen_holds(const float at[3]) { return at[2] > kCanteenFrom; }
// Its tables' middles. They are the hall's own table again, benches and all.
struct CanteenTable { float x, z; };
constexpr CanteenTable kCanteenTables[] = {{4950.0f, 6600.0f}, {4950.0f, 7190.0f}, {5480.0f, 7190.0f}};
// Seats go by tables of four, the hall's own first: west side (north, south),
// then east. taken: a bit for each one of our people has, or is walking to.
constexpr int kCanteenSeats = 4 + 4 * static_cast<int>(sizeof kCanteenTables / sizeof kCanteenTables[0]);
void canteen_taken(std::uint32_t taken);
// Once per vblank: its flames, its walls, the way out at its far end, and the zone the
// game's camera follows in. hunter: where the player stands, or null.
void canteen_vblank(psprecomp::Runtime &rt, const float *eye, const float *hunter);
// Once, as the player comes into the hall: where to stand instead of the game's
// own way in, which is now the opening between the two rooms.
bool canteen_take_arrival(float to[3]);

}  // namespace mhfu
