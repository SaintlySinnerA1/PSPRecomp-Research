#pragma once
// Hunter bodies of our own: an armoured hunter built by the game's own code
// from its own files, any number of them, beside the player's and never in a
// party slot. The village's hunters wear them (mhfu_village.cpp), and hunters
// met on a quest are such bodies (mhfu_field.cpp). How they are built:
// LEARNINGS.md, 2026-12-19, "NPC hunters in real armour".

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

// ---- Calls into the game -------------------------------------------------
// Runs one compiled body, and stops at a call into another unit.
bool call_guest(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args, std::uint32_t *v0 = nullptr);
// Through the dispatcher: the function may call any other. Gives v0.
std::uint32_t call_game(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args);
// The same with float arguments (f12 onwards).
std::uint32_t call_game_f(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args, std::initializer_list<float> fargs);

// ---- The armour ----------------------------------------------------------
struct ArmourSet { std::array<int, 6> model{}; int chest = 0; std::uint32_t hair = 0u; };   // chest: that piece's place in its table; hair: its colour, 0xBBGGRR (0: as the file has it, grey)
// Finds the game's sets in its armour tables, once.
void scan_armour(const psprecomp::GuestMemory &m);
// The complete sets of a sex and rank (0 low, 1 high, 2 G), by rarity.
const std::vector<ArmourSet> &armour_sets(bool female, int tier);
// The set of that name ("Khezu", "Hunter's") made for that rank, or the nearest
// there is below; for a gunner the lighter cut. Null: no such set.
const ArmourSet *set_called(bool female, const std::string &name, int rank, bool gunner);
// That set with the hunter's own head on it (guild_head).
constexpr int kHairs = 20;
ArmourSet with_head(const ArmourSet &set, bool female, const std::string &head, int rank, bool gunner, std::uint32_t look);
std::uint32_t hair_colour_in_turn(std::uint32_t turn);   // for those with no look of their own; nine turns in a row have nine colours, none grey
// The name of an armour piece (part 0 legs, 2 head, 3 chest, 4 arms, 5 waist).
std::string armour_name(const psprecomp::GuestMemory &m, int part, int index);

// ---- Bodies --------------------------------------------------------------
constexpr std::uint32_t kMotionData = 0x088D6108u;     // (object, id): the motion
constexpr std::uint32_t kPlayChannel = 0x0886574Cu;    // (object, id, motion, channel)
constexpr std::uint32_t kBlendChannel = 0x08865810u;   // the same, cross-faded over f12 frames
constexpr std::uint32_t kComposeBones = 0x088640F8u;   // (motion block, matrix; f12-f14 scale)

struct HunterBody {
    std::uint32_t obj = 0u;
    std::uint32_t motion[2] = {0u, 0u};      // the ids it plays (0: to be set)
    std::uint32_t rest = 0u;                 // its weapon's record (+0x7F4), once looked up
    std::vector<std::uint32_t> memory;       // mod memory it holds
};
// A weapon in its hand or on its back: its class (the game's, 0 to 10: 4 sword
// and shield, 10 bow) and its model, with the class's own motions (from 1000).
// `carried`: only ever on its back (in the village), so without those motions.
struct Arms { int kind = -1; int model = 0; bool carried = false; };
// About 190 KB of mod memory each, 130 KB more with a weapon. False if it
// cannot be built.
bool build_body(psprecomp::Runtime &rt, const ArmourSet &set, bool female, HunterBody &body, const Arms &arms = {});
// The weapons of a class by rarity (0 = Rare 1): their models.
const std::vector<int> &weapons_of(const psprecomp::GuestMemory &m, int kind, int rarity);
// One of that class for a weapon of that level (mhfu_guild.hpp), by the hunter's taste.
Arms arms_of(const psprecomp::GuestMemory &m, int kind, int level, std::uint32_t look);
// In the game's list of hunters: updated and drawn.
void link_body(psprecomp::GuestMemory &m, std::uint32_t obj);
// On a quest, every vblank after its motion is set: where its weapon is, by the
// player's own rule (the motion and how far it is in it; the drawn bit, +0x410).
// `strikes`: it is swinging or shooting. True: in the hand; false: on the back.
bool carry_weapon(psprecomp::Runtime &rt, HunterBody &body, int motion, bool strikes);
void unlink_body(psprecomp::GuestMemory &m, std::uint32_t obj);

// A hunt's motions have no walk, only the crouched one. The village has (2, and
// 102 for the upper body): kept in mod memory when first seen there, for the
// hunters met on a map. `obj`: a body in the village.
void keep_walk(psprecomp::Runtime &rt, std::uint32_t obj);
std::uint32_t kept_walk(std::uint32_t channel);   // 0: none yet

// The hooks bodies need: the game's allocations go into mod memory while one is
// built, and nothing of mod memory goes back to the game's heap. At start-up;
// calling it again is harmless.
bool install_body_hooks(psprecomp::Runtime &rt);
bool bodies_ready();
// Called right before the game frees every object (leaving the lobby or a
// quest): bodies leave the lists then.
void before_objects_are_freed(void (*what)(psprecomp::GuestMemory &));
// While `when` says so, the village people's own parts come from mod memory too.
void people_from_mod_memory(bool (*when)());
std::size_t free_people_memory();   // how many blocks were left

}  // namespace mhfu
