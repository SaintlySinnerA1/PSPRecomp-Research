#pragma once
// The hunters' goods (mhfu_market.hpp) on a stall of the Lower Lane, in the game's
// own shop list: they stand above what that stall sells, at the game's prices,
// "x2" behind the name, and cannot be bought beyond what is there. What a hunter's note
// asks for is worth twice as much in the Sell list there, as many as it asks for.
// All the lane's stalls ask what the roads from the hunting maps make of the price.

#include "mhfu_market.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

constexpr int kShelfStall = 1;   // of the lane's: the keepsakes nearest the bridge

// After every load of the village's program: its functions are hooked anew, and
// what came home since is laid out as soon as the guild is there.
void shelf_overlay_loaded(psprecomp::Runtime &rt);
void shelf_vblank(psprecomp::Runtime &rt);
// The stall's list opens: the goods go before its own. Every other shop's: stall -1.
void shelf_opens(psprecomp::Runtime &rt, std::uint32_t shop, int stall, std::vector<std::uint16_t> &stock);
// Where that list was written: the shop sells from it now, at our prices. half: what the trader
// with the big pack has at half price today.
void shelf_shown(const psprecomp::GuestMemory &m, std::uint32_t list, int stall, const std::vector<std::uint16_t> &stock, const std::vector<std::uint16_t> &half);
void shelf_memory_gone();               // the mods' memory was given back
MarketTrade shelf_closes();             // what was done there last

}  // namespace mhfu
