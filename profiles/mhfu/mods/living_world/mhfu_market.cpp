// What the village's hunters sell. See mhfu_market.hpp.

#include "mhfu_market.hpp"

#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <set>
#include <sstream>

namespace mhfu {
namespace {

using namespace market;

unsigned roll(Market &m, unsigned sides) {
    m.dice ^= m.dice << 13;
    m.dice ^= m.dice >> 17;
    m.dice ^= m.dice << 5;
    return (m.dice >> 8) % sides;
}

const GuildHunter *hunter(const Guild &g, int id) {
    for (const GuildHunter &h : g.hunters) if (h.id == id) return &h;
    return nullptr;
}

std::size_t kinds(const Market &m, bool small) {
    std::set<int> seen;
    for (const MarketLot &l : m.lots) if ((l.from < 0) == small) seen.insert(l.item);
    return seen.size();
}
int pieces(const Market &m, int item) {
    return static_cast<int>(std::count_if(m.lots.begin(), m.lots.end(), [&](const MarketLot &l) { return l.item == item; }));
}

// Where a thing of that monster comes from, if the line does not say or says a map this build does not have.
int map_of(int from, int map) {
    return map >= 0 && map < static_cast<int>(hunt_maps().size()) ? map : guild_targets()[static_cast<std::size_t>(from / 3)].maps.front();
}

// One carve of that body. False: nothing that may lie there.
bool bring(Guild &g, const MarketGoods &goods, const MarketNote &n) {
    Market &m = g.market;
    const auto list = goods.carves.find(n.from);
    if (list == goods.carves.end()) return false;
    int left = static_cast<int>(roll(m, 100u)), item = 0;
    for (const auto &[share, what] : list->second)
        if (left < share) { item = what; break; } else left -= share;
    if (goods.price.count(item) == 0u || pieces(m, item) >= kPieces) return false;
    const bool there = std::any_of(m.lots.begin(), m.lots.end(), [&](const MarketLot &l) { return l.item == item && l.from >= 0; });   // a small thing can be the same
    if (!there && kinds(m, false) >= kKinds) {   // no room: what has lain there longest goes
        const auto oldest = std::find_if(m.lots.begin(), m.lots.end(), [](const MarketLot &l) { return l.from >= 0; });
        const int out = oldest->item;
        std::erase_if(m.lots, [&](const MarketLot &l) { return l.item == out; });
    }
    m.lots.push_back({item, n.hunter, n.from, n.map, n.time});
    return true;
}

}  // namespace

bool market_allows(int share, int rarity, int flags, int price, bool in_a_shop) {
    return share >= kLeastShare && rarity <= kMostRarity && flags == 0 && price > 0 && price <= kMostPrice && !in_a_shop;
}

void market_note(Guild &g, const GuildHunter &h, int rank) {
    if (!g.market.on || h.last.target < 0 || !h.last.won || h.last.caught || guild_wants_sets(h)) return;
    g.market.notes.push_back({h.id, h.last.target * 3 + rank, h.last.map, g.time});
    if (g.market.notes.size() > kNotes) g.market.notes.erase(g.market.notes.begin());
}

bool market_lay_out(Guild &g, const MarketGoods &goods) {
    Market &m = g.market;
    if (!m.on || goods.price.empty()) return false;
    bool changed = false;
    // Who is gone sells no more. Not before the village has heard of it: an empty place would tell.
    changed |= std::erase_if(m.lots, [&](const MarketLot &l) { return hunter(g, l.hunter) == nullptr; }) != 0u;
    if (!m.opened) {
        // The first time: one thing each, out of what they have hunted already. Not of a hunt
        // the Elder has not heard of, nor of what the player caught.
        m.opened = changed = true;
        m.dice = (m.dice ^ g.dice) | 1u;
        for (const GuildHunter &h : g.hunters) {
            if (guild_wants_sets(h)) continue;
            int but = -1;
            for (const GuildParty &p : g.parties)
                if (p.id == h.party && h.last.won && h.last.target == p.hunt.target && h.last.at >= p.hunt.started && (p.state == PartyState::Back || h.last.caught)) but = p.hunt.target * 3 + p.hunt.rank;
            std::vector<int> had;
            for (std::size_t s = 0; s < h.parts.size(); ++s) if (h.parts[s] > (static_cast<int>(s) == but ? 1 : 0)) had.push_back(static_cast<int>(s));
            if (had.empty()) continue;
            const int from = had[roll(m, static_cast<unsigned>(had.size()))];
            bring(g, goods, {h.id, from, map_of(from, h.last.won && h.last.target == from / 3 ? h.last.map : -1), g.time});
        }
        m.small_at = g.time - kSmallEvery;
    }
    for (const MarketNote &n : m.notes) {
        if (hunter(g, n.hunter) != nullptr) bring(g, goods, n);
        changed = true;
    }
    m.notes.clear();
    std::vector<int> sellers;   // of small things: who has been out, and does not save for a set
    for (const GuildHunter &h : g.hunters) if (h.won + h.lost > 0 && !guild_wants_sets(h)) sellers.push_back(h.id);
    if (g.time - m.small_at >= kSmallEvery && kinds(m, true) < kSmallKinds && !sellers.empty() && !goods.small.empty()) {
        for (int tries = 0; tries < 12 && kinds(m, true) < kSmallKinds; ++tries) {
            const int item = goods.small[roll(m, static_cast<unsigned>(goods.small.size()))];
            if (goods.price.count(item) == 0u || pieces(m, item) != 0) continue;
            const int who = sellers[roll(m, static_cast<unsigned>(sellers.size()))];
            for (int k = 1 + static_cast<int>(roll(m, 2u)); k > 0; --k) m.lots.push_back({item, who, -1, -1, g.time});
        }
        m.small_at = g.time;
        changed = true;
    }
    return changed;
}

int market_left(const Guild &g, int item) { return pieces(g.market, item); }

std::vector<int> market_items(const Guild &g) {
    std::vector<int> out;
    for (const bool small : {false, true})
        for (auto l = g.market.lots.rbegin(); l != g.market.lots.rend(); ++l)
            if ((l->from < 0) == small && std::find(out.begin(), out.end(), l->item) == out.end()) out.push_back(l->item);
    return out;
}

int market_sell(Guild &g, int item, int number, int zenny_each) {
    Market &m = g.market;
    int went = 0;
    for (auto l = m.lots.begin(); l != m.lots.end() && went < number;) {
        if (l->item != item) { ++l; continue; }
        const int who = l->hunter;
        const bool small = l->from < 0;
        for (GuildHunter &h : g.hunters) if (h.id == who) h.money += std::max(1, zenny_each / kZennyPerCoin);
        const auto same = std::find_if(m.sold.begin(), m.sold.end(), [&](const MarketSale &s) { return s.hunter == who && s.item == item && g.time - s.time < 60; });
        if (same != m.sold.end()) { ++same->number; same->zenny += zenny_each; std::rotate(same, same + 1, m.sold.end()); }   // the latest is the last
        else m.sold.push_back({who, item, 1, zenny_each, g.time});
        l = m.lots.erase(l);
        ++went;
        if (small && pieces(m, item) == 0) m.small_at = g.time;
    }
    std::erase_if(m.sold, [&](const MarketSale &s) { return g.time - s.time > kThanked; });
    return went;
}

std::string market_write(const Guild &g) {
    const Market &m = g.market;
    if (!m.opened && m.notes.empty()) return "";
    std::ostringstream out;
    out << "market " << m.dice << ' ' << (m.opened ? 1 : 0) << ' ' << m.small_at << '\n';
    for (const MarketNote &n : m.notes) out << "brought " << n.hunter << ' ' << n.from << ' ' << n.map << ' ' << n.time << '\n';
    for (const MarketLot &l : m.lots) out << "lot " << l.item << ' ' << l.hunter << ' ' << l.from << ' ' << l.map << ' ' << l.time << '\n';
    for (const MarketSale &s : m.sold) out << "sold " << s.hunter << ' ' << s.item << ' ' << s.number << ' ' << s.zenny << ' ' << s.time << '\n';
    return out.str();
}

void market_read(const std::string &tag, const std::string &line, Guild &g) {
    Market &m = g.market;
    std::istringstream in(line);
    std::string first;
    in >> first;
    const int froms = 3 * kGuildMonsters;
    if (tag == "market") {
        std::uint32_t dice = 0;
        int opened = 0;
        long long at = 0;
        if (in >> dice >> opened >> at && dice != 0u) { m.dice = dice; m.opened = opened == 1; m.small_at = at; }
    } else if (tag == "brought") {
        MarketNote n;
        if (in >> n.hunter >> n.from >> n.map >> n.time && n.from >= 0 && n.from < froms && m.notes.size() < kNotes) { n.map = map_of(n.from, n.map); m.notes.push_back(n); }
    } else if (tag == "lot") {
        MarketLot l;
        if (in >> l.item >> l.hunter >> l.from >> l.map >> l.time && l.item > 0 && l.item < 1261 && l.from >= -1 && l.from < froms && pieces(m, l.item) < kPieces &&
            (pieces(m, l.item) > 0 || kinds(m, l.from < 0) < (l.from < 0 ? kSmallKinds : kKinds))) { if (l.from >= 0) l.map = map_of(l.from, l.map); m.lots.push_back(l); }
    } else if (tag == "sold") {
        MarketSale s;
        if (in >> s.hunter >> s.item >> s.number >> s.zenny >> s.time && s.item > 0 && s.item < 1261 && s.number > 0) m.sold.push_back(s);
    }
}

}  // namespace mhfu
