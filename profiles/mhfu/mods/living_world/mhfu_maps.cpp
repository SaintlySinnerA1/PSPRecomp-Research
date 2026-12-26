#include "mhfu_maps.hpp"

#include <algorithm>
#include <set>

namespace mhfu {

const std::vector<HuntMap> &hunt_maps() {
    static const std::vector<HuntMap> all = {
        // 11 by day, 21 by night
        {"Snowy Mountains", true, 98, {94, 96, 97, 100},
         {{92, {93, 99}}, {93, {92, 94, 100}}, {94, {93, 95}}, {95, {94, 96, 99}}, {96, {95, 97, 100}}, {97, {96, 100}}, {99, {92, 95}}, {100, {93, 96, 97}}},
         {99},
         {{101, 92}, {102, 93}, {103, 94}, {104, 95}, {105, 96}, {106, 97}, {107, 98}, {108, 99}, {109, 100}}},
        // 3 by day, 17 by night
        {"Desert", false, 140, {142, 144, 145, 150},
         {{141, {147}}, {142, {143, 144, 150}}, {143, {141, 142}}, {144, {142, 145, 147}}, {145, {144, 150}}, {147, {141, 144}}, {150, {145, 142}}},
         {141, 144},
         {{45, 140}, {47, 141}, {48, 142}, {49, 143}, {50, 144}, {51, 145}, {52, 146}, {53, 147}, {54, 148}, {55, 149}, {56, 150}}},
    };
    return all;
}

int map_by_day(int area) {
    static const std::map<int, int> nights = [] {
        std::map<int, int> n;
        for (const HuntMap &m : hunt_maps()) n.insert(m.nights.begin(), m.nights.end());
        return n;
    }();
    const auto it = nights.find(area);
    return it != nights.end() ? it->second : area;
}

int map_of(int area) {
    const int day = map_by_day(area);
    for (std::size_t k = 0; k < hunt_maps().size(); ++k) {
        const HuntMap &m = hunt_maps()[k];
        // (the areas no hunt goes to, as the Desert's 146, are its all the same)
        if (day == m.camp || m.links.count(day) != 0 || std::any_of(m.nights.begin(), m.nights.end(), [&](const auto &n) { return n.second == day; })) return static_cast<int>(k);
    }
    return -1;
}

const std::vector<int> &map_links(int map, int area) {
    static const std::vector<std::vector<int>> starts = [] {
        std::vector<std::vector<int>> s;
        for (const HuntMap &m : hunt_maps()) s.emplace_back(m.starts.begin(), m.starts.end());
        return s;
    }();
    const std::size_t k = map >= 0 && map < static_cast<int>(hunt_maps().size()) ? static_cast<std::size_t>(map) : 0u;
    const auto it = hunt_maps()[k].links.find(area);
    return it != hunt_maps()[k].links.end() && !it->second.empty() ? it->second : starts[k];
}

int map_toward_camp(int area) {
    const int map = map_of(area), from = map_by_day(area);
    if (map < 0) return area;
    const HuntMap &m = hunt_maps()[static_cast<std::size_t>(map)];
    // Out from the camp, so the first of an area's links to be reached is on its shortest way.
    std::set<int> done(m.by_camp.begin(), m.by_camp.end());
    if (done.count(from) != 0) return m.camp;
    std::vector<int> edge = m.by_camp;
    while (!edge.empty()) {
        if (const auto it = m.links.find(from); it != m.links.end())
            for (const int to : it->second) if (std::find(edge.begin(), edge.end(), to) != edge.end()) return to;
        std::vector<int> next;
        for (const auto &[a, links] : m.links)
            if (done.count(a) == 0 && std::any_of(links.begin(), links.end(), [&](int to) { return std::find(edge.begin(), edge.end(), to) != edge.end(); })) next.push_back(a);
        done.insert(next.begin(), next.end());
        edge = next;
    }
    return m.camp;
}

}  // namespace mhfu
