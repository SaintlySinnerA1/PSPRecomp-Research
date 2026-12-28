#pragma once
// Requests out of the world (plain records and rules, no game memory; tests/asks_test.cpp;
// the game's side is mhfu_asks_host.cpp). A party that lost a hunt and told the Elder may ask
// for help: then his list has one card more, "the one that beat us". Underneath is the
// village's own quest for that monster in that place, one the player has done before.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace mhfu {

struct Guild;
struct GuildParty;

namespace asking {
constexpr int kFor = 150 * 60;       // after the last loss to it nobody asks any more (as long as a road is shut)
constexpr int kBetween = 90 * 60;    // from the end of one request to the next
constexpr int kThanked = 2 * 3600;   // so long they speak of it when the player brought it down
}  // namespace asking

struct AskLoss {
    int map{0}, target{-1}, party{0};
    long long at{0};                    // when the hunt was lost
    bool cost{false};                   // one of them will not hunt again
};
struct AskDone { int map{0}, target{-1}, party{0}; long long at{0}; };
struct Asks {
    bool on{false};                     // PSPRECOMP_MHFU_WORLD_QUESTS; not saved
    bool shown{false};                  // the open one is on this character's list; not saved
    std::vector<AskLoss> heard;         // low rank, told, nobody has won there since: one for each pair
    std::array<long long, 6> won_at{-1, -1, -1, -1, -1, -1};   // the last hunt won there, by a party (as told) or the player; by hunt_maps(), the first six: the Elder has no quest in the Great Forest
    AskLoss open;                       // target -1: none
    int last_map{-1}, last_target{-1};  // of the one before: not the same twice in a row
    long long over_at{-1};              // when that ended, -1 never
    AskDone done;                       // the last one the player brought down; target -1 none
    bool theirs{true};                  // that was this character, or one who could have; not saved
};

// The village's quest for a monster (its number in guild_targets()) in a place, 0 none.
int ask_quest(int map, int target);
// The Elder hears how a hunt went that ended at `at`; `cost`: somebody is lost to the party by it. True: they have done what was asked for themselves.
bool ask_told(Guild &g, const GuildParty &p, long long at, bool cost);
// The village is loaded: an old request goes, a new one may come. may(quest): this character
// has done it, and there is such a monster there. True: something changed.
bool ask_lay_out(Guild &g, const std::function<bool(int quest)> &may);
// What the player brought down there, by kind, a party's own left out. True: that was
// what they had asked for.
bool ask_fell(Guild &g, int map, const std::map<int, int> &fell);
// The request's quest is cleared, whoever did it.
void ask_cleared(Guild &g, int quest);
struct AskWords { std::string title, words, client; };
AskWords ask_words(const Guild &g);
std::string ask_write(const Guild &g);
void ask_read(const std::string &tag, const std::string &line, Guild &g);

}  // namespace mhfu
