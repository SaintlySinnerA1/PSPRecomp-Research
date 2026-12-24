#pragma once
// Room for more than 20 people in the village (and the Guild Hall).
//
// lobby_task keeps the people of a scene in a list of 20. One added when it is
// full is still made, stepped and drawn (the object groups do that), but the
// game has lost it: it is not found by a lookup and not freed when the scene
// changes. Here those go on a second list, and the game's functions that go
// through its own list (clear, freeze, mark) go through both.
//
// Only people of the first 20 can be talked to (the game looks for someone
// near by index, 0 to 19), so people the mod added change places between the
// two lists: those nearest the hunter are on the game's.
#include <cstdint>
#include <vector>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

// Everyone in the scene: the game's list, then ours.
std::vector<std::uint32_t> village_people(const psprecomp::GuestMemory &memory);
// How many are on our list.
std::size_t village_people_more();
// After every lobby_task load: hooks the list's functions (they are
// registered again with the overlay) and starts with an empty second list.
void village_people_loaded(psprecomp::Runtime &runtime);
// The game freed every object itself (leaving the lobby).
void village_people_forget();
// People further down the list than 20 (off: PSPRECOMP_MHFU_VILLAGE_CROWD=20
// or old).
bool village_people_enabled();

} // namespace mhfu
