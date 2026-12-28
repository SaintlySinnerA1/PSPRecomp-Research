// What the Lower Lane's stalls sell. See mhfu_stalls.hpp.

#include "mhfu_stalls.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace mhfu {

bool stall_sells(int wares, unsigned item) {
    using Range = std::pair<unsigned, unsigned>;
    static const std::vector<Range> goods[] = {
        {{30, 30}, {161, 196}},                                                                 // herbs, mushrooms, berries, seeds
        {{57, 57}, {76, 77}, {136, 152}, {154, 154}, {156, 160}, {298, 299}, {327, 327}, {348, 348}, {357, 357}, {365, 365}},   // nets, bait, spits, flutes, fangs
        {{43, 43}, {47, 49}, {53, 55}, {161, 161}, {163, 163}, {171, 171}, {174, 174}, {229, 239}},   // meat, fish, and what goes with them
        {{7, 7}, {22, 22}, {30, 30}, {43, 43}, {47, 49}, {161, 162}, {165, 165}, {171, 171}},   // what keeps one warm on the way
        {{7, 16}, {18, 19}, {21, 22}, {24, 24}, {30, 32}, {34, 34}},                            // potions and drinks
    };
    if (wares < 0 || wares >= static_cast<int>(std::size(goods))) return false;
    return std::any_of(goods[wares].begin(), goods[wares].end(), [&](const Range &r) { return item >= r.first && item <= r.second; });
}

int stall_from(unsigned item) {
    enum { Snowy, Desert, Jungle, Swamp, Volcano, Forest };
    // One map a thing, though most grow on several: else one busy road would do for nearly all.
    static const std::map<unsigned, int> from = {
        {7, Forest}, {9, Swamp}, {11, Swamp}, {21, Snowy}, {22, Desert}, {24, Snowy}, {30, Desert},                              // by their herbs, mushrooms, ice and peppers
        {43, Snowy}, {57, Forest}, {136, Snowy}, {137, Jungle}, {138, Jungle}, {144, Swamp}, {145, Volcano}, {146, Volcano},     // meat; bugs; picks by their ore
        {148, Jungle}, {149, Jungle}, {150, Jungle},                                                                            // nets: spiderweb and ivy
        {162, Desert}, {163, Forest}, {164, Forest}, {165, Volcano}, {166, Snowy}, {167, Swamp}, {168, Snowy}, {169, Swamp}, {170, Desert}, {171, Desert},
        {177, Snowy}, {178, Swamp}, {179, Jungle}, {180, Swamp}, {182, Volcano}, {185, Jungle}, {186, Desert}, {187, Volcano}, {189, Forest}, {190, Forest}, {191, Volcano}, {194, Desert}, {195, Desert},
        {229, Jungle}, {231, Snowy}, {232, Desert}, {233, Desert}, {234, Swamp}, {235, Forest}, {236, Swamp},                     // fish
        {327, Jungle}, {348, Forest}, {357, Desert}, {365, Volcano},                                                             // horn and fangs
    };
    const auto it = from.find(item);
    return it == from.end() ? -1 : it->second;
}

std::vector<std::uint16_t> stall_stock(int wares, const std::vector<std::uint16_t> &on_offer) {
    std::vector<std::uint16_t> out;
    for (const std::uint16_t item : on_offer)
        if (stall_sells(wares, item) && std::find(out.begin(), out.end(), item) == out.end()) out.push_back(item);
    return out;
}

}  // namespace mhfu
