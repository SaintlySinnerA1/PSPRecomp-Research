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
    for (const MarketLot &l : m.lots) if (!market_of_a_pack(l) && (l.from < 0) == small) seen.insert(l.item);
    return seen.size();
}
// Money for `number` at `each` zenny, in the hunters' coins. Rounded up: else two bought apart cost less than both at once.
// Who lives by the game's prices counts zenny by zenny.
long long cost(const Guild &g, int number, int each) { return guild_trades(g) ? 1ll * number * each : 1ll * (number * each + kZennyPerCoin - 1) / kZennyPerCoin * kZennyPerCoin; }
int can_pay(const Guild &g, const GuildHunter &h, const MarketWant &w) {
    int n = w.left;
    while (n > 0 && cost(g, n, w.each) > guild_purse(h)) --n;
    return n;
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

// Whether a note for that armour holds, as far as the village has heard: a kill still to be
// told does not take it down, nor does a death (a note gone would tell). Who packs is no secret.
bool still_wants(const Guild &g, const GuildHunter &h, int from) {
    const bool back = std::any_of(g.parties.begin(), g.parties.end(), [&](const GuildParty &p) { return p.id == h.party && p.state == PartyState::Back; });
    return h.fate != Fate::Moved && guild_saves_for(h, from, back ? guild_untold(g, h) : -1);
}

// The counter's prices, by what lies there and who has use for it, as far as the village knows.
int percent_of(const Guild &g, const MarketGoods &goods, int item) {
    const Market &m = g.market;
    bool asked = std::any_of(m.wants.begin(), m.wants.end(), [&](const MarketWant &w) { return w.item == item; });
    for (const auto &[from, list] : goods.needed)
        if (!asked && std::any_of(list.begin(), list.end(), [&, item = item](const auto &one) { return one.first == item; }))
            asked = std::any_of(g.hunters.begin(), g.hunters.end(), [&, from = from](const GuildHunter &h) { return still_wants(g, h, from); });
    return pieces(m, item) >= kPieces ? (asked ? 100 : 85) : asked ? 125 : 100;
}
void price_goods(Guild &g, const MarketGoods &goods) {
    g.market.percent.clear();
    if (g.market.moves) for (const MarketLot &l : g.market.lots) g.market.percent[l.item] = percent_of(g, goods, l.item);
}

// Hunts won on that map of late, since the last that was lost there.
int busy(const Guild &g, const MarketRoad &r) {
    return static_cast<int>(std::count_if(r.won.begin(), r.won.end(), [&](long long at) { return g.time - at < kRoadFor; }));
}
bool opened_by_player(const Guild &g, const MarketRoad &r) { return r.player_at >= 0 && r.player_at > r.lost_at && g.time - r.player_at < kRoadFor; }
constexpr int kPlayerIsWorth = 2;
void ways(Guild &g) {
    for (std::size_t k = 0; k < kMaps; ++k) {
        const MarketRoad &r = g.market.roads[k];
        const int hunters = std::min(busy(g, r), 3);
        const bool player = opened_by_player(g, r) && hunters < kPlayerIsWorth;
        const int won = !g.market.moves ? 0 : player ? kPlayerIsWorth : hunters;
        g.market.ways[k] = {kRoadOff[won], g.market.moves && won == 0 && r.lost_at >= 0 && g.time - r.lost_at < kRoadFor ? r.lost_to : -1,
                            won > 0 && player};
    }
}

// One who saves for armour and finds a piece for it on the counter buys it, at the counter's
// price, from whoever brought it. Only at home, and one of them an hour. True if one did.
bool deal(Guild &g, const MarketGoods &goods) {
    Market &m = g.market;
    std::erase_if(m.deals, [&](const MarketDeal &d) { return g.time - d.time > kThanked; });
    if (!guild_trades(g) || (!m.deals.empty() && g.time - m.deals.back().time < kDealEvery)) return false;
    std::vector<std::pair<int, std::pair<int, int>>> open;   // hunter, (from, item)
    for (const GuildHunter &h : g.hunters) {
        const bool here = guild_fit(g, h) && std::any_of(g.parties.begin(), g.parties.end(), [&](const GuildParty &p) { return p.id == h.party && p.state == PartyState::Home; });
        if (!here) continue;
        for (const auto &[from, list] : goods.needed)
            if (guild_saves_for(h, from))
                for (const auto &one : list)
                    if (const auto price = goods.price.find(one.first); price != goods.price.end() && pieces(m, one.first) > 0 && market_price(g, goods, one.first) <= guild_purse(h)) open.push_back({h.id, {from, one.first}});
    }
    if (open.empty()) return false;
    const auto &[who, what] = open[roll(m, static_cast<unsigned>(open.size()))];
    const auto &[from, item] = what;
    const auto lot = std::find_if(m.lots.begin(), m.lots.end(), [&, item = item](const MarketLot &l) { return l.item == item; });
    const int price = market_price(g, goods, item), seller = lot->hunter;
    m.lots.erase(lot);
    for (GuildHunter &h : g.hunters) {
        if (h.id == who) { guild_pay(h, -price); h.parts[static_cast<std::size_t>(from)] += 1; g.books.counter += price; }
        if (h.id == seller) { guild_pay(h, price); g.books.sales += price; }
    }
    m.deals.push_back({who, seller, item, price, g.time});
    return true;
}

// New notes, and old ones taken down. True if anything changed.
bool ask(Guild &g, const MarketGoods &goods) {
    Market &m = g.market;
    const auto stale = [&](const MarketWant &w) {
        const GuildHunter *h = hunter(g, w.hunter);
        return h == nullptr || g.time - w.time >= kWantFor || !still_wants(g, *h, w.from) || pieces(m, w.item) > 0;   // it lies on the counter: no need to ask
    };
    bool changed = std::erase_if(m.wants, stale) != 0u;
    std::erase_if(m.got, [&](const MarketSale &s) { return g.time - s.time > kThanked; });
    std::vector<const GuildHunter *> who;   // may write one
    for (const GuildHunter &h : g.hunters) {
        const auto has = [&](const auto &list) { return std::any_of(list.begin(), list.end(), [&](const auto &e) { return e.hunter == h.id; }); };
        if (guild_wants_sets(h) && h.fate == Fate::None && !has(m.wants) && !has(m.got)) who.push_back(&h);   // who has just got something waits a while
    }
    while (m.wants.size() < kWants && !who.empty()) {
        const std::size_t k = roll(m, static_cast<unsigned>(who.size()));
        const GuildHunter &h = *who[k];
        who.erase(who.begin() + static_cast<std::ptrdiff_t>(k));
        std::vector<std::pair<int, std::pair<int, int>>> open;   // from, (item, zenny)
        for (const auto &[from, list] : goods.needed)
            if (guild_saves_for(h, from) && still_wants(g, h, from))   // nothing for what is complete, told or not
                for (const auto &one : list) if (cost(g, 1, one.second) <= guild_purse(h) && pieces(m, one.first) == 0) open.push_back({from, one});
        if (open.empty()) continue;
        const auto &[from, one] = open[roll(m, static_cast<unsigned>(open.size()))];
        MarketWant w{h.id, from, one.first, 1 + static_cast<int>(roll(m, kMostWanted)), one.second, g.time};
        w.left = can_pay(g, h, w);
        m.wants.push_back(w);
        changed = true;
    }
    return changed;
}

}  // namespace

bool market_may_ask(int share, int flags, int shop_pays, bool in_a_shop) { return share >= kLeastShare && flags == 0 && shop_pays > 0 && !in_a_shop; }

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
    changed |= std::erase_if(m.lots, [&](const MarketLot &l) { return l.hunter != 0 && hunter(g, l.hunter) == nullptr; }) != 0u;
    // The player's small things find a taker; they would keep the hunters' away.
    changed |= std::erase_if(m.lots, [&](const MarketLot &l) { return l.hunter == 0 && l.from < 0 && g.time - l.time >= kSmallEvery; }) != 0u;
    changed |= std::erase_if(m.lots, [&](const MarketLot &l) { return market_of_a_pack(l) && g.time - l.time >= pack::kSpokenOf; }) != 0u;
    price_goods(g, goods);
    changed |= deal(g, goods);   // before anything new: what lies there has been seen
    if (!m.opened) {
        // The first time: one thing each, out of what they have hunted already. Not of a hunt
        // the Elder has not heard of, nor of what the player caught.
        m.opened = changed = true;
        m.dice = (m.dice ^ g.dice) | 1u;
        for (const GuildHunter &h : g.hunters) {
            if (guild_wants_sets(h)) continue;
            const int but = guild_untold(g, h);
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
    changed |= ask(g, goods);
    changed |= pack_lay_out(g, goods);
    price_goods(g, goods);
    ways(g);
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

int market_sell(Guild &g, int item, int number, int zenny_each, int *paid) {
    Market &m = g.market;
    if (paid != nullptr) *paid = 0;
    int went = 0;
    for (auto l = m.lots.begin(); l != m.lots.end() && went < number;) {
        if (l->item != item) { ++l; continue; }
        const int who = l->hunter;
        const bool small = l->from < 0 && !market_of_a_pack(*l);
        const int gets = guild_trades(g) ? zenny_each : std::max(1, zenny_each / kZennyPerCoin) * kZennyPerCoin;
        for (GuildHunter &h : g.hunters) if (h.id == who) {
            guild_pay(h, gets);
            g.books.sales += gets;
            if (paid != nullptr) *paid = who;
        }
        const auto same = std::find_if(m.sold.begin(), m.sold.end(), [&](const MarketSale &s) { return s.hunter == who && s.item == item && g.time - s.time < 60; });
        if (same != m.sold.end()) { ++same->number; same->zenny += zenny_each; std::rotate(same, same + 1, m.sold.end()); }   // the latest is the last
        else if (who != 0) m.sold.push_back({who, item, 1, zenny_each, g.time});   // the player's own goes back without a word
        l = m.lots.erase(l);
        ++went;
        if (small && pieces(m, item) == 0) m.small_at = g.time;
    }
    std::erase_if(m.sold, [&](const MarketSale &s) { return g.time - s.time > kThanked; });
    return went;
}

unsigned market_roll(Market &m, unsigned sides) { return roll(m, sides); }

int market_take(Guild &g, const MarketGoods &goods, int item, int number) {
    Market &m = g.market;
    if (!guild_trades(g) || goods.price.count(item) == 0u) return 0;
    int from = -1;
    for (const auto &[f, list] : goods.carves)
        if (from < 0 && std::any_of(list.begin(), list.end(), [&, item = item](const auto &c) { return c.second == item && c.first >= kLeastShare; })) from = f;
    int took = 0;
    while (took < number && pieces(m, item) < kPieces && (pieces(m, item) > 0 || kinds(m, from < 0) < (from < 0 ? kSmallKinds : kKinds))) {
        m.lots.push_back({item, 0, from, from < 0 ? -1 : map_of(from, -1), g.time});
        ++took;
    }
    if (took > 0 && m.moves && m.percent.count(item) == 0u) m.percent[item] = percent_of(g, goods, item);   // what lay there keeps its price
    return took;
}

void market_road(Guild &g, int map, bool won, int target, long long ended) {
    if (!g.market.on || map < 0 || map >= static_cast<int>(kMaps)) return;
    MarketRoad &r = g.market.roads[static_cast<std::size_t>(map)];
    if (won && ended > r.lost_at) {
        r.won.push_back(ended);
        std::sort(r.won.begin(), r.won.end());
        if (r.won.size() > 3u) r.won.erase(r.won.begin());
    } else if (!won && ended > r.lost_at) {
        r.lost_at = ended;
        r.lost_to = target;
        std::erase_if(r.won, [&](long long at) { return at <= ended; });   // news can come in another order than it happened
    }
}

bool market_road_player(Guild &g, int map) {
    if (!g.market.on || map < 0 || map >= static_cast<int>(kMaps)) return false;
    MarketRoad &r = g.market.roads[static_cast<std::size_t>(map)];
    const bool opens = busy(g, r) < kPlayerIsWorth && !opened_by_player(g, r);
    r.player_at = g.time;   // kept in any case: an older loss may be told later
    return opens;
}

std::map<int, int> market_players_kills(const Guild &g, int map, long long since, std::map<int, int> fell) {
    for (const GuildParty &p : g.parties) {
        const auto along = std::find_if(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.party == p.id && h.last.won && h.last.target >= 0 && h.last.map == map && h.last.at >= since; });
        const bool there = p.state == PartyState::Out && p.hunt.by != GuildHunt::By::Guild && guild_hunt_map(p.hunt) == map;   // and has not noticed yet
        const int target = along != g.hunters.end() ? along->last.target : there ? p.hunt.target : -1;
        if (target < 0) continue;
        const auto it = fell.find(guild_targets()[static_cast<std::size_t>(target)].kind);
        if (it != fell.end() && it->second > 0) --it->second;
    }
    return fell;
}
int market_players_own(const Guild &g, int map, long long since, std::map<int, int> fell) {
    int own = 0;
    for (const auto &[kind, number] : market_players_kills(g, map, since, std::move(fell))) own += number;
    return own;
}

int market_lane_price(int day, int sells, int off) { return std::max(1, std::min(day, std::max(sells, (day * (100 - off) + 99) / 100))); }

int market_price(const Guild &g, const MarketGoods &goods, int item) {
    auto price = goods.price.find(item);
    if (price == goods.price.end() && (price = goods.pack.find(item)) == goods.pack.end()) return 0;
    const auto percent = g.market.percent.find(item);
    return !g.market.moves || percent == g.market.percent.end() ? price->second : (price->second * percent->second + 99) / 100;
}

std::vector<MarketWant> market_notes(const Guild &g) {
    std::vector<MarketWant> out;
    for (MarketWant w : g.market.wants)
        if (const GuildHunter *h = hunter(g, w.hunter); h != nullptr && still_wants(g, *h, w.from)) {
            w.left = can_pay(g, *h, w);
            if (w.left > 0) out.push_back(w);
        }
    return out;
}

int market_wanted(const Guild &g, int item, int *each) {
    int n = 0;
    for (const MarketWant &w : market_notes(g))
        if (w.item == item) {
            n += w.left;
            if (each != nullptr) *each = w.each;
        }
    return n;
}

int market_row_pays(int wanted, int each, int usual, int now, int number) {
    const bool holds = wanted > 0 && (number == 0 || (now == each && number <= wanted));
    return holds ? each : usual;
}

int market_buy(Guild &g, int item, int number) {
    Market &m = g.market;
    int took = 0;
    for (MarketWant &w : m.wants) {
        GuildHunter *h = nullptr;
        for (GuildHunter &o : g.hunters) if (o.id == w.hunter) h = &o;
        if (w.item != item || h == nullptr || !still_wants(g, *h, w.from)) continue;
        const int n = std::min(can_pay(g, *h, w), number - took);
        if (n <= 0) continue;
        const long long pays = cost(g, n, w.each);
        guild_pay(*h, -pays);
        g.books.notes += pays;
        w.left -= n;
        took += n;
        if (w.left == 0) h->parts[static_cast<std::size_t>(w.from)] += 1;   // as good as a kill of its own
        const auto same = std::find_if(m.got.begin(), m.got.end(), [&](const MarketSale &s) { return s.hunter == w.hunter && s.item == item && g.time - s.time < 60; });
        if (same != m.got.end()) { same->number += n; same->zenny += n * w.each; std::rotate(same, same + 1, m.got.end()); }
        else m.got.push_back({w.hunter, item, n, n * w.each, g.time});
    }
    std::erase_if(m.wants, [](const MarketWant &w) { return w.left <= 0; });
    return took;
}

std::string market_write(const Guild &g) {
    const Market &m = g.market;
    std::ostringstream out;
    for (std::size_t k = 0; k < kMaps; ++k) {
        const MarketRoad &r = m.roads[k];
        if (r.lost_at < 0 && r.won.empty() && r.player_at < 0) continue;
        out << "road " << k << ' ' << r.lost_at << ' ' << r.lost_to << ' ' << r.player_at;
        for (const long long at : r.won) out << ' ' << at;
        out << '\n';
    }
    if (!m.opened && m.notes.empty()) return out.str();
    out << "market " << m.dice << ' ' << (m.opened ? 1 : 0) << ' ' << m.small_at << '\n';
    for (const MarketNote &n : m.notes) out << "brought " << n.hunter << ' ' << n.from << ' ' << n.map << ' ' << n.time << '\n';
    for (const MarketLot &l : m.lots) out << (market_of_a_pack(l) ? "packlot " : "lot ") << l.item << ' ' << l.hunter << ' ' << l.from << ' ' << l.map << ' ' << l.time << '\n';
    for (const MarketSale &s : m.sold) out << "sold " << s.hunter << ' ' << s.item << ' ' << s.number << ' ' << s.zenny << ' ' << s.time << '\n';
    for (const MarketWant &w : m.wants) out << "want " << w.hunter << ' ' << w.from << ' ' << w.item << ' ' << w.left << ' ' << w.each << ' ' << w.time << '\n';
    for (const MarketSale &s : m.got) out << "got " << s.hunter << ' ' << s.item << ' ' << s.number << ' ' << s.zenny << ' ' << s.time << '\n';
    for (const MarketDeal &d : m.deals) out << "deal " << d.buyer << ' ' << d.seller << ' ' << d.item << ' ' << d.zenny << ' ' << d.time << '\n';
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
    } else if (tag == "lot" || tag == "packlot") {
        MarketLot l;
        if (in >> l.item >> l.hunter >> l.from >> l.map >> l.time && l.item > 0 && l.item < 1261 && l.from >= -1 && l.from < froms && (tag == "lot" || market_of_a_pack(l)) && pieces(m, l.item) < kPieces &&
            (tag == "packlot" || pieces(m, l.item) > 0 || kinds(m, l.from < 0) < (l.from < 0 ? kSmallKinds : kKinds))) { if (tag == "lot") l.map = l.from >= 0 ? map_of(l.from, l.map) : -1; m.lots.push_back(l); }
    } else if (tag == "sold" || tag == "got") {
        MarketSale s;
        if (in >> s.hunter >> s.item >> s.number >> s.zenny >> s.time && s.item > 0 && s.item < 1261 && s.number > 0) (tag == "sold" ? m.sold : m.got).push_back(s);
    } else if (tag == "road") {
        int map = -1;
        MarketRoad r;
        if (in >> map >> r.lost_at >> r.lost_to >> r.player_at && map >= 0 && map < static_cast<int>(kMaps) && r.lost_at <= g.time && r.player_at <= g.time) {
            if (r.lost_to < 0 || r.lost_to >= kGuildMonsters) r.lost_to = -1;
            for (long long at = 0; in >> at && r.won.size() < 3u;) if (at > r.lost_at && at >= 0 && at <= g.time) r.won.push_back(at);   // one to come would never grow old
            std::sort(r.won.begin(), r.won.end());
            m.roads[static_cast<std::size_t>(map)] = r;
        }
    } else if (tag == "deal") {
        MarketDeal d;
        if (in >> d.buyer >> d.seller >> d.item >> d.zenny >> d.time && d.item > 0 && d.item < 1261 && d.zenny > 0) m.deals.push_back(d);
    } else if (tag == "want") {
        MarketWant w;
        if (in >> w.hunter >> w.from >> w.item >> w.left >> w.each >> w.time && w.from >= 0 && w.from < froms && w.item > 0 && w.item < 1261 && w.left > 0 && w.left <= kMostWanted && w.each > 0 &&
            m.wants.size() < kWants && std::none_of(m.wants.begin(), m.wants.end(), [&](const MarketWant &o) { return o.hunter == w.hunter; })) m.wants.push_back(w);
    }
}

}  // namespace mhfu
