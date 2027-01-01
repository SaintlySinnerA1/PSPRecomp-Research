#pragma once
// Living World mode (2026-12-19; the owner's brief "MHFU PC: Living World
// Mod", milestone 01): a hunting map becomes several regions that share its
// scenery but keep their own state, and the hunter travels between them from
// camp. Off unless PSPRECOMP_MHFU_LIVING_WORLD=1; with it off nothing here
// touches the game.
//
// One simulation, two scales (the owner's Three Banners model): the region
// the hunter is in runs in the game itself; the others are records that the
// world module keeps and puts back into the game on arrival.

#include "game_adapter.hpp"
#include "mhfu_ecology.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mhfu {

// What the adapter knows this vblank, for the world module.
struct WorldFrame {
    psprecomp::GuestMemory *memory{nullptr};
    bool hunt{false};             // a quest's field is running (game_task)
    bool menu_open{false};        // a game menu or dialogue is up
    int area{-1};                 // the hunter's area (stage numbering), -1 unknown
    std::uint32_t hunter{0u};     // hunter object, 0 if none
    std::vector<std::uint32_t> monsters;  // live monster objects
    std::vector<std::uint32_t> captured;  // those of them the player has caught
    // Moves the hunter (all three position copies); false if it could not.
    bool (*teleport)(float x, float y, float z){nullptr};
    // The area's collision; `revision` changes with the mesh. False if none.
    bool (*collision)(std::vector<host::CollisionTriangle> &out, std::uint64_t &revision){nullptr};
    // Its exits and spots, as the adapter reads them.
    bool (*landmarks)(std::vector<host::Landmark> &out){nullptr};
};

bool world_enabled();
// Which of the listed monsters are caught: asleep for good, their health left,
// still in the list. Once per vblank. PSPRECOMP_MHFU_CAPTURES=0 (a control):
// none, ever, and the guild's hunters strike on as it falls asleep.
bool captures_on();
std::vector<std::uint32_t> captured_monsters(psprecomp::GuestMemory &m, const std::vector<std::uint32_t> &monsters);
// Where the mode keeps its own saves (SAVEDATA/LivingWorld, beside the game's).
std::filesystem::path world_save_folder();
// Which of its map's regions the hunter is in (0 the first, and at home), and all the health of the
// animal that is this monster in the game now (0: not one of the regions').
int world_region();
// The kinds of large monsters living in the first region of a map (hunt_maps()), and
// those that died there with none come since.
void world_kinds(int map, std::vector<int> &alive, std::vector<int> &dead);
// ---- The village's hunters hunt these same animals (mhfu_ecology.hpp). PSPRECOMP_MHFU_WORLD_HUNTED=0 (a control):
// each hunt of theirs has a monster of its own, and nothing out there changes by it. `play`: the guild's time.
bool world_hunted_on();
int world_prey(int map, int kind, long long play);
// The end of a hunt of theirs (GuildWild::Over).
void world_hunted(int map, int kind, bool won, int health, bool in_game, bool helped, long long play);
void world_play(long long play);
// None of that kind is there for a quest: the last one died, and not by the village's hunters, whose Guild would send for nobody then.
bool world_quest_gone(int map, int kind);
// What is known to live on a map and what is gone, without the kinds of which there is news to come.
std::vector<WildKnown> world_known(int map, const std::set<int> &untold);
std::string world_kind_name(int kind);   // "" unknown
// What the village can say of them. PSPRECOMP_MHFU_WORLD_WORDS=0 (a control): nothing.
std::vector<WildWord> world_words();
// A monster with this area is one the world keeps out of the field.
bool world_out_of_field(int area);
// The village's hunters are at this one too, and may be when the player has gone.
// Returns which animal it is, 0 if none of the world's.
int world_shared(std::uint32_t monster);
int world_animal(std::uint32_t monster);
int world_monster_max(std::uint32_t monster);
// The monsters' part of a character's world (mhfu_slots.hpp). world_take: a character
// begins, with this text or, without one, with regions nobody has seen. `from`: for the log.
std::string world_save_text();
bool world_can_read(const std::string &text);
void world_take(const std::string *text, const std::string &from);
// Once per vblank, after the adapter's own work. Draws the world's on-screen
// parts (region banner, travel menu, inspector) into the mod HUD.
void world_vblank(const WorldFrame &frame);

}  // namespace mhfu
