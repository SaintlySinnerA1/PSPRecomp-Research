#pragma once
// Living World, milestone 03: what happens in the regions while the hunter
// is not there to see it. Plain records and rules, no game memory, so the
// whole of it runs in a test (profiles/mhfu/tests/ecology_test.cpp).
//
// Time is expedition time: seconds of the quest clock, added up over every
// quest. Nothing happens while the game is off or the hunter is in town.
//
// The rules, each on a fixed 10 s tick, so the same time passed in one step
// or in a thousand gives the same world:
//   - a wounded large monster heals once the hunter has been gone a while;
//   - large monsters move between areas, only to places where their own kind
//     has been seen standing (learned from the game, never guessed);
//   - two of them in one area fight until one has had enough and leaves;
//   - they feed on the herds in their area;
//   - herds grow back towards the size the game gives them, slowly, and an
//     emptied area is found again by others after longer;
//   - a dead large monster is replaced by a newcomer after longer still.
// What the hunter could be looking at is left to the game: the large monsters
// of the region he is in that this quest brought, and the herds of the area he is in.

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mhfu {

struct Individual {
    int id{0};
    int kind{0};
    int hp{0}, max_hp{0};
    int area{-1};
    float pos[3]{};
    bool alive{true};
    long long died{-1};       // expedition time, -1 not known
    long long next_move{-1};  // when it goes somewhere else, -1 not decided
    long long fed{-1};        // when it last fed, -1 never
    long long came{-1};       // when it took a dead one's place, -1 always there
    bool shared{false};       // the village's hunters were at it when the player last saw it: how it is now, only they know
};

struct Herd {
    int count{0};
    int most{0};          // as many as the game puts there: it grows back to this
    long long since{0};   // the last change
};

struct Region {
    const char *key{""};
    const char *name{""};
    int map{0};           // in hunt_maps()
    std::vector<Individual> roster;
    std::map<int, int> slain;  // small monsters by kind
    std::set<int> areas;
    int visits{0};
    // Small monsters living here, by (area, kind). Set by the first count of
    // an area, lowered by kills; the game's spawns beyond it are kept out of
    // the field.
    std::map<std::pair<int, int>, Herd> population;
    long long left_at{-1};  // when the hunter last left, -1 never here
};

struct Spot {  // a place a large monster of this kind has stood
    int kind{0}, area{-1};
    float pos[3]{};
};

struct Ecology {
    long long time{0};          // expedition seconds, all quests
    std::uint32_t dice{0x4D484655u};
    std::vector<Spot> spots;
};

namespace ecology {
constexpr int kTick = 10;
constexpr int kRest = 120;             // left alone this long before it heals
constexpr int kHealEvery = 60, kHealPercent = 5;
constexpr int kStayLeast = 180, kStayMost = 420;
constexpr int kFeedEvery = 600;
constexpr int kGrowEvery = 300;        // a herd: one more
constexpr int kReturnAfter = 900;      // an emptied area: the first one back
constexpr int kNewcomerAfter = 1800;   // after a large monster's death
constexpr int kFightEvery = 60, kFightPercent = 4, kFleePercent = 40;
}  // namespace ecology

struct EcologyView {
    int region{-1};  // the hunter's region and area; -1: nowhere
    int area{-1};
    std::set<int> in_game{};  // the large monsters of that region the game has: it moves them itself
};

// loud: worth a line in the journal; otherwise only of use in a log.
using EcologyNote = std::function<void(const std::string &text, bool loud)>;
// Whether a monster can go from one area to the other (day and night are
// different area numbers for the same places).
using SameMap = std::function<bool(int from, int to)>;

// Lets `seconds` of expedition time pass.
void ecology_pass(Ecology &eco, std::vector<Region> &regions, int &next_id, int seconds, const EcologyView &view,
                  const SameMap &same_map, const std::function<std::string(int kind)> &name, const EcologyNote &note);

// What people can say of the large monsters, newest first: gone with none come since, come
// of late in a dead one's place, or hurt (60% of its health or less). One for each kind and map.
struct WildWord {
    enum class What { Gone, Came, Hurt } what{What::Gone};
    int map{0}, kind{0};
    std::string name;
    long long at{0};          // of it, in expedition time; the hurt ones: when the hunter left them
};
std::vector<WildWord> ecology_words(const Ecology &eco, const std::vector<Region> &regions, const std::function<std::string(int kind)> &name);

// A large monster of this kind has been seen standing here.
void ecology_learn(Ecology &eco, int kind, int area, const float pos[3]);

}  // namespace mhfu
