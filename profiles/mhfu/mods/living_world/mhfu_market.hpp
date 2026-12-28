#pragma once
// What the village's hunters bring home and sell: a few hides and scales, on one
// counter of the Lower Lane, at the game's own prices (mhfu_shelf.cpp). The things
// come from hunts that were won, out of the game's own carve lists, and what the
// player pays goes to who brought them. The village's own shops stay as they are.
// The other way round, who saves for a monster's armour leaves a note: a thing of
// that monster its smith needs, at twice what a shop pays. The player sells it at
// the same counter, and the hunter is a step nearer to that armour.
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
constexpr std::size_t kWants = 3;       // notes at a time, one a hunter
constexpr int kMostWanted = 3;          // pieces on a note
constexpr int kWantFor = 4 * 3600;      // so long a note hangs
constexpr int kWantPays = 2;            // times what a shop pays
constexpr int kDealEvery = 3600;        // so long after one bought something there does the next
constexpr std::size_t kMaps = 6;        // the first of hunt_maps(): the roads the stalls' own wares come by. The Great Forest has
                                        // none; what hunters carve there can still lie on the counter
constexpr int kRoadFor = 150 * 60;      // so long a hunt that was won keeps a road busy
constexpr int kRoadOff[4] = {0, 5, 10, 20};   // percent, by such hunts since the last that was lost there
}  // namespace market

// A won hunt a thing came home from. from: target * 3 + rank, as in GuildHunter::parts.
struct MarketNote { int hunter{0}, from{0}, map{-1}; long long time{0}; };
// A piece on the counter. from -1: a small thing; hunter 0: the player sold it.
struct MarketLot { int item{0}, hunter{0}, from{-1}, map{-1}; long long time{0}; };
// A piece out of a pack the player brought home: a small thing with a map.
inline bool market_of_a_pack(const MarketLot &l) { return l.from < 0 && l.map >= 0; }
struct MarketSale { int hunter{0}, item{0}, number{0}, zenny{0}; long long time{0}; };
// A note: `left` pieces of that item, at `each` zenny, for the armour of that target and rank.
struct MarketWant { int hunter{0}, from{0}, item{0}, left{0}, each{0}; long long time{0}; };

// One of them bought a piece off the counter; seller 0: it was the player's.
struct MarketDeal { int buyer{0}, seller{0}, item{0}, zenny{0}; long long time{0}; };

// What the player last did at the counter: bought something of the hunters', sold for a
// note, or sold what lies there now; or brought a keeper what it had asked for (mhfu_errand.hpp).
enum class MarketTrade { None, PlayerBought, PlayerSold, PlayerLeft, PlayerErrand };

// The road from a hunting map: what comes along it to the lane's stalls costs less the more
// hunts were won there of late. A hunt that is lost shuts it until somebody wins there
// again. All of it as the village has heard it, dated by when the hunt ended.
struct MarketRoad {
    long long lost_at{-1};             // -1 never
    int lost_to{-1};                   // in guild_targets()
    long long player_at{-1};           // the player's own quest was cleared there, after that loss; -1 never
    std::vector<long long> won;        // since that loss, the oldest first, as many as count
};
// The same as the stalls have it: settled when the village is loaded, and kept until the next load.
struct MarketWay { int off{0}, lost_to{-1}; bool player{false}; };
// What the stall that was opened last has to say of its prices; not saved.
struct MarketLane { int stall{-1}; bool sale{false}; std::set<int> cheaper, from; };   // maps

struct Market {
    bool on{false};          // PSPRECOMP_MHFU_MARKET=0 (a control) or no game: nothing is noted; not saved
    bool opened{false};
    std::uint32_t dice{0x4D41524Bu};   // its own: the hunts are the same with and without it
    long long small_at{0};   // when small things were laid out last
    std::vector<MarketNote> notes;
    std::vector<MarketLot> lots;       // the oldest first
    std::vector<MarketSale> sold;      // of late, the oldest first
    std::vector<MarketWant> wants;     // as written; market_notes() is what holds now
    std::vector<MarketSale> got;       // what the player sold to them of late, the latest last
    std::vector<MarketDeal> deals;     // among themselves of late, the latest last
    std::map<int, std::string> names;  // the game's names of what lies there; not saved
    std::set<int> shown;               // what this player gets to see of it; not saved
    bool moves{false};                 // prices do (mhfu_shelf.cpp); not saved
    std::array<MarketRoad, market::kMaps> roads;
    std::array<MarketWay, market::kMaps> ways;   // not saved
    std::map<int, int> percent;        // of the game's price, for what lies on the counter; not saved
    MarketLane lane;
};

// Out of the game's tables: what may lie there, and what a body gives.
struct MarketGoods {
    std::map<int, int> price;          // of every allowed thing
    std::map<int, int> pack;           // of what may come out of a pack (mhfu_pack.hpp); no hunter buys these
    std::map<int, std::vector<std::pair<int, int>>> carves;   // by from: percent, item
    std::vector<int> small;
    std::map<int, int> errands;        // what a keeper may ask for, and what a shop pays for one
    // For the armour of a target and rank, by from: what of that monster is in its
    // recipes (the same for blades and guns), and what a note pays for one.
    std::map<int, std::vector<std::pair<int, int>>> needed;
};
// Whether a thing may lie there at all; share: percent of the list it is in.
bool market_allows(int share, int rarity, int flags, int price, bool in_a_shop);
// Whether a note may ask for it: rarer and dearer things too, the player need not sell.
bool market_may_ask(int share, int flags, int shop_pays, bool in_a_shop);

// h is home from its hunt (h.last) of that rank: if it was won it sells its share; who saves
// for a monster's armour does not, and one the player caught goes to the Guild.
void market_note(Guild &g, const GuildHunter &h, int rank);
// The village is loaded: what came home since is laid out. True if anything changed.
bool market_lay_out(Guild &g, const MarketGoods &goods);
int market_left(const Guild &g, int item);
std::vector<int> market_items(const Guild &g);   // what lies there, the newest kind first
// The player bought: the oldest pieces go, and who brought them is paid. The number that went.
int market_sell(Guild &g, int item, int number, int zenny_each, int *paid = nullptr);
// The notes as they hold now: of who is still among us, no more than its purse can pay.
std::vector<MarketWant> market_notes(const Guild &g);
int market_wanted(const Guild &g, int item, int *each = nullptr);   // pieces, over all notes
// The player sold them that: the notes shorten, their hunters pay. The number they took.
int market_buy(Guild &g, int item, int number);
// The player sold the stall that at a shop's price: as much of it as there is room for lies there
// from now on, and a hunter may come to need it. The number that does.
int market_take(Guild &g, const MarketGoods &goods, int item, int number);
unsigned market_roll(Market &m, unsigned sides);   // its own dice
// A hunt on that map has been told in the village; ended: when it was over.
void market_road(Guild &g, int map, bool won, int target, long long ended);
// The player's own quest there was cleared, and a big monster fell to the player: as good as two
// hunts won by others, and no more on top of theirs. True if that makes things cheaper than they were.
bool market_road_player(Guild &g, int map);
// Of the big ones that fell on the player's quest (the game's kind: how many), since it began: those
// that no party brought down. A party tells of its own; one that lost has left it to the player.
int market_players_own(const Guild &g, int map, long long since, std::map<int, int> fell);
std::map<int, int> market_players_kills(const Guild &g, int map, long long since, std::map<int, int> fell);   // the same, which
// What a stall asks for a thing the store or the trader has for `day` zenny today and any shop
// buys for `sells`: `off` percent less, rounded up, never more than `day`, never a gain.
int market_lane_price(int day, int sells, int off);
// What the counter asks for a piece: less when two lie there, more when one of them needs it.
int market_price(const Guild &g, const MarketGoods &goods, int item);
// What a row of the Sell list pays now: `each` while the notes want that many, else `usual`.
// number: how many are being chosen in that row, 0 none yet. From then on its price only
// falls: hunters come home and spend while the list is open, and nobody shall sell twenty
// at a price for two.
int market_row_pays(int wanted, int each, int usual, int now, int number);

// For guild_write and guild_read. A line that makes no sense is passed over.
std::string market_write(const Guild &g);
void market_read(const std::string &tag, const std::string &line, Guild &g);

}  // namespace mhfu
