// The hunters' goods in the game's shop. See mhfu_shelf.hpp.
//
// The shop's object (lobby_task): +0x10 its rows, +0x14 the list it sells from,
// +0x24 what it does (0 buys to the pouch, 1 sells, 2 buys to the box), +0x40 the
// row chosen, +0x44 how many, +0x48 how many rows. A row is 16 bytes: price,
// name, state (0 to be had, 1 grey), item (+0xC).
//   0x09A7FA60(shop, item, number)  may that many be bought, or sold? Asked for every
//                                   row to buy and each time the number is raised
//   0x09A7FE08(shop)                the sale; right after it
//   0x09A7F038(shop)                the rows are made anew
//   0x09A80660(shop, _)             each picture, once all is settled
//   0x09A80100(shop, item, number)  can that be paid? asked by the first of them only
// Our hooks do their part BEFORE the game's function and hand over to it. After
// it they could not: a function that calls another hooked one comes back to our
// caller at that call (runtime.cpp), not when it is through.

#include "mhfu_shelf.hpp"

#include "mhfu_bodies.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_lane.hpp"
#include "mhfu_market.hpp"
#include "mhfu_roam.hpp"
#include "mhfu_stalls.hpp"
#include "mod_hooks.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kMay = 0x09A7FA60u, kSale = 0x09A7FE08u, kRows = 0x09A7F038u, kDraw = 0x09A80660u, kPay = 0x09A80100u;
constexpr std::uint32_t kGameSys = 0x089CC558u, kMoney = 0x696F0u, kKnown = 0x6AC54u;   // a bit for each item it has held
constexpr std::uint32_t kItems = 0x0899D2B8u, kTexts = 0x089CC560u;
constexpr std::uint32_t kBodies = 0x09CD90B0u, kLists = 0x09CD7FB0u;                    // game_sub: 52 bytes a monster; the carve lists
constexpr std::uint32_t kStocks[3][2] = {{0x09B070A8u, 8u}, {0x09B070D0u, 5u}, {0x09B070F8u, 9u}};   // store, trader, Guild Hall
constexpr std::uint32_t kRecipes = 0x0893B938u;   // of armour: 26 bytes each, kind, 0, piece, four times item and number; kind 0xFF ends them
constexpr std::uint32_t kMostMoney = 9999999u;
constexpr int kItemCount = 1261, kRankColumn[3] = {1, 2, 5};
constexpr std::uint32_t kNameRoom = 32u, kNameCount = 12u;
// What any hunt in the snow brings: Bullfango, Kelbi, Anteka, Giaprey.
constexpr int kSmall[] = {321, 328, 330, 340, 342};

Runtime::RecompiledFunction g_may = nullptr, g_sale = nullptr, g_rows = nullptr, g_draw = nullptr, g_pay = nullptr;
MarketGoods g_goods;
std::set<int> g_raised;   // items whose Sell price a note has changed since the stall opened
bool g_lay_out = false;
MarketTrade g_trade = MarketTrade::None;
std::uint32_t g_shop = 0u, g_list = 0u, g_names = 0u;
std::set<int> g_here;    // the goods in this shop's list
bool g_shelf = false;    // it is the hunters' stall
int g_stall = -1;
bool g_errand = false;   // its keeper had an errand as it opened
std::map<int, int> g_price;   // what this stall asks today; settled as it opens
struct Pending { bool on{false}, selling{false}, wanted{false}, errand{false}; int item{0}, number{0}; std::uint32_t price{0}, money{0}; } g_pending;

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

std::string item_name(const GuestMemory &m, int item) {
    const std::uint32_t block = kTexts, table = block + m.load32(block + 3u * 4u);
    std::string out;
    if (!in_ram(table)) return out;
    for (std::uint32_t at = table + m.load32(table + 4u * static_cast<std::uint32_t>(item)); in_ram(at) && m.load8(at) != 0u && out.size() < 24u; ++at) out += static_cast<char>(m.load8(at));
    return out;
}

// "Khezu Mail S": the set and its mark.
std::pair<std::string, std::string> set_and_mark(const std::string &piece) {
    std::istringstream words(piece);
    std::vector<std::string> w{std::istream_iterator<std::string>(words), {}};
    std::string mark, name;
    if (w.size() > 2u && w.back().size() == 1u) { mark = w.back(); w.pop_back(); }
    if (!w.empty()) w.pop_back();
    for (const std::string &part : w) name += (name.empty() ? "" : " ") + part;
    return {name, mark};
}

// What of each monster its armour is made of, as the hunters wear it at each rank.
void read_needed(const GuestMemory &m, const std::set<int> &in_shops, MarketGoods &out) {
    std::map<std::pair<std::string, std::string>, std::set<int>> made_of;
    int n = 0;
    for (std::uint32_t at = kRecipes; m.load8(at) != 0xFFu; at += 26u, ++n) {
        const int kind = m.load8(at);
        if (n >= 4000 || kind > 4) {
            std::fprintf(stderr, "[shelf] the armour's recipes are not where they were: no notes\n");
            return;
        }
        std::set<int> &items = made_of[set_and_mark(armour_name(m, kind == 0 ? 0 : kind + 1, m.load16(at + 2u)))];
        for (std::uint32_t k = 0; k < 4u; ++k) if (const int item = m.load16(at + 4u + 4u * k); item != 0) items.insert(item);
    }
    scan_armour(m);
    for (const auto &[from, carves] : out.carves) {
        const GuildTarget &t = guild_targets()[static_cast<std::size_t>(from / 3)];
        const ArmourSet *set = set_called(false, t.armour, from % 3, false);
        const auto needs = made_of.find(set != nullptr ? set_and_mark(armour_name(m, 3, set->chest)) : std::pair<std::string, std::string>{});
        if (set == nullptr || needs == made_of.end()) continue;
        for (const auto &[share, item] : carves) {
            if (item <= 0 || item >= kItemCount || needs->second.count(item) == 0u) continue;
            const std::uint32_t record = kItems + 24u * static_cast<std::uint32_t>(item);
            const int pays = static_cast<int>(m.load32(record + 0x10u));
            if (market_may_ask(share, m.load8(record + 4u), pays, in_shops.count(item) != 0u)) out.needed[from].push_back({item, market::kWantPays * pays});
        }
    }
}

// The game's tables, once a load. Empty if they are not what they should be.
MarketGoods read_goods(const GuestMemory &m) {
    MarketGoods out;
    std::set<int> in_shops;
    for (const auto &[lists, count] : kStocks)
        for (std::uint32_t k = 0; k < count; ++k)
            for (std::uint32_t at = m.load32(lists + 4u * k), n = 0; in_ram(at) && n < 200u && m.load16(at) != 0xFFFFu; at += 2u, ++n) in_shops.insert(m.load16(at));
    if (in_shops.count(7) == 0u) return {};   // a Potion is in each of them
    const auto allowed = [&](int item, int share) {
        if (item <= 0 || item >= kItemCount) return false;
        const std::uint32_t record = kItems + 24u * static_cast<std::uint32_t>(item);
        const int price = static_cast<int>(m.load32(record + 0xCu));
        if (!market_allows(share, m.load8(record + 2u), m.load8(record + 4u), price, in_shops.count(item) != 0u)) return false;
        out.price[item] = price;
        return true;
    };
    const std::vector<GuildTarget> &targets = guild_targets();
    for (std::size_t t = 0; t < targets.size(); ++t)
        for (int rank = targets[t].least; rank < 3; ++rank) {
            const std::uint32_t list = m.load16(kBodies + 52u * static_cast<std::uint32_t>(targets[t].kind - 1) + 2u * static_cast<std::uint32_t>(kRankColumn[rank]));
            if (list >= 1088u) continue;
            std::vector<std::pair<int, int>> carves;
            int sum = 0;
            for (std::uint32_t at = m.load32(kLists + 4u * list), n = 0; in_ram(at) && n < 20u && m.load16(at) != 0xFFFFu; at += 4u, ++n) {
                carves.push_back({m.load16(at), m.load16(at + 2u)});
                sum += carves.back().first;
            }
            if (sum != 100) {   // every one of the game's adds up to that
                std::fprintf(stderr, "[shelf] the carve list of kind %d adds up to %d: no goods\n", targets[t].kind, sum);
                return {};
            }
            for (const auto &[share, item] : carves) (void)allowed(item, share);
            out.carves[static_cast<int>(t) * 3 + rank] = std::move(carves);
        }
    for (const int item : kSmall) if (allowed(item, 100)) out.small.push_back(item);
    for (const ErrandGood &e : errand_goods()) {
        const std::uint32_t record = kItems + 24u * static_cast<std::uint32_t>(e.item);
        const int pays = static_cast<int>(m.load32(record + 0x10u));
        if (market_may_ask(100, m.load8(record + 4u), pays, in_shops.count(e.item) != 0u)) out.errands[e.item] = pays;
        else std::fprintf(stderr, "[errands] item %d is not to be asked for\n", e.item);
    }
    for (const int item : pack_goods()) {   // not among the prices: the hunters do not deal in these
        const std::uint32_t record = kItems + 24u * static_cast<std::uint32_t>(item);
        const int price = static_cast<int>(m.load32(record + 0xCu));
        if (out.price.count(item) == 0u && market_allows(100, m.load8(record + 2u), m.load8(record + 4u), price, in_shops.count(item) != 0u)) out.pack[item] = price;
        else std::fprintf(stderr, "[shelf] item %d is not for the counter\n", item);
    }
    read_needed(m, in_shops, out);
    return out;
}

// What a hunt costs and brings: supplies at the store's prices, carves at what a shop gives.
// PSPRECOMP_MHFU_PURSES=0: the hunters live by the Guild's fee alone (a control).
GuildPrices read_prices(const GuestMemory &m, const MarketGoods &goods) {
    GuildPrices out;
    if (const char *v = std::getenv("PSPRECOMP_MHFU_PURSES"); (v != nullptr && *v == '0') || goods.carves.empty()) return out;
    const auto costs = [&](std::uint32_t item, std::uint32_t at) { return static_cast<int>(m.load32(kItems + 24u * item + at)); };
    out.potion = costs(7u, 0xCu);
    out.whetstone = costs(153u, 0xCu);
    out.hot = costs(22u, 0xCu);
    out.cool = costs(21u, 0xCu);
    for (const auto &[from, list] : goods.carves) {
        GuildPrices::Body &body = out.bodies[from];
        body.carves = std::min<int>(m.load8(kBodies + 52u * static_cast<std::uint32_t>(guild_targets()[static_cast<std::size_t>(from / 3)].kind - 1) + 42u), 9);
        for (const auto &[share, item] : list) body.pays.push_back({share, item > 0 && item < kItemCount ? costs(static_cast<std::uint32_t>(item), 0x10u) : 0});
    }
    return out;
}

// Other counters use the same functions, and their objects may come to lie at the same place.
// +0x23 is 0 in the shops for things only; the smith's has the same object and leaves +0x14 as it was.
bool ours(const GuestMemory &m, std::uint32_t shop) { return g_shop != 0u && shop == g_shop && g_list != 0u && m.load32(shop + 0x14u) == g_list && m.load8(shop + 0x23u) == 0u; }
bool hunters_stall(const GuestMemory &m, std::uint32_t shop) { return g_shelf && ours(m, shop); }
// Where something may be wanted of the player: by its keeper, and there by the hunters.
bool asking_stall(const GuestMemory &m, std::uint32_t shop) { return (g_shelf || g_errand) && ours(m, shop); }
int wanted_here(const Guild &g, int item, int *each = nullptr) {
    const int errand = errand_wants(g, g_stall, item, each);
    return errand > 0 ? errand : g_shelf ? market_wanted(g, item, each) : 0;
}

// Our prices, in the rows to buy: they are what is shown, multiplied and paid.
void put_prices(GuestMemory &m, std::uint32_t shop) {
    if (g_price.empty() || !ours(m, shop) || m.load8(shop + 0x24u) == 1u) return;
    const std::uint32_t rows = m.load32(shop + 0x10u), count = std::min(m.load32(shop + 0x48u), 128u);
    for (std::uint32_t i = 0; i < count && in_ram(rows); ++i)
        if (const auto price = g_price.find(m.load16(rows + 16u * i + 0xCu)); price != g_price.end()) m.store32(rows + 16u * i, static_cast<std::uint32_t>(price->second));
}

// Can that many be paid? The game asks its own table; the answer has to go with the rows.
void pay_hook(Runtime &rt, AllegrexContext &ctx) {
    const GuestMemory &m = rt.memory();
    const auto price = g_price.find(static_cast<int>(ctx.gpr[5] & 0xFFFFu));
    if (price == g_price.end() || !ours(m, ctx.gpr[4]) || m.load8(ctx.gpr[4] + 0x24u) == 1u) {
        g_pay(rt, ctx);
        return;
    }
    const long long number = static_cast<std::int16_t>(ctx.gpr[6] & 0xFFFFu), money = m.load32(m.load32(kGameSys) + kMoney);
    ctx.gpr[2] = price->second * number <= money ? 1u : 0u;
    ctx.pc = ctx.gpr[31];
}

void may_hook(Runtime &rt, AllegrexContext &ctx) {
    const int item = static_cast<int>(ctx.gpr[5] & 0xFFFFu);
    const Guild *g = guild_live();
    int most = -1;   // no matter to us
    if (g != nullptr && asking_stall(rt.memory(), ctx.gpr[4])) {
        if (rt.memory().load8(ctx.gpr[4] + 0x24u) != 1u) most = g_here.count(item) != 0u ? market_left(*g, item) : -1;
        else if (const int wanted = wanted_here(*g, item); wanted > 0) most = wanted;
    }
    if (most >= 0 && static_cast<int>(ctx.gpr[6]) > most) {
        ctx.gpr[2] = 0u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_may(rt, ctx);
}

// What the rows of the Sell list pay, each picture anew (market_row_pays).
void price_rows(GuestMemory &m, const Guild &g, std::uint32_t shop) {
    const std::uint32_t rows = m.load32(shop + 0x10u), count = std::min(m.load32(shop + 0x48u), 24u);
    const bool choosing = m.load8(shop + 0x21u) == 7u || m.load8(shop + 0x21u) == 8u;   // how many; are you sure
    for (std::uint32_t i = 0; i < count && in_ram(rows); ++i) {
        const std::uint32_t row = rows + 16u * i;
        const int item = m.load16(row + 0xCu);
        if (m.load16(row + 8u) != 0u || item <= 0 || item >= kItemCount) continue;
        const int usual = static_cast<int>(m.load32(kItems + 24u * static_cast<std::uint32_t>(item) + 0x10u)), now = static_cast<int>(m.load32(row));
        int each = 0;
        const int wanted = wanted_here(g, item, &each);
        const int number = choosing && i == m.load32(shop + 0x40u) ? static_cast<int>(m.load32(shop + 0x44u)) : 0;
        if (wanted > 0) g_raised.insert(item);
        if (g_raised.count(item) != 0u) m.store32(row, static_cast<std::uint32_t>(market_row_pays(wanted, each, usual, now, number)));
    }
}

void sale_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t shop = ctx.gpr[4];
    g_pending.on = false;
    put_prices(m, shop);
    if (const Guild *g = guild_live(); g != nullptr && asking_stall(m, shop) && m.load8(shop + 0x24u) == 1u) price_rows(m, *g, shop);
    if (const Guild *g = guild_live(); g != nullptr && asking_stall(m, shop)) {
        const std::uint32_t row = m.load32(shop + 0x10u) + 16u * m.load32(shop + 0x40u);
        const bool selling = m.load8(shop + 0x24u) == 1u;
        int each = -1;
        const int item = in_ram(row) ? m.load16(row + 0xCu) : 0;
        const bool wanted = selling && wanted_here(*g, item, &each) > 0 && static_cast<int>(m.load32(row)) == each;
        if (item != 0 && (selling ? wanted || (g_shelf && g_goods.price.count(item) != 0u) : g_here.count(item) != 0u))
            g_pending = {true, selling, wanted, errand_wants(*g, g_stall, item) > 0, m.load16(row + 0xCu), static_cast<int>(m.load32(shop + 0x44u)), m.load32(row), m.load32(m.load32(kGameSys) + kMoney)};
    }
    g_sale(rt, ctx);
}

void rows_hook(Runtime &rt, AllegrexContext &ctx) {
    const GuestMemory &m = rt.memory();
    if (Guild *g = guild_live(); g != nullptr && g_pending.on && asking_stall(m, ctx.gpr[4])) {
        g_pending.on = false;
        const std::uint32_t money = m.load32(m.load32(kGameSys) + kMoney), paid = g_pending.price * static_cast<std::uint32_t>(g_pending.number);
        const bool sold = g_pending.selling && money == std::min(kMostMoney, g_pending.money + paid);
        if (sold && !g_pending.wanted) {
            const int lie = market_take(*g, g_goods, g_pending.item, g_pending.number);
            if (lie > 0) {
                g->market.names[g_pending.item] = item_name(m, g_pending.item);
                g_trade = MarketTrade::PlayerLeft;
                guild_note()("the player sells " + std::to_string(g_pending.number) + " " + g->market.names[g_pending.item] + " to the stall for " + std::to_string(paid) + "z, " + std::to_string(lie) + " more lie there");
            }
        } else if (sold && g_pending.errand) {
            const int took = errand_bring(*g, g_stall, g_pending.item, g_pending.number);
            if (took > 0) g_trade = MarketTrade::PlayerErrand;
            guild_note()("the player brings stall " + std::to_string(g_stall) + " " + std::to_string(took) + " " + g->market.names[g_pending.item] + " for " + std::to_string(paid) + "z, " + std::to_string(errand_wants(*g, g_stall, g_pending.item)) + " still to bring");
        } else if (sold) {
            const int took = market_buy(*g, g_pending.item, g_pending.number);
            if (took > 0) g_trade = MarketTrade::PlayerSold;
            guild_note()("the player sells " + std::to_string(took) + " " + g->market.names[g_pending.item] + " for " + std::to_string(paid) + "z" +
                         (took > 0 ? " to hunter " + std::to_string(g->market.got.back().hunter) : "") + ", " + std::to_string(market_wanted(*g, g_pending.item)) + " still wanted");
        } else if (!g_pending.selling && g_pending.money - money == paid && paid != 0u) {
            int paid_to = 0;   // the player's own can lie there too
            const int went = market_sell(*g, g_pending.item, g_pending.number, static_cast<int>(g_pending.price), &paid_to);
            if (paid_to != 0) g_trade = MarketTrade::PlayerBought;
            else if (went > 0 && g_trade == MarketTrade::PlayerLeft && market_left(*g, g_pending.item) == 0) g_trade = MarketTrade::None;   // taken back again
            guild_note()("the player buys " + std::to_string(went) + " " + g->market.names[g_pending.item] + " for " + std::to_string(paid) + "z" +
                         (paid_to != 0 ? " of hunter " + std::to_string(paid_to) : ", its own") + ", " + std::to_string(market_left(*g, g_pending.item)) + " left");
        }
    }
    g_rows(rt, ctx);
}

void draw_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t shop = ctx.gpr[4];
    put_prices(m, shop);
    if (const Guild *g = guild_live(); g != nullptr && g_names != 0u && hunters_stall(m, shop) && m.load8(shop + 0x24u) != 1u) {
        const std::uint32_t rows = m.load32(shop + 0x10u), count = std::min(m.load32(shop + 0x48u), 128u);
        std::uint32_t k = 0u;
        for (std::uint32_t i = 0; i < count && k < kNameCount && in_ram(rows); ++i) {
            const std::uint32_t row = rows + 16u * i;
            const int item = m.load16(row + 0xCu), left = g_here.count(item) != 0u ? market_left(*g, item) : 0;
            if (g_here.count(item) == 0u) continue;
            const std::uint32_t at = g_names + kNameRoom * k++;
            const auto name = g->market.names.find(item);
            if (name == g->market.names.end()) continue;
            const std::string text = (name->second + (left > 0 ? " x" + std::to_string(left) : "")).substr(0, kNameRoom - 1u);
            for (std::uint32_t c = 0; c <= text.size(); ++c) m.store8(at + c, c < text.size() ? static_cast<std::uint8_t>(text[c]) : 0u);
            m.store32(row + 4u, at);
        }
    }
    if (const Guild *g = guild_live(); g != nullptr && asking_stall(m, shop) && m.load8(shop + 0x24u) == 1u) {
        price_rows(m, *g, shop);
    }
    g_draw(rt, ctx);
}

}  // namespace

void shelf_overlay_loaded(Runtime &rt) {
    const Guild *g = guild_live();
    g_shop = g_list = 0u;
    g_shelf = g_errand = false;
    g_stall = -1;
    g_here.clear();
    g_price.clear();
    g_pending.on = false;
    if (g == nullptr || !g->market.on) return;
    g_lay_out = true;
    struct Hook { std::uint32_t at; Runtime::RecompiledFunction ours; Runtime::RecompiledFunction *was; const char *name; };
    const Hook hooks[] = {{kMay, &may_hook, &g_may, "mhfu_shelf_may"}, {kSale, &sale_hook, &g_sale, "mhfu_shelf_sale"}, {kRows, &rows_hook, &g_rows, "mhfu_shelf_rows"}, {kDraw, &draw_hook, &g_draw, "mhfu_shelf_draw"}, {kPay, &pay_hook, &g_pay, "mhfu_shelf_pay"}};
    for (const Hook &h : hooks) {
        const Runtime::RecompiledFunction now = rt.function_at(h.at);
        if (now == nullptr || now == h.ours) continue;
        *h.was = now;
        rt.register_function(h.at, h.ours, h.name);
        rt.set_guest_hook(h.at, true);
    }
}

// PSPRECOMP_MHFU_ERRAND="stall,item[,left]" (test): that keeper asks for that, from now on.
static void test_errand(Guild &g, const std::vector<int> &wares) {
    static bool done = false;
    const char *text = std::getenv("PSPRECOMP_MHFU_ERRAND");
    int stall = 0, item = 0, left = 3;
    if (!g.errands.on || std::exchange(done, true) || text == nullptr || std::sscanf(text, "%d,%d,%d", &stall, &item, &left) < 2) return;
    const ErrandGood *e = stall >= 0 && stall < static_cast<int>(wares.size()) ? errand_good(item, wares[static_cast<std::size_t>(stall)]) : nullptr;
    if (e == nullptr || g_goods.errands.count(item) == 0u) { std::fprintf(stderr, "[errands] PSPRECOMP_MHFU_ERRAND: no such errand\n"); return; }
    g.errands.open = {stall, e->wares, *e->maps.begin(), item, left, left, std::max(errand::kLeast, errand::kPays * g_goods.errands[item]), g.time};
}

void shelf_vblank(Runtime &rt) {
    Guild *g = guild_live();
    if (!g_lay_out || g == nullptr) return;
    g_lay_out = false;
    const GuestMemory &m = rt.memory();
    g_goods = read_goods(m);
    g->prices = read_prices(m, g_goods);
    const std::size_t dealt = g->market.deals.size();
    const long long last = dealt != 0u ? g->market.deals.back().time : -1;
    const bool changed = market_lay_out(*g, g_goods);
    std::vector<int> wares;
    for (int k = 0; k < kLaneStalls; ++k) wares.push_back(lane_wares(k));
    test_errand(*g, wares);
    (void)errand_lay_out(*g, wares, g_goods.errands, roam_known_maps(m));
    if (const int item = g->errands.open.item; item != 0) g->market.names[item] = item_name(m, item);
    if (const Errand &e = g->errands.open; e.stall >= 0)
        std::fprintf(stderr, "[errands] stall %d wants %d of %d %s from the %s at %dz\n", e.stall, e.left, e.asked, g->market.names[e.item].c_str(), guild_map_name(e.map), e.each);
    else if (g->errands.on) std::fprintf(stderr, "[errands] none\n");
    if (!g->market.deals.empty() && g->market.deals.back().time != last) {
        const MarketDeal &d = g->market.deals.back();
        guild_note()("hunter " + std::to_string(d.buyer) + " buys " + guild_a(item_name(m, d.item)) + " at the stall for " + std::to_string(d.zenny) + "z, " + (d.seller != 0 ? "of hunter " + std::to_string(d.seller) : "the player's"));
    }
    if (g->market.moves) {
        std::string roads;
        for (std::size_t k = 0; k < g->market.ways.size(); ++k) {
            const MarketWay &way = g->market.ways[k];
            roads += (k != 0u ? ", " : " ") + std::string(guild_map_name(static_cast<int>(k))) + " -" + std::to_string(way.off) + "%" + (way.player ? " (the player's)" : "") + (way.lost_to >= 0 ? " (lost)" : "");
        }
        for (const auto &[item, percent] : g->market.percent) if (percent != 100) roads += ", " + item_name(m, item) + " " + std::to_string(percent) + "%";
        std::fprintf(stderr, "[shelf] the roads:%s\n", roads.c_str());
    }
    if (guild_trades(*g)) {
        const GuildBooks &b = g->books;
        std::fprintf(stderr, "[shelf] prices: potion %d, whetstone %d, hot %d, cool %d, %zu bodies. The hunters' books since the start: fees %lldz, carves %lldz, sales %lldz; supplies %lldz (the Guild %lldz), gear %lldz, notes %lldz, counter %lldz\n",
                     g->prices.potion, g->prices.whetstone, g->prices.hot, g->prices.cool, g->prices.bodies.size(), b.fees, b.carves, b.sales, b.supplies, b.helped, b.gear, b.notes, b.counter);
    }
    std::string there;
    for (const int item : market_items(*g)) {
        g->market.names[item] = item_name(m, item);
        there += (there.empty() ? "" : ", ") + g->market.names[item] + " x" + std::to_string(market_left(*g, item));
    }
    for (const auto *list : {&g->market.sold, &g->market.got}) for (const MarketSale &s : *list) g->market.names[s.item] = item_name(m, s.item);
    for (const MarketDeal &d : g->market.deals) g->market.names[d.item] = item_name(m, d.item);
    std::string asked;
    for (const MarketWant &w : g->market.wants) {
        g->market.names[w.item] = item_name(m, w.item);
        asked += (asked.empty() ? "" : ", ") + std::to_string(w.hunter) + " " + g->market.names[w.item] + " x" + std::to_string(w.left) + " at " + std::to_string(w.each) + "z";
    }
    std::fprintf(stderr, "[shelf] notes, of %zu sets there are things for: %s\n", g_goods.needed.size(), asked.empty() ? "none" : asked.c_str());
    std::fprintf(stderr, "[shelf] %zu kinds of goods may lie there; now: %s\n", g_goods.price.size(), there.empty() ? "nothing" : there.c_str());
    if (changed) guild_note()("the hunters' goods are laid out");
}

void shelf_opens(Runtime &rt, std::uint32_t shop, int stall, std::vector<std::uint16_t> &stock) {
    Guild *g = guild_live();
    g_shop = g_list = 0u;
    g_shelf = g_errand = false;
    g_stall = -1;
    g_here.clear();
    g_price.clear();
    g_raised.clear();
    g_trade = MarketTrade::None;
    g_pending.on = false;
    if (g == nullptr || !g->market.on || stall < 0) return;
    g_shop = shop;
    g_stall = stall;
    g_errand = g->errands.on && g->errands.open.stall == stall;
    if (stall != kShelfStall) return;
    g_shelf = true;
    if (g_names == 0u) g_names = vcs::mod::mod_alloc(rt, kNameRoom * kNameCount);
    const GuestMemory &m = rt.memory();
    // Only what this hunter has held before, as the game's own lists would name it; small things and what it sold here always.
    static const bool all = [] { const char *v = std::getenv("PSPRECOMP_MHFU_MARKET"); return v != nullptr && *v == '2'; }();
    std::vector<std::uint16_t> goods;
    for (const int item : market_items(*g)) {
        const bool known = (m.load32(m.load32(kGameSys) + kKnown + 4u * (static_cast<std::uint32_t>(item) >> 5u)) >> (item & 31) & 1u) != 0u;
        const bool small = std::any_of(g->market.lots.begin(), g->market.lots.end(), [&](const MarketLot &l) { return l.item == item && (l.from < 0 || l.hunter == 0); });
        if (known || small || all) goods.push_back(static_cast<std::uint16_t>(item));
    }
    for (const std::uint16_t item : goods) g_here.insert(item);
    g->market.shown = g_here;   // before the keeper speaks
    stock.insert(stock.begin(), goods.begin(), goods.end());
    std::fprintf(stderr, "[shelf] the stall opens: %zu of the hunters' %zu kinds\n", goods.size(), market_items(*g).size());
}

void shelf_shown(const GuestMemory &m, std::uint32_t list, int stall, const std::vector<std::uint16_t> &stock, const std::vector<std::uint16_t> &half) {
    g_list = list;
    Guild *g = guild_live();
    if (g == nullptr || !g->market.on) return;
    MarketLane &lane = g->market.lane;
    lane = {stall, false, {}, {}};
    if (!g->market.moves) return;
    const int thanks = errand_off(*g, stall);
    std::string log;
    for (const std::uint16_t item : stock) {
        const std::uint32_t record = kItems + 24u * item;
        const int full = static_cast<int>(m.load32(record + 0xCu)), sells = static_cast<int>(m.load32(record + 0x10u));
        int asks = full;
        if (g_here.count(item) != 0u) asks = market_price(*g, g_goods, item);
        else if (std::find(half.begin(), half.end(), item) != half.end()) {   // her sale is hers: half is half, and no road makes that cheaper
            asks = full / 2;
            lane.sale = true;
        } else {
            const int from = stall_from(item), off = from >= 0 ? g->market.ways[static_cast<std::size_t>(from)].off : 0;
            asks = market_lane_price(full, sells, std::max(off, thanks));
            if (from >= 0 && market_lane_price(full, sells, off) < full) lane.cheaper.insert(from);
            else if (from >= 0 && off == 0 && thanks == 0) lane.from.insert(from);   // a little off a cheap thing is nothing off: no word of it
        }
        g_price[item] = asks;
        if (asks != full) log += " " + std::to_string(item) + ":" + std::to_string(full) + ">" + std::to_string(asks);
    }
    std::fprintf(stderr, "[shelf] prices at stall %d%s%s:%s\n", stall, lane.sale ? ", her sale" : "", thanks != 0 ? ", with thanks" : "", log.empty() ? " the game's" : log.c_str());
}

void shelf_memory_gone() { g_names = g_list = 0u; }

MarketTrade shelf_closes() {
    g_shop = g_list = 0u;
    return g_trade;
}

}  // namespace mhfu
