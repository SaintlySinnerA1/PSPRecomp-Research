// What the village's hunters sell (mods/living_world/mhfu_market.hpp), without the game.

#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_market.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

using namespace mhfu;

namespace {

const GuildNote kQuiet = [](const std::string &) {};
const std::vector<int> kSizes = {3, 2, 2, 2};

// Goods like the game's: of each monster and rank a thing at 53%, one at 30%, one
// that is dear, and nothing for the rest.
MarketGoods goods() {
    MarketGoods out;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) {
        const int first = 700 + from;
        out.carves[from] = {{53, first}, {30, first + 100}, {15, first + 200}, {2, 0}};
        out.price[first] = 2400;
        out.price[first + 100] = 1000;   // first + 200 may not be sold
    }
    out.carves[0][1].second = 340;       // and one is a small thing too, as the Giaprey Scale is
    for (const int small : {321, 328, 330, 340, 342}) { out.small.push_back(small); out.price[small] = 400; }
    return out;
}
const MarketGoods kGoods = goods();

Guild guild(std::uint32_t seed, bool on = true) {
    Guild g;
    g.market.on = on;
    guild_found(g, seed, kSizes);
    return g;
}
const GuildHunter *hunter(const Guild &g, int id) {
    for (const GuildHunter &h : g.hunters) if (h.id == id) return &h;
    return nullptr;
}
std::string without_market(const std::string &text) {
    std::istringstream in(text);
    std::string line, out;
    while (std::getline(in, line)) {
        bool ours = false;
        for (const char *tag : {"market ", "brought ", "lot ", "sold "}) ours = ours || line.rfind(tag, 0) == 0;
        if (!ours) out += line + "\n";
    }
    return out;
}

void allowed() {
    check(market_allows(53, 3, 0, 2400, false), "a hide may");
    check(!market_allows(14, 3, 0, 2400, false), "a rarity may not");
    check(!market_allows(53, 4, 0, 2400, false), "nor what is rare");
    check(!market_allows(53, 3, 2, 2400, false), "nor what has a mark");
    check(!market_allows(53, 3, 0, 11000, false), "nor what is dear");
    check(!market_allows(53, 3, 0, 0, false), "nor what has no price");
    check(!market_allows(53, 3, 0, 60, true), "nor what a shop has");
}

void the_counter() {
    long long shown = 0, bare = 0, bare_most = 0, looks = 0;
    for (std::uint32_t seed = 1; seed <= 20u; ++seed) {
        Guild g = guild(seed), plain = guild(seed, false);
        std::map<int, std::set<int>> won;   // hunter: what it has won against
        long long empty = 0;
        for (int hour = 0; hour < 500; ++hour) {
            for (int part = 0; part < 4; ++part) {
                guild_pass(g, 900, false, kQuiet);
                guild_pass(plain, 900, false, kQuiet);
                for (const MarketNote &n : g.market.notes) {
                    const GuildHunter *h = hunter(g, n.hunter);
                    if (h == nullptr) continue;
                    check(!guild_wants_sets(*h), "who saves for a set sells nothing");
                    check(h->parts[static_cast<std::size_t>(n.from)] > 0, "what is brought was hunted and won");
                    won[n.hunter].insert(n.from);
                }
            }
            market_lay_out(g, kGoods);
            check(g.market.notes.empty(), "all is laid out");
            std::map<int, int> pieces;
            std::set<int> kinds, small;
            for (const MarketLot &l : g.market.lots) {
                ++pieces[l.item];
                (l.from < 0 ? small : kinds).insert(l.item);
                if (l.from < 0) { const GuildHunter *who = hunter(g, l.hunter); check(who != nullptr && who->won + who->lost > 0 && !guild_wants_sets(*who), "small things are of who has been out"); }
                check(kGoods.price.count(l.item) != 0u, "only what may be sold");
                check(hunter(g, l.hunter) != nullptr, "whose it is is among us");
                if (l.from >= 0) check(l.item == 700 + l.from || l.item == (l.from == 0 ? 340 : 800 + l.from), "it is that monster's");
            }
            for (const auto &[item, n] : pieces) check(n >= 1 && n <= market::kPieces, "two of a kind at most");
            check(kinds.size() <= market::kKinds && small.size() <= market::kSmallKinds, "no more kinds than fit");
            check(market_items(g).size() == pieces.size(), "each once in the list");
            empty = kinds.empty() ? empty + 1 : 0;
            bare_most = std::max(bare_most, empty);
            bare += kinds.empty() ? 1 : 0;
            shown += static_cast<long long>(kinds.size());
            ++looks;
        }
        check(without_market(guild_write(g)) == without_market(guild_write(plain)), "the hunts are the same with it and without, while nobody buys");
        check(plain.market.notes.empty() && plain.market.lots.empty(), "without it there is nothing");
    }
    std::printf("the counter: %.1f kinds of hunters' goods at a look, bare %.1f%% of the time, %lld h at most\n", static_cast<double>(shown) / static_cast<double>(looks),
                100.0 * static_cast<double>(bare) / static_cast<double>(looks), bare_most);
    check(bare_most <= 10, "it is never bare for long");
}

void sales() {
    Guild g = guild(7u);
    guild_pass(g, 40 * 3600, false, kQuiet);
    market_lay_out(g, kGoods);
    const auto lot = std::find_if(g.market.lots.begin(), g.market.lots.end(), [](const MarketLot &l) { return l.from >= 0; });
    check(lot != g.market.lots.end(), "something lies there");
    if (lot == g.market.lots.end()) return;
    const int item = lot->item, who = lot->hunter, there = market_left(g, item), had = hunter(g, who)->money;
    const std::size_t all = g.market.lots.size();
    check(market_sell(g, item, 1, 2400) == 1 && market_left(g, item) == there - 1 && g.market.lots.size() == all - 1u, "one goes");
    check(hunter(g, who)->money == had + 24, "and its price to who brought it");
    check(g.market.sold.size() == 1u && g.market.sold[0].hunter == who && g.market.sold[0].item == item && g.market.sold[0].zenny == 2400, "it is written down");
    check(market_sell(g, item, 5, 2400) == there - 1 && market_left(g, item) == 0, "never more than there is");
    check(market_sell(g, item, 1, 2400) == 0, "nor from nothing");
    check(!market_lay_out(g, kGoods), "loading the village again brings nothing new");
    const std::size_t left = g.market.lots.size();
    guild_pass(g, 6 * 3600, false, kQuiet);
    market_lay_out(g, kGoods);
    check(g.market.lots.size() > left, "hunts do");
}

// The latest sale is the last on record, also when it joins an older one; a small thing is not back at once.
void latest() {
    Guild g = guild(3u);
    const int a = g.hunters[0].id, b = g.hunters[1].id;
    g.market.opened = true;
    g.market.lots = {{700, a, 0, 0, 0}, {701, b, 1, 0, 0}, {700, a, 0, 0, 0}, {321, b, -1, -1, 0}};
    market_sell(g, 700, 1, 2400);
    market_sell(g, 701, 1, 2400);
    market_sell(g, 700, 1, 2400);
    check(g.market.sold.size() == 2u && g.market.sold.back().hunter == a && g.market.sold.back().number == 2, "the last sale is the last");
    guild_pass(g, 5 * 3600, false, kQuiet);
    g.market.notes.clear();
    market_sell(g, 321, 1, 400);
    check(!market_lay_out(g, kGoods) && g.market.lots.empty(), "a small thing sold is not back at once");
    g.time += market::kSmallEvery;
    check(market_lay_out(g, kGoods), "but later");
}

// The counter's first day tells nothing the Elder has not heard, and names the place the hunter does.
void first_day() {
    int looked = 0, placed = 0, bare = 0;
    for (std::uint32_t seed = 1; seed <= 400u; ++seed) {
        Guild g = guild(seed, false);
        market_lay_out(g, kGoods);
        g.market.on = true;
        { Guild fresh = g; market_lay_out(fresh, kGoods); check(fresh.market.lots.empty(), "nobody has been out yet: nothing to sell"); ++bare; }
        guild_pass(g, 3000, false, kQuiet);
        g.market.notes.clear();
        std::map<int, int> untold;   // hunter: from
        for (const GuildParty &p : g.parties)
            for (const GuildHunter &h : g.hunters)
                if (h.party == p.id && p.state == PartyState::Back && h.last.won && h.last.at >= p.hunt.started && h.parts[static_cast<std::size_t>(p.hunt.target * 3 + p.hunt.rank)] == 1) untold[h.id] = p.hunt.target * 3 + p.hunt.rank;
        looked += static_cast<int>(untold.size());
        market_lay_out(g, kGoods);
        for (const MarketLot &l : g.market.lots) {
            if (l.from < 0) continue;
            check(untold.count(l.hunter) == 0u || untold[l.hunter] != l.from, "not before the Elder knows");
            const GuildHunter *h = hunter(g, l.hunter);
            if (h->last.won && h->last.target == l.from / 3) { check(l.map == h->last.map, "the place is the one the hunter tells of"); ++placed; }
        }
    }
    check(looked > 5 && placed > 5 && bare == 400, "there was something to look at");
}

void kept() {
    Guild g = guild(11u), back;
    guild_pass(g, 30 * 3600, false, kQuiet);
    market_lay_out(g, kGoods);
    market_sell(g, g.market.lots.front().item, 1, 400);
    guild_pass(g, 5 * 3600, false, kQuiet);
    check(!g.market.notes.empty(), "hunts not laid out yet are in it too");
    const std::string text = guild_write(g);
    back.market.on = true;
    check(guild_read(text, back) && guild_write(back) == text, "saved and read, the same");
    check(back.market.on, "and the switch stays");
    // A save from before: the counter is opened once, out of what they have hunted.
    Guild old;
    old.market.on = true;
    check(guild_read(without_market(text), old) && !old.market.opened, "a save from before is read");
    check(market_lay_out(old, kGoods) && old.market.opened && !old.market.lots.empty(), "and has something to show at once");
    // Nonsense is passed over, and the guild is there.
    Guild odd;
    check(guild_read(text + "lot x y\nlot 5000 1 0 0 0\nlot 700 1 99 0 0\nmarket 0 7 1\nbrought 1 -4 0 0\nsold 1 700 0 0 0\n", odd) && guild_write(odd) == text, "lines without sense are passed over");
    Guild far;
    check(guild_read(text + "lot 700 1 0 6 0\nlot 340 1 0 -1 0\nbrought 1 0 200 0\n", far), "a map this build does not have");
    for (const MarketLot &l : far.market.lots) check(l.from < 0 || (l.map >= 0 && l.map < 6), "is one of those it has");
    for (const MarketNote &n : far.market.notes) check(n.map >= 0 && n.map < 6, "in a note too");
    // Bought out many times over: still no more than fits.
    std::string many = text;
    for (int k = 0; k < 40; ++k) many += "lot " + std::to_string(700 + k) + " 1 " + std::to_string(k) + " 0 0\n";
    check(guild_read(many, odd), "too many lines are read");
    std::set<int> kinds;
    for (const MarketLot &l : odd.market.lots) if (l.from >= 0) kinds.insert(l.item);
    check(kinds.size() <= market::kKinds, "and cut to what fits");
}

// The same in one step or in many, and buying everything does not run away.
void steps_and_purses() {
    Guild one = guild(5u), many = guild(5u);
    guild_pass(one, 7200, false, kQuiet);
    for (int k = 0; k < 720; ++k) guild_pass(many, 10, false, kQuiet);
    check(guild_write(one) == guild_write(many), "one step or many");
    double rich = 0, usual = 0;
    for (std::uint32_t seed = 1; seed <= 10u; ++seed) {
        Guild g = guild(seed), plain = guild(seed, false);
        for (int hour = 0; hour < 500; ++hour) {
            guild_pass(g, 3600, false, kQuiet);
            guild_pass(plain, 3600, false, kQuiet);
            market_lay_out(g, kGoods);
            while (!g.market.lots.empty()) market_sell(g, g.market.lots.front().item, 2, 2400);
        }
        for (const GuildHunter &h : g.hunters) rich += h.armour;
        for (const GuildHunter &h : plain.hunters) usual += h.armour;
    }
    std::printf("armour after 500 h: %.1f, and %.1f when the player buys all there is\n", usual / 90.0, rich / 90.0);
    check(rich < usual * 1.6, "a rich player does not make them all masters");
}

}  // namespace

int main() {
    allowed();
    the_counter();
    sales();
    latest();
    first_day();
    kept();
    steps_and_purses();
    return 0;
}
