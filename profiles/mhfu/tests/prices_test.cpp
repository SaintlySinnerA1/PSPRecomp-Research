// The prices on the Lower Lane (mhfu_market.hpp, mhfu_stalls.hpp): what the roads from the
// hunting maps make of them, and what the hunters' counter asks.
#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_market.hpp"
#include "mhfu_stalls.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <set>
#include <string>

using namespace mhfu;
using namespace mhfu::market;

namespace {
const GuildNote kQuiet = [](const std::string &) {};
const std::vector<int> kSizes = {3, 2, 2, 2};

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
const MarketGoods kGoods = goods();

// With a purse of their own they buy from each other too.
GuildPrices prices() {
    GuildPrices out;
    out.potion = 66;
    out.whetstone = 80;
    out.hot = 250;
    out.cool = 300;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) out.bodies[from] = {3, {{70, from % 3 == 0 ? 600 : from % 3 == 1 ? 1300 : 3400}, {30, 700}}};
    return out;
}

Guild guild(std::uint32_t seed, bool moves = true, bool purses = false) {
    Guild g;
    if (purses) g.prices = prices();
    g.market.on = true;
    g.market.moves = moves;
    guild_found(g, seed, kSizes);
    return g;
}
std::array<int, kMaps> offs(const Guild &g) {
    std::array<int, kMaps> out{};
    for (std::size_t k = 0; k < kMaps; ++k) out[k] = g.market.ways[k].off;
    return out;
}

// Never above the game's price, never a gain, and never nothing.
void the_price() {
    for (int day = 1; day <= 3000; ++day)
        for (const int sells : {0, day / 10, day / 2, day * 9 / 10, day}) {
            int before = day;
            for (const int off : kRoadOff) {
                const int asks = market_lane_price(day, sells, off);
                check(asks <= day && asks >= sells && asks >= 1 && asks <= before, "between what it sells for and the game's price, and less with more off");
                check(asks * 100 >= day * (100 - off), "rounded up");
                before = asks;
            }
            check(market_lane_price(day, sells, 0) == day, "nothing off is the game's price");
        }
    check(market_lane_price(66, 6, 5) == 63 && market_lane_price(66, 6, 10) == 60 && market_lane_price(66, 6, 20) == 53, "a potion");
}

// Every map has something on every kind of food and wares stall, and no thing a map that is not there.
void origins() {
    std::array<int, kMaps> things{};
    int none = 0;
    for (unsigned item = 1; item < 1200u; ++item) {
        bool sold = false;
        for (int wares = 0; wares < 5; ++wares) sold = sold || stall_sells(wares, item);
        const int from = stall_from(item);
        check(from >= -1 && from < static_cast<int>(kMaps), "one of the maps, or none");
        check(from < 0 || sold, "only what a stall can have");
        if (from >= 0) ++things[static_cast<std::size_t>(from)];
        else if (sold) ++none;
    }
    for (const int n : things) check(n >= 5, "each map sends several things");
    check(stall_from(177) == 0 && stall_from(170) == 1 && stall_from(163) == 5, "mushrooms from the snow, cactus flowers from the desert, herbs from the forest");
    check(stall_from(151) == -1 && stall_from(0) == -1, "a spit grows nowhere");
}

void one_road() {
    Guild g = guild(1u);
    g.time = 100000;
    const auto look = [&] { market_lay_out(g, kGoods); return g.market.ways[2]; };
    check(look().off == 0 && look().lost_to < 0, "nothing heard: the game's price, and nobody to blame");
    market_road(g, 2, true, 4, g.time - 9000 + 60);
    check(look().off == 5, "one won");
    market_road(g, 2, true, 4, g.time - 200);
    market_road(g, 2, true, 4, g.time - 100);
    check(look().off == 20, "three won");
    market_road(g, 2, true, 4, g.time - 50);
    check(look().off == 20 && g.market.roads[2].won.size() == 3u, "no more than that");
    // News in another order than it happened.
    market_road(g, 2, false, 4, g.time - 100);
    check(look().off == 5 && look().lost_to < 0, "what was won after the loss still counts");
    market_road(g, 2, true, 4, g.time - 150);
    check(look().off == 5, "what was won before it does not");
    market_road(g, 2, false, 7, g.time - 10);
    check(look().off == 0 && look().lost_to == 7, "lost: shut, and by whom");
    // The player opens it, and does not make it busier.
    check(market_road_player(g, 2) && look().off == 10 && look().player && look().lost_to < 0, "the player opens the road");
    g.time += 10;
    check(!market_road_player(g, 2) && look().off == 10, "once");
    market_road(g, 2, true, 4, g.time - 5);
    check(look().off == 10 && look().player, "a party's does not come on top");
    market_road(g, 2, true, 4, g.time - 4);
    check(look().off == 10 && !look().player, "with two of theirs it is theirs");
    market_road(g, 2, true, 4, g.time - 3);
    check(look().off == 20, "and with three as busy as it gets");
    // A loss from before the player's win, told after it, does not shut the road again; whatever was known before.
    for (const bool busy : {false, true}) {
        Guild late = guild(3u);
        late.time = 200000;
        if (busy) market_road(late, 0, true, 5, late.time - 3000);
        check(market_road_player(late, 0), "cleared");
        market_road(late, 0, false, 5, late.time - 300);
        market_lay_out(late, kGoods);
        check(late.market.ways[0].off == 10 && late.market.ways[0].player && late.market.ways[0].lost_to < 0, "the player was there after them");
        market_road(late, 0, false, 5, late.time + 300);
        late.time += 400;
        market_lay_out(late, kGoods);
        check(late.market.ways[0].off == 0 && !late.market.ways[0].player && late.market.ways[0].lost_to == 5, "a later one does");
    }
    {   // And a win that grows old leaves the player's.
        Guild old = guild(3u);
        old.time = 200000;
        market_road(old, 0, true, 5, old.time - 100);
        market_road(old, 0, true, 5, old.time - 90);
        old.time += kRoadFor - 200;
        check(!market_road_player(old, 0), "busy already");
        old.time += 150;
        market_lay_out(old, kGoods);
        check(old.market.ways[0].off == 10 && old.market.ways[0].player, "the player's still counts");
    }
    const std::string text = guild_write(g);
    Guild back;
    back.market.on = back.market.moves = true;
    check(guild_read(text, back) && guild_write(back) == text, "saved and read, the same");
    market_lay_out(back, kGoods);
    market_lay_out(g, kGoods);
    check(offs(back) == offs(g), "and the prices with it");
    g.time += kRoadFor;
    check(look().off == 0 && !look().player && look().lost_to < 0, "old news is no news");
    // Switched off, or lines without sense.
    Guild off = back;
    off.market.moves = false;
    market_lay_out(off, kGoods);
    check(offs(off) == std::array<int, kMaps>{} && off.market.percent.empty(), "the control: the game's prices");
    Guild odd;
    odd.market.on = true;
    check(guild_read(text + "road 9 1 1 -1 5\nroad 1 99999999 1 -1\nroad x\nroad -1 2 2 -1\n", odd) && guild_write(odd) == text, "nonsense is passed over");
    check(guild_read(text + "road 1 50 99 -1 40 60 99999999 70\n", odd) && odd.market.roads[1].lost_to == -1 && odd.market.roads[1].won == std::vector<long long>({60, 70}), "and what cannot be is left out");
    // A new world, and only the player has been out there.
    Guild young, again;
    young.market.on = true;
    guild_found(young, 8, {3, 2, 2, 2});
    young.time = 500;
    check(market_road_player(young, 1) && guild_read(guild_write(young), again) && again.market.roads[1].player_at == young.market.roads[1].player_at && young.market.roads[1].player_at >= 0, "a road that only the player opened is saved");
    market_road(g, -1, true, 1, 5);
    market_road(g, 6, false, 1, 5);
    check(!market_road_player(g, -1) && !market_road_player(g, 6), "a map that is not there");
}

// What a party did shows in no price before the village has heard of it.
void no_news_by_price() {
    int back = 0, told = 0;
    for (std::uint32_t seed = 1; seed <= 60u; ++seed) {
        Guild g = guild(seed);
        for (int k = 0; k < 200; ++k) {
            // In the village: parties come home and wait to be told.
            const auto roads = [&] { std::string out; for (const MarketRoad &r : g.market.roads) out += std::to_string(r.lost_at) + "," + std::to_string(r.won.size()) + (r.won.empty() ? "" : std::to_string(r.won.back())) + ";"; return out; };
            const std::string before = roads();
            guild_pass(g, 300, true, kQuiet);
            check(roads() == before, "nothing is known while nobody has told");
            for (GuildParty &p : g.parties) if (p.state == PartyState::Back) {
                ++back;
                const int map = guild_hunt_map(p.hunt);
                const bool won = p.won;
                const long long ended = p.due - guild::kNewsFor;
                check(ended <= g.time, "it is over");
                const std::string now = roads();
                guild_told(g, p.id);
                if (map >= static_cast<int>(kMaps)) { check(roads() == now, "the Great Forest has no road to the lane"); ++told; continue; }
                const MarketRoad &r = g.market.roads[static_cast<std::size_t>(map)];
                const bool late = r.won.size() == 3u && r.won.front() > ended;   // three later ones are known already, and no more count
                check(won ? late || r.lost_at >= ended || std::find(r.won.begin(), r.won.end(), ended) != r.won.end() : r.lost_at >= ended, "told, it is known by the day it happened");
                ++told;
            }
            guild_pass(g, 1800, false, kQuiet);
        }
    }
    check(back > 200 && told == back, "there was news");
}

// Whose the big one was that fell on the player's quest.
void whose() {
    Guild g = guild(9u);
    g.time = 50000;
    GuildParty &p = g.parties.front();
    const int target = 2, kind = guild_targets()[2].kind, map = guild_targets()[2].maps.front();
    const long long began = g.time - 1000;
    const std::map<int, int> one = {{kind, 1}}, other = {{kind + 100, 1}};
    const auto end = [&](bool won, long long at, PartyState state) {
        p.state = state;
        p.won = won;
        p.hunt = {};
        p.hunt.target = target;
        p.hunt.beside = 5;
        for (GuildHunter &h : g.hunters) if (h.party == p.id) { h.last = {}; h.last.target = target; h.last.won = won; h.last.at = at; h.last.map = map; }
    };
    check(market_players_own(g, map, began, one) == 1, "nobody else was there");
    end(true, g.time - 10, PartyState::Back);
    check(market_players_own(g, map, began, one) == 0, "slain by a party, in sight or out of it: theirs");
    check(market_players_own(g, map, began, {{kind, 2}}) == 1, "the second is the player's");
    check(market_players_own(g, map, began, other) == 1, "as is another kind");
    check(market_players_own(g, map == 0 ? 1 : 0, began, one) == 1, "theirs was on another map");
    end(true, g.time - 700, PartyState::Home);
    check(market_players_own(g, map, began, one) == 0, "told already: theirs all the same");
    end(true, began - 1, PartyState::Back);
    check(market_players_own(g, map, began, one) == 1, "that was before this quest");
    end(false, g.time - 10, PartyState::Back);
    check(market_players_own(g, map, began, one) == 1, "they lost to it, and the player did not");
    end(false, began - 5000, PartyState::Out);
    p.hunt.by = GuildHunt::By::Field;
    check(market_players_own(g, map, began, one) == 0, "they are at it still: it is theirs");
    p.hunt.by = GuildHunt::By::Guild;
    check(market_players_own(g, map, began, one) == 1, "out, but not with this one");
}

// A kill nobody has told of makes no piece dearer.
void no_news_by_the_counter() {
    int tried = 0;
    std::map<std::pair<int, int>, int> seen;
    for (std::uint32_t seed = 1; seed <= 400u; ++seed) {
        Guild g = guild(seed);
        guild_pass(g, 20 * 3600, false, kQuiet);
        for (GuildParty &p : g.parties) {
            const std::size_t from = static_cast<std::size_t>(p.hunt.target * 3 + p.hunt.rank);
            if (p.hunt.target < 0) continue;
            Guild now = g;
            const int item = 700 + static_cast<int>(from);
            now.market.wants.clear();
            now.market.lots = {{item, now.hunters.front().id, static_cast<int>(from), 0, now.time}};
            for (GuildHunter &h : now.hunters) h.parts[from] = 0;
            for (GuildParty &o : now.parties) o.state = PartyState::Home;
            GuildHunter *who = nullptr;
            for (GuildHunter &h : now.hunters) if (h.party == p.id && who == nullptr) { h.parts[from] = 1; if (guild_saves_for(h, static_cast<int>(from), -1)) who = &h; else h.parts[from] = 0; }
            if (who == nullptr) continue;
            for (GuildParty &o : now.parties) if (o.id == p.id) { o.state = PartyState::Back; o.won = true; o.hunt.started = now.time - 100; }
            who->last.target = p.hunt.target;
            who->last.won = true;
            who->last.caught = false;
            who->last.at = now.time;
            const auto percent = [&](Guild look) { market_lay_out(look, kGoods); const auto it = look.market.percent.find(item); return it == look.market.percent.end() ? 0 : it->second; };
            if (percent(now) == 0 || market_left(now, item) != 1) continue;
            const int before = percent(now);
            for (GuildParty &o : now.parties) o.state = PartyState::Home;
            const int after = percent(now);
            if (after == 0) continue;   // bought on the spot
            ++seen[{before, after}];
            check((before == 100 && after == 125) || (before == 85 && after == 100), "dearer only once it is told");
            ++tried;
        }
    }
    for (const auto &[pair, number] : seen) std::printf("untold %d, told %d: %d times\n", pair.first, pair.second, number);
    check(tried > 20, "it was tried");
}

// How the prices come out over many days: no map always dear, none always cheap.
void the_days() {
    std::array<std::array<int, 4>, kMaps> seen{};
    int looks = 0, changed = 0;
    for (std::uint32_t seed = 1; seed <= 30u; ++seed) {
        Guild g = guild(seed);
        guild_pass(g, 10 * 3600, false, kQuiet);
        for (int hour = 0; hour < 200; ++hour) {
            const auto before = offs(g);
            guild_pass(g, 2000, false, kQuiet);
            market_lay_out(g, kGoods);
            changed += offs(g) != before ? 1 : 0;
            ++looks;
            for (std::size_t k = 0; k < kMaps; ++k) ++seen[k][static_cast<std::size_t>(std::find(std::begin(kRoadOff), std::end(kRoadOff), g.market.ways[k].off) - std::begin(kRoadOff))];
        }
    }
    for (std::size_t k = 0; k < kMaps; ++k) {
        std::printf("%-17s", guild_map_name(static_cast<int>(k)));
        for (std::size_t n = 0; n < 4u; ++n) std::printf("  %2d%% off: %4.1f%%", kRoadOff[n], 100.0 * seen[k][n] / looks);
        std::printf("\n");
        for (std::size_t n = 0; n < 4u; ++n) check(seen[k][n] * 100 > looks * 10 && seen[k][n] * 100 < looks * 45, "each price is met on each map, none nearly always");
    }
    std::printf("something is new at %.0f%% of the looks\n", 100.0 * changed / looks);
}

// The hunters' counter: dearer when one of them needs it, less when two lie there; and that is what a hunter pays.
void the_counter() {
    std::array<int, 4> seen{};
    int deals = 0, dearer = 0;
    for (std::uint32_t seed = 1; seed <= 40u; ++seed) {
        Guild g = guild(seed, true, true), plain = guild(seed, false, true);
        for (int hour = 0; hour < 100; ++hour) {
            guild_pass(g, 3600, false, kQuiet);
            guild_pass(plain, 3600, false, kQuiet);
            market_lay_out(g, kGoods);
            market_lay_out(plain, kGoods);
            for (const int item : market_items(plain)) check(market_price(plain, kGoods, item) == kGoods.price.at(item), "the control: the game's prices");
            for (const int item : market_items(g)) {
                const int full = kGoods.price.at(item), asks = market_price(g, kGoods, item), percent = g.market.percent.at(item);
                check(percent == 85 || percent == 100 || percent == 125, "one of three");
                check(asks == (full * percent + 99) / 100, "and that is the price");
                check(percent != 85 || market_left(g, item) == kPieces, "less for two only");
                ++seen[percent == 85 ? 0u : percent == 100 ? 1u : 2u];
                // One is taken: what is left costs what it did.
                if (hour % 9 == 0 && market_left(g, item) == kPieces) { market_sell(g, item, 1, asks); check(market_price(g, kGoods, item) == asks, "not dearer in the hand"); }
            }
            for (const MarketDeal &d : g.market.deals) if (d.time == g.time) {
                const int full = kGoods.price.at(d.item);
                check(d.zenny == full || d.zenny == (full * 85 + 99) / 100 || d.zenny == (full * 125 + 99) / 100, "a hunter pays what is asked");
                dearer += d.zenny > full ? 1 : 0;
                ++deals;
            }
        }
    }
    std::printf("the counter: %d at 85%%, %d at 100%%, %d at 125%%; %d deals, %d of them at 125%%\n", seen[0], seen[1], seen[2], deals, dearer);
    check(seen[0] > 100 && seen[1] > 100 && seen[2] > 20 && deals > 50, "all of it was met");
}
}  // namespace

int main() {
    the_price();
    origins();
    one_road();
    no_news_by_price();
    whose();
    no_news_by_the_counter();
    the_days();
    the_counter();
    return 0;
}
