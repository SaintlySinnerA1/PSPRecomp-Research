// The village's hunters in the background. See mhfu_guild.hpp.

#include "mhfu_guild.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace mhfu {
namespace {

using namespace guild;

constexpr const char *kMagic = "mhfu-guild";
constexpr int kVersion = 1;

std::uint32_t roll(Guild &g) {
    std::uint32_t x = g.dice != 0u ? g.dice : 1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return g.dice = x;
}
int between(Guild &g, int least, int most) { return least + static_cast<int>((roll(g) >> 8) % static_cast<std::uint32_t>(most - least + 1)); }

std::string who(const GuildHunter &h) { return "hunter " + std::to_string(h.id); }
std::string who(const GuildParty &p) { return "party " + std::to_string(p.id); }

int level_of(const GuildHunt &h) { return h.rank * kRankLevels + guild_targets()[static_cast<std::size_t>(h.target)].level; }

// How much better (or worse) a gear level makes it: a tenth a level.
double by_level(int levels) { return std::pow(1.1, std::clamp(levels, -15, 15)); }

constexpr int kPartsForSet = 3;   // kills of a monster that make its armour
int set_level(int set) { return set < 0 ? -1 : set % 3 * kRankLevels + guild_targets()[static_cast<std::size_t>(set / 3)].level; }
// Some want a monster's armour and save up for it; the others only want theirs
// to hold.
bool wants_sets(const GuildHunter &h) { return (h.look >> 20) % 100u < 33u; }
// The best set it has the parts for and that beats its own, -1 none.
int next_set(const GuildHunter &h) {
    int best = -1;
    if (wants_sets(h))
        for (int s = 0; s < static_cast<int>(h.parts.size()); ++s)
            if (h.parts[static_cast<std::size_t>(s)] >= kPartsForSet && set_level(s) > set_level(h.set) && set_level(s) > set_level(best)) best = s;
    return best;
}
// What one who has hunted for years already has, by its gear.
void old_set(GuildHunter &h) {
    if (!wants_sets(h) || h.armour < 6) return;
    std::vector<int> fits;
    for (int s = 0; s < static_cast<int>(h.parts.size()); ++s) if (set_level(s) <= h.armour && set_level(s) > h.armour - 7) fits.push_back(s);
    if (!fits.empty()) h.set = fits[(h.look >> 9) % fits.size()];
}

struct Pass {
    Guild &g;
    const GuildNote &note;

    template <class F> void members(const GuildParty &p, F f) {
        for (GuildHunter &h : g.hunters) if (h.party == p.id) f(h);
    }
    int fit(const GuildParty &p) {
        int n = 0;
        members(p, [&](const GuildHunter &h) { n += guild_fit(g, h) ? 1 : 0; });
        return n;
    }
    int size(const GuildParty &p) {
        int n = 0;
        members(p, [&](const GuildHunter &) { ++n; });
        return n;
    }

    // At home: the next step of gear, whichever lags, as long as there is money.
    void shop(GuildHunter &h) {
        for (;;) {
            if (const int set = next_set(h); set >= 0) {   // that comes first
                const int price = 2 * guild_price(h);
                if (h.money < price) return;
                h.money -= price;
                h.parts[static_cast<std::size_t>(set)] -= kPartsForSet;
                h.set = set;
                h.armour = std::min(kTopLevel, h.armour + 2);
                h.set_at = g.time;
                h.set_price = price;
                note(who(h) + " has a " + guild_targets()[static_cast<std::size_t>(set / 3)].name + " set made, armour level " + std::to_string(h.armour));
                continue;
            }
            int &step = h.weapon < h.armour ? h.weapon : h.armour;
            const int price = guild_price(h);
            if (h.money < price || step >= kTopLevel) return;
            h.money -= price;
            ++step;
            (&step == &h.armour ? h.set_at : h.weapon_at) = g.time;
            (&step == &h.armour ? h.set_price : h.weapon_price) = price;
            const bool rank = &step == &h.armour && step % kRankLevels == 0;
            note(who(h) + (&step == &h.armour ? " buys armour, level " : " buys a weapon, level ") + std::to_string(step) + (rank ? (step >= 2 * kRankLevels ? ": G rank now" : ": high rank now") : ""));
        }
    }

    bool set_off(GuildParty &p) {
        const int n = fit(p);
        if (p.state != PartyState::Home || n == 0 || (n == 1 && size(p) > 1)) return false;
        int gear = 0;
        members(p, [&](const GuildHunter &h) { if (guild_fit(g, h)) gear += h.weapon + h.armour; });
        const int level = gear / (2 * n);
        // Something of about their own level; now and then too much for them.
        const auto &targets = guild_targets();
        const int most = level + (between(g, 0, 99) < 15 ? 5 : 2);
        std::vector<std::pair<int, int>> open;   // target, rank
        int nearest = 1000;
        std::pair<int, int> easiest{0, 0};
        for (int rank = 0; rank < 3; ++rank)
            for (std::size_t t = 0; t < targets.size(); ++t) {
                const int at = rank * kRankLevels + targets[t].level;
                if (at <= most && at >= level - 3) open.push_back({static_cast<int>(t), rank});
                if (std::abs(at - level) < nearest) { nearest = std::abs(at - level); easiest = {static_cast<int>(t), rank}; }
            }
        const auto pick = open.empty() ? easiest : open[static_cast<std::size_t>(between(g, 0, static_cast<int>(open.size()) - 1))];
        GuildHunt h;
        h.target = pick.first;
        h.rank = pick.second;
        h.health = kFull;
        h.started = g.time;
        const int map = targets[static_cast<std::size_t>(h.target)].map;
        static constexpr int starts[2][4] = {{94, 96, 97, 100}, {142, 144, 145, 150}};
        h.area = starts[map][between(g, 0, 3)];
        h.found_at = g.time + between(g, 60, 210);
        h.moves_at = h.found_at + between(g, 150, 420);
        members(p, [&](GuildHunter &m) {
            m.along = guild_fit(g, m);
            m.fell = 0;
            m.health = kFull;
            m.potions = kPotions;
            m.back_at = 0;
        });
        p.hunt = h;
        p.state = PartyState::Out;
        p.due = 0;
        note(who(p) + " (" + std::to_string(n) + ") sets off after " + guild_hunt_text(h));
        return true;
    }

    void finish(GuildParty &p, bool won, const char *how, bool caught = false) {
        const GuildHunt &h = p.hunt;
        const int level = level_of(h), minutes = static_cast<int>((g.time - h.started) / 60);
        const Company player = guild_company(h);
        members(p, [&](GuildHunter &m) {
            if (!m.along) return;   // stayed at home
            m.along = false;
            m.last = {h.target, won, minutes, m.fell, g.time, player, caught};
            ++(won ? m.won : m.lost);
            if (won) ++m.parts[static_cast<std::size_t>(h.target * 3 + h.rank)];
            m.money += won ? 22 + 5 * level : 5;
            m.skill = std::min(100, m.skill + (won && level + 3 >= (m.weapon + m.armour) / 2 ? 1 : 0));
            const bool down = m.back_at > g.time || m.health < kFull / 4;
            if (!won && down && between(g, 0, 99) < 60) {
                m.hurt_until = g.time + kLaidUp;
                note(who(m) + " is laid up");
            }
            m.health = kFull;
            m.back_at = 0;
        });
        p.won = won;
        p.caught = caught;
        p.hunt.by = GuildHunt::By::Guild;
        p.state = PartyState::Back;
        p.due = g.time + kNewsFor;
        note(who(p) + (caught ? " has captured " : won ? " has slain " : " has lost to ") + guild_hunt_text(h) + ": " + how + ", " + std::to_string(minutes) + " min, " + std::to_string(h.carts) + " carts" +
             (player == Company::Helped ? ", the player helped" : player == Company::Watched ? ", the player watched" : player == Company::Left ? ", the player left them" : ""));
    }

    // A blow lands on m. True if it is carted off for it.
    bool struck(GuildHunt &h, GuildHunter &m, int force) {
        m.health -= static_cast<int>(between(g, 100, 420) * by_level(level_of(h) - m.armour) * force / 100.0);
        if (m.health > 0) return false;
        ++h.carts;
        ++m.carts;
        ++m.fell;
        m.health = kFull;
        m.potions = std::max(m.potions, 3);
        m.back_at = g.time + between(g, 60, 120);
        return true;
    }

    void hunt(GuildParty &p) {
        GuildHunt &h = p.hunt;
        const GuildTarget &t = guild_targets()[static_cast<std::size_t>(h.target)];
        if (g.time - h.started >= kTimeLimit) { finish(p, false, "out of time"); return; }
        if (h.by == GuildHunt::By::Field) return;
        if (g.time < h.found_at) {   // on the way: they see to their wounds
            members(p, [&](GuildHunter &m) { if (m.back_at <= g.time) m.health = std::min(kFull, m.health + 40); });
            return;
        }
        if (h.by == GuildHunt::By::Guild && g.time >= h.moves_at) {
            const std::vector<int> &to = guild_links(t.map, h.area);
            const int from = h.area;
            h.area = to[static_cast<std::size_t>(between(g, 0, static_cast<int>(to.size()) - 1))];
            h.found_at = g.time + between(g, 20, 70);
            h.moves_at = h.found_at + between(g, 150, 420);
            h.health = std::min(kFull, h.health + 10);
            note(who(p) + ": the " + t.name + " goes from area " + std::to_string(from) + " to " + std::to_string(h.area) + ", " + std::to_string(h.health / 10) + "% left");
            return;
        }
        bool over = false;
        members(p, [&](GuildHunter &m) {
            if (over || !m.along || m.back_at > g.time) return;
            if (m.health < kFull * 2 / 5 && m.potions > 0) {   // a tick to drink
                --m.potions;
                m.health = std::min(kFull, m.health + 350);
            } else {
                h.left += static_cast<int>(1000.0 * kTick * guild_might(m, h) * between(g, 50, 150) / 100.0);   // thousandths of its health
                h.health -= h.left / 1000;
                h.left %= 1000;
                if (h.health <= 0) { over = true; return; }
            }
            // As on screen (mhfu_field.cpp): one that reads the monster is hit a third as often as one that cannot.
            if (between(g, 0, 999) < static_cast<int>(215.0 * (1.5 - 0.011 * m.skill)) && struck(h, m, 100) && h.carts >= kCarts) over = true;
        });
        if (h.health <= 0) { h.health = 0; finish(p, true, "slain"); }
        else if (h.carts >= kCarts) finish(p, false, "carted three times");
    }

    void home(GuildParty &p) {
        p.state = PartyState::Home;
        p.due = g.time + between(g, kRestLeast, kRestMost);
        members(p, [&](GuildHunter &h) { shop(h); });
    }
};

}  // namespace

const std::vector<GuildTarget> &guild_targets() {
    static const std::vector<GuildTarget> all = {
        {"Giadrome", 77, 0, 0, 16}, {"Daimyo Hermitaur", 48, 1, 2, 24}, {"Blangonga", 51, 0, 4, 28},
        {"Khezu", 15, 0, 5, 28},    {"Monoblos", 26, 1, 7, 34},         {"Tigrex", 75, 0, 9, 38},
    };
    return all;
}

const char *guild_map_name(int map) { return map == 0 ? "Snowy Mountains" : "Desert"; }

// As the game's own exit lists have them (logged by the hunt autopilot, runs
// khezu4 and on; Desert in LEARNINGS 2026-12-13). The camps, 98 and 140, are left out.
const std::vector<int> &guild_links(int map, int area) {
    static const std::map<int, std::vector<int>> links[2] = {
        {{92, {93, 99}}, {93, {92, 94, 100}}, {94, {93, 95}}, {95, {94, 96, 99}}, {96, {95, 97, 100}}, {97, {96, 100}}, {99, {92, 95}}, {100, {93, 96, 97}}},
        {{141, {147}}, {142, {143, 144, 150}}, {143, {141, 142}}, {144, {142, 145, 147}}, {145, {144, 150}}, {147, {141, 144}}, {150, {145, 142}}}};
    const auto &m = links[map == 0 ? 0 : 1];
    const auto it = m.find(area);
    return it != m.end() ? it->second : m.begin()->second;
}

bool guild_fit(const Guild &g, const GuildHunter &h) { return h.hurt_until <= g.time; }
int guild_price(const GuildHunter &h) { return 40 + 10 * std::min(h.weapon, h.armour); }
int guild_weapon(const GuildHunter &h) {
    static const int classes[] = {0, 2, 3, 4, 6, 7, 8, 9, 10, 1, 5};
    return classes[(h.look >> 7) % std::size(classes)];
}
namespace {
std::uint32_t taste(std::uint32_t look, std::uint32_t of) {   // apart from what else goes by the look
    std::uint32_t t = (look ^ of) * 0x9E3779B1u;
    t ^= t >> 15; t *= 0x85EBCA77u; t ^= t >> 13;
    return t;
}
GuildOutfit body_outfit(const GuildHunter &h, bool snow);
}  // namespace
int guild_hair(std::uint32_t look, int hairs) { return static_cast<int>(taste(look, 0x48u) % static_cast<std::uint32_t>(std::max(1, hairs))); }
std::string guild_head(std::uint32_t look, int level, bool monster_set, bool snow, bool town) {
    static const char *const plain[] = {"Leather", "Chain", "Hunter's", "Mafumofu", "Bone", "Battle", "Vespoid", "Hi-Metal"};
    const std::uint32_t way = taste(look, 0x11u) % 100u;
    if (way < 35u) return town ? "-" : "";
    if (way >= 65u || monster_set) return "";   // a monster's set is worn whole
    const std::string other = plain[taste(look, 0x22u) % (level >= 5 ? 8u : 4u)];
    return other == "Mafumofu" && !snow ? "" : other;
}
GuildOutfit guild_outfit(const GuildHunter &h, bool snow, bool town) {
    GuildOutfit o = body_outfit(h, snow);
    o.head = guild_head(h.look, h.armour, h.set >= 0, snow, town);
    return o;
}
namespace {
GuildOutfit body_outfit(const GuildHunter &h, bool snow) {
    static const char *const monsters[] = {"Giaprey", "Hermitaur", "Blango", "Khezu", "Monoblos", "Tigrex"};   // as guild_targets()
    static const char *const forged[] = {"Bone", "Battle", "Vespoid", "Hi-Metal"}, *const plain[] = {"Leather", "Chain", "Hunter's"};
    const int weapon = guild_weapon(h);
    const bool gunner = weapon == 10 || weapon == 1 || weapon == 5;
    if (h.set >= 0) return {monsters[h.set / 3], h.set % 3, gunner};
    const int rank = guild_rank(h);
    if ((h.look >> 3) % 100u < (rank > 0 ? 40u : h.armour >= 5 ? 20u : 0u)) return {forged[(h.look >> 11) % 4u], rank, gunner};
    if (snow && h.look / 7919u % 100u < 85u) return {"Mafumofu", rank, gunner};
    return {plain[(h.look >> 15) % 3u], rank, gunner};
}
}  // namespace
int guild_rank(const GuildHunter &h) { return std::min(2, h.armour / kRankLevels); }

std::string guild_hunt_text(const GuildHunt &h) {
    if (h.target < 0) return "nothing";
    const GuildTarget &t = guild_targets()[static_cast<std::size_t>(h.target)];
    return std::string(h.rank == 0 ? "a low rank " : h.rank == 1 ? "a high rank " : "a G rank ") + t.name + " in the " + guild_map_name(t.map);
}

void guild_found(Guild &g, std::uint32_t seed, const std::vector<int> &sizes) {
    g = Guild{};
    g.dice = seed != 0u ? seed : 1u;
    for (int k = 0; k < 8; ++k) roll(g);
    for (std::size_t s = 0; s < sizes.size(); ++s) {
        GuildParty p;
        p.id = static_cast<int>(s);
        p.due = between(g, 30, kRestMost);
        g.parties.push_back(p);
        // Most in low rank gear, a party in high rank now and then, G rank rarely.
        const int r = between(g, 0, 99), base = r < 70 ? between(g, 0, 6) : r < 94 ? between(g, 10, 16) : between(g, 20, 24);
        for (int k = 0; k < sizes[s]; ++k) {
            GuildHunter h;
            h.id = static_cast<int>(g.hunters.size()) + 1;
            h.party = p.id;
            h.female = between(g, 0, 99) < 35;
            h.look = roll(g);
            h.weapon = base + between(g, 0, 2);
            h.armour = base + between(g, 0, 2);
            h.skill = std::clamp(15 + 2 * base + between(g, 0, 20), 0, 100);
            h.money = between(g, 0, 40);
            old_set(h);
            g.hunters.push_back(h);
        }
    }
}

void guild_pass(Guild &g, int seconds, bool watched, const GuildNote &note) {
    // Seconds that do not fill a tick wait in the clock itself.
    Pass pass{g, note};
    for (const long long end = g.time + std::max(0, seconds); g.time < end;) {
        ++g.time;
        if (g.time % kTick != 0) continue;
        for (GuildParty &p : g.parties) {
            if (p.state == PartyState::Out) pass.hunt(p);
            else if (!watched && p.state == PartyState::Back && g.time >= p.due) pass.home(p);
            else if (!watched && p.state == PartyState::Home && g.time >= p.due) pass.set_off(p);
        }
    }
}

bool guild_set_off(Guild &g, int party, const GuildNote &note) {
    Pass pass{g, note};
    for (GuildParty &p : g.parties) if (p.id == party) return pass.set_off(p);
    return false;
}

double guild_might(const GuildHunter &m, const GuildHunt &h) {
    const GuildTarget &t = guild_targets()[static_cast<std::size_t>(h.target)];
    return kFull / (60.0 * t.work) * by_level(m.weapon - level_of(h)) * (0.6 + 0.008 * m.skill);
}

bool guild_hurt(Guild &g, int hunter, int force, const GuildNote &note) {
    Pass pass{g, note};
    for (GuildHunter &m : g.hunters)
        for (GuildParty &p : g.parties) {
            if (m.id != hunter || p.id != m.party || p.state != PartyState::Out || !m.along) continue;
            if (!pass.struck(p.hunt, m, force)) return false;
            note(who(m) + " is carted off, " + std::to_string(p.hunt.carts) + " for " + who(p));
            if (p.hunt.carts >= kCarts) pass.finish(p, false, "carted three times");
            return true;
        }
    return false;
}

void guild_end(Guild &g, int party, bool won, const char *how, const GuildNote &note, bool caught) {
    Pass pass{g, note};
    for (GuildParty &p : g.parties)
        if (p.id == party && p.state == PartyState::Out) {
            if (won) p.hunt.health = 0;
            caught = caught && won;
            if (caught) p.hunt.helped = std::max(p.hunt.helped, kHelp);
            pass.finish(p, won, how, caught);
        }
}

void guild_release(Guild &g, int party) {
    for (GuildParty &p : g.parties) {
        if (p.id != party || p.state != PartyState::Out || p.hunt.by == GuildHunt::By::Guild) continue;
        p.hunt.by = GuildHunt::By::Guild;
        p.hunt.player_here = false;
        p.hunt.health = std::clamp(p.hunt.health, 1, kFull);
        p.hunt.found_at = std::max(p.hunt.found_at, g.time + between(g, 20, 70));
        p.hunt.moves_at = p.hunt.found_at + between(g, 150, 420);
    }
}

void guild_told(Guild &g, int party) {
    const GuildNote quiet = [](const std::string &) {};
    Pass pass{g, quiet};
    for (GuildParty &p : g.parties) if (p.id == party && p.state == PartyState::Back) pass.home(p);
}

Company guild_company(const GuildHunt &hunt) {
    if (hunt.helped >= kHelp) return Company::Helped;
    if (hunt.beside < kMetFor) return Company::None;
    return hunt.player_here ? Company::Watched : Company::Left;
}

std::string guild_write(const Guild &g) {
    std::ostringstream out;
    out << kMagic << ' ' << kVersion << '\n' << "time " << g.time << ' ' << g.dice << '\n';
    for (const GuildParty &p : g.parties) {
        const GuildHunt &h = p.hunt;
        out << "party " << p.id << ' ' << static_cast<int>(p.state) << ' ' << p.due << ' ' << (p.caught ? 2 : p.won ? 1 : 0) << ' ' << h.target << ' ' << h.rank << ' ' << h.area << ' ' << h.health << ' '
            << h.left << ' ' << h.started << ' ' << h.found_at << ' ' << h.moves_at << ' ' << h.carts << '\n';
    }
    for (const GuildHunter &h : g.hunters)
        out << "hunter " << h.id << ' ' << h.party << ' ' << (h.female ? 1 : 0) << ' ' << h.look << ' ' << h.skill << ' ' << h.weapon << ' ' << h.armour << ' ' << h.money << ' ' << h.health << ' '
            << h.potions << ' ' << h.back_at << ' ' << h.hurt_until << ' ' << (h.along ? 1 : 0) << ' ' << h.won << ' ' << h.lost << ' ' << h.carts << '\n';
    for (const GuildHunter &h : g.hunters)   // a line of its own: saves without it are read too
        out << "memory " << h.id << ' ' << h.fell << ' ' << h.last.target << ' ' << (h.last.caught ? 2 : h.last.won ? 1 : 0) << ' ' << h.last.minutes << ' ' << h.last.fell << ' ' << h.last.at << ' '
            << h.set_at << ' ' << h.set_price << ' ' << h.weapon_at << ' ' << h.weapon_price << '\n';
    for (const GuildHunter &h : g.hunters) {
        out << "sets " << h.id << ' ' << h.set;
        for (const int n : h.parts) out << ' ' << n;
        out << '\n';
    }
    for (const GuildParty &p : g.parties) if (p.hunt.beside > 0 || p.hunt.helped > 0) out << "company " << p.id << ' ' << p.hunt.beside << ' ' << p.hunt.helped << '\n';
    for (const GuildHunter &h : g.hunters) if (h.last.player != Company::None) out << "met " << h.id << ' ' << static_cast<int>(h.last.player) << '\n';
    return out.str();
}

bool guild_read(const std::string &text, Guild &g) {
    std::istringstream file(text);
    std::string line, tag;
    int version = 0;
    if (!(file >> tag >> version) || tag != kMagic || version != kVersion) return false;
    std::getline(file, line);
    Guild read;
    bool sets = false;
    while (std::getline(file, line)) {
        std::istringstream in(line);
        in >> tag;
        if (!in) continue;
        if (tag == "time") {
            if (!(in >> read.time >> read.dice)) return false;
        } else if (tag == "party") {
            GuildParty p;
            GuildHunt &h = p.hunt;
            int state = 0, won = 0;
            if (!(in >> p.id >> state >> p.due >> won >> h.target >> h.rank >> h.area >> h.health >> h.left >> h.started >> h.found_at >> h.moves_at >> h.carts)) return false;
            if (state < 0 || state > 2 || h.rank < 0 || h.rank > 2 || h.target < -1 || h.target >= static_cast<int>(guild_targets().size()) || (state != 0 && h.target < 0)) return false;
            p.state = static_cast<PartyState>(state);
            p.won = won != 0;
            p.caught = won == 2;
            read.parties.push_back(p);
        } else if (tag == "hunter") {
            GuildHunter h;
            int female = 0, along = 0;
            if (!(in >> h.id >> h.party >> female >> h.look >> h.skill >> h.weapon >> h.armour >> h.money >> h.health >> h.potions >> h.back_at >> h.hurt_until >> along >> h.won >> h.lost >> h.carts)) return false;
            h.female = female != 0;
            h.along = along != 0;
            h.skill = std::clamp(h.skill, 0, 100);
            h.weapon = std::clamp(h.weapon, 0, kTopLevel);
            h.armour = std::clamp(h.armour, 0, kTopLevel);
            read.hunters.push_back(h);
        } else if (tag == "memory") {
            GuildHunter h;
            int won = 0;
            if (!(in >> h.id >> h.fell >> h.last.target >> won >> h.last.minutes >> h.last.fell >> h.last.at >> h.set_at >> h.set_price >> h.weapon_at >> h.weapon_price)) return false;
            if (h.last.target < -1 || h.last.target >= static_cast<int>(guild_targets().size())) return false;
            for (GuildHunter &o : read.hunters)
                if (o.id == h.id) {
                    o.fell = h.fell;
                    o.last = h.last;
                    o.last.won = won != 0;
                    o.last.caught = won == 2;
                    o.set_at = h.set_at;
                    o.set_price = h.set_price;
                    o.weapon_at = h.weapon_at;
                    o.weapon_price = h.weapon_price;
                }
        } else if (tag == "sets") {
            GuildHunter h;
            if (!(in >> h.id >> h.set) || h.set < -1 || h.set >= static_cast<int>(h.parts.size())) return false;
            for (int &n : h.parts) if (!(in >> n) || n < 0) return false;
            for (GuildHunter &o : read.hunters) if (o.id == h.id) { o.set = h.set; o.parts = h.parts; }
            sets = true;
        } else if (tag == "company") {
            int id = 0, beside = 0, helped = 0;
            if (!(in >> id >> beside >> helped)) return false;
            for (GuildParty &p : read.parties) if (p.id == id) { p.hunt.beside = beside; p.hunt.helped = helped; }
        } else if (tag == "met") {
            int id = 0, how = 0;
            if (!(in >> id >> how) || how < 0 || how > 3) return false;
            for (GuildHunter &h : read.hunters) if (h.id == id) h.last.player = static_cast<Company>(how);
        }
    }
    if (read.parties.empty() || read.hunters.empty()) return false;
    if (!sets) for (GuildHunter &h : read.hunters) old_set(h);   // a save from before there were any
    g = read;
    return true;
}

}  // namespace mhfu
