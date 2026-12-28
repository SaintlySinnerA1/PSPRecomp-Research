#pragma once
// Requests out of the world (mhfu_asks.hpp) in the running game: one more card on the Village
// Elder's list, first of its level. The game draws it, asks the fee and pays as ever: until
// the gate it has a number of its own, from there on it is the village's own quest for that
// monster, with the hunters' words on the paper. PSPRECOMP_MHFU_WORLD_QUESTS=0 leaves it out.
#include <cstdint>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

// After every load of a program: the village's functions are registered anew with it.
void asks_overlay_loaded(std::uint32_t base);
void install_asks(psprecomp::Runtime &runtime);
// Once per vblank in the village, before the guild is saved: after a load, what is asked.
void asks_vblank(psprecomp::Runtime &runtime);
// Out of the gate with an accepted quest (mhfu_roam.cpp has the hook): the number underneath.
void asks_at_gate(psprecomp::GuestMemory &memory, std::uint32_t lobby);
// Its file is in memory: the words on it.
void asks_set_up(psprecomp::GuestMemory &memory);
// The quest that is on, if it is such a request (from its file until the village), else 0.
int asks_quest();

}  // namespace mhfu
