// The hunters' goods in the game's shop. See mhfu_shelf.hpp.
//
// The shop's object (lobby_task): +0x10 its rows, +0x14 the list it sells from,
// +0x24 what it does (0 buys to the pouch, 1 sells, 2 buys to the box), +0x40 the
// row chosen, +0x44 how many, +0x48 how many rows. A row is 16 bytes: price,
// name, state (0 to be had, 1 grey), item (+0xC).
//   0x09A7FA60(shop, item, number)  may that many be bought? Asked for every
//                                   row and each time the number is raised
//   0x09A7FE08(shop)                the sale; right after it
//   0x09A7F038(shop)                the rows are made anew
//   0x09A80660(shop, _)             each picture, once all is settled
// Our hooks do their part BEFORE the game's function and hand over to it. After
// it they could not: a function that calls another hooked one comes back to our
// caller at that call (runtime.cpp), not when it is through.

#include "mhfu_shelf.hpp"

#include "mhfu_guild_host.hpp"
#include "mhfu_market.hpp"
#include "mod_hooks.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kMay = 0x09A7FA60u, kSale = 0x09A7FE08u, kRows = 0x09A7F038u, kDraw = 0x09A80660u;
constexpr std::uint32_t kGameSys = 0x089CC558u, kMoney = 0x696F0u, kKnown = 0x6AC54u;   // a bit for each item it has held
constexpr std::uint32_t kItems = 0x0899D2B8u, kTexts = 0x089CC560u;
constexpr std::uint32_t kBodies = 0x09CD90B0u, kLists = 0x09CD7FB0u;                    // game_sub: 52 bytes a monster; the carve lists
constexpr std::uint32_t kStocks[3][2] = {{0x09B070A8u, 8u}, {0x09B070D0u, 5u}, {0x09B070F8u, 9u}};   // store, trader, Guild Hall
constexpr int kItemCount = 1261, kRankColumn[3] = {1, 2, 5};
constexpr std::uint32_t kNameRoom = 32u, kNameCount = 12u;
// What any hunt in the snow brings: Bullfango, Kelbi, Anteka, Giaprey.
constexpr int kSmall[] = {321, 328, 330, 340, 342};

Runtime::RecompiledFunction g_may = nullptr, g_sale = nullptr, g_rows = nullptr, g_draw = nullptr;
MarketGoods g_goods;
bool g_lay_out = false, g_sold = false;
std::uint32_t g_shop = 0u, g_list = 0u, g_names = 0u;
std::set<int> g_here;    // the goods in this shop's list
struct Pending { bool on{false}; int item{0}, number{0}; std::uint32_t price{0}, money{0}; } g_pending;

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

std::string item_name(const GuestMemory &m, int item) {
    const std::uint32_t block = kTexts, table = block + m.load32(block + 3u * 4u);
    std::string out;
    if (!in_ram(table)) return out;
    for (std::uint32_t at = table + m.load32(table + 4u * static_cast<std::uint32_t>(item)); in_ram(at) && m.load8(at) != 0u && out.size() < 24u; ++at) out += static_cast<char>(m.load8(at));
    return out;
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
        for (int rank = 0; rank < 3; ++rank) {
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
    return out;
}

// Other counters use the same functions, and their objects may come to lie at the same place.
bool ours(const GuestMemory &m, std::uint32_t shop) { return g_shop != 0u && shop == g_shop && g_list != 0u && !g_here.empty() && m.load32(shop + 0x14u) == g_list; }

void may_hook(Runtime &rt, AllegrexContext &ctx) {
    const int item = static_cast<int>(ctx.gpr[5] & 0xFFFFu);
    const Guild *g = guild_live();
    if (g != nullptr && ours(rt.memory(), ctx.gpr[4]) && rt.memory().load8(ctx.gpr[4] + 0x24u) != 1u && g_here.count(item) != 0u &&
        static_cast<int>(ctx.gpr[6]) > market_left(*g, item)) {
        ctx.gpr[2] = 0u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_may(rt, ctx);
}

void sale_hook(Runtime &rt, AllegrexContext &ctx) {
    const GuestMemory &m = rt.memory();
    const std::uint32_t shop = ctx.gpr[4];
    g_pending.on = false;
    if (ours(m, shop) && m.load8(shop + 0x24u) != 1u) {
        const std::uint32_t row = m.load32(shop + 0x10u) + 16u * m.load32(shop + 0x40u);
        if (in_ram(row) && g_here.count(m.load16(row + 0xCu)) != 0u)
            g_pending = {true, m.load16(row + 0xCu), static_cast<int>(m.load32(shop + 0x44u)), m.load32(row), m.load32(m.load32(kGameSys) + kMoney)};
    }
    g_sale(rt, ctx);
}

void rows_hook(Runtime &rt, AllegrexContext &ctx) {
    const GuestMemory &m = rt.memory();
    if (Guild *g = guild_live(); g != nullptr && g_pending.on && ours(m, ctx.gpr[4])) {
        g_pending.on = false;
        const std::uint32_t money = m.load32(m.load32(kGameSys) + kMoney), paid = g_pending.price * static_cast<std::uint32_t>(g_pending.number);
        if (g_pending.money - money == paid && paid != 0u) {
            const int went = market_sell(*g, g_pending.item, g_pending.number, static_cast<int>(g_pending.price));
            g_sold = went > 0;
            const MarketSale *s = g->market.sold.empty() ? nullptr : &g->market.sold.back();
            guild_note()("the player buys " + std::to_string(went) + " " + g->market.names[g_pending.item] + " for " + std::to_string(paid) + "z" +
                         (s != nullptr ? " of hunter " + std::to_string(s->hunter) : "") + ", " + std::to_string(market_left(*g, g_pending.item)) + " left");
        }
    }
    g_rows(rt, ctx);
}

void draw_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t shop = ctx.gpr[4];
    if (const Guild *g = guild_live(); g != nullptr && g_names != 0u && ours(m, shop) && m.load8(shop + 0x24u) != 1u) {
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
    g_draw(rt, ctx);
}

}  // namespace

void shelf_overlay_loaded(Runtime &rt) {
    const Guild *g = guild_live();
    g_shop = g_list = 0u;
    g_here.clear();
    g_pending.on = false;
    if (g == nullptr || !g->market.on) return;
    g_lay_out = true;
    struct Hook { std::uint32_t at; Runtime::RecompiledFunction ours; Runtime::RecompiledFunction *was; const char *name; };
    const Hook hooks[] = {{kMay, &may_hook, &g_may, "mhfu_shelf_may"}, {kSale, &sale_hook, &g_sale, "mhfu_shelf_sale"}, {kRows, &rows_hook, &g_rows, "mhfu_shelf_rows"}, {kDraw, &draw_hook, &g_draw, "mhfu_shelf_draw"}};
    for (const Hook &h : hooks) {
        const Runtime::RecompiledFunction now = rt.function_at(h.at);
        if (now == nullptr || now == h.ours) continue;
        *h.was = now;
        rt.register_function(h.at, h.ours, h.name);
        rt.set_guest_hook(h.at, true);
    }
}

void shelf_vblank(Runtime &rt) {
    Guild *g = guild_live();
    if (!g_lay_out || g == nullptr) return;
    g_lay_out = false;
    const GuestMemory &m = rt.memory();
    g_goods = read_goods(m);
    const bool changed = market_lay_out(*g, g_goods);
    std::string there;
    for (const int item : market_items(*g)) {
        g->market.names[item] = item_name(m, item);
        there += (there.empty() ? "" : ", ") + g->market.names[item] + " x" + std::to_string(market_left(*g, item));
    }
    for (const MarketSale &s : g->market.sold) g->market.names[s.item] = item_name(m, s.item);
    std::fprintf(stderr, "[shelf] %zu kinds of goods may lie there; now: %s\n", g_goods.price.size(), there.empty() ? "nothing" : there.c_str());
    if (changed) guild_note()("the hunters' goods are laid out");
}

void shelf_opens(Runtime &rt, std::uint32_t shop, int stall, std::vector<std::uint16_t> &stock) {
    Guild *g = guild_live();
    g_shop = g_list = 0u;
    g_here.clear();
    g_sold = false;
    g_pending.on = false;
    if (g == nullptr || !g->market.on || stall != kShelfStall) return;
    if (g_names == 0u) g_names = vcs::mod::mod_alloc(rt, kNameRoom * kNameCount);
    const GuestMemory &m = rt.memory();
    // Only what this hunter has held before, as the game's own lists would name it; small things always.
    static const bool all = [] { const char *v = std::getenv("PSPRECOMP_MHFU_MARKET"); return v != nullptr && *v == '2'; }();
    std::vector<std::uint16_t> goods;
    for (const int item : market_items(*g)) {
        const bool known = (m.load32(m.load32(kGameSys) + kKnown + 4u * (static_cast<std::uint32_t>(item) >> 5u)) >> (item & 31) & 1u) != 0u;
        const bool small = std::any_of(g->market.lots.begin(), g->market.lots.end(), [&](const MarketLot &l) { return l.item == item && l.from < 0; });
        if (known || small || all) goods.push_back(static_cast<std::uint16_t>(item));
    }
    for (const std::uint16_t item : goods) g_here.insert(item);
    g->market.shown = g_here;   // before the keeper speaks
    stock.insert(stock.begin(), goods.begin(), goods.end());
    g_shop = shop;
    std::fprintf(stderr, "[shelf] the stall opens: %zu of the hunters' %zu kinds\n", goods.size(), market_items(*g).size());
}

void shelf_shown(std::uint32_t list) { g_list = list; }

bool shelf_closes() {
    g_shop = g_list = 0u;
    return g_sold;
}

}  // namespace mhfu
