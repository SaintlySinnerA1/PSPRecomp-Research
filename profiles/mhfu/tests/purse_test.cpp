// The hunters' own money (mhfu_guild.cpp, mhfu_market.cpp): they pay for what they take
// along, sell what they carve, and buy from each other; and get on as they did before.
#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_market.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

using namespace mhfu;
using namespace mhfu::guild;

namespace {
const GuildNote kQuiet = [](const std::string &) {};
const std::vector<int> kSizes = {3, 2, 2, 2};

// Prices like the game's. A body brings about 1,600z, 3,500z and 9,200z by rank; a
// monster's own differ, the harder ones bring more.
GuildPrices prices() {
    GuildPrices out;
    out.potion = 66;
    out.whetstone = 80;
    out.hot = 250;
    out.cool = 300;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) {
        const int piece = (from % 3 == 0 ? 530 : from % 3 == 1 ? 1170 : 3070) * (6 + guild_targets()[static_cast<std::size_t>(from / 3)].level) / 10;
        out.bodies[from] = {3, {{53, piece}, {30, piece * 5 / 4}, {15, piece / 2}, {2, 0}}};
    }
    return out;
}
MarketGoods goods() {
    MarketGoods out;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) {
        out.carves[from] = {{53, 700 + from}, {30, 800 + from}, {15, 900 + from}, {2, 0}};
        out.price[700 + from] = 2400 + 2000 * (from % 3);
        out.price[800 + from] = 1000;
        out.needed[from] = {{700 + from, 480 + 400 * (from % 3)}, {900 + from, 980}};
    }
    for (const int small : {321, 328, 330, 340, 342}) { out.small.push_back(small); out.price[small] = 400; }
    return out;
}
const GuildPrices kPrices = prices();
const MarketGoods kGoods = goods();

Guild guild(std::uint32_t seed, bool own_money = true) {
    Guild g;
    g.market.on = true;
    if (own_money) g.prices = kPrices;
    g.market.moves = own_money;   // and the counter's prices with them
    guild_found(g, seed, kSizes);
    return g;
}
long long purses(const Guild &g) {
    long long all = 0;
    for (const GuildHunter &h : g.hunters) all += guild_purse(h);
    return all;
}
// Every zenny has come from somewhere and gone somewhere.
void balance(const Guild &g) {
    const GuildBooks &b = g.books;
    check(purses(g) == b.came + b.fees + b.carves + b.sales - b.supplies - b.gear - b.notes - b.counter - b.left, "the books balance");
    for (const GuildHunter &h : g.hunters) check(h.money >= 0 && h.change >= 0 && h.change < 100, "no purse below nothing");
}

// 60 worlds of 500 hours, beside the same with free supplies; a village load each hour. The
// armour is what they wear over all that time: at one moment nine hunters differ by chance.
void as_well_off_as_before() {
    constexpr std::uint32_t kWorlds = 60u;
    struct Sum { double armour[2]{}, looks[2]{}, won{0}, hunts{0}, ended[4]{}, top{0}, sets{0}, heads{0}; } now, was;
    long long helped = 0, supplies = 0, fees = 0, carves = 0;
    int deals = 0, kinds = 0;
    for (std::uint32_t seed = 1; seed <= kWorlds; ++seed)
        for (const bool own : {true, false}) {
            Guild g = guild(seed * 7919u, own);
            Sum &s = own ? now : was;
            std::size_t dealt = 0;
            std::map<int, std::pair<int, int>> tally;   // won, lost: of all who ever were
            long long last = -1;
            for (int hour = 0; hour < 500; ++hour) {
                guild_pass(g, 3600, false, kQuiet);
                market_lay_out(g, kGoods);
                balance(g);
                if (own) kinds += static_cast<int>(market_items(g).size());
                if (!g.market.deals.empty() && g.market.deals.back().time != last) { last = g.market.deals.back().time; ++dealt; }
                for (const GuildHunter &h : g.hunters) { s.armour[hour >= 150] += h.armour; ++s.looks[hour >= 150]; tally[h.id] = {h.won, h.lost}; }
            }
            for (const auto &[id, t] : tally) { s.won += t.first; s.hunts += t.first + t.second; }
            for (const GuildHunter &h : g.hunters) { s.top += guild_rank(h) == 2; s.sets += h.set >= 0; ++s.heads; }
            for (int k = 1; k < 4; ++k) s.ended[k] += g.ended[static_cast<std::size_t>(k)];
            if (!own) { check(dealt == 0u && g.books.supplies == 0 && g.books.carves == 0, "without prices, as before"); continue; }
            deals += static_cast<int>(dealt);
            helped += g.books.helped;
            supplies += g.books.supplies;
            fees += g.books.fees;
            carves += g.books.carves;
        }
    const auto row = [](const char *name, const Sum &s) {
        std::printf("%s: armour %.2f in the first 150 h, %.2f from then to 500 h; %.1f%% won; %.0f dead, %.0f hurt for good, %.0f moved on; %.0f in G rank, %.0f in a monster's set\n", name, s.armour[0] / s.looks[0], s.armour[1] / s.looks[1], 100 * s.won / s.hunts, s.ended[1], s.ended[2], s.ended[3], s.top, s.sets);
    };
    row("before", was);
    row("own money", now);
    const double hours = kWorlds * 500.0;
    std::printf("an hour, all hunters: fees %.0fz, carves %.0fz, supplies %.0fz, the Guild helps with %.0fz (%.2f%%); %d deals at the counter in all, %.1f kinds lie there\n", fees / hours, carves / hours, supplies / hours, helped / hours, 100.0 * helped / (supplies + helped), deals, kinds / hours);
    for (int k = 0; k < 2; ++k) check(std::abs(now.armour[k] / now.looks[k] / (was.armour[k] / was.looks[k]) - 1.0) < 0.06, "their pace is what it was");
    check(now.won / now.hunts > was.won / was.hunts - 0.02 && now.won / now.hunts < was.won / was.hunts + 0.02, "they win as often");
    check(now.ended[1] < was.ended[1] * 1.3 && now.ended[1] > was.ended[1] * 0.7, "and die no more often");
    check(now.top * 8 < now.heads, "few get to G rank");
    check(helped > 0 && helped * 50 < supplies, "now and then the Guild has to help, not often");
    check(deals > 600, "they do trade among themselves");
}

// What a trip costs, and who pays.
void a_trip() {
    int poor = 0, blades = 0, warm = 0;
    for (std::uint32_t seed = 1; seed <= 200u; ++seed) {
        Guild g = guild(seed);
        for (GuildHunter &h : g.hunters) {
            h.potions = static_cast<int>(seed % 12u);
            h.money = static_cast<int>(seed % 9u);
            h.change = 37;
        }
        const Guild before = g;
        check(guild_set_off(g, 1, kQuiet), "sets off");
        const int map = guild_hunt_map(g.parties[1].hunt);
        for (std::size_t k = 0; k < g.hunters.size(); ++k) {
            const GuildHunter &h = g.hunters[k], &b = before.hunters[k];
            if (h.party != 1) { check(guild_purse(h) == guild_purse(b) && h.potions == b.potions, "who stays pays nothing"); continue; }
            const int weapon = guild_weapon(h);
            const bool gun = weapon == 10 || weapon == 1 || weapon == 5;
            const int costs = 66 * std::max(0, 10 - b.potions) + (gun ? 0 : 80) + (map == 0 ? 250 : map == 1 || map == 4 ? 300 : 0);
            blades += gun ? 0 : 1;
            warm += map == 0 ? 1 : 0;
            check(h.potions == kPotions, "ten potions, whatever the purse");
            check(guild_purse(h) == std::max(0ll, guild_purse(b) - costs), "paid as far as it goes");
            check((h.guild_paid == g.time) == (guild_purse(b) < costs), "and the Guild pays the rest");
            poor += h.guild_paid >= 0 ? 1 : 0;
        }
    }
    check(poor > 50 && blades > 50 && warm > 5, "all of it was tried");
}

// The same in one step or many, and through a save.
void kept() {
    for (std::uint32_t seed = 1; seed <= 12u; ++seed) {
        Guild one = guild(seed), many = guild(seed);
        market_lay_out(one, kGoods);
        market_lay_out(many, kGoods);
        guild_pass(one, 36000, false, kQuiet);
        for (int k = 0; k < 3600; ++k) guild_pass(many, 10, false, kQuiet);
        check(guild_write(one) == guild_write(many), "one step or many");
        for (int k = 0; k < 30; ++k) { guild_pass(one, 3600, false, kQuiet); market_lay_out(one, kGoods); }
        Guild back;
        back.market.on = true;
        back.prices = kPrices;
        check(guild_read(guild_write(one), back) && guild_write(back) == guild_write(one), "saved and read, the same");
        check(back.prices.potion == 66, "a save does not take the prices away");
        for (Guild *g : {&one, &back}) { guild_pass(*g, 36000, false, kQuiet); market_lay_out(*g, kGoods); }
        check(guild_write(back) == guild_write(one), "and goes on the same");
        // An older build's save has none of these lines.
        std::string text = guild_write(one), old;
        for (std::size_t at = 0, end = 0; at < text.size(); at = end + 1) {
            end = text.find('\n', at);
            const std::string line = text.substr(at, end - at);
            if (line.rfind("purse ", 0) != 0 && line.rfind("deal ", 0) != 0) old += line + "\n";
        }
        check(guild_read(old + "purse 1 5000 0\npurse x\ndeal 1 2 99999 5 5\n", back) && back.hunters.size() == one.hunters.size(), "it is read, and nonsense passed over");
        for (std::size_t k = 0; k < one.hunters.size(); ++k) check(back.hunters[k].money == one.hunters[k].money && back.hunters[k].change == 0, "with the coins it had");
    }
}

// At the counter: a hunter who needs a piece buys it, and what the player sells lies there.
void the_counter() {
    int bought = 0, own = 0, refused = 0, taken = 0;
    for (std::uint32_t seed = 1; seed <= 40u; ++seed) {
        Guild g = guild(seed);
        guild_pass(g, 36000, false, kQuiet);
        market_lay_out(g, kGoods);
        g.market.lots.clear();
        g.market.deals.clear();
        g.market.notes.clear();
        const int item = 700 + 3 * static_cast<int>(seed % 15u);
        check(market_take(g, kGoods, 5, 3) == 0, "what may not lie there does not");
        check(market_take(g, kGoods, item, 5) == market::kPieces && market_left(g, item) == market::kPieces, "two of a kind and no more");
        for (int k = 0; k < 40; ++k) market_take(g, kGoods, 700 + k, 1);
        check(market_items(g).size() == market::kKinds, "six kinds and no more");
        for (const int small : kGoods.small) market_take(g, kGoods, small, 1);
        check(market_items(g).size() == market::kKinds + market::kSmallKinds, "and two small ones");
        g.market.lots.clear();
        check(market_take(g, kGoods, item, 2) == 2, "again");
        // One at home that wants just that.
        GuildHunter &h = g.hunters[static_cast<std::size_t>(seed) % g.hunters.size()];
        const int from = item - 700;
        for (GuildHunter &o : g.hunters) o.parts.fill(0);
        h.look = (h.look & ~(0xFFFu << 20)) | (100u << 20);   // one of those who save for sets
        check(guild_wants_sets(h), "it saves");
        h.set = -1;
        h.fate = Fate::None;
        h.hurt_until = 0;
        h.parts[static_cast<std::size_t>(from)] = 1;
        for (GuildParty &p : g.parties) p.state = PartyState::Home;
        h.money = 23;
        h.change = 99;
        Guild poor = g;
        market_lay_out(poor, kGoods);
        check(poor.market.deals.empty(), "2,399z do not buy it");
        ++refused;
        Guild out = g;
        for (GuildHunter &o : out.hunters) o.money = 500;
        for (GuildParty &p : out.parties) p.state = PartyState::Out;
        market_lay_out(out, kGoods);
        check(out.market.deals.empty(), "nor does who is out on a hunt");
        const int price = kGoods.price.at(item);
        h.money = 500;
        const long long purse = guild_purse(h);
        const int id = h.id;
        market_lay_out(g, kGoods);
        check(g.market.deals.size() == 1u && g.market.deals[0].buyer == id && g.market.deals[0].seller == 0 && g.market.deals[0].item == item, "it buys the player's");
        for (const GuildHunter &o : g.hunters)
            if (o.id == id) check(guild_purse(o) == purse - price && o.parts[static_cast<std::size_t>(from)] == 2, "pays the price on the list, and is a step nearer");
        check(market_left(g, item) == 1, "one is left");
        market_lay_out(g, kGoods);
        check(g.market.deals.size() == 1u, "and nobody buys the counter empty at once");
        ++bought;
        // Back to the player: nobody is paid, nobody is thanked.
        const long long all = purses(g);
        int paid = -1;
        g.market.lots.push_back({901, id, from, 0, g.time});
        check(market_sell(g, 901, 1, 700, &paid) == 1 && paid == id && purses(g) == all + 700, "a hunter's is the hunter's");
        check(market_sell(g, item, 1, price, &paid) == 1 && paid == 0 && purses(g) == all + 700 && g.market.sold.size() == 1u, "the player's own comes back for its price");
        // A small thing nobody of them needs does not lie there for good.
        for (const int small : kGoods.small) if (market_take(g, kGoods, small, 1) == 1) {
            const auto its = [&] { return std::count_if(g.market.lots.begin(), g.market.lots.end(), [&](const MarketLot &l) { return l.hunter == 0 && l.item == small; }); };
            check(its() == 1, "it lies there");
            g.time += market::kSmallEvery;
            market_lay_out(g, kGoods);
            check(its() == 0, "and has found a taker");
            ++taken;
            break;
        }
        ++own;
    }
    check(bought == 40 && own == 40 && refused == 40 && taken > 10, "all of it was tried");
}

// A player who fills all notes, buys all and sells all: the books hold, and nobody gets rich by it.
void a_busy_player() {
    double busy = 0, idle = 0;
    for (std::uint32_t seed = 1; seed <= 10u; ++seed) {
        Guild g = guild(seed), other = guild(seed);
        for (int hour = 0; hour < 500; ++hour) {
            guild_pass(g, 3600, false, kQuiet);
            guild_pass(other, 3600, false, kQuiet);
            market_lay_out(other, kGoods);
            market_lay_out(g, kGoods);
            for (const MarketWant &w : market_notes(g)) market_buy(g, w.item, w.left);
            if (hour % 3 == 0) for (const int item : market_items(g)) market_sell(g, item, 2, kGoods.price.at(item));
            else market_take(g, kGoods, 700 + static_cast<int>((seed * 7u + static_cast<unsigned>(hour)) % 45u), 2);
            balance(g);
        }
        for (const GuildHunter &h : g.hunters) busy += h.armour / 90.0;
        for (const GuildHunter &h : other.hunters) idle += h.armour / 90.0;
    }
    std::printf("armour after 500 h: %.1f alone, %.1f with a player who trades each hour\n", idle, busy);
    check(busy < idle * 1.6, "it helps them, and does not make them all masters");
}
}  // namespace

int main() {
    a_trip();
    the_counter();
    kept();
    as_well_off_as_before();
    a_busy_player();
    return 0;
}
