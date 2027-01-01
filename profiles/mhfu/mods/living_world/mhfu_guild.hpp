#pragma once
// Living World, milestone 04, first part (the owner's design, 2026-12-22):
// the village's hunters live in the background. They take quests, hunt, win
// or lose, earn, buy gear and get hurt whether or not anyone looks; Pokke
// shows what came of it after the next load. Plain records and rules, no
// game memory, so all of it runs in a test (profiles/mhfu/tests/guild_test.cpp).
//
// Time is play time: seconds in the village, the Guild Hall or on a quest.
// Nothing happens while the game is off. Everything runs on a fixed 10 s
// tick, so the same time in one step or in a thousand gives the same guild.
//
// A hunt is played out as one goes: the party walks to the monster, fights
// it, loses it when it moves to a neighbouring area (the maps' own links),
// follows; whoever goes down is carted to camp, the third cart or the fiftieth
// minute ends it. How long it takes and how it ends come out of the hunters'
// skill, weapons and armour against the monster.
//
// The monsters, their species numbers and the maps are the game's. How strong
// each is here (level, work) is this mod's own measure, not the game's HP.

#include "mhfu_market.hpp"
#include "mhfu_asks.hpp"
#include "mhfu_errand.hpp"
#include "mhfu_pack.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mhfu {

namespace guild {
constexpr int kTick = 10;
constexpr int kFull = 1000;               // a hunter's health, a monster's
constexpr int kTimeLimit = 50 * 60;
constexpr int kCarts = 3;
constexpr int kPotions = 10;
constexpr int kRestLeast = 120, kRestMost = 360;   // at home between quests
constexpr int kNewsFor = 600;             // back, unseen: this long the Elder has not heard yet
constexpr int kMetFor = 20;               // seconds beside each other before it counts as having met
constexpr int kHelp = 100;                // a tenth of the monster's health is help
constexpr int kLaidUp = 900;              // hurt badly: not seen for this long
constexpr int kRankLevels = 10;           // gear levels to a rank: 0-9 low, 10-19 high, 20-29 G
constexpr int kTopLevel = 3 * kRankLevels - 1;
constexpr int kPacking = 900;             // between saying it leaves Pokke and leaving
constexpr int kGapLeast = 3600, kGapMost = 3 * 3600;   // how long a place stays empty
constexpr int kMourned = 6 * 3600;        // so long people speak of one who is gone
constexpr std::size_t kGoneKept = 200;    // in the guild's list; the oldest go first
}  // namespace guild

// What the player did when they met on a hunt (the owner's design: the
// background sees whether the player helps, watches or goes).
enum class Company { None, Watched, Helped, Left };

constexpr int kGuildMonsters = 17, kFirstMonsters = 6;   // in guild_targets(); the first of them, before 2026-12-26

// What a hunter remembers of its last hunt, to talk about (mhfu_talk.hpp).
struct GuildMemory {
    int target{-1};
    bool won{false};
    int minutes{0};
    int fell{0};             // how often it was carted itself
    long long at{0};         // when it was over
    Company player{Company::None};
    bool caught{false};      // won, and the player caught it: not slain
    int map{-1};             // where that was, in hunt_maps()
};

// How a hunter's days in Pokke end (the owner, 2026-12-23: "we could make them
// die", and "follow the lore of this village"). The game's own: a small village
// guarded by skilled hunters, who come for fame and fortune in the Snowy
// Mountains; its last hunter lives there still, retired by an injury. So one
// may die, or never hunt again; who has made a name moves on to a bigger town.
// Their number never grows: a beginner comes only when a place is free.
enum class Fate { None, Died, Invalid, Moved };

struct GuildHunter {
    int id{0};
    std::string name;        // one word, no two alike among those the guild has on its list
    int party{0};
    bool female{false};
    std::uint32_t look{0};   // which of the sets of its level it wears
    int skill{20};           // 0 to 100
    int weapon{0}, armour{0};  // gear levels, 0 to kTopLevel
    int money{0};
    int health{guild::kFull};
    int potions{guild::kPotions};
    long long back_at{0};    // in a hunt: carted, in the fight again from then on
    long long hurt_until{0}; // laid up at home until then
    bool along{false};       // went on the party's hunt (hurt ones stay behind)
    int won{0}, lost{0}, carts{0};
    int fell{0};             // carted in the hunt going on
    GuildMemory last;
    long long set_at{-1}, weapon_at{-1};   // when it last bought either, -1 never
    int set_price{0}, weapon_price{0};
    // The owner's design (2026-12-23): most wear what a shop could sell; a
    // monster's armour takes that monster's materials. Kills it has parts of,
    // by target * 3 + rank, and the one such set it owns (-1 none).
    std::array<int, 3 * kGuildMonsters> parts{};
    int set{-1};
    Fate fate{Fate::None};   // decided; it is gone once the Elder has heard (Moved: once packed, unseen)
    long long came{-1};      // when it came to Pokke, -1 from before
    int change{0};           // zenny beside the coins, under a hundred
    long long guild_paid{-1};   // when the Guild last paid for what it took along, -1 never
    int slain{0};            // monsters its hunts brought down (captures are not among them)
    int best{-1};            // the hardest of them, target * 3 + rank, -1 none
};

// One who is no more among them.
struct GuildGone {
    int id{0}, party{0};
    std::string name;
    bool female{false};
    Fate how{Fate::None};
    long long at{0};
    int target{-1}, won{0}, armour{0};   // what it was after last
    int slain{0}, best{-1};
};

// What a hunter has on: the set's name as the game's chest pieces have it
// ("Mafumofu", "Hunter's", "Khezu"), its rank, and whether it is cut for a gunner.
// `head`: whose helmet ("" the set's own, "-" none: the hair shows).
struct GuildOutfit { std::string name; int rank{0}; bool gunner{false}; std::string head; };
// Its own way with helmets, for as long as it lives (the owner, 2026-12-23:
// "something that would give them personalities"): its set's, another plain
// one, or none in town; out on a hunt that one wears its set's.
std::string guild_head(std::uint32_t look, int level, bool monster_set, bool snow, bool town);
int guild_hair(std::uint32_t look, int hairs);   // which hair, 0 to hairs - 1

enum class PartyState { Home, Out, Back };   // Back: returned, the news not told yet

struct GuildHunt {
    int target{-1};          // in guild_targets()
    int rank{0};             // 0 low, 1 high, 2 G
    int area{-1};            // stage number, where the monster is
    int health{0};           // the monster's, of kFull
    int left{0};             // what a tick's work left over (thousandths)
    long long started{0};
    long long found_at{0};   // the party is with it from then on
    long long moves_at{0};
    int carts{0};
    // Who runs it. Not saved: a game closed in between leaves the hunt to the
    // background, from where it stood.
    enum class By { Guild, Both, Field };   // Both: the game has the monster (its health and area), the party is out of sight
    By by{By::Guild};                       // Field: the party is before the player (mhfu_field.cpp)
    int beside{0};           // seconds the player was there while they fought it
    int helped{0};           // what the player took off it, of kFull
    bool player_here{false}; // now; not saved
};

struct GuildParty {
    int id{0};
    PartyState state{PartyState::Home};
    long long due{0};        // Home: sets off; Back: the news is old
    GuildHunt hunt;          // Out: the one going on; else the last one
    bool won{false};         // of the last one
    bool caught{false};      // and by a capture, the player's
    long long opening{0};    // a place is free: when a beginner may take it, 0 none
    long long seen_until{0}; // at home before the player's eyes (the Guild Hall): nobody goes before then; not saved
};

// What the game asks and pays, out of its tables (mhfu_shelf.cpp): with it hunters pay for
// what they take along and sell what they carve. Without, a hunt costs nothing and the
// Guild's fee is all there is, as before 2026-12-26.
struct GuildPrices {
    int potion{0}, whetstone{0}, hot{0}, cool{0};
    struct Body { int carves{0}; std::vector<std::pair<int, int>> pays; };   // percent, zenny
    std::map<int, Body> bodies;   // by target * 3 + rank
};
// Every zenny that came to the hunters and went, since the program started (tests, the log).
struct GuildBooks { long long came{0}, fees{0}, carves{0}, sales{0}, supplies{0}, gear{0}, notes{0}, counter{0}, left{0}, helped{0}; };

// The animals out there (mhfu_ecology.hpp): with it a party goes after one that is there, as it is, and what
// comes of the hunt is the animal's fate too. Empty: each hunt has a monster of its own, as before 2027.
struct GuildWild {
    std::function<int(int map, int kind)> prey;   // its health, of kFull; 0: none of that kind there now
    struct Over {             // a hunt is over
        int map{0}, kind{0};
        bool won{false};
        int health{0};        // what it has left
        bool in_game{false};  // the party was before the player, or the game had its monster
        bool helped{false};   // the player had a hand in it
    };
    std::function<void(const Over &)> over;
};

struct Guild {
    long long time{0};
    std::uint32_t dice{0x4755494Cu};
    std::vector<GuildHunter> hunters;
    std::vector<GuildParty> parties;
    std::vector<GuildGone> gone;     // the last kGoneKept, oldest first
    std::array<int, 4> ended{};      // by Fate, all of them
    bool lives{true};                // false: nobody ever goes (a control; not saved)
    bool more{true};                 // false: every monster only on its first map (a control; not saved)
    Market market;                   // what they sell (mhfu_market.hpp)
    Packs packs;                     // what they had to leave (mhfu_pack.hpp)
    Asks asks;                       // what they ask the player for (mhfu_asks.hpp)
    Errands errands;                 // and what the lane's keepers do (mhfu_errand.hpp)
    GuildPrices prices;              // empty: a hunt costs nothing (a control, and before the first village); not saved
    GuildBooks books;                // not saved
    GuildWild wild;                  // not saved
};

struct GuildTarget {
    const char *name, *brief, *armour;   // brief: for the Guild's list; armour: its set's name, as on the game's chest pieces
    int kind;        // the game's species number
    std::vector<int> maps;   // where it lives, in hunt_maps() (mhfu_maps.hpp)
    int level;       // within a rank
    int work;        // minutes for one even hunter
    const char *advice;   // what hunters say of it: the game's own monster behaves so
    int least{0};         // the lowest rank the game has it at: 1 high
};
const std::vector<int> &large_kinds();             // the game's own list of the large monsters (0x0886D644)
bool large_kind(int kind);
const std::vector<GuildTarget> &guild_targets();   // the save has their numbers: new ones only at the end
std::string guild_a(const std::string &name);      // "a Khezu", "an Iodrome"
const char *guild_map_name(int map);

// The guild's list of its hunters: who is here first, the best on top, then
// who is gone, the latest first.
struct GuildEntry {
    std::string name;
    int rank{0};             // 0 low, 1 high, 2 G: as it is, or was
    int slain{0}, best{-1};
    Fate fate{Fate::None};   // as the Elder knows it
    enum class Now { Here, Hunting, LaidUp, Gone } now{Now::Here};
    int last{-1};            // what it hunted last: what a dead one fell to
};
std::vector<GuildEntry> guild_list(const Guild &g);
// A hunter passing through: never one of the names on that list.
std::string guild_visitor_name(std::uint32_t look, bool female);

using GuildNote = std::function<void(const std::string &text)>;

// The first guild: a party for each size.
void guild_found(Guild &g, std::uint32_t seed, const std::vector<int> &sizes);
// Lets `seconds` pass. watched: the village is on screen, so parties leave
// and tell their news there (guild_set_off, guild_told), not by themselves.
void guild_pass(Guild &g, int seconds, bool watched, const GuildNote &note);
// A party at home goes out on a quest now. False if it cannot.
bool guild_set_off(Guild &g, int party, const GuildNote &note);
// What a hunter does to its party's monster in a second, of kFull, on average.
double guild_might(const GuildHunter &h, const GuildHunt &hunt);
// A blow from the monster, `force` in percent of a usual one. True if it went
// down for good (carted; the third cart ends the hunt).
bool guild_hurt(Guild &g, int hunter, int force, const GuildNote &note);
// The hunt ends here and now: the game says so, not the dice.
// `caught`: a win by the player's capture, which is help whatever it took off.
void guild_end(Guild &g, int party, bool won, const char *how, const GuildNote &note, bool caught = false);
// The game no longer has the hunt: the background goes on from here.
void guild_release(Guild &g, int party);
// A party that is back has told the Elder.
void guild_told(Guild &g, int party);
Company guild_company(const GuildHunt &hunt);   // as it stands now
bool guild_fit(const Guild &g, const GuildHunter &h);
bool guild_laid_up(const Guild &g, const GuildHunter &h);   // hurt, and will be well again
// A party's hunt is lost and this hunter with it (tests).
bool guild_lose(Guild &g, int hunter, Fate how, const GuildNote &note);
int guild_rank(const GuildHunter &h);   // by its armour
bool guild_wants_sets(const GuildHunter &h);   // saves for a monster's armour, and sells nothing
// Whether the armour of that target and rank is on its way: some of the kills it
// takes, not all, and better than what it has. `untold`: one kill fewer of these.
bool guild_saves_for(const GuildHunter &h, int from, int untold = -1);
// The target and rank of a win the Elder has not heard of yet, or the player's capture; -1 none.
int guild_untold(const Guild &g, const GuildHunter &h);
int guild_price(const GuildHunter &h);  // of what it buys next
bool guild_trades(const Guild &g);      // they live by the game's prices
long long guild_purse(const GuildHunter &h);   // in zenny
void guild_pay(GuildHunter &h, long long zenny);   // to it, or from it
// What it takes along for that map, over what it still has: potions, a whetstone for a blade, a drink against cold or heat.
int guild_supplies(const Guild &g, const GuildHunter &h, int map);
int guild_weapon(const GuildHunter &h);  // its class, the game's number (10 a bow, 1 and 5 bowguns)
// By where it goes: most wear Pokke's own Mafumofu in the snow; in the desert
// Leather, Chain or Hunter's. Who has a monster's set wears that anywhere.
GuildOutfit guild_outfit(const GuildHunter &h, bool snow, bool town = false);
int guild_hunt_map(const GuildHunt &h);   // the map it is on, in hunt_maps()
std::string guild_place(const GuildMemory &last);   // where a remembered hunt was
std::string guild_hunt_text(const GuildHunt &h);   // "a high rank Khezu in the Snowy Mountains"

// The save, one record a line.
std::string guild_write(const Guild &g);
bool guild_read(const std::string &text, Guild &g);

}  // namespace mhfu
