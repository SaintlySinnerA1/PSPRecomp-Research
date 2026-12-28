// The keepers' errands (mods/living_world/mhfu_errand.hpp), without the game: who asks for
// what and when, what is paid, how long it is remembered, and what is said of it.
#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_talk.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace mhfu;

namespace {
const std::vector<int> kWares = {0, 1, 2, 3, 1, 3, 4, 2};   // lane_wares()
const std::map<int, int> kSells = {{202, 60}, {75, 6}, {139, 15}, {292, 15}, {161, 45}, {219, 60}, {188, 78}};
const std::set<int> kEverywhere = {0, 1, 2, 3, 4, 5};

Guild founded(std::uint32_t seed) {
    Guild g;
    g.market.on = g.market.moves = g.errands.on = true;
    guild_found(g, seed, {3, 2, 2, 2});
    g.time = 1000;
    for (const auto &[item, pays] : kSells) g.market.names[item] = "Thing";
    return g;
}
Talker keeper(int stall) {
    Talker t;
    t.role = Talker::Role::Keeper;
    t.wares = kWares[static_cast<std::size_t>(stall)];
    t.stall = stall;
    t.sells = true;
    return t;
}
bool fits(const std::string &text) {
    std::string row, all;
    int rows = 0;
    for (std::istringstream in(talk_rows(text)); std::getline(in, row); ++rows) {
        if (row.size() > static_cast<std::size_t>(talk::kLetters)) return false;
        all += (rows == 0 ? "" : " ") + row;
    }
    if (rows > talk::kRows || all != text) std::fprintf(stderr, "does not fit: %s\n", text.c_str());
    return rows <= talk::kRows && all == text;
}
bool says(const Guild &g, const Talker &t, const std::string &what) {
    const std::vector<std::string> all = talk_lines(t, &g);
    return std::any_of(all.begin(), all.end(), [&](const std::string &l) { return l.find(what) != std::string::npos; });
}

void who_asks() {
    std::set<int> stalls, items, maps, counts;
    for (std::uint32_t seed = 1; seed <= 400; ++seed) {
        Guild g = founded(seed);
        g.time = 1000 + 37 * static_cast<long long>(seed);
        check(errand_lay_out(g, kWares, kSells, kEverywhere), "one comes at the first load");
        const Errand o = g.errands.open;
        const ErrandGood *e = errand_good(o.item, o.wares);
        check(e != nullptr && e->maps.count(o.map) != 0u && o.wares == kWares[static_cast<std::size_t>(o.stall)], "of its own wares, from where it is found");
        check(o.left == o.asked && o.left >= 3 && o.left <= 5 && o.each == std::max(errand::kLeast, 3 * kSells.at(o.item)), "a few, at three times a shop's price");
        stalls.insert(o.stall), items.insert(o.item), maps.insert(o.map), counts.insert(o.left);
        check(!errand_lay_out(g, kWares, kSells, kEverywhere) && g.errands.open.at == o.at, "it stays at the next load");
    }
    check(stalls.size() == kWares.size() && items.size() == kSells.size() && maps.size() == 6u && counts.size() == 3u, "all of them have their turn");
    for (std::uint32_t seed = 1; seed <= 50; ++seed) {
        Guild g = founded(seed);
        g.time += seed;
        check(errand_lay_out(g, kWares, kSells, {0}) && g.errands.open.map == 0, "only from where this character can go");
        Guild none = founded(seed);
        check(!errand_lay_out(none, kWares, kSells, {}) && !errand_lay_out(none, kWares, {}, kEverywhere) && !errand_lay_out(none, {5, -1}, kSells, kEverywhere) && none.errands.open.stall < 0, "nobody, else");
        none.errands.on = false;
        check(!errand_lay_out(none, kWares, kSells, kEverywhere) && none.errands.open.stall < 0, "nor when it is off");
    }
}

void by_the_roads() {
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        Guild g = founded(seed);
        g.time += 11 * seed;
        for (auto &w : g.market.ways) w = {10, -1, false};
        check(!errand_lay_out(g, kWares, kSells, kEverywhere), "wagons came from everywhere: nobody lacks anything");
        g.market.ways[4] = {0, -1, false};
        check(errand_lay_out(g, kWares, kSells, kEverywhere) && g.errands.open.map == 4, "from where none came");
        Guild s = founded(seed);
        s.time += 11 * seed;
        s.market.ways[2] = {0, 3, false};
        check(errand_lay_out(s, kWares, kSells, kEverywhere) && s.errands.open.map == 2, "where the hunters lost, before all else");
    }
}

void its_course() {
    Guild g = founded(3);
    check(errand_lay_out(g, kWares, kSells, kEverywhere), "one");
    g.errands.open.left = g.errands.open.asked = 4;
    const Errand o = g.errands.open;
    const int other = (o.stall + 1) % 8;
    int each = 0;
    check(errand_wants(g, o.stall, o.item, &each) == 4 && each == o.each, "wanted there");
    check(errand_wants(g, other, o.item) == 0 && errand_wants(g, -1, o.item) == 0 && errand_wants(g, o.stall, 7) == 0, "and nowhere else, nor anything else");
    check(errand_bring(g, other, o.item, 2) == 0 && errand_bring(g, o.stall, 7, 2) == 0 && errand_bring(g, o.stall, o.item, 0) == 0 && errand_bring(g, o.stall, o.item, -3) == 0 && g.errands.open.left == 4, "nothing for those");
    check(errand_bring(g, o.stall, o.item, 3) == 3 && errand_wants(g, o.stall, o.item) == 1 && errand_off(g, o.stall) == 0, "three of four");
    Guild back = founded(9);
    check(guild_read(guild_write(g), back) && guild_write(back) == guild_write(g) && back.errands.open.left == 1 && back.errands.on, "saved half done");
    g.time += 100;
    check(errand_bring(g, o.stall, o.item, 5) == 1 && g.errands.open.stall < 0 && errand_wants(g, o.stall, o.item) == 0, "no more than it asked for");
    check(errand_off(g, o.stall) == errand::kFriendOff && errand_off(g, other) == 0 && errand_off(g, -1) == 0, "that keeper is grateful, no other");
    check(guild_read(guild_write(g), back) && guild_write(back) == guild_write(g) && errand_off(back, o.stall) == errand::kFriendOff && back.errands.last_item == o.item, "saved done");
    const long long done = g.time;
    g.time = done + errand::kBetween - 1;
    check(!errand_lay_out(g, kWares, kSells, kEverywhere), "a while without");
    g.time = done + errand::kBetween;
    check(errand_lay_out(g, kWares, kSells, kEverywhere) && g.errands.open.item != o.item && g.errands.open.stall != o.stall, "then another, for something else");
    g.time = done + errand::kFriendFor;
    check(errand_off(g, o.stall) == 0, "thanks do not last for ever");
    // Nobody went.
    const Errand next = g.errands.open;
    g.time = next.at + errand::kFor - 1;
    check(!errand_lay_out(g, kWares, kSells, kEverywhere) && g.errands.open.stall == next.stall, "it waits");
    g.time = next.at + errand::kFor;
    check(errand_lay_out(g, kWares, kSells, kEverywhere) && g.errands.open.stall < 0 && errand_off(g, next.stall) == 0 && g.errands.last_item == next.item, "and gives up, without a grudge");
    // Two within the time of thanks: both keepers keep their word.
    Guild two = founded(12);
    two.errands.open = {1, 1, 0, 202, 3, 3, 180, two.time};
    check(errand_bring(two, 1, 202, 3) == 3, "the first");
    two.time += 75 * 60;
    two.errands.open = {2, 2, 0, 161, 3, 3, 135, two.time};
    check(errand_bring(two, 2, 161, 3) == 3 && errand_off(two, 1) != 0 && errand_off(two, 2) != 0, "and the next");
    check(guild_read(guild_write(two), back) && back.errands.done.size() == 2u && errand_off(back, 1) != 0 && errand_off(back, 2) != 0 && guild_write(back) == guild_write(two), "saved, both");
    two.time += 75 * 60;
    check(errand_off(two, 1) == 0 && errand_off(two, 2) != 0 && errand_thanks(two, 2)->item == 161, "each for as long as it was promised");
    // Nobody is out of what lies on the counter by the bridge.
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        Guild full = founded(seed);
        full.time += seed;
        full.market.lots.push_back({202, 1, -1, 0, full.time});
        check(errand_lay_out(full, {-1, 1}, kSells, {0}) && full.errands.open.item == 292, "not what lies there");
    }
    // Not what the hunters ask for at the same counter, and not what is no longer to be had.
    Guild odd = founded(4);
    errand_lay_out(odd, kWares, kSells, kEverywhere);
    std::map<int, int> less = kSells;
    less.erase(odd.errands.open.item);
    check(errand_lay_out(odd, kWares, less, kEverywhere) && odd.errands.open.stall < 0, "a thing that a shop sells after all");
}

void nonsense() {
    Guild g = founded(5), odd = founded(6);
    const std::string text = guild_write(g);
    check(text.find("errand") == std::string::npos, "nothing to say, nothing written");
    for (const char *line : {"errandopen 1 1 0 202 3 0 180 10", "errandopen 1 1 0 202 3 4 180 10", "errandopen 1 1 0 202 9 9 180 10", "errandopen 1 1 9 202 3 3 180 10", "errandopen 1 1 6 202 3 3 180 10", "errandopen -1 1 0 202 3 3 180 10", "errandopen 1 1 0 7 3 3 180 10",
                             "errandopen 1 4 0 202 3 3 180 10", "errandopen 1 -1 0 202 3 3 180 10", "errandopen 1 1 0 202 3 3 180 99999999", "errandopen 1 1 0 202 3 3 0 10", "errandopen x", "errandopen", "errandover 5 99999999", "errandover -1 4", "errandover", "erranddone 99 0 202 4", "erranddone 1 0 202 -4", "errandwhat 1 2 3"}) {
        check(guild_read(text + line + "\n", odd) && guild_write(odd) == text, line);
    }
    check(guild_read(text + "errandopen 1 1 0 202 3 3 180 10\n", odd) && odd.errands.open.left == 3, "and a good one is not");
}

void words() {
    for (std::size_t stall = 0; stall < kWares.size(); ++stall)
        for (const ErrandGood &e : errand_goods()) {
            if (e.wares != kWares[stall]) continue;
            for (const int map : e.maps)
                for (int left = 1; left <= 5; ++left) {
                    Guild g = founded(7);
                    g.errands.open = {static_cast<int>(stall), e.wares, map, e.item, 5, left, 9999, g.time};
                    const Talker t = keeper(static_cast<int>(stall));
                    g.market.ways[static_cast<std::size_t>(map)].off = 0;
                    if (left == 5) {
                        Guild came = g;
                        came.market.ways[static_cast<std::size_t>(map)].off = 10;
                        const std::string but = talk_lines(t, &came)[0];
                        check(fits(but) && but.rfind("A wagon came from the", 0) == 0, "the road is open again");
                    }
                    check(!says(g, t, "going that way"), "nobody spreads the word of its own stall");
                    const std::vector<std::string> all = talk_lines(t, &g);
                    check(all[0].find(left == 5 ? "Bring me five" : "all set") != std::string::npos && all[1].find("sell it here") != std::string::npos, "that first");
                    for (const std::string &l : all) check(fits(l), "a line fits the talk box");
                    check(fits(talk_goodbye(t, &g, MarketTrade::PlayerErrand)) && talk_goodbye(t, &g, MarketTrade::PlayerErrand).find("more would be perfect") != std::string::npos, "part of it");
                    Talker resident, next = keeper((static_cast<int>(stall) + 1) % 8);
                    check(says(g, resident, std::string(e.many) + " from the") && !says(g, next, "all set") && !says(g, next, "Bring me five"), "the village talks of it, the other keepers do not ask");
                    for (const std::string &l : talk_lines(resident, &g)) check(fits(l), "and that fits");
                    Guild off = g;
                    off.errands.on = false;
                    check(!says(off, t, "Bring me") && !says(off, t, "all set") && !says(off, resident, std::string(e.many) + " from the"), "off is off");
                }
            Guild g = founded(8);
            g.errands.done = {{static_cast<int>(stall), *e.maps.begin(), e.item, g.time}};
            const Talker t = keeper(static_cast<int>(stall));
            check(says(g, t, "came just in time") && fits(talk_lines(t, &g)[0]) && fits(talk_goodbye(t, &g, MarketTrade::PlayerErrand)), "thanks");
            g.time += errand::kFriendFor;
            check(!says(g, t, "came just in time"), "for a while");
        }
}
}  // namespace

int main() {
    who_asks();
    by_the_roads();
    its_course();
    nonsense();
    words();
    std::set<std::string> signs;   // 31 letters fit on the hall's paper
    for (int stall = 0; stall < 8; ++stall) signs.insert(errand_sign(stall));
    check(signs.size() == 8u && errand_sign(4) == "Keepsake stall, upper street", "each stall has a sign of its own");
    for (const std::string &s : signs) check(s.size() <= 30u, "and it fits");
    return 0;
}
