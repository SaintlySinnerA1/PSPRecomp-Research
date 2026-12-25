// What the Lower Lane's stalls sell. See mhfu_stalls.hpp.

#include "mhfu_stalls.hpp"

#include <algorithm>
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

std::vector<std::uint16_t> stall_stock(int wares, const std::vector<std::uint16_t> &on_offer) {
    std::vector<std::uint16_t> out;
    for (const std::uint16_t item : on_offer)
        if (stall_sells(wares, item) && std::find(out.begin(), out.end(), item) == out.end()) out.push_back(item);
    return out;
}

}  // namespace mhfu
