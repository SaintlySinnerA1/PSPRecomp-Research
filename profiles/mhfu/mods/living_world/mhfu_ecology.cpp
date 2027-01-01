// The regions' own life between visits. See mhfu_ecology.hpp.

#include "mhfu_ecology.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <cmath>

namespace mhfu {
namespace {

using namespace ecology;

constexpr float kSpotApart = 1200.0f;
constexpr int kSpotsPerArea = 3;

std::uint32_t roll(Ecology &eco) {
    std::uint32_t x = eco.dice != 0u ? eco.dice : 1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return eco.dice = x;
}

long long stay(Ecology &eco) { return eco.time + kStayLeast + static_cast<long long>(roll(eco) % (kStayMost - kStayLeast + 1)); }

// Another area of the map this kind has stood in (not `avoid`), or none.
const Spot *somewhere_else(Ecology &eco, int map, int kind, int from, int avoid, const SameMap &same_map) {
    std::vector<const Spot *> open;
    for (const Spot &s : eco.spots)
        if (s.kind == kind && map_of(s.area) == map && s.area != from && s.area != avoid && (from < 0 || same_map(from, s.area))) open.push_back(&s);
    return open.empty() ? nullptr : open[roll(eco) % open.size()];
}

bool can_leave(const Ecology &eco, int map, const Individual &i, const SameMap &same_map) {
    return std::any_of(eco.spots.begin(), eco.spots.end(), [&](const Spot &s) { return s.kind == i.kind && map_of(s.area) == map && s.area != i.area && same_map(i.area, s.area); });
}

void put(Individual &i, const Spot &s) {
    i.area = s.area;
    std::copy(std::begin(s.pos), std::end(s.pos), i.pos);
}

std::string who(const Individual &i, const std::function<std::string(int)> &name) { return name(i.kind) + " #" + std::to_string(i.id); }

struct Pass {
    Ecology &eco;
    int &next_id;
    const EcologyView &view;
    const SameMap &same_map;
    const std::function<std::string(int)> &name;
    const EcologyNote &note;

    void move(Individual &i, const Region &r, const char *why) {
        i.next_move = stay(eco);
        const Spot *to = somewhere_else(eco, r.map, i.kind, i.area, -1, same_map);
        if (to == nullptr) return;
        const int from = i.area;
        put(i, *to);
        note(who(i, name) + why + " area " + std::to_string(from) + " for " + std::to_string(i.area) + " in " + r.name, false);
    }

    void large(Region &r, bool here) {
        const auto games = [&](const Individual &i) { return here && view.in_game.count(i.id) != 0u; };
        std::set<int> fought;
        if (eco.time % kFightEvery == 0) {
            for (std::size_t a = 0; a < r.roster.size(); ++a) {
                for (std::size_t b = a + 1; b < r.roster.size(); ++b) {
                    Individual &x = r.roster[a], &y = r.roster[b];
                    if (!x.alive || !y.alive || games(x) || games(y) || x.area < 0 || x.area != y.area) continue;
                    // Nowhere for either to go: they keep apart, or both would be half dead for good.
                    if (!can_leave(eco, r.map, x, same_map) && !can_leave(eco, r.map, y, same_map)) continue;
                    const auto enough = [](const Individual &i) { return i.hp * 100 <= i.max_hp * kFleePercent; };
                    if (enough(x) || enough(y)) {  // the weaker one leaves; with nowhere to go they keep apart
                        Individual &loser = x.hp * static_cast<long long>(y.max_hp) <= y.hp * static_cast<long long>(x.max_hp) ? x : y;
                        move(loser, r, " was driven off, leaving");
                        continue;
                    }
                    if (fought.empty()) note(who(x, name) + " and " + who(y, name) + " fight in area " + std::to_string(x.area) + " of " + r.name, false);
                    for (Individual *i : {&x, &y}) i->hp = std::max(1, i->hp - std::max(1, i->max_hp * kFightPercent / 100));
                    fought.insert(x.id);
                    fought.insert(y.id);
                }
            }
        }
        for (Individual &i : r.roster) {
            if (!i.alive || games(i)) continue;
            if (eco.time % kHealEvery == 0 && !fought.count(i.id) && i.hp < i.max_hp && (here || r.left_at < 0 || eco.time - r.left_at >= kRest))
                i.hp = std::min(i.max_hp, i.hp + std::max(1, i.max_hp * kHealPercent / 100));
            if (i.next_move < 0) i.next_move = stay(eco);
            if (eco.time >= i.next_move && !fought.count(i.id)) move(i, r, " left");
            if (i.fed < 0) i.fed = eco.time;
            if (eco.time - i.fed < kFeedEvery) continue;
            for (auto &[key, herd] : r.population) {
                if (key.first != i.area || herd.count < 2 || (here && key.first == view.area)) continue;  // the last one gets away
                --herd.count;
                herd.since = eco.time;
                i.fed = eco.time;
                note(who(i, name) + " hunted a " + name(key.second) + " in area " + std::to_string(i.area) + " of " + r.name + ": " +
                         std::to_string(herd.count) + " left",
                     false);
                break;
            }
        }
    }

    void herds(Region &r, bool here) {
        for (auto &[key, herd] : r.population) {
            if (here && key.first == view.area) {
                herd.since = eco.time;  // in the hunter's sight: the game's own
                continue;
            }
            if (herd.count >= herd.most) continue;
            if (eco.time - herd.since < (herd.count == 0 ? kReturnAfter : kGrowEvery)) continue;
            ++herd.count;
            herd.since = eco.time;
            if (herd.count == 1) note(name(key.second) + " are back in area " + std::to_string(key.first) + " of " + r.name, true);
        }
    }

    void newcomers(Region &r, bool here) {
        std::map<int, Individual *> dead;  // by kind: the last to die, where none lives
        for (Individual &i : r.roster)
            if (!i.alive) {
                if (i.died < 0) i.died = eco.time;
                Individual *&last = dead[i.kind];
                if (last == nullptr || i.died > last->died) last = &i;
            }
        for (const Individual &i : r.roster)
            if (i.alive) dead.erase(i.kind);
        for (const auto &[kind, last] : dead) {
            if (eco.time - last->died < kNewcomerAfter) continue;
            const Spot *at = somewhere_else(eco, r.map, kind, -1, here ? view.area : -1, same_map);
            if (at == nullptr) continue;
            Individual fresh;
            fresh.id = next_id++;
            fresh.kind = kind;
            fresh.hp = fresh.max_hp = last->max_hp;
            put(fresh, *at);
            fresh.next_move = stay(eco);
            fresh.fed = fresh.came = eco.time;
            const int old = last->id;
            // Its predecessor's story is in the journal; the record goes.
            std::erase_if(r.roster, [kind](const Individual &i) { return i.kind == kind && !i.alive; });
            r.roster.push_back(fresh);
            note(who(fresh, name) + " has moved into " + r.name + ", where #" + std::to_string(old) + " died", true);
            break;  // the roster changed: the next kind on the next tick
        }
    }
};

}  // namespace

void ecology_pass(Ecology &eco, std::vector<Region> &regions, int &next_id, int seconds, const EcologyView &view,
                  const SameMap &same_map, const std::function<std::string(int kind)> &name, const EcologyNote &note) {
    Pass pass{eco, next_id, view, same_map, name, note};
    for (int s = 0; s < seconds; ++s) {
        ++eco.time;
        if (eco.time % kTick != 0) continue;
        for (std::size_t k = 0; k < regions.size(); ++k) {
            const bool here = static_cast<int>(k) == view.region;
            pass.large(regions[k], here);
            pass.herds(regions[k], here);
            pass.newcomers(regions[k], here);
        }
    }
}

std::vector<WildWord> ecology_words(const Ecology &eco, const std::vector<Region> &regions, const std::function<std::string(int kind)> &name) {
    std::vector<WildWord> out;
    for (const Region &r : regions)
        for (const Individual &i : r.roster) {
            const bool gone = !i.alive && std::none_of(regions.begin(), regions.end(), [&](const Region &o) {   // (the Snowy Mountains are four)
                return o.map == r.map && std::any_of(o.roster.begin(), o.roster.end(), [&](const Individual &l) { return l.kind == i.kind && l.alive; });
            });
            const bool known = i.alive && !i.shared;
            const bool came = known && i.came >= 0 && eco.time - i.came < kNewcomerAfter, hurt = known && i.hp * 100ll <= i.max_hp * 60ll;
            if (!gone && !came && !hurt) continue;
            const WildWord w{gone ? WildWord::What::Gone : hurt ? WildWord::What::Hurt : WildWord::What::Came, r.map, i.kind, name(i.kind),
                             gone ? i.died : hurt ? r.left_at : i.came};
            const auto same = std::find_if(out.begin(), out.end(), [&](const WildWord &o) { return o.map == w.map && o.kind == w.kind; });
            if (same == out.end()) out.push_back(w);
            else if (w.at > same->at) *same = w;
        }
    std::stable_sort(out.begin(), out.end(), [](const WildWord &a, const WildWord &b) { return a.at > b.at; });
    return out;
}

void ecology_learn(Ecology &eco, int kind, int area, const float pos[3]) {
    int there = 0;
    for (const Spot &s : eco.spots) {
        if (s.kind != kind || s.area != area) continue;
        if (++there >= kSpotsPerArea || std::hypot(s.pos[0] - pos[0], s.pos[2] - pos[2]) < kSpotApart) return;
    }
    Spot s;
    s.kind = kind;
    s.area = area;
    std::copy(pos, pos + 3, s.pos);
    eco.spots.push_back(s);
}

}  // namespace mhfu
