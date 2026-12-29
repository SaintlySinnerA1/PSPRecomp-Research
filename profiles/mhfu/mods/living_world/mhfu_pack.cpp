#include "mhfu_pack.hpp"

#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <sstream>

namespace mhfu {
namespace {

using namespace pack;

unsigned roll(std::uint32_t &d, unsigned sides) { d ^= d << 13; d ^= d >> 17; d ^= d << 5; return (d >> 8) % sides; }

struct Thing { int item, share; };
// Out of the map's own gathering lists, and the hides of what lives there. Nothing lent (flag 4),
// none of the tickets' things (2), rarity 3 at most: a small sum in a shop.
const std::vector<Thing> &found(int map) {
    static const std::vector<Thing> none, by_map[] = {
        {{153, 18}, {202, 14}, {219, 12}, {161, 10}, {201, 10}, {292, 8}, {177, 8}, {328, 7}, {342, 7}, {321, 6}},      // Snowy Mountains
        {{170, 16}, {202, 13}, {171, 11}, {203, 11}, {191, 10}, {254, 9}, {165, 8}, {360, 8}, {253, 7}, {358, 7}},      // Desert
        {{177, 14}, {202, 14}, {203, 13}, {161, 11}, {201, 9}, {292, 8}, {178, 8}, {351, 8}, {349, 8}, {328, 7}},       // Jungle
        {{191, 14}, {167, 12}, {164, 11}, {203, 11}, {180, 10}, {178, 9}, {201, 9}, {321, 8}, {366, 8}, {253, 8}},      // Swamp
        {{202, 20}, {203, 15}, {153, 13}, {165, 11}, {201, 11}, {188, 8}, {171, 6}, {321, 6}, {366, 5}, {368, 5}},      // Volcano
        {{163, 14}, {202, 13}, {203, 11}, {161, 11}, {185, 10}, {75, 9}, {189, 9}, {351, 8}, {349, 8}, {321, 7}},       // Forest and Hills
        {{153, 14}, {161, 13}, {171, 11}, {177, 10}, {292, 10}, {219, 9}, {252, 9}, {182, 8}, {253, 8}, {328, 8}},      // Great Forest
    };
    return map >= 0 && map < static_cast<int>(std::size(by_map)) ? by_map[map] : none;
}
// Of these, what no shop of the village has.
const std::vector<Thing> &rest(int map) {
    static const std::vector<Thing> none, by_map[] = {
        {{202, 30}, {219, 30}, {201, 25}, {254, 10}, {290, 5}},
        {{203, 30}, {202, 25}, {253, 20}, {254, 20}, {290, 5}},
        {{202, 30}, {203, 30}, {201, 25}, {254, 10}, {198, 5}},
        {{203, 30}, {201, 25}, {253, 20}, {219, 15}, {254, 10}},
        {{202, 35}, {203, 30}, {201, 25}, {254, 5}, {290, 5}},
        {{202, 30}, {203, 30}, {201, 20}, {253, 15}, {290, 5}},
        {{219, 30}, {253, 30}, {203, 20}, {254, 20}},
    };
    return map >= 0 && map < static_cast<int>(std::size(by_map)) ? by_map[map] : none;
}
int pick(std::uint32_t &d, const std::vector<Thing> &of) {
    int all = 0;
    for (const Thing &t : of) all += t.share;
    if (all == 0) return 0;
    int left = static_cast<int>(roll(d, static_cast<unsigned>(all)));
    for (const Thing &t : of) if ((left -= t.share) < 0) return t.item;
    return of.back().item;
}

}  // namespace

void pack_left(Guild &g, const GuildParty &p) {
    Packs &k = g.packs;
    const int map = guild_hunt_map(p.hunt);
    if (!k.on || p.hunt.carts < guild::kCarts || map < 0 || map > 31 || (k.maps >> map & 1u) == 0u) return;
    const std::uint32_t seed = (roll(k.dice, 1u << 23) << 1) | 1u;   // always rolled: a full map shifts nothing
    if (static_cast<int>(roll(k.dice, 100u)) >= k.chance || pack_on(g, map) != nullptr) return;
    GuildPack o;
    o.party = p.id;
    o.map = map;
    o.area = map_by_day(p.hunt.area);
    o.target = p.hunt.target;
    o.at = g.time;
    o.seed = seed;
    for (const GuildHunter &h : g.hunters) if (h.party == p.id && h.along) o.who.push_back(h.id);
    if (map_of(o.area) == map && !o.who.empty()) k.all.push_back(o);
}

void pack_told(Guild &g, int party) { for (GuildPack &o : g.packs.all) if (o.party == party && o.told == 0) o.told = std::max(1ll, g.time); }

void pack_tick(Guild &g) {
    std::erase_if(g.packs.all, [&](const GuildPack &o) {
        if (o.home == 0) return g.time - o.at >= kLies && g.packs.player_map != o.map;
        return o.told == 0 ? g.time - o.home >= 3 * kSpokenOf : !pack_spoken_of(g, o);
    });
}

// Until its goods have been on the counter it is not old news: the counter is laid out only as the player comes home.
bool pack_spoken_of(const Guild &g, const GuildPack &p) { return p.home != 0 && p.told != 0 && g.time - std::max(p.home, p.told) < (p.laid ? 1 : 3) * kSpokenOf; }

void pack_drop(Guild &g, int party, long long at) { std::erase_if(g.packs.all, [&](const GuildPack &o) { return o.party == party && o.at == at && o.told == 0 && o.home == 0; }); }

bool pack_place(Guild &g, int party, long long at, int area, int x, int y, int z) {
    for (GuildPack &o : g.packs.all)
        if (o.party == party && o.at == at && o.area == map_by_day(area) && o.home == 0 && !o.placed) {
            o.placed = true; o.x = x; o.y = y; o.z = z;
            return true;
        }
    return false;
}

const GuildPack *pack_on(const Guild &g, int map) {
    for (const GuildPack &o : g.packs.all) if (o.map == map && o.home == 0) return &o;
    return nullptr;
}

PackHolds pack_holds(const GuildPack &p) {
    PackHolds out;
    std::uint32_t d = p.seed;
    for (int k = 0; k < 4; ++k) (void)roll(d, 2u);
    for (int &item : out.finder) item = pick(d, found(p.map));
    for (std::size_t k = 0; k < kRest; ++k) if (const int item = pick(d, rest(p.map)); item != 0) out.rest.push_back(item);
    return out;
}

const std::vector<int> &pack_goods() {
    static const std::vector<int> all = [] {
        std::vector<int> v;
        for (int map = 0; map < static_cast<int>(hunt_maps().size()); ++map) for (const Thing &t : rest(map)) v.push_back(t.item);
        return v;
    }();
    return all;
}

bool pack_home(Guild &g, int map) {
    for (GuildPack &o : g.packs.all) if (o.map == map && o.home == 0) { o.home = std::max(1ll, g.time); return true; }
    return false;
}

bool pack_lay_out(Guild &g, const MarketGoods &goods) {
    bool changed = false, cleared = false;
    for (GuildPack &o : g.packs.all) {
        if (o.home == 0 || o.told == 0 || o.laid) continue;   // the counter does not tell before they do
        o.laid = changed = true;
        o.home = std::max(1ll, g.time);   // spoken of from now on, as long as the goods lie there
        const GuildHunter *who = nullptr;   // one who was there, rather one who sells anyway
        for (const GuildHunter &h : g.hunters)
            if (std::find(o.who.begin(), o.who.end(), h.id) != o.who.end() && (who == nullptr || (guild_wants_sets(*who) && !guild_wants_sets(h)))) who = &h;
        if (who == nullptr) continue;
        if (!cleared) std::erase_if(g.market.lots, [](const MarketLot &l) { return market_of_a_pack(l); });   // the last one's
        cleared = true;
        for (const int item : pack_holds(o).rest)   // (not what a keeper is out of just now)
            if (goods.pack.count(item) != 0u && market_left(g, item) < market::kPieces && !(g.errands.on && g.errands.open.item == item)) g.market.lots.push_back({item, who->id, -1, o.map, g.time});
    }
    return changed;
}

int area_number(int area) {
    // The numbers on the game's painted maps, by which area leads to which.
    static const std::map<int, int> known = {
        {99, 1}, {95, 2}, {94, 3}, {92, 4}, {93, 5}, {100, 6}, {96, 7}, {97, 8},                                        // Snowy Mountains
        {146, 1}, {141, 2}, {143, 3}, {147, 4}, {145, 5}, {144, 6}, {142, 7}, {148, 8}, {149, 9}, {150, 10},            // Desert
        {111, 1}, {112, 2}, {113, 3}, {114, 4}, {115, 5}, {119, 6}, {118, 7}, {117, 8}, {116, 9}, {120, 10},            // Jungle
        {152, 1}, {153, 2}, {154, 3}, {160, 4}, {158, 5}, {157, 6}, {159, 7}, {156, 8}, {155, 9},                       // Swamp
        {164, 1}, {165, 2}, {166, 3}, {162, 4}, {163, 5}, {168, 6}, {167, 7}, {169, 8}, {76, 9}, {77, 10},              // Volcano
        {39, 1}, {38, 2}, {33, 3}, {37, 4}, {40, 5}, {32, 6}, {41, 7}, {35, 8}, {36, 9}, {34, 10}, {42, 11}, {43, 12},  // Forest and Hills
        {248, 1}, {249, 2}, {250, 3}, {251, 4}, {252, 5}, {253, 6}, {254, 7}, {255, 8},                                 // Great Forest
    };
    const auto it = known.find(map_by_day(area));
    return it == known.end() ? 0 : it->second;
}

std::string pack_place_name(const GuildPack &p) {
    const int n = area_number(p.area);
    return std::string(guild_map_name(p.map)) + (n > 0 ? ", area " + std::to_string(n) : "");
}

std::string pack_write(const Guild &g) {
    const Packs &k = g.packs;
    std::ostringstream out;
    if (k.on || !k.all.empty()) out << "packs " << k.dice << '\n';
    for (const GuildPack &o : k.all) {
        out << "pack " << o.party << ' ' << o.map << ' ' << o.area << ' ' << o.target << ' ' << o.at << ' ' << o.seed << ' ' << o.told << ' ' << o.home << ' ' << (o.laid ? 1 : 0) << ' ' << (o.placed ? 1 : 0) << ' '
            << o.x << ' ' << o.y << ' ' << o.z;
        for (const int id : o.who) out << ' ' << id;
        out << '\n';
    }
    return out.str();
}

void pack_read(const std::string &tag, const std::string &line, Guild &g) {
    std::istringstream in(line);
    std::string first;
    in >> first;
    if (tag == "packs") {
        std::uint32_t d = 0;
        if (in >> d && d != 0u) g.packs.dice = d;
    } else if (tag == "pack") {
        GuildPack o;
        int laid = 0, placed = 0;
        if (!(in >> o.party >> o.map >> o.area >> o.target >> o.at >> o.seed >> o.told >> o.home >> laid >> placed >> o.x >> o.y >> o.z)) return;
        if (o.map < 0 || o.map >= static_cast<int>(hunt_maps().size()) || map_of(o.area) != o.map || o.target < 0 || o.target >= static_cast<int>(guild_targets().size()) || o.seed == 0u) return;
        for (const long long t : {o.at, o.told, o.home}) if (t < 0 || t > g.time) return;   // one to come would never be gone
        o.laid = laid != 0;
        o.placed = placed != 0;
        for (int id = 0; in >> id && o.who.size() < 8u;) if (id > 0) o.who.push_back(id);
        if (o.who.empty() || (o.home == 0 && pack_on(g, o.map) != nullptr)) return;
        if (g.packs.all.size() < 24u) g.packs.all.push_back(o);
    }
}

}  // namespace mhfu
