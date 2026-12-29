// A pack left in the field (mods/living_world/mhfu_pack.hpp), without the game: when one is
// left, how long it lies, what is in it, who is paid for the rest and what is said of it.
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

using namespace mhfu;

namespace {
const GuildNote kQuiet = [](const std::string &) {};
const std::vector<int> kSizes = {3, 2, 2, 2};

GuildPrices prices() {
    GuildPrices out;
    out.potion = 66;
    out.whetstone = 80;
    out.hot = 250;
    out.cool = 300;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) out.bodies[from] = {3, {{70, from % 3 == 0 ? 600 : from % 3 == 1 ? 1300 : 3400}, {30, 700}}};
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
    for (const int item : pack_goods()) out.pack[item] = 800;
    return out;
}
const GuildPrices kPrices = prices();
const MarketGoods kGoods = goods();

Guild founded(std::uint32_t seed, bool packs) {
    Guild g;
    g.prices = kPrices;
    g.market.on = g.market.moves = true;
    g.packs.on = packs;
    guild_found(g, seed, kSizes);
    return g;
}
std::string without_packs(const std::string &save) {
    std::string out, line;
    for (std::istringstream in(save); std::getline(in, line);) if (line.rfind("pack", 0) != 0) out += line + "\n";
    return out;
}
int on_counter(const Guild &g) { return static_cast<int>(std::count_if(g.market.lots.begin(), g.market.lots.end(), [](const MarketLot &l) { return market_of_a_pack(l); })); }
int hunter_id(const Guild &g, int id) { return static_cast<int>(std::count_if(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.id == id; })); }
void name_all(Guild &g) {
    for (const MarketLot &l : g.market.lots) { g.market.names[l.item] = "Unknown Skull"; g.market.shown.insert(l.item); }
}
bool says(const std::vector<std::string> &lines, const std::string &part) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string &l) { return l.find(part) != std::string::npos; });
}
bool fits(const std::string &text) {
    int rows = 0;
    std::size_t kept = 0, all = 0;
    std::string row;
    for (std::istringstream in(talk_rows(text)); std::getline(in, row); ++rows) {
        if (row.size() > static_cast<std::size_t>(talk::kLetters)) return false;
        for (const char c : row) kept += c != ' ' ? 1u : 0u;
    }
    for (const char c : text) all += c != ' ' ? 1u : 0u;
    return rows <= talk::kRows && kept == all;
}
// Everything anybody in the village would say now, each line looked at.
std::vector<std::string> talk_of(const Guild &g, int hunter) {
    Talker t;
    t.role = hunter > 0 ? Talker::Role::Hunter : hunter == 0 ? Talker::Role::Resident : Talker::Role::Keeper;
    t.hunter = hunter;
    t.shelf = t.sells = hunter < 0;
    t.stall = hunter < 0 ? 0 : -1;
    t.wares = 0;
    std::vector<std::string> out = talk_lines(t, &g);
    for (const std::string &l : out) if (l.find("pack") != std::string::npos && !fits(l)) { std::fprintf(stderr, "too long: %s\n", l.c_str()); std::exit(1); }
    return out;
}
}  // namespace

int main() {
    // Left, and gone again; and nothing else is any different for it.
    int left = 0, homes = 0, early = 0, mourned = 0;
    std::map<int, int> areas;
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        Guild with = founded(seed, true), bare = founded(seed, false);
        std::set<long long> seen;
        for (int k = 0; k < 6 * 300; ++k) {
            guild_pass(with, 600, false, kQuiet);
            guild_pass(bare, 600, false, kQuiet);
            if (k % 6 == 5) { market_lay_out(with, kGoods); market_lay_out(bare, kGoods); }
            std::set<int> maps;
            for (const GuildPack &p : with.packs.all) {
                check(p.home != 0 || maps.insert(p.map).second, "two packs on a map");
                check(with.time - p.at < pack::kLies + guild::kTick, "a pack lies too long");
                check(p.map >= 0 && map_of(p.area) == p.map && p.area == map_by_day(p.area) && p.area != hunt_maps()[static_cast<std::size_t>(p.map)].camp, "a pack where no hunt was");
                check(area_number(p.area) > 0, "nobody can say which area");
                check(!p.who.empty() && p.who.size() <= 4u, "nobody left it");
                if (!seen.insert(p.at).second) continue;
                ++left;
                ++areas[p.area];
                const PackHolds h = pack_holds(p), again = pack_holds(p);
                check(h.finder == again.finder && h.rest == again.rest, "its things change");
                check(h.rest.size() == pack::kRest && std::none_of(h.finder.begin(), h.finder.end(), [](int i) { return i <= 0 || i >= 0x4ED || i == 0x80; }), "an empty pack");
            }
            if (k % 25 == 0) {   // with packs on several maps: all that anyone says of them fits (talk_of)
                for (const GuildHunter &h : with.hunters) (void)talk_of(with, h.id);
                (void)talk_of(with, 0);
                (void)talk_of(with, -1);
            }
            if (k % 100 == 0) {
                Guild back;
                back.packs.on = back.market.on = true;
                const std::string save = guild_write(with);
                check(guild_read(save, back) && guild_write(back) == save, "a pack is not read as it was written");
            }
        }
        check(without_packs(guild_write(with)) == without_packs(guild_write(bare)), "the hunts are others because of the packs");
        check(bare.packs.all.empty() && guild_write(bare).find("\npack") == std::string::npos, "packs, though there are none");
        Guild once = founded(seed, true), bits = founded(seed, true);
        guild_pass(once, 60000, false, kQuiet);
        for (int k = 0; k < 20000; ++k) guild_pass(bits, 3, false, kQuiet);
        check(guild_write(once) == guild_write(bits), "it depends on how the time passes");
    }
    std::printf("%.2f packs an hour are left, in %zu areas\n", left / 3600.0, areas.size());
    std::set<int> maps_of;
    for (const auto &[area, n] : areas) maps_of.insert(map_of(area));
    check(maps_of.size() == hunt_maps().size(), "some map never has one");
    check(areas.size() > 40u, "too few areas ever have one");
    // Every area a hunt may end in has a number of its own, 1 and on, as painted.
    for (const HuntMap &m : hunt_maps()) {
        std::set<int> numbers;
        for (const auto &[area, to] : m.links) check(area_number(area) > 0 && numbers.insert(area_number(area)).second, "two areas with one number, or none");
        check(area_number(m.camp) == 0 && *numbers.rbegin() <= 12, "the camp has a number");
    }

    // Brought home: told of only once the Elder knows, and paid to one who was there.
    for (std::uint32_t seed = 20; seed < 41; ++seed) {   // each map in turn, one at a time
        const int map = static_cast<int>((seed - 20u) % hunt_maps().size());
        Guild g = founded(seed, true);
        g.packs.maps = 1u << map;
        g.packs.chance = 100;
        std::set<std::pair<long long, bool>> done;
        for (int k = 0; k < 6000; ++k) {
            guild_pass(g, 200, false, kQuiet);
            const GuildPack *lying = pack_on(g, map);
            if (lying == nullptr || !done.insert({lying->at, lying->told != 0}).second) continue;
            const GuildPack was = *lying;
            Guild c = g;
            market_lay_out(c, kGoods);
            for (const GuildHunter &h : c.hunters) {
                const bool speaks = says(talk_of(c, h.id), "pack in the") || says(talk_of(c, h.id), "pack still") || says(talk_of(c, h.id), "no pack!");
                check(speaks == (was.told != 0 && std::find(was.who.begin(), was.who.end(), h.id) != was.who.end()), "the wrong one speaks of the pack");
            }
            check(says(talk_of(c, -1), "had to leave a pack") == (was.told != 0), "the keeper knows too soon, or not at all");
            check((says(talk_of(c, 0), "left a pack") || says(talk_of(c, 0), "lost a pack")) == (was.told != 0), "the village knows too soon, or not at all");
            check(pack_home(c, map) && pack_on(c, map) == nullptr && !pack_home(c, map), "it is brought home twice");
            ++homes;
            if (was.told == 0) {
                ++early;
                market_lay_out(c, kGoods);
                name_all(c);
                check(on_counter(c) == 0 && !says(talk_of(c, 0), "hunters' pack home"), "the counter tells before they do");
                guild_told(c, was.party);
            }
            market_lay_out(c, kGoods);
            name_all(c);
            const int alive = static_cast<int>(std::count_if(was.who.begin(), was.who.end(), [&](int id) { return hunter_id(c, id) != 0; }));
            check((on_counter(c) >= 1) == (alive > 0) && on_counter(c) <= static_cast<int>(pack::kRest), "the rest is not on the counter");
            check(says(talk_of(c, 0), "hunters' pack home"), "nobody in the village heard of it");
            bool died = false;
            for (const GuildGone &o : c.gone) died = died || (o.how == Fate::Died && o.at >= was.at && std::find(was.who.begin(), was.who.end(), o.id) != was.who.end());
            for (const GuildHunter &h : c.hunters) {
                const std::vector<std::string> lines = talk_of(c, h.id);
                const bool thanks = says(lines, "our pack home") || says(lines, "found our pack") || says(lines, "Our pack!") || says(lines, "carried our pack");
                check(thanks == (std::find(was.who.begin(), was.who.end(), h.id) != was.who.end()), "the wrong one thanks the player");
                check(!died || !(says(lines, "a drink") || says(lines, "earned it")), "too glad, with one of them dead");
                mourned += died && says(lines, "would have thanked") ? 1 : 0;
            }
            if (alive == 0) continue;
            {   // Another one soon after, of the same hunters; then one of them dies on a hunt of later.
                Guild d = c;
                GuildPack next = *std::find_if(d.packs.all.begin(), d.packs.all.end(), [&](const GuildPack &o) { return o.at == was.at; });
                next.at = next.told = d.time + 1;
                next.home = 0;
                next.laid = false;
                d.packs.all.push_back(next);
                d.time += 2;
                // Home and told, but the player is long away before the counter is laid out: it is not forgotten.
                Guild away = d;
                away.packs.all = {next};
                away.packs.all.front().home = away.time;
                away.packs.player_map = -1;
                away.packs.maps = 0u;
                for (int t = 0; t < 5; ++t) guild_pass(away, pack::kSpokenOf / 2, false, kQuiet);
                check(away.packs.all.size() == 1u && market_lay_out(away, kGoods) && away.packs.all.front().laid, "forgotten before its goods were on the counter");
                const auto twice = [&](const char *what) {
                    for (const GuildHunter &h : d.hunters) {
                        const std::vector<std::string> lines = talk_of(d, h.id);
                        check(std::set<std::string>(lines.begin(), lines.end()).size() == lines.size(), what);
                        if (std::find(was.who.begin(), was.who.end(), h.id) == was.who.end()) continue;
                        const bool lies = pack_on(d, map) != nullptr;
                        check(says(lines, "left another in the") == lies, what);
                        check(!lies || !says(lines, "earned it"), what);
                    }
                };
                twice("a second pack, and they are of two minds");
                check(pack_home(d, map), "the second one does not come home");
                twice("two packs home, and the thanks come twice");
                for (const GuildHunter &h : d.hunters) check(!says(talk_of(d, h.id), "The rest is at the stall"), "the rest is said to be at the stall, but it was not laid out");
                if (!died) {
                    GuildGone dead{};
                    dead.id = was.who.front();
                    dead.name = "Nobody";
                    dead.how = Fate::Died;
                    dead.at = d.time + 60;
                    d.time += 61;
                    d.gone.push_back(dead);
                    for (const GuildHunter &h : d.hunters) check(!says(talk_of(d, h.id), "Nobody would have thanked"), "dead of a later hunt, and never thanked the player");
                }
            }
            const auto lot = std::find_if(c.market.lots.begin(), c.market.lots.end(), [](const MarketLot &l) { return market_of_a_pack(l); });
            const int item = lot->item, who = lot->hunter, price = market_price(c, kGoods, item);
            check(std::find(was.who.begin(), was.who.end(), who) != was.who.end(), "one who was not there is paid");
            check(says(talk_of(c, -1), "pack home!") && price > 0, "the keeper does not say whose it is");
            Guild back;
            back.market.on = back.packs.on = true;
            check(guild_read(guild_write(c), back) && guild_write(back) == guild_write(c), "the counter's pieces are not read as they were written");
            const auto purse = [&](const Guild &of) { for (const GuildHunter &h : of.hunters) if (h.id == who) return guild_purse(h); return 0ll; };
            const long long had = purse(c);
            int paid = 0;
            check(market_sell(c, item, 1, price, &paid) == 1 && paid == who && purse(c) == had + price, "nobody is paid for it");
            for (int t = 0; t < 3; ++t) { guild_pass(c, pack::kSpokenOf / 2, false, kQuiet); market_lay_out(c, kGoods); }
            check(std::none_of(c.market.lots.begin(), c.market.lots.end(), [&](const MarketLot &l) { return market_of_a_pack(l) && l.time <= was.at; }) && std::none_of(c.packs.all.begin(), c.packs.all.end(), [&](const GuildPack &p) { return p.at == was.at; }),
                  "it is spoken of for ever");
        }
    }
    std::printf("%d brought home, %d of them before the news, %d words for the dead\n", homes, early, mourned);
    check(homes > 100 && early > 10 && mourned > 0, "too few to tell");

    // Two of one party's, on two maps, in either order; the second one in the list is home.
    for (const bool newer : {false, true}) {
        Guild g = founded(5, true);
        g.packs.all.clear();
        g.time = 100000;
        GuildPack lies, home;
        lies.party = home.party = g.parties.front().id;
        for (const GuildHunter &h : g.hunters) if (h.party == lies.party) lies.who.push_back(h.id);
        home.who = lies.who;
        lies.map = 1; lies.area = 147; lies.seed = 11; lies.told = 95000;
        home.map = 2; home.area = 112; home.seed = 13; home.told = 95000; home.home = 99000;
        lies.at = newer ? 94000 : 92000;
        home.at = 93000;
        for (const bool first : {false, true}) {
            g.packs.all = first ? std::vector<GuildPack>{home, lies} : std::vector<GuildPack>{lies, home};
            const std::string where = "Desert, area 4";
            check(says(talk_of(g, lies.who.front()), "now we've left another in the " + where) == newer && says(talk_of(g, lies.who.front()), "still lies in the " + where) != newer, "the packs in the wrong order");
            check(says(talk_of(g, 0), "pack in the Desert") && says(talk_of(g, 0), "pack home"), "the village speaks of one only");
            // Both home before the counter is laid out: the goods of both lie there.
            Guild two = g;
            check(pack_home(two, 1), "it does not come home");
            market_lay_out(two, kGoods);
            std::set<int> from;
            for (const MarketLot &l : two.market.lots) if (market_of_a_pack(l)) from.insert(l.map);
            check(from.size() == 2u, "the goods of one are lost");
            // Then one comes home whose hunters are all gone: nobody sells it, and the others' goods stay.
            const int lie = on_counter(two);
            GuildPack nobody = home;
            nobody.map = 3; nobody.area = 152; nobody.who = {9999}; nobody.home = nobody.at = two.time;
            two.packs.all.push_back(nobody);
            check(pack_lay_out(two, kGoods) && on_counter(two) == lie, "a pack of nobody's clears the counter");
        }
    }
    // It waits while the player is there, and the spot is that loss's own.
    Guild g = founded(9, true);
    g.packs.maps = 1u;
    g.packs.chance = 100;
    while (pack_on(g, 0) == nullptr) guild_pass(g, 10, false, kQuiet);
    const GuildPack p = *pack_on(g, 0);
    {
        Guild d = g;
        pack_drop(d, p.party, p.at + 1);
        check(pack_on(d, 0) != nullptr, "another loss takes it away");
        pack_drop(d, p.party, p.at);
        check((pack_on(d, 0) == nullptr) == (p.told == 0), "it is not taken away");
    }
    check(!pack_place(g, p.party, p.at + 1, p.area, 1, 2, 3) && !pack_place(g, p.party, p.at, p.area == 99 ? 95 : 99, 1, 2, 3) && !pack_place(g, p.party + 1, p.at, p.area, 1, 2, 3) && !pack_on(g, 0)->placed, "another hunt moves it");
    check(pack_place(g, p.party, p.at, p.area, 1, 2, 3) && pack_on(g, 0)->z == 3 && !pack_place(g, p.party, p.at, p.area, 4, 5, 6), "it is not placed once");
    g.packs.player_map = 0;
    guild_pass(g, 2 * pack::kLies, false, kQuiet);
    check(pack_on(g, 0) != nullptr && pack_on(g, 0)->at == p.at, "it goes before the player's eyes");
    g.packs.player_map = -1;
    guild_pass(g, 20, false, kQuiet);
    check(pack_on(g, 0) == nullptr || pack_on(g, 0)->at != p.at, "it never goes");

    // Lines that make no sense are passed over.
    const std::string save = guild_write(g);
    Guild back;
    back.market.on = back.packs.on = true;
    check(guild_read(save + "pack x\npack 0 9 99 0 1 1 0 0 0 0 0 0 0 1\npack 0 0 99 0 99999999 5 0 0 0 0 0 0 0 1\npack 0 0 140 0 5 5 0 0 0 0 0 0 0 1\npack 0 0 99 0 5 5 0 0 0 0 0 0 0\npacks 0\npacklot 202 1 -1 -1 5\npacklot 202 1 3 0 5\n", back) && guild_write(back) == save, "nonsense is read");
    std::printf("pack: all passed\n");
}
