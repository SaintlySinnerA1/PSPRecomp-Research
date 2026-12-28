// The keepers' errands. See mhfu_errand.hpp.

#include "mhfu_errand.hpp"

#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <sstream>

namespace mhfu {
namespace {

using namespace errand;

constexpr int kStalls = 16, kItems = 1261, kMost = 5;

void remember(Guild &g, const ErrandDone &d) {
    std::erase_if(g.errands.done, [&](const ErrandDone &o) { return o.stall == d.stall || g.time - o.at >= kFriendFor; });
    if (g.time - d.at < kFriendFor) g.errands.done.push_back(d);
}

// No dice of its own to keep: the time of the village is another at every load, and the hunts' dice (only looked at) in every village.
unsigned pick(const Guild &g, unsigned turn, std::size_t sides) {
    std::uint32_t x = g.dice ^ static_cast<std::uint32_t>(g.time) * 0x9E3779B1u + turn * 0x85EBCA6Bu + static_cast<std::uint32_t>(g.errands.last_item) * 0xC2B2AE35u + 1u;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    x *= 0x297A2D39u;
    x ^= x >> 15;
    return x % static_cast<std::uint32_t>(sides);
}

void end(Guild &g) {
    g.errands.last_item = g.errands.open.item;
    g.errands.over_at = g.time;
    g.errands.open = {};
}

}  // namespace

const std::vector<ErrandGood> &errand_goods() {
    enum { Snowy, Desert, Jungle, Swamp, Volcano, Forest };
    // By the lists of the village's gathering quests (10101, 10103, 10102, 10201, 10301, 10202):
    // where a trip brings about three of it or more, and no shop has it.
    static const std::vector<ErrandGood> all = {
        {202, 1, {Snowy, Desert, Jungle, Volcano, Forest}, true, "lump of iron ore", "lumps of iron ore", "I'm out of iron for my picks"},
        {75, 1, {Jungle, Swamp, Forest}, false, "spiderweb", "spiderwebs", "my nets are full of holes"},
        {139, 1, {Desert, Jungle}, false, "frog", "frogs", "I've no bait left to sell"},
        {292, 1, {Snowy, Jungle, Volcano}, false, "bone", "bones", "I've nothing left to carve"},
        {161, 2, {Snowy, Jungle, Forest}, false, "jar of honey", "jars of honey", "my roast is nothing without honey"},
        {161, 3, {Snowy, Jungle, Forest}, false, "jar of honey", "jars of honey", "everybody wants something sweet"},
        {161, 4, {Snowy, Jungle, Forest}, false, "jar of honey", "jars of honey", "the children want honey in their milk"},
        {219, 4, {Snowy, Swamp}, true, "ice crystal", "ice crystals", "my milk is getting warm"},
        {188, 0, {Volcano}, false, "dragon seed", "dragon seeds", "the gunners keep asking for seeds"},
    };
    return all;
}

const ErrandGood *errand_good(int item, int wares) {
    for (const ErrandGood &e : errand_goods()) if (e.item == item && (wares < 0 || e.wares == wares)) return &e;
    return nullptr;
}

const char *errand_stall(int stall) {   // as they stand in mhfu_lane.cpp: five by the lane, three on the great steps
    static const char *const names[] = {"the greens stall on the lane", "the keepsake stall by the bridge", "the cook's stall on the lane", "the egg stall on the lane",
                                        "the keepsake stall on the upper street", "the egg stall on the great steps", "the milk stall on the great steps", "the cook's stall on the great steps"};
    return stall >= 0 && stall < 8 ? names[stall] : "a stall on the lane";
}

bool errand_lay_out(Guild &g, const std::vector<int> &wares, const std::map<int, int> &sells, const std::set<int> &places) {
    Errands &a = g.errands;
    if (!a.on || sells.empty()) return false;
    const auto stall_of = [&](int stall) { return stall >= 0 && stall < static_cast<int>(wares.size()) ? wares[static_cast<std::size_t>(stall)] : -1; };
    bool changed = false;
    if (a.open.stall >= 0) {
        const bool holds = stall_of(a.open.stall) >= 0 && errand_good(a.open.item, stall_of(a.open.stall)) != nullptr && sells.count(a.open.item) != 0u;
        if (holds && g.time - a.open.at < kFor) return false;
        end(g);
        changed = true;
    }
    if (a.over_at >= 0 && g.time - a.over_at < kBetween) return changed;
    struct May { int stall, map; const ErrandGood *good; };
    std::vector<May> shut, quiet;
    for (int stall = 0; stall < static_cast<int>(wares.size()); ++stall)
        for (const ErrandGood &e : errand_goods()) {
            if (stall_of(stall) < 0 || e.wares != stall_of(stall) || e.item == a.last_item || sells.count(e.item) == 0u || errand_off(g, stall) != 0 || market_wanted(g, e.item) > 0 || market_left(g, e.item) > 0) continue;
            for (const int map : e.maps) {
                const MarketWay &way = g.market.ways[static_cast<std::size_t>(map)];
                if (places.count(map) != 0u && way.off == 0) (way.lost_to >= 0 ? shut : quiet).push_back({stall, map, &e});
            }
        }
    const std::vector<May> &open = shut.empty() ? quiet : shut;   // where nobody dares to go, first
    if (open.empty()) return changed;
    const May &one = open[pick(g, 1u, open.size())];
    const int gives = sells.at(one.good->item), number = kMost - static_cast<int>(pick(g, 2u, 3u));
    a.open = {one.stall, one.good->wares, one.map, one.good->item, number, number, std::max(kLeast, kPays * gives), g.time};
    return true;
}

int errand_wants(const Guild &g, int stall, int item, int *each) {
    const Errand &o = g.errands.open;
    if (!g.errands.on || stall < 0 || o.stall != stall || o.item != item) return 0;
    if (each != nullptr) *each = o.each;
    return o.left;
}

int errand_bring(Guild &g, int stall, int item, int number) {
    const int took = std::min(errand_wants(g, stall, item), std::max(number, 0));
    if (took == 0) return 0;
    Errand &o = g.errands.open;
    o.left -= took;
    if (o.left > 0) return took;
    remember(g, {o.stall, o.map, o.item, g.time});
    end(g);
    return took;
}

const ErrandDone *errand_thanks(const Guild &g, int stall) {
    if (g.errands.on) for (const ErrandDone &d : g.errands.done) if (d.stall == stall && g.time - d.at < kFriendFor) return &d;
    return nullptr;
}
std::string errand_sign(int stall) {
    std::string s = errand_stall(stall);
    s.erase(0, s.find(' ') + 1u);   // the article
    for (const std::string at : {" on the ", " by the "})
        if (const std::size_t k = s.find(at); k != std::string::npos) s.replace(k, at.size(), ", ");
    s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
int errand_off(const Guild &g, int stall) { return errand_thanks(g, stall) != nullptr ? kFriendOff : 0; }

std::string errand_write(const Guild &g) {
    const Errands &a = g.errands;
    std::ostringstream out;
    if (a.over_at >= 0) out << "errandover " << a.last_item << ' ' << a.over_at << '\n';
    if (const Errand &o = a.open; o.stall >= 0) out << "errandopen " << o.stall << ' ' << o.wares << ' ' << o.map << ' ' << o.item << ' ' << o.asked << ' ' << o.left << ' ' << o.each << ' ' << o.at << '\n';
    for (const ErrandDone &d : a.done) out << "erranddone " << d.stall << ' ' << d.map << ' ' << d.item << ' ' << d.at << '\n';
    return out.str();
}

void errand_read(const std::string &tag, const std::string &line, Guild &g) {
    if (tag.rfind("errand", 0) != 0) return;
    std::istringstream in(line);
    std::string first;
    in >> first;
    const auto good = [&](int stall, int map, int item, long long at) {
        return stall >= 0 && stall < kStalls && map >= 0 && map < static_cast<int>(hunt_maps().size()) && errand_good(item) != nullptr && at >= 0 && at <= g.time;
    };
    if (tag == "errandover") {
        int item = 0;
        long long at = 0;
        if (in >> item >> at && item >= 0 && item < kItems && at >= 0 && at <= g.time) { g.errands.last_item = item; g.errands.over_at = at; }
    } else if (tag == "errandopen") {
        Errand o;
        if (in >> o.stall >> o.wares >> o.map >> o.item >> o.asked >> o.left >> o.each >> o.at && errand_good(o.item, std::max(o.wares, 0)) != nullptr && good(o.stall, o.map, o.item, o.at) && o.asked <= kMost && o.left >= 1 && o.left <= o.asked && o.each >= 1 && o.each <= 9999) g.errands.open = o;
    } else if (tag == "erranddone") {
        ErrandDone d;
        if (in >> d.stall >> d.map >> d.item >> d.at && good(d.stall, d.map, d.item, d.at)) remember(g, d);
    }
}

}  // namespace mhfu
