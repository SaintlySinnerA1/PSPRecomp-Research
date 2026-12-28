#include "mhfu_asks.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <sstream>

namespace mhfu {
namespace {

// One hunt of that monster and nothing else, in the Elder's own list (LIVING_WORLD.md).
struct Pair { int map, kind, quest; };
constexpr Pair kPairs[] = {
    {0, 77, 10104}, {0, 15, 10203}, {0, 51, 10302}, {0, 75, 10401},   // Snowy Mountains: Giadrome, Khezu, Blangonga, Tigrex
    {1, 28, 10115}, {1, 48, 10210}, {1, 26, 10307},                   // Desert: Gendrome, Daimyo Hermitaur, Monoblos
    {2, 27, 10109}, {2, 6, 10110}, {2, 52, 10111}, {2, 48, 10206},    // Jungle: Velocidrome, Yian Kut-Ku, Congalala, Daimyo Hermitaur
    {3, 52, 10215}, {3, 31, 10216},                                   // Swamp: Congalala, Iodrome
    {4, 31, 10311}, {4, 22, 10312}, {4, 17, 10411},                   // Volcano: Iodrome, Basarios, Gravios
    {5, 6, 10217},                                                    // Forest and Hills: Yian Kut-Ku
};

bool same(const AskLoss &l, int map, int target) { return l.target >= 0 && l.map == map && l.target == target; }

void end(Guild &g) {
    Asks &a = g.asks;
    a.last_map = a.open.map;
    a.last_target = a.open.target;
    a.over_at = g.time;
    a.open = {};
    a.shown = false;
}

}  // namespace

int ask_quest(int map, int target) {
    if (target < 0 || target >= static_cast<int>(guild_targets().size())) return 0;
    for (const Pair &p : kPairs) if (p.map == map && p.kind == guild_targets()[static_cast<std::size_t>(target)].kind) return p.quest;
    return 0;
}

bool ask_told(Guild &g, const GuildParty &p, long long at, bool cost) {
    Asks &a = g.asks;
    const int map = guild_hunt_map(p.hunt), target = p.hunt.target;
    if (!a.on || map < 0 || map >= static_cast<int>(a.won_at.size()) || target < 0) return false;
    if (p.won) {
        // News can come in another order than it happened.
        a.won_at[static_cast<std::size_t>(map)] = std::max(a.won_at[static_cast<std::size_t>(map)], at);
        std::erase_if(a.heard, [&](const AskLoss &l) { return l.map == map && l.at <= at; });
        const bool over = same(a.open, map, target) && a.open.at <= at;
        if (over) end(g);
        return over;
    }
    if (same(a.open, map, target)) a.open.at = std::max(a.open.at, at);
    if (p.hunt.rank != 0 || ask_quest(map, target) == 0 || at <= a.won_at[static_cast<std::size_t>(map)]) return false;
    AskLoss loss{map, target, p.id, at, cost};
    std::erase_if(a.heard, [&](const AskLoss &l) {
        if (!same(l, map, target)) return false;
        if (l.at > loss.at) { const bool any = l.cost || loss.cost; loss = l; loss.cost = any; }
        else loss.cost = loss.cost || l.cost;
        return true;
    });
    a.heard.push_back(loss);
    return false;
}

bool ask_lay_out(Guild &g, const std::function<bool(int quest)> &may) {
    Asks &a = g.asks;
    if (!a.on) return false;
    bool changed = std::erase_if(a.heard, [&](const AskLoss &l) { return g.time - l.at >= asking::kFor; }) != 0u;
    if (a.done.target >= 0 && g.time - a.done.at >= asking::kThanked) { a.done = {}; changed = true; }
    if (a.open.target >= 0 && g.time - a.open.at >= asking::kFor) { end(g); changed = true; }
    if (a.open.target < 0 && (a.over_at < 0 || g.time - a.over_at >= asking::kBetween)) {
        const AskLoss *best = nullptr;
        for (const AskLoss &l : a.heard) {
            if ((l.map == a.last_map && l.target == a.last_target) || !may(ask_quest(l.map, l.target))) continue;
            if (best == nullptr || (l.cost != best->cost ? l.cost : l.at > best->at)) best = &l;
        }
        if (best != nullptr) { a.open = *best; changed = true; }
    }
    // One made for another character of this world, or for a monster that is no more: it stays, unseen.
    a.shown = a.open.target >= 0 && may(ask_quest(a.open.map, a.open.target));
    return changed;
}

bool ask_fell(Guild &g, int map, const std::map<int, int> &fell) {
    Asks &a = g.asks;
    if (!a.on || map < 0 || map >= static_cast<int>(a.won_at.size())) return false;
    const auto down = [&](int target) {
        const auto it = fell.find(guild_targets()[static_cast<std::size_t>(target)].kind);
        return it != fell.end() && it->second > 0;
    };
    if (std::any_of(fell.begin(), fell.end(), [](const auto &f) { return f.second > 0; })) {
        a.won_at[static_cast<std::size_t>(map)] = g.time;   // an older loss may be told later
        std::erase_if(a.heard, [&](const AskLoss &l) { return l.map == map; });
    }
    if (a.open.target < 0 || a.open.map != map || !down(a.open.target)) return false;
    if (a.shown) {   // else nobody had asked this one
        a.done = {a.open.map, a.open.target, a.open.party, g.time};
        a.theirs = true;
    }
    end(g);
    return true;
}

void ask_cleared(Guild &g, int quest) {
    if (g.asks.open.target >= 0 && ask_quest(g.asks.open.map, g.asks.open.target) == quest) end(g);
}

AskWords ask_words(const Guild &g) {
    // No '%' in the title: the hunting log prints with it.
    return {"The One That Beat Us",
            g.asks.open.cost ? "One of us will never hunt\nagain, and it's still out\nthere. Please, bring it down\nfor all of Pokke!"
                             : "It sent us home beaten, and\nit's still out there. It's\ntoo much for us. Please, go\nafter it for us!",
            "Hunters of Pokke"};
}

std::string ask_write(const Guild &g) {
    const Asks &a = g.asks;
    std::ostringstream out;
    const auto loss = [&](const char *tag, const AskLoss &l) { out << tag << ' ' << l.map << ' ' << l.target << ' ' << l.party << ' ' << l.at << ' ' << (l.cost ? 1 : 0) << '\n'; };
    if (a.over_at >= 0) out << "askover " << a.last_map << ' ' << a.last_target << ' ' << a.over_at << '\n';
    for (std::size_t k = 0; k < a.won_at.size(); ++k) if (a.won_at[k] >= 0) out << "askwon " << k << ' ' << a.won_at[k] << '\n';
    for (const AskLoss &l : a.heard) loss("askloss", l);
    if (a.open.target >= 0) loss("askopen", a.open);
    if (a.done.target >= 0) out << "askdone " << a.done.map << ' ' << a.done.target << ' ' << a.done.party << ' ' << a.done.at << '\n';
    return out.str();
}

void ask_read(const std::string &tag, const std::string &line, Guild &g) {
    if (tag.rfind("ask", 0) != 0) return;
    Asks &a = g.asks;
    std::istringstream in(line);
    std::string first;
    in >> first;
    const auto past = [&](long long at) { return at >= 0 && at <= g.time; };   // one to come would never be over
    if (tag == "askover") {
        int map = 0, target = 0;
        long long at = 0;
        if (in >> map >> target >> at && ask_quest(map, target) != 0 && past(at)) { a.last_map = map; a.last_target = target; a.over_at = at; }
    } else if (tag == "askwon") {
        int map = 0;
        long long at = 0;
        if (in >> map >> at && map >= 0 && map < static_cast<int>(a.won_at.size()) && past(at)) a.won_at[static_cast<std::size_t>(map)] = at;
    } else if (tag == "askloss" || tag == "askopen") {
        AskLoss l;
        int cost = 0;
        if (!(in >> l.map >> l.target >> l.party >> l.at >> cost) || ask_quest(l.map, l.target) == 0 || !past(l.at)) return;
        l.cost = cost != 0;
        if (tag == "askopen") a.open = l;
        else if (std::none_of(a.heard.begin(), a.heard.end(), [&](const AskLoss &o) { return same(o, l.map, l.target); })) a.heard.push_back(l);
    } else if (tag == "askdone") {
        AskDone d;
        if (in >> d.map >> d.target >> d.party >> d.at && ask_quest(d.map, d.target) != 0 && past(d.at)) a.done = d;
    }
}

}  // namespace mhfu
