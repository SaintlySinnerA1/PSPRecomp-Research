#pragma once
// Errands of the Lower Lane's keepers (plain records and rules, no game memory;
// tests/errand_test.cpp; the game's side is mhfu_shelf.cpp). No wagon came from a hunting map
// of late: then one of them may be out of something that lies about there, and asks the player
// for a few. It pays three times what a shop does, and whoever brought it all buys a little
// cheaper there for a while. No monster needed: only things that no shop sells, picked up or
// mined on the village's own gathering quest there.
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace mhfu {

struct Guild;

namespace errand {
constexpr int kFor = 4 * 3600;       // so long one stays, in play
constexpr int kBetween = 60 * 60;    // from the end of one to the next
constexpr int kPays = 3;             // times what a shop gives
constexpr int kLeast = 40;           // zenny a piece, at least
constexpr int kFriendFor = 150 * 60; // so long the keeper is grateful (as long as a road stays busy)
constexpr int kFriendOff = 10;       // percent
}  // namespace errand

struct ErrandGood {
    int item;                        // the game's number
    int wares;                       // whose: lane_wares()
    std::set<int> maps;              // in hunt_maps(): where a beginner finds enough of it
    bool pick;                       // it takes a pickaxe
    const char *one, *many, *why;
};
const std::vector<ErrandGood> &errand_goods();
const ErrandGood *errand_good(int item, int wares = -1);
std::string errand_sign(int stall);    // "Egg stall, lane": the same, short enough for the hall's paper
const char *errand_stall(int stall);   // "the egg stall on the lane": which of the eight, some sell the same

struct Errand { int stall{-1}, wares{0}, map{0}, item{0}, asked{0}, left{0}, each{0}; long long at{0}; };   // stall -1: none
struct ErrandDone { int stall{-1}, map{0}, item{0}; long long at{0}; };
struct Errands {
    bool on{false};                  // PSPRECOMP_MHFU_ERRANDS; not saved
    Errand open;
    std::vector<ErrandDone> done;    // those the player did of late, the latest last, one a stall
    int last_item{0};                // of the one before: not the same twice in a row
    long long over_at{-1};           // when that ended, -1 never
};

// The village is loaded, and the roads are settled (market_lay_out): an old errand goes, a new
// one may come. wares: of each stall, by its number, below 0 no errands there; sells: what a
// shop gives for the things, only those a note may ask for; places: the maps this character
// can go to. True: something changed.
bool errand_lay_out(Guild &g, const std::vector<int> &wares, const std::map<int, int> &sells, const std::set<int> &places);
// How many of that the stall still wants, at `each` zenny.
int errand_wants(const Guild &g, int stall, int item, int *each = nullptr);
// The player sold it that. The number it took.
int errand_bring(Guild &g, int stall, int item, int number);
// Percent off that keeper's own wares, for who helped.
int errand_off(const Guild &g, int stall);
const ErrandDone *errand_thanks(const Guild &g, int stall);   // for what; null: none
std::string errand_write(const Guild &g);
void errand_read(const std::string &tag, const std::string &line, Guild &g);

}  // namespace mhfu
