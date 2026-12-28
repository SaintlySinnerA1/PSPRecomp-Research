#pragma once
// What the village's hunters bring home and sell: a few hides and scales, on one
// counter of the Lower Lane, at the game's own prices (mhfu_shelf.cpp). The things
// come from hunts that were won, out of the game's own carve lists, and what the
// player pays goes to who brought them. The village's own shops stay as they are.
// Plain records and rules, no game memory (tests/market_test.cpp).

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mhfu {

struct Guild;
struct GuildHunter;

namespace market {
constexpr std::size_t kKinds = 6;       // of hunters' goods on the counter
constexpr int kPieces = 2;              // of a kind
constexpr std::size_t kSmallKinds = 2;  // beside them: what any hunt brings
constexpr int kSmallEvery = 1800;       // seconds until a small thing that was sold is replaced
constexpr int kLeastShare = 15;         // percent of a body's list: no rarities
constexpr int kMostRarity = 3, kMostPrice = 10000;
constexpr int kThanked = 2 * 3600;      // so long a hunter speaks of a sale
constexpr std::size_t kNotes = 24;      // hunts not yet laid out; the oldest go first
constexpr int kZennyPerCoin = 100;      // the hunters' money is counted in hundreds
}  // namespace market

// A won hunt a thing came home from. from: target * 3 + rank, as in GuildHunter::parts.
struct MarketNote { int hunter{0}, from{0}, map{-1}; long long time{0}; };
// A piece on the counter. from -1: a small thing.
struct MarketLot { int item{0}, hunter{0}, from{-1}, map{-1}; long long time{0}; };
struct MarketSale { int hunter{0}, item{0}, number{0}, zenny{0}; long long time{0}; };

struct Market {
    bool on{false};          // PSPRECOMP_MHFU_MARKET=0 (a control) or no game: nothing is noted; not saved
    bool opened{false};
    std::uint32_t dice{0x4D41524Bu};   // its own: the hunts are the same with and without it
    long long small_at{0};   // when small things were laid out last
    std::vector<MarketNote> notes;
    std::vector<MarketLot> lots;       // the oldest first
    std::vector<MarketSale> sold;      // of late, the oldest first
    std::map<int, std::string> names;  // the game's names of what lies there; not saved
    std::set<int> shown;               // what this player gets to see of it; not saved
};

// Out of the game's tables: what may lie there, and what a body gives.
struct MarketGoods {
    std::map<int, int> price;          // of every allowed thing
    std::map<int, std::vector<std::pair<int, int>>> carves;   // by from: percent, item
    std::vector<int> small;
};
// Whether a thing may lie there at all; share: percent of the list it is in.
bool market_allows(int share, int rarity, int flags, int price, bool in_a_shop);

// h is home from its hunt (h.last) of that rank: if it was won it sells its share; who saves
// for a monster's armour does not, and one the player caught goes to the Guild.
void market_note(Guild &g, const GuildHunter &h, int rank);
// The village is loaded: what came home since is laid out. True if anything changed.
bool market_lay_out(Guild &g, const MarketGoods &goods);
int market_left(const Guild &g, int item);
std::vector<int> market_items(const Guild &g);   // what lies there, the newest kind first
// The player bought: the oldest pieces go, and who brought them is paid. The number that went.
int market_sell(Guild &g, int item, int number, int zenny_each);

// For guild_write and guild_read. A line that makes no sense is passed over.
std::string market_write(const Guild &g);
void market_read(const std::string &tag, const std::string &line, Guild &g);

}  // namespace mhfu
