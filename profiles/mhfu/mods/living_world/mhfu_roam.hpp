#pragma once
// Roaming: a hunting map walked with no quest to do, and home again with what
// was found there.
//
// The way out is the village's gate: with no quest accepted it did nothing, now
// it asks where to (mhfu_roam_page.hpp) and leads there. Underneath runs one of the
// village's own quests there, the gathering one or one that
// brings a large monster that is about, changed as it is set up: no goal, a program
// that waits for ever, a clock kept from running out, fainting free of charge, and
// its own words. Home is by the menu's "Abandon Quest" (it reads
// "Return Home" then), which would put pouch, money and points back to how they
// were: just before it does, the copies it puts back are made anew. Such a trip
// is no abandoned quest either: it is not counted or put in the hunting log, and what
// was slain goes on the hunter's records.
#include <cstdint>
#include <set>
#include <vector>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

void install_roam_hooks(psprecomp::Runtime &runtime);
// After every load of a program: the village's functions are registered anew with it.
void roam_overlay_loaded(std::uint32_t base);
// Once per vblank. `hunt`: a quest's field is there; `hunter`: 0 if none.
void roam_vblank(psprecomp::GuestMemory &memory, bool hunt, std::uint32_t hunter, const std::vector<std::uint32_t> &monsters, unsigned long long vblank);
// The gate's page; once per vblank, once what is drawn over the picture may be added to.
void roam_gate_vblank(psprecomp::GuestMemory &memory, bool hunt, std::uint32_t hunter);
// The gate's way out is ours, and our words are for this language, alone.
bool roam_gate_holds(const psprecomp::GuestMemory &memory);
std::uint32_t roam_language(const psprecomp::GuestMemory &memory);   // 8 none
// The player has cleared that quest of the village's.
bool village_quest_done(const psprecomp::GuestMemory &memory, std::uint16_t quest);
// The hunting maps this character can walk to, in hunt_maps(): the first one, and where a quest of the village's was done.
std::set<int> roam_known_maps(const psprecomp::GuestMemory &memory);
// This trip is one of those (from its first moment in the field until the village).
bool roaming();
// The last one that was given up was such a trip, and what was found on it is kept; until the next quest begins.
bool roam_kept();

} // namespace mhfu
