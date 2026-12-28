#pragma once
// Living World: the game's hunting maps, as the hunters in the background and
// their bodies on a quest need them. Which areas, which lead where, which is
// the camp, and which night area is which by day: all by the game's own exit
// lists (tools/world_navigation.js; the selector of each is named in the table).
// Areas are counted by day here.

#include <array>
#include <map>
#include <utility>
#include <vector>

namespace mhfu {

struct HuntMap {
    const char *name;
    bool cold;                               // Mafumofu weather
    int camp;
    std::array<int, 4> starts;               // where a monster may be when a hunt begins
    std::map<int, std::vector<int>> links;   // of each area a hunt can go to; never the camp
    std::vector<int> by_camp;                // the areas with an exit to the camp (not always those the camp leads to)
    std::vector<std::pair<int, int>> nights; // night, day
    std::vector<int> others;                 // by day and night the same, and no hunt goes there
};
const std::vector<HuntMap> &hunt_maps();

// An area's number by day (one that has none, or is on no map here: itself).
int map_by_day(int area);
// The map an area, by day or night, is on; -1 if on none of them.
int map_of(int area);
// Where that area leads to (not the camp). For an area the map does not have,
// or that nothing leads out of: where a hunt may start.
const std::vector<int> &map_links(int map, int area);
// The next area on the shortest way to the camp, from any of its areas.
int map_toward_camp(int area);

}  // namespace mhfu
