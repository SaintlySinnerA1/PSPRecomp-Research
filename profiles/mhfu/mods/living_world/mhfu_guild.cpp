// The village's hunters in the background. See mhfu_guild.hpp.

#include "mhfu_guild.hpp"

#include "mhfu_maps.hpp"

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

// Its name, by its look, so a save from before there were any gives the same
// ones each time; the next free one if someone has it.
const char *const kWomen[] = {"Alva", "Brenna", "Calla", "Dagny", "Edda", "Fenna", "Greta", "Hilde", "Isa", "Jorun", "Katla", "Liv", "Maren", "Nessa", "Oda", "Petra", "Runa", "Signe", "Thora", "Una",
                              "Vigdis", "Wenna", "Ylva", "Astrid", "Birgit", "Elke", "Freya", "Gudrun", "Inga", "Kirsa", "Linnea", "Mila", "Noor", "Ragna", "Solveig", "Tilda", "Ursa", "Vesna", "Yrsa", "Zofia"};
const char *const kMen[] = {"Arn", "Bjarke", "Colm", "Dag", "Egil", "Finn", "Gunnar", "Halvor", "Ivar", "Joss", "Kettil", "Leif", "Magnus", "Njal", "Orm", "Piers", "Ragnar", "Sten", "Torvald", "Ulf",
                            "Viggo", "Wystan", "Yngve", "Aksel", "Bram", "Corin", "Dorn", "Erik", "Frode", "Garrick", "Hakon", "Jarl", "Knut", "Lars", "Mikkel", "Osric", "Rolf", "Sigurd", "Tarn", "Varg"};
std::string name_for(const Guild &g, bool female, std::uint32_t look) {
    constexpr std::size_t n = std::size(kWomen);
    static_assert(n == std::size(kMen));
    for (const bool gone_too : {true, false})   // rather one nobody ever had
        for (std::size_t k = 0; k < n; ++k) {
            const std::string name = (female ? kWomen : kMen)[(look / 31u + k) % n];
            if (std::any_of(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.name == name; })) continue;
            if (gone_too && std::any_of(g.gone.begin(), g.gone.end(), [&](const GuildGone &o) { return o.name == name; })) continue;
            return name;
        }
    return "Nameless";
}
std::string who(const GuildParty &p) { return "party " + std::to_string(p.id); }

int level_of(const GuildHunt &h) { return h.rank * kRankLevels + guild_targets()[static_cast<std::size_t>(h.target)].level; }

// How much better (or worse) a gear level makes it: a tenth a level.
double by_level(int levels) { return std::pow(1.1, std::clamp(levels, -15, 15)); }

// In thousandths, each time it went down in a lost hunt; more for each level
// the monster is above its armour.
constexpr int kLastHunt = 3, kLastHuntLevel = 1;
constexpr int kMadeIt = 2 * kRankLevels, kLongHere = 250, kMoveOn = 12;   // G rank, or that many hunts won: thousandths a hunt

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
// A monster the game has from high rank up only is offered so many times as often: few of
// Pokke's hunters are up to one, and the Great Forest would lie empty (guild_test prints how long).
constexpr std::size_t kForTheBest = 4;
// How many of the monsters there are for this guild.
int monsters(const Guild &g) { return g.more ? kGuildMonsters : kFirstMonsters; }
// What one who has hunted for years already has, by its gear.
void old_set(const Guild &g, GuildHunter &h) {
    if (!wants_sets(h) || h.armour < 6) return;
    std::vector<int> fits;
    for (int s = 0; s < 3 * monsters(g); ++s) if (s % 3 >= guild_targets()[static_cast<std::size_t>(s / 3)].least && set_level(s) <= h.armour && set_level(s) > h.armour - 7) fits.push_back(s);
    if (!fits.empty()) h.set = fits[(h.look >> 9) % fits.size()];
}

struct Pass {
    Guild &g;
    const GuildNote &note;

    void gear(GuildHunter &h, int coins) { guild_pay(h, -100ll * coins); g.books.gear += 100ll * coins; }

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
                gear(h, price);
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
            gear(h, price);
            ++step;
            (&step == &h.armour ? h.set_at : h.weapon_at) = g.time;
            (&step == &h.armour ? h.set_price : h.weapon_price) = price;
            const bool rank = &step == &h.armour && step % kRankLevels == 0;
            note(who(h) + (&step == &h.armour ? " buys armour, level " : " buys a weapon, level ") + std::to_string(step) + (rank ? (step >= 2 * kRankLevels ? ": G rank now" : ": high rank now") : ""));
        }
    }

    bool set_off(GuildParty &p) {
        const int n = fit(p);
        if (p.state != PartyState::Home || n == 0 || (n == 1 && (size(p) > 1 || p.opening != 0))) return false;
        int gear = 0, least = 2 * kTopLevel;
        members(p, [&](const GuildHunter &h) { if (guild_fit(g, h)) { gear += h.weapon + h.armour; least = std::min(least, h.weapon + h.armour); } });
        // With a beginner along they take what it can bear.
        const int level = std::min(gear / (2 * n), least / 2 + 4);
        // Something of about their own level; now and then too much for them.
        const auto &targets = guild_targets();
        const int most = level + (between(g, 0, 99) < 15 ? 5 : 2);
        std::vector<std::pair<int, int>> open, there;   // target, rank; those of them one of which is there
        // The maps it can be hunted on. One that is there, and that no other party is after.
        const auto maps_of = [&](int t, bool any) {
            const std::vector<int> &all = targets[static_cast<std::size_t>(t)].maps;
            std::vector<int> maps(all.begin(), g.more ? all.end() : all.begin() + 1);
            if (!any)
                std::erase_if(maps, [&](int map) {
                    return std::any_of(g.parties.begin(), g.parties.end(), [&](const GuildParty &o) { return o.state == PartyState::Out && o.hunt.target == t && guild_hunt_map(o.hunt) == map; }) ||
                           g.wild.prey(map, targets[static_cast<std::size_t>(t)].kind) <= 0;
                });
            return maps;
        };
        int nearest = 1000;
        std::pair<int, int> easiest{0, 0};
        for (int rank = 0; rank < 3; ++rank)
            for (std::size_t t = 0; t < static_cast<std::size_t>(monsters(g)); ++t) {
                if (rank < targets[t].least) continue;
                const int at = rank * kRankLevels + targets[t].level;
                if (at <= most && at >= level - 3) open.insert(open.end(), targets[t].least > 0 ? kForTheBest : 1u, {static_cast<int>(t), rank});
                if (std::abs(at - level) < nearest) { nearest = std::abs(at - level); easiest = {static_cast<int>(t), rank}; }
            }
        if (g.wild.prey) for (const auto &o : open) if (!maps_of(o.first, false).empty()) there.push_back(o);
        const bool any = there.empty();   // none is known to be there: one that has just come, then
        if (!any) open = there;
        const auto pick = open.empty() ? easiest : open[static_cast<std::size_t>(between(g, 0, static_cast<int>(open.size()) - 1))];
        GuildHunt h;
        h.target = pick.first;
        h.rank = pick.second;
        h.health = kFull;
        h.started = g.time;
        const std::vector<int> maps = maps_of(h.target, any);
        const int map = maps[maps.size() > 1u ? static_cast<std::size_t>(between(g, 0, static_cast<int>(maps.size()) - 1)) : 0u];   // (no roll without a choice)
        if (g.wild.prey) if (const int left = g.wild.prey(map, targets[static_cast<std::size_t>(h.target)].kind); left > 0) h.health = std::min(left, kFull);
        h.area = hunt_maps()[static_cast<std::size_t>(map)].starts[static_cast<std::size_t>(between(g, 0, 3))];
        h.found_at = g.time + between(g, 60, 210);
        h.moves_at = h.found_at + between(g, 150, 420);
        members(p, [&](GuildHunter &m) {
            m.along = guild_fit(g, m);
            m.fell = 0;
            m.health = kFull;
            if (m.along && guild_trades(g)) {   // nobody goes without: the Guild pays what a purse cannot
                const int costs = guild_supplies(g, m, map), pays = static_cast<int>(std::min<long long>(costs, guild_purse(m)));
                guild_pay(m, -pays);
                g.books.supplies += pays;
                if (pays < costs) { m.guild_paid = g.time; g.books.helped += costs - pays; }
            }
            if (m.along || !guild_trades(g)) m.potions = kPotions;
            m.back_at = 0;
        });
        p.hunt = h;
        p.state = PartyState::Out;
        p.due = 0;
        note(who(p) + " (" + std::to_string(n) + ") sets off after " + guild_hunt_text(h));
        return true;
    }

    // Gone down in a hunt that was lost: the more it was out of its depth, the
    // likelier that was its last. One of a party at a time, and none while a
    // place in it is free.
    void down_for_good(GuildParty &p, GuildHunter &m, int level) {
        if (!g.lives || p.opening != 0) return;
        bool one = false;
        members(p, [&](const GuildHunter &o) { one = one || o.fate != Fate::None; });
        const int depth = std::max(0, level - m.armour);
        if (one || between(g, 0, 999) >= (kLastHunt + kLastHuntLevel * depth) * m.fell) return;
        m.fate = between(g, 0, 99) < 50 ? Fate::Died : Fate::Invalid;
        note(who(m) + (m.fate == Fate::Died ? " did not live through it" : " will never hunt again"));
    }

    void gone(GuildParty &p, int id) {
        const auto it = std::find_if(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.id == id; });
        if (it == g.hunters.end()) return;
        g.gone.push_back({it->id, it->party, it->name, it->female, it->fate, g.time, it->last.target, it->won, it->armour, it->slain, it->best});
        if (g.gone.size() > kGoneKept) g.gone.erase(g.gone.begin());
        ++g.ended[static_cast<std::size_t>(it->fate)];
        g.books.left += guild_purse(*it);
        note(who(*it) + ", " + it->name + "," + (it->fate == Fate::Died ? " is dead" : it->fate == Fate::Invalid ? " has given up hunting" : " has left Pokke") + ", after " + std::to_string(it->won + it->lost) + " hunts");
        g.hunters.erase(it);
        p.opening = g.time + between(g, kGapLeast, kGapMost);
    }

    // At home and out of the player's sight: who has packed goes, who has come
    // takes the free place.
    void come_and_go(GuildParty &p) {
        int leaves = 0;
        members(p, [&](const GuildHunter &h) { if (h.fate == Fate::Moved && g.time >= h.hurt_until) leaves = h.id; });
        if (leaves != 0) gone(p, leaves);
        if (p.opening == 0 || g.time < p.opening) return;
        p.opening = 0;
        GuildHunter h;
        for (const GuildHunter &o : g.hunters) h.id = std::max(h.id, o.id);
        for (const GuildGone &o : g.gone) h.id = std::max(h.id, o.id);
        ++h.id;
        h.party = p.id;
        h.female = between(g, 0, 99) < 35;
        h.look = roll(g);
        h.weapon = between(g, 0, 2);
        h.armour = between(g, 0, 2);
        h.skill = between(g, 5, 25);
        h.money = between(g, 0, 40);
        g.books.came += guild_purse(h);
        h.came = g.time;
        h.name = name_for(g, h.female, h.look);
        note(who(h) + ", " + h.name + ", has come to Pokke, a beginner, and joins " + who(p));
        g.hunters.push_back(h);
        p.due = std::max(p.due, g.time + between(g, kRestLeast, kRestMost));
    }

    // The Guild's fee, and what the shop gives for the carves. One of them each keeps: for the
    // counter by the bridge, or for its own armour. What the player caught is not carved. The
    // fee is less by 45% of what carves usually bring: they get on as before (purse_test).
    void earn(GuildHunter &m, const GuildHunt &h, bool won, bool caught) {
        long long fee = won ? 2200 + 500 * level_of(h) : 500, carves = 0;
        const auto body = g.prices.bodies.find(h.target * 3 + h.rank);
        if (won && !caught && guild_trades(g) && body != g.prices.bodies.end()) {
            const int cuts = std::max(0, body->second.carves - 1);
            long long usual = 0;
            for (const auto &[share, zenny] : body->second.pays) usual += static_cast<long long>(share) * zenny * cuts;
            fee = std::max(500ll, fee - usual * 9 / 2000);
            for (int k = 0; k < cuts; ++k) {
                int left = static_cast<int>(market_roll(g.market, 100u));
                for (const auto &[share, zenny] : body->second.pays)
                    if (left < share) { carves += zenny; break; } else left -= share;
            }
        }
        guild_pay(m, fee + carves);
        g.books.fees += fee;
        g.books.carves += carves;
    }

    void finish(GuildParty &p, bool won, const char *how, bool caught = false) {
        const GuildHunt &h = p.hunt;
        const int level = level_of(h), minutes = static_cast<int>((g.time - h.started) / 60);
        const Company player = guild_company(h);
        if (g.wild.over) g.wild.over({guild_hunt_map(h), guild_targets()[static_cast<std::size_t>(h.target)].kind, won, won ? 0 : std::clamp(h.health, 1, kFull), h.by != GuildHunt::By::Guild, caught || player == Company::Helped});
        if (!won) pack_left(g, p);
        members(p, [&](GuildHunter &m) {
            if (!m.along) return;   // stayed at home
            m.along = false;
            m.last = {h.target, won, minutes, m.fell, g.time, player, caught, guild_hunt_map(h)};
            ++(won ? m.won : m.lost);
            if (won) ++m.parts[static_cast<std::size_t>(h.target * 3 + h.rank)];
            if (won && !caught) {
                ++m.slain;
                if (set_level(h.target * 3 + h.rank) > set_level(m.best)) m.best = h.target * 3 + h.rank;
            }
            earn(m, h, won, caught);
            if (won && level + 3 >= (m.weapon + m.armour) / 2 && between(g, 0, 99) < std::max(4, 60 - m.skill)) m.skill = std::min(100, m.skill + 1);   // the more it knows, the slower
            const bool down = m.back_at > g.time || m.health < kFull / 4;
            if (!won && down && between(g, 0, 99) < 60) {
                m.hurt_until = g.time + kLaidUp;
                note(who(m) + " is laid up");
            }
            // With the player's help everyone comes home.
            if (!won && m.fell > 0 && player != Company::Helped) down_for_good(p, m, level);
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
            const std::vector<int> &to = map_links(guild_hunt_map(h), h.area);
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
        const long long ended = p.due - kNewsFor;   // told now
        market_road(g, guild_hunt_map(p.hunt), p.won, p.hunt.target, ended);
        pack_told(g, p.id);
        p.state = PartyState::Home;
        p.due = g.time + between(g, kRestLeast, kRestMost);
        int lost = 0;
        bool going = p.opening != 0;
        members(p, [&](GuildHunter &h) {
            if (h.fate == Fate::Died || h.fate == Fate::Invalid) lost = h.id;
            going = going || h.fate != Fate::None;
        });
        if (ask_told(g, p, ended, lost != 0)) note("the hunters did what they had asked the player for: the request is over");
        if (lost != 0) gone(p, lost);
        members(p, [&](GuildHunter &h) {
            if (h.fate != Fate::None) return;
            if (h.last.at >= p.hunt.started && h.last.target == p.hunt.target) market_note(g, h, p.hunt.rank);   // was along
            shop(h);
            // It has made its name here: on to somewhere bigger, one at a time.
            if (going || !g.lives || !p.won || (h.armour < kMadeIt && h.won < kLongHere) || between(g, 0, 999) >= kMoveOn) return;
            going = true;
            h.fate = Fate::Moved;
            h.hurt_until = g.time + kPacking;
            note(who(h) + " will leave Pokke");
        });
    }
};

}  // namespace

const std::vector<int> &large_kinds() {
    static const std::vector<int> all{1, 6, 8, 11, 14, 15, 17, 20, 21, 22, 26, 27, 28, 31, 33, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 51, 52, 53, 54, 59, 60, 64, 65, 67, 68, 75, 77, 78, 81, 82, 83, 84, 85, 86, 87, 89};
    return all;
}
bool large_kind(int kind) { return std::find(large_kinds().begin(), large_kinds().end(), kind) != large_kinds().end(); }

const std::vector<GuildTarget> &guild_targets() {
    static const std::vector<GuildTarget> all = {
        {"Giadrome", "Giadrome", "Giaprey", 77, {0}, 0, 16, "Giadrome never comes alone. Clear out the Giaprey first, or they'll nip at your back."},
        {"Daimyo Hermitaur", "Hermitaur", "Hermitaur", 48, {1, 2}, 2, 24, "A Daimyo Hermitaur hides behind those claws. Get around it and go for the shell."},
        {"Blangonga", "Blangonga", "Blango", 51, {0}, 4, 28, "Fire! That's what a Blangonga can't stand. Trust me."},
        {"Khezu", "Khezu", "Khezu", 15, {0, 3}, 5, 28, "A Khezu can't see you. It smells you. Creepy thing..."},
        {"Monoblos", "Monoblos", "Monoblos", 26, {1}, 7, 34, "Get a Monoblos to run its horn into a rock wall. Then it's your turn!"},
        {"Tigrex", "Tigrex", "Tigrex", 75, {0}, 9, 38, "Never stand in front of a Tigrex. Never. I mean it."},
        // Since 2026-12-26.
        {"Velocidrome", "Velocidrome", "Velociprey", 27, {2, 5}, 1, 18, "A Velocidrome leaps at you from far off. Keep moving, and mind the pack around it."},
        {"Congalala", "Congalala", "Conga", 52, {2, 3}, 3, 26, "Never stand behind a Congalala. I'm not joking! And take a Deodorant along."},
        {"Gendrome", "Gendrome", "Genprey", 28, {1}, 1, 18, "Don't let a Gendrome bite you. You'll lie there stiff while the pack comes closer."},
        {"Iodrome", "Iodrome", "Ioprey", 31, {3, 4}, 2, 20, "An Iodrome spits poison. Take more Antidotes along than you think."},
        {"Yian Kut-Ku", "Kut-Ku", "Kut-Ku", 6, {2, 5}, 3, 24, "See the ears on a Yian Kut-Ku? One loud bang and it doesn't know where it is."},
        {"Basarios", "Basarios", "Basarios", 22, {4}, 4, 28, "That boulder over there? Look twice. A Basarios lies in the ground and waits for you."},
        {"Gravios", "Gravios", "Gravios", 17, {4, 3}, 8, 38, "When a Gravios opens its mouth, be anywhere but in front of it. And bring Cool Drinks."},
        {"Rathian", "Rathian", "Rathian", 1, {5}, 5, 30, "A Rathian swings that tail right over her own head. It's poisoned, so don't stand there."},
        {"Rathalos", "Rathalos", "Rathalos", 11, {5}, 7, 34, "A Rathalos rarely stays on the ground. Bring Flash Bombs and he'll come down soon enough."},
        // Since 2026-12-28: the Great Forest's own. No quest of the game's has either at low rank.
        {"Hypnocatrice", "Hypno", "Hypno", 82, {6}, 3, 26, "A Hypnocatrice breathes sleep at you. Doze off in front of it and you'll wake up in the cart.", 1},
        {"Nargacuga", "Nargacuga", "Narga", 81, {6}, 8, 38, "A Nargacuga is behind you before you've turned around. When its tail goes up, jump aside!", 1},
    };
    static_assert(kFirstMonsters < kGuildMonsters);
    return all;
}
std::string guild_a(const std::string &name) {
    return (!name.empty() && std::string("AEIOUaeiou").find(name[0]) != std::string::npos ? "an " : "a ") + name;
}

const char *guild_map_name(int map) { return hunt_maps()[static_cast<std::size_t>(map)].name; }

bool guild_fit(const Guild &g, const GuildHunter &h) { return h.fate == Fate::None && h.hurt_until <= g.time; }
bool guild_laid_up(const Guild &g, const GuildHunter &h) { return h.fate == Fate::None && h.hurt_until > g.time; }
// The first steps are cheap, a master's cost a fortune.
bool guild_trades(const Guild &g) { return g.market.on && g.prices.potion > 0; }
long long guild_purse(const GuildHunter &h) { return 100ll * h.money + h.change; }
void guild_pay(GuildHunter &h, long long zenny) {
    const long long has = std::clamp(guild_purse(h) + zenny, 0ll, 100ll * 1000000000);
    h.money = static_cast<int>(has / 100);
    h.change = static_cast<int>(has % 100);
}
int guild_supplies(const Guild &g, const GuildHunter &h, int map) {
    const int weapon = guild_weapon(h);
    return g.prices.potion * std::max(0, kPotions - std::max(0, h.potions)) + (weapon == 10 || weapon == 1 || weapon == 5 ? 0 : g.prices.whetstone) + (map == 0 ? g.prices.hot : map == 1 || map == 4 ? g.prices.cool : 0);
}
int guild_price(const GuildHunter &h) {
    const int level = std::min(h.weapon, h.armour);
    return 60 + 40 * level + 5 * level * level;
}
bool guild_lose(Guild &g, int hunter, Fate how, const GuildNote &note) {
    Pass pass{g, note};
    for (GuildParty &p : g.parties)
        for (GuildHunter &h : g.hunters) {
            if (h.id != hunter || h.party != p.id) continue;
            if (p.state == PartyState::Home && !pass.set_off(p)) return false;
            if (p.state != PartyState::Out) return false;
            pass.finish(p, false, "carted three times");
            for (GuildHunter &o : g.hunters) if (o.party == p.id) { o.fate = o.id == hunter ? how : Fate::None; o.hurt_until = 0; }
            note(who(h) + (how == Fate::Died ? " did not live through it" : " will never hunt again"));
            return true;
        }
    return false;
}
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
    static const char *const forged[] = {"Bone", "Battle", "Vespoid", "Hi-Metal"}, *const plain[] = {"Leather", "Chain", "Hunter's"};
    const int weapon = guild_weapon(h);
    const bool gunner = weapon == 10 || weapon == 1 || weapon == 5;
    if (h.set >= 0) return {guild_targets()[static_cast<std::size_t>(h.set / 3)].armour, h.set % 3, gunner};
    const int rank = guild_rank(h);
    if ((h.look >> 3) % 100u < (rank > 0 ? 40u : h.armour >= 5 ? 20u : 0u)) return {forged[(h.look >> 11) % 4u], rank, gunner};
    if (snow && h.look / 7919u % 100u < 85u) return {"Mafumofu", rank, gunner};
    return {plain[(h.look >> 15) % 3u], rank, gunner};
}
}  // namespace
int guild_rank(const GuildHunter &h) { return std::min(2, h.armour / kRankLevels); }

int guild_hunt_map(const GuildHunt &h) {
    const int map = map_of(h.area);
    return map >= 0 ? map : h.target >= 0 ? guild_targets()[static_cast<std::size_t>(h.target)].maps.front() : 0;
}
std::string guild_place(const GuildMemory &last) {
    return guild_map_name(last.map >= 0 ? last.map : last.target >= 0 ? guild_targets()[static_cast<std::size_t>(last.target)].maps.front() : 0);
}
std::string guild_hunt_text(const GuildHunt &h) {
    if (h.target < 0) return "nothing";
    const GuildTarget &t = guild_targets()[static_cast<std::size_t>(h.target)];
    return std::string(h.rank == 0 ? "a low rank " : h.rank == 1 ? "a high rank " : "a G rank ") + t.name + " in the " + guild_map_name(guild_hunt_map(h));
}

void guild_found(Guild &g, std::uint32_t seed, const std::vector<int> &sizes) {
    const bool lives = g.lives, more = g.more, market = g.market.on, moves = g.market.moves;
    GuildPrices prices = std::move(g.prices);
    GuildWild wild = std::move(g.wild);
    const Packs packs = g.packs;
    const bool asks = g.asks.on, errands = g.errands.on;
    g = Guild{};
    g.prices = std::move(prices);
    g.wild = std::move(wild);
    g.lives = lives;
    g.more = more;
    g.market.on = market;
    g.market.moves = moves;
    g.asks.on = asks;
    g.errands.on = errands;
    g.packs.on = packs.on;
    g.packs.chance = packs.chance;
    g.packs.maps = packs.maps;
    g.packs.dice = (seed * 0x9E3779B1u) | 1u;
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
            g.books.came += guild_purse(h);
            old_set(g, h);
            h.name = name_for(g, h.female, h.look);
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
        pack_tick(g);
        for (GuildParty &p : g.parties) {
            if (p.state == PartyState::Out) pass.hunt(p);
            else if (!watched && p.state == PartyState::Back && g.time >= p.due) pass.home(p);
            else if (!watched && p.state == PartyState::Home && g.time >= p.seen_until) {
                pass.come_and_go(p);
                if (g.time >= p.due) pass.set_off(p);
            }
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

std::string guild_visitor_name(std::uint32_t look, bool female) {
    static const char *const women[] = {"Berit", "Cilla", "Dorte", "Embla", "Gerda", "Hanne", "Jytte", "Lova", "Moa", "Rika"}, *const men[] = {"Anders", "Bo", "Casper", "Eskil", "Folke", "Gorm", "Henrik", "Ingvar", "Olaf", "Troels"};
    return (female ? women : men)[look / 97u % 10u];
}

std::vector<GuildEntry> guild_list(const Guild &g) {
    std::vector<GuildEntry> out;
    for (const GuildHunter &h : g.hunters) {
        GuildEntry e{h.name, guild_rank(h), h.slain, h.best, Fate::None, GuildEntry::Now::Here, h.last.target};
        for (const GuildParty &p : g.parties)
            if (p.id == h.party && ((p.state == PartyState::Out && h.along) || (p.state == PartyState::Back && h.last.target >= 0 && h.last.at >= p.hunt.started))) e.now = GuildEntry::Now::Hunting;   // not heard of yet
        if (e.now == GuildEntry::Now::Here && guild_laid_up(g, h)) e.now = GuildEntry::Now::LaidUp;
        out.push_back(e);
    }
    std::stable_sort(out.begin(), out.end(), [](const GuildEntry &a, const GuildEntry &b) { return a.rank != b.rank ? a.rank > b.rank : a.slain > b.slain; });
    for (auto it = g.gone.rbegin(); it != g.gone.rend(); ++it) out.push_back({it->name, std::min(2, it->armour / kRankLevels), it->slain, it->best, it->how, GuildEntry::Now::Gone, it->target});
    return out;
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
        // As many as ever; more only for the monsters since.
        std::size_t most = 3 * kFirstMonsters;
        for (std::size_t s = most; s < h.parts.size(); ++s) if (h.parts[s] != 0) most = s + 1;
        for (std::size_t s = 0; s < most; ++s) out << ' ' << h.parts[s];
        out << '\n';
    }
    for (const GuildParty &p : g.parties) if (p.hunt.beside > 0 || p.hunt.helped > 0) out << "company " << p.id << ' ' << p.hunt.beside << ' ' << p.hunt.helped << '\n';
    for (const GuildParty &p : g.parties) if (p.opening != 0) out << "opening " << p.id << ' ' << p.opening << '\n';
    for (const GuildHunter &h : g.hunters) if (h.fate != Fate::None || h.came >= 0) out << "life " << h.id << ' ' << static_cast<int>(h.fate) << ' ' << h.came << '\n';
    for (const GuildHunter &h : g.hunters) out << "name " << h.id << ' ' << h.slain << ' ' << h.best << ' ' << h.name << '\n';
    for (const GuildGone &o : g.gone) out << "gone " << o.id << ' ' << o.party << ' ' << (o.female ? 1 : 0) << ' ' << static_cast<int>(o.how) << ' ' << o.at << ' ' << o.target << ' ' << o.won << ' ' << o.armour << ' ' << o.slain << ' ' << o.best << ' ' << o.name << '\n';
    out << "ended " << g.ended[1] << ' ' << g.ended[2] << ' ' << g.ended[3] << '\n';
    for (const GuildHunter &h : g.hunters)   // only where it is not the first of its maps
        if (h.last.target >= 0 && h.last.map >= 0 && h.last.map != guild_targets()[static_cast<std::size_t>(h.last.target)].maps.front()) out << "where " << h.id << ' ' << h.last.map << '\n';
    for (const GuildHunter &h : g.hunters) if (h.last.player != Company::None) out << "met " << h.id << ' ' << static_cast<int>(h.last.player) << '\n';
    for (const GuildHunter &h : g.hunters) if (h.change != 0 || h.guild_paid >= 0) out << "purse " << h.id << ' ' << h.change << ' ' << h.guild_paid << '\n';
    return out.str() + market_write(g) + pack_write(g) + ask_write(g) + errand_write(g);
}

bool guild_wants_sets(const GuildHunter &h) { return wants_sets(h); }

bool guild_saves_for(const GuildHunter &h, int from, int untold) {
    const int parts = h.parts[static_cast<std::size_t>(from)] - (from == untold ? 1 : 0);
    return wants_sets(h) && parts > 0 && parts < kPartsForSet && set_level(from) > set_level(h.set);
}

int guild_untold(const Guild &g, const GuildHunter &h) {
    for (const GuildParty &p : g.parties)
        if (p.id == h.party && h.last.won && h.last.target == p.hunt.target && h.last.at >= p.hunt.started && (p.state == PartyState::Back || h.last.caught)) return p.hunt.target * 3 + p.hunt.rank;
    return -1;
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
            for (int &n : h.parts) {   // fewer in a save from when there were fewer monsters
                if ((in >> std::ws).eof()) break;
                if (!(in >> n) || n < 0) return false;
            }
            for (GuildHunter &o : read.hunters) if (o.id == h.id) { o.set = h.set; o.parts = h.parts; }
            sets = true;
        } else if (tag == "purse") {   // (a line that makes no sense costs under a hundred zenny)
            int id = 0, change = 0;
            long long paid = -1;
            if (in >> id >> change >> paid && change >= 0 && change < 100)
                for (GuildHunter &h : read.hunters) if (h.id == id) { h.change = change; h.guild_paid = paid; }
        } else if (tag == "company") {
            int id = 0, beside = 0, helped = 0;
            if (!(in >> id >> beside >> helped)) return false;
            for (GuildParty &p : read.parties) if (p.id == id) { p.hunt.beside = beside; p.hunt.helped = helped; }
        } else if (tag == "opening") {
            int id = 0;
            long long at = 0;
            if (!(in >> id >> at)) return false;
            for (GuildParty &p : read.parties) if (p.id == id) p.opening = at;
        } else if (tag == "life") {
            int id = 0, fate = 0;
            long long came = -1;
            if (!(in >> id >> fate >> came) || fate < 0 || fate > 3) return false;
            for (GuildHunter &h : read.hunters) if (h.id == id) { h.fate = static_cast<Fate>(fate); h.came = came; }
        } else if (tag == "name") {
            GuildHunter h;
            if (!(in >> h.id >> h.slain >> h.best >> h.name) || h.best < -1 || h.best >= static_cast<int>(h.parts.size())) return false;
            for (GuildHunter &o : read.hunters) if (o.id == h.id) { o.slain = h.slain; o.best = h.best; o.name = h.name; }
        } else if (tag == "gone") {
            GuildGone o;
            int female = 0, how = 0;
            if (!(in >> o.id >> o.party >> female >> how >> o.at >> o.target >> o.won >> o.armour >> o.slain >> o.best >> o.name) || o.best < -1 || o.best >= static_cast<int>(GuildHunter{}.parts.size()) || how < 1 || how > 3 || o.target < -1 || o.target >= static_cast<int>(guild_targets().size())) return false;
            o.female = female != 0;
            o.how = static_cast<Fate>(how);
            read.gone.push_back(o);
        } else if (tag == "ended") {
            if (!(in >> read.ended[1] >> read.ended[2] >> read.ended[3])) return false;
        } else if (tag == "where") {
            int id = 0, map = 0;
            if (!(in >> id >> map)) return false;
            if (map >= 0 && map < static_cast<int>(hunt_maps().size()))   // (a map of a later build: as if it had not said)
                for (GuildHunter &h : read.hunters) if (h.id == id && h.last.target >= 0) h.last.map = map;
        } else if (tag == "met") {
            int id = 0, how = 0;
            if (!(in >> id >> how) || how < 0 || how > 3) return false;
            for (GuildHunter &h : read.hunters) if (h.id == id) h.last.player = static_cast<Company>(how);
        } else {
            market_read(tag, line, read);
            pack_read(tag, line, read);
            ask_read(tag, line, read);
            errand_read(tag, line, read);
        }
    }
    if (read.parties.empty() || read.hunters.empty()) return false;
    if (!sets) for (GuildHunter &h : read.hunters) old_set(g, h);   // a save from before there were any
    for (GuildHunter &h : read.hunters)   // a save from before they had names
        if (h.name.empty()) { h.name = name_for(read, h.female, h.look); h.slain = h.won; }
    for (GuildHunter &h : read.hunters) if (h.last.target >= 0 && h.last.map < 0) h.last.map = guild_targets()[static_cast<std::size_t>(h.last.target)].maps.front();
    read.lives = g.lives;
    read.more = g.more;
    read.market.on = g.market.on;
    read.asks.on = g.asks.on;
    read.errands.on = g.errands.on;
    read.packs.on = g.packs.on;
    read.packs.chance = g.packs.chance;
    read.packs.maps = g.packs.maps;
    read.packs.player_map = g.packs.player_map;
    read.prices = g.prices;
    read.wild = g.wild;
    read.books = {};
    for (const GuildHunter &h : read.hunters) read.books.came += guild_purse(h);
    read.market.names = g.market.names;
    read.market.shown = g.market.shown;
    read.market.moves = g.market.moves;
    read.market.ways = g.market.ways;
    read.market.percent = g.market.percent;
    read.market.lane = g.market.lane;
    g = read;
    return true;
}

}  // namespace mhfu
