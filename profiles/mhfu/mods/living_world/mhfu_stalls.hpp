#pragma once
// What the Lower Lane's stalls sell. Each sells the part of what the village's
// own two sellers have that day (the store, and the trader with the big pack
// when she is in) that fits its counter: so nothing is to be had earlier or
// cheaper than in the game. Plain rules, no game memory (tests/talk_test.cpp).

#include <cstdint>
#include <vector>

namespace mhfu {

// Whether item (the game's number) lies on a counter of these wares: 0 greens,
// 1 keepsakes and gear for a trip, 2 the cook's meat and fish, 3 eggs and warm
// food, 4 drinks (lane_wares).
bool stall_sells(int wares, unsigned item);
// Those of on_offer that do, in that order, each once.
std::vector<std::uint16_t> stall_stock(int wares, const std::vector<std::uint16_t> &on_offer);

}  // namespace mhfu
