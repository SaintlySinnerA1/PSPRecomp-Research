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
         {{101, 92}, {102, 93}, {103, 94}, {104, 95}, {105, 96}, {106, 97}, {107, 98}, {108, 99}, {109, 100}}, {}},
        // 3 by day, 17 by night
        {"Desert", false, 140, {142, 144, 145, 150},
         {{141, {147}}, {142, {143, 144, 150}}, {143, {141, 142}}, {144, {142, 145, 147}}, {145, {144, 150}}, {147, {141, 144}}, {150, {145, 142}}},
         {141},   // the camp leads to 144 too, but 144 not back to it
         {{45, 140}, {47, 141}, {48, 142}, {49, 143}, {50, 144}, {51, 145}, {52, 146}, {53, 147}, {54, 148}, {55, 149}, {56, 150}}, {}},
        // 6 by day, 20 by night. (120, the secret place with no way out but the way in, is in both.)
        {"Jungle", false, 110, {113, 116, 117, 119},
         {{111, {112, 116}}, {112, {111, 113, 115}}, {113, {117, 112, 114, 116, 118}}, {114, {113}}, {115, {112, 118, 119}}, {116, {111, 113, 118}}, {117, {113, 119}}, {118, {113, 115, 116, 119}}, {119, {115, 117, 118}}},
         {111, 114, 115},
         {{1, 110}, {2, 111}, {3, 112}, {4, 113}, {5, 114}, {18, 115}, {19, 116}, {22, 117}, {23, 118}, {26, 119}}, {120}},
        // 4 by day, 18 by night.
        {"Swamp", false, 151, {154, 155, 156, 159},
         {{152, {153}}, {153, {152, 154, 160}}, {154, {153, 155, 160}}, {155, {154, 159}}, {156, {157, 160}}, {157, {156, 158, 159}}, {158, {157}}, {159, {155, 157}}, {160, {153, 154, 156}}},
         {152, 158},
         {{16, 151}, {44, 152}, {67, 153}, {68, 154}, {69, 155}, {70, 156}, {71, 157}, {72, 158}, {73, 159}, {75, 160}}, {}},
        // 5 by day, 19 by night.
        {"Volcano", false, 161, {163, 165, 166, 168},
         {{76, {167, 77}}, {77, {165, 76}}, {162, {163, 166}}, {163, {162, 166, 168}}, {164, {165}}, {165, {164, 166, 77}}, {166, {162, 163, 165, 167}}, {167, {166, 168, 169, 76}}, {168, {163, 167, 169}}, {169, {167, 168}}},
         {162, 164},
         {{58, 161}, {59, 162}, {60, 163}, {61, 164}, {62, 165}, {63, 166}, {64, 167}, {65, 168}, {78, 76}, {79, 77}}, {}},
        // 2, by day and night the same.
        {"Forest and Hills", false, 21, {33, 34, 35, 38},
         {{32, {38, 40}}, {33, {34, 36, 37, 38}}, {34, {33, 35, 42}}, {35, {34, 36, 39, 41}}, {36, {33, 35}}, {37, {33, 40}}, {38, {32, 33, 39}}, {39, {35, 38}}, {40, {32, 37}}, {41, {35}}, {42, {34, 43}}, {43, {42}}},
         {39}, {}, {}},
        // 30 by day, 31 by night: each area ten further on. (256 leads out to 254, and nothing in.)
        {"Great Forest", false, 247, {251, 252, 254, 250},
         {{248, {249, 250}}, {249, {248, 251, 253}}, {250, {248, 251, 254}}, {251, {249, 250, 252}}, {252, {251, 253, 254}}, {253, {249, 252, 254}}, {254, {250, 252, 253, 255}}, {255, {254}}},
         {248, 253},
         {{257, 247}, {258, 248}, {259, 249}, {260, 250}, {261, 251}, {262, 252}, {263, 253}, {264, 254}, {265, 255}, {266, 256}}, {256}},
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
        if (day == m.camp || m.links.count(day) != 0 || std::find(m.others.begin(), m.others.end(), day) != m.others.end() || std::any_of(m.nights.begin(), m.nights.end(), [&](const auto &n) { return n.second == day; })) return static_cast<int>(k);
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
