// The village's hunters and the wild, together (mods/living_world/mhfu_guild.hpp, mhfu_ecology.hpp), without the game:
// what they slay is gone, what beats them is hurt, and they go after what is there.

#include "../../../tests/host_check.hpp"
#include "mhfu_ecology.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <algorithm>
#include <map>
#include <set>

using namespace mhfu;
using namespace mhfu::ecology;

namespace {

constexpr int kVelocidrome = 27, kGiadrome = 77;
const GuildNote kQuiet = [](const std::string &) {};
const SameMap kDay = [](int from, int to) { return (map_by_day(from) == from) == (map_by_day(to) == to); };
const auto kName = [](int kind) { return std::to_string(kind); };

struct World {
    Ecology eco;
    std::vector<Region> regions;
    int next_id = 1;
    Guild g;
    EcologyView view;
    int already = 0;   // won against one that was gone
    explicit World(std::uint32_t seed, bool together = true) {
        static const char *const keys[] = {"desert", "jungle", "swamp", "volcano", "forest", "greatforest"};
        for (const char *key : {"north", "south", "east", "west"}) regions.push_back({key, key, 0});
        for (int map = 1; map < static_cast<int>(hunt_maps().size()); ++map) regions.push_back({keys[map - 1], keys[map - 1], map});
        if (together) tie();   // as the game does, before the first hunters
        guild_found(g, seed, {3, 2, 2, 2});
        check(!together || (g.wild.prey && g.wild.over), "a guild founded anew forgets the wild");
    }
    void tie() {
        g.wild.prey = [this](int map, int kind) { play(); return ecology_prey(regions, map, kind); };
        g.wild.over = [this](const GuildWild::Over &o) {
            play();
            if (o.won && ecology_prey(regions, o.map, o.kind) == 0) ++already;
            ecology_hunted(eco, regions, next_id, o.map, o.kind, o.won, o.health, g.time, view);
        };
    }
    World(const World &) = delete;
    void play() { ecology_play(eco, regions, next_id, g.time, view, kDay, kName, [](const std::string &, bool) {}); }
    Individual &add(int region, int kind, int hp, int max_hp, int area = -1) {
        Individual i;
        i.id = next_id++;
        i.kind = kind;
        i.hp = hp;
        i.max_hp = max_hp;
        i.area = area;
        i.alive = hp > 0;
        if (!i.alive) i.died = eco.time;
        regions[static_cast<std::size_t>(region)].roster.push_back(i);
        return regions[static_cast<std::size_t>(region)].roster.back();
    }
    bool hunted(int map, int kind, bool w, int health) { return ecology_hunted(eco, regions, next_id, map, kind, w, health, g.time, view); }
    const Individual &one(int region) const { return regions[static_cast<std::size_t>(region)].roster.back(); }
};
constexpr int kJungle = 5;   // its region; 2 its map

void slain_is_gone() {
    World w(1u);
    w.add(kJungle, kVelocidrome, 800, 1600);
    check(ecology_prey(w.regions, 2, kVelocidrome) == 500, "half its health, as the player left it");
    w.g.time = 5000;
    check(w.hunted(2, kVelocidrome, true, 0) && !w.one(kJungle).alive && w.one(kJungle).hunted == 5000, "slain by them");
    check(ecology_prey(w.regions, 2, kVelocidrome) == 0 && ecology_prey(w.regions, 5, kVelocidrome) == kHealth, "none there, and the other map's lives on");
    check(!ecology_quest_gone(w.regions, 2, kVelocidrome), "a quest brings another all the same");
    w.play();
    w.g.time += kNewcomerPlay - 1;
    w.play();
    check(!w.one(kJungle).alive, "another too soon");
    ++w.g.time;
    w.play();
    check(w.regions[kJungle].roster.size() == 1u && w.one(kJungle).alive && w.one(kJungle).hp == 1600 && w.one(kJungle).hunted == -1 && w.one(kJungle).area == -1,
          "another has come, with no place of its kind known and while the player is at home");
}

void the_players_own() {
    World w(1u);
    w.add(0, kGiadrome, 0, 240);
    w.add(1, kGiadrome, 200, 240);
    check(ecology_prey(w.regions, 0, kGiadrome) == 0 && ecology_quest_gone(w.regions, 0, kGiadrome), "what the player slew stays gone, for a quest too");
    check(!w.hunted(0, kGiadrome, true, 0) && w.one(0).hunted == -1 && w.one(1).alive, "nor is it theirs now, and the next region's is left alone");
    w.g.time = 100000;
    w.play();
    check(!w.one(0).alive, "and only an expedition's time brings another");
    // A pair: one slain by the player, one by them.
    Region pair;
    pair.roster = {w.one(0), w.one(0)};
    check(ecology_players_kill(pair, kGiadrome), "his");
    pair.roster[0].hunted = pair.roster[1].hunted = 7;
    check(!ecology_players_kill(pair, kGiadrome) && !ecology_players_kill(pair, kVelocidrome), "not his");
}

void beaten_by_it() {
    World w(1u);
    w.add(kJungle, kVelocidrome, 1600, 1600).shared = true;
    w.play();
    check(w.hunted(2, kVelocidrome, false, 300) && w.one(kJungle).hp == 480 && !w.one(kJungle).shared, "it got away hurt");
    check(!w.hunted(2, kVelocidrome, false, 900) && w.one(kJungle).hp == 480, "no better for a second hunt");
    w.g.time += 10 * kHealEvery;
    w.play();
    check(w.one(kJungle).hp == 480 + 10 * 80, "it heals by play time");
    w.view.region = kJungle;
    w.g.time += kHealEvery;
    w.play();
    check(w.one(kJungle).hp == 1280, "on an expedition the regions' own rules see to that");
    w.view = {};
    w.g.time += 10 * kHealEvery;
    w.play();
    check(w.one(kJungle).hp == 1600 && w.one(kJungle).hunted == -1, "whole again, and nothing more to do");
    World n(1u);
    check(!n.hunted(2, kVelocidrome, false, 1000) && n.regions[kJungle].roster.empty(), "unscathed, and nobody knows it");
    check(n.hunted(2, kVelocidrome, false, 400) && ecology_prey(n.regions, 2, kVelocidrome) == 400, "one nobody had met, hurt");
    check(n.hunted(2, kVelocidrome, true, 0) && ecology_prey(n.regions, 2, kVelocidrome) == 0 && n.regions[kJungle].roster.size() == 1u, "and slain by the next");
}

void in_the_players_sight() {
    World w(1u);
    w.add(kJungle, kVelocidrome, 800, 1600).shared = true;
    w.view.region = kJungle;
    w.view.in_game = {w.one(kJungle).id};
    check(!w.hunted(2, kVelocidrome, true, 0) && w.one(kJungle).alive && w.one(kJungle).shared, "the game has it: it is the game's");
    check(!ecology_parted(w.regions, 2, kVelocidrome, true, 5, {}) && w.one(kJungle).shared, "the game has none: the background's rules go on");
    check(ecology_parted(w.regions, 2, kVelocidrome, false, 5, w.view) && !w.one(kJungle).shared && w.one(kJungle).hunted == -1, "they are at it no longer");
    check(ecology_parted(w.regions, 2, kVelocidrome, true, 5, w.view) && w.one(kJungle).hunted == 5, "brought down by them before the player: theirs");
    World s(1u);   // the player went on to South with them, and left
    s.add(0, kGiadrome, 240, 240);
    s.add(1, kGiadrome, 120, 240).shared = true;
    s.view.region = 2;
    check(ecology_prey(s.regions, 0, kGiadrome) == 500 && s.hunted(0, kGiadrome, true, 0) && s.one(0).alive && !s.one(1).alive, "theirs is the one they were seen at");
    check(s.one(1).lies && s.hunted(0, kGiadrome, true, 0) && !s.one(0).lies, "it lies there for the player to find; one he never met does not");
    // Of a pair the game has, the one that fell is the one they slew.
    World p(1u);
    p.add(kJungle, kVelocidrome, 900, 1600).shared = true;
    p.add(kJungle, kVelocidrome, 3, 1600).shared = true;
    const auto &pair = p.regions[kJungle].roster;
    p.view.region = kJungle;
    p.view.in_game = {pair[0].id, pair[1].id};
    check(ecology_parted(p.regions, 2, kVelocidrome, true, 5, p.view) && pair[0].hunted == -1 && pair[1].hunted == 5, "the other one's");
    // One the player has felled lies beside the one they bring down: each keeps its own.
    World q(1u);
    q.add(kJungle, kVelocidrome, 0, 1600).alive = false;
    q.add(kJungle, kVelocidrome, 300, 1600).shared = true;
    const auto &two = q.regions[kJungle].roster;
    q.view.region = kJungle;
    q.view.in_game = {two[0].id, two[1].id};
    check(ecology_parted(q.regions, 2, kVelocidrome, true, 5, q.view) && two[0].hunted == -1 && two[1].hunted == 5, "his stays his, theirs is theirs");
    q.view.in_game = {two[0].id};
    check(ecology_parted(q.regions, 2, kVelocidrome, true, 6, q.view) && two[0].hunted == -1, "and a party that was not at it has no claim to his");
}

void old_news() {
    World w(1u);
    const auto words = [&] { return ecology_words(w.eco, w.regions, kName); };
    w.hunted(2, kVelocidrome, true, 0);
    w.g.time = 1000;
    w.play();
    w.hunted(1, 28, true, 0);
    check(words().size() == 2u && words()[0].kind == 28 && words()[0].what == WildWord::What::Gone, "the latest first, though no expedition's time went by");
    w.g.time = kNewcomerPlay;
    w.play();
    const std::vector<WildWord> both = words();
    check(both.size() == 2u && std::any_of(both.begin(), both.end(), [](const WildWord &o) { return o.what == WildWord::What::Came; }), "another has come");
    w.g.time += 1000;
    w.play();
    check(words().size() == 2u && words()[0].kind == 28 && words()[0].what == WildWord::What::Came, "the latest first");
    w.g.time += 2 * kNewcomerPlay;
    w.play();
    check(words().empty(), "and old news is none");
}

void known() {
    World w(1u);
    w.add(0, kGiadrome, 0, 240);
    w.add(1, kGiadrome, 100, 240);
    w.add(0, 75, 0, 5000);
    w.add(2, 51, 100, 3000).shared = true;
    w.add(0, 15, 90, 100);
    const auto all = ecology_known(w.regions, 0, {});
    const auto how = [&](int kind) { return std::find_if(all.begin(), all.end(), [&](const WildKnown &k) { return k.kind == kind; })->how; };
    check(all.size() == 4u && how(kGiadrome) == WildKnown::How::Gone && how(75) == WildKnown::How::Gone && how(51) == WildKnown::How::There && how(15) == WildKnown::How::There, "what is known of a map");
    check(ecology_known(w.regions, 0, {75}).size() == 3u && ecology_known(w.regions, 1, {}).empty(), "not what is not heard of yet, nor another map's");
}

// Parties go after what is there, never two after the same one.
void after_what_is_there() {
    World w(3u);
    for (int region = 0; region < static_cast<int>(w.regions.size()); ++region)
        for (const GuildTarget &t : guild_targets())
            if (t.kind != kVelocidrome && std::find(t.maps.begin(), t.maps.end(), w.regions[static_cast<std::size_t>(region)].map) != t.maps.end()) w.add(region, t.kind, 0, 100);
    w.add(kJungle, kVelocidrome, 0, 100);
    w.add(8, kVelocidrome, 70, 100);   // the Forest and Hills
    for (GuildHunter &h : w.g.hunters) h.weapon = h.armour = 1;
    check(guild_set_off(w.g, 0, kQuiet) && guild_targets()[static_cast<std::size_t>(w.g.parties[0].hunt.target)].kind == kVelocidrome && guild_hunt_map(w.g.parties[0].hunt) == 5 && w.g.parties[0].hunt.health == 700, "the only one there is, as it is");
    check(guild_set_off(w.g, 1, kQuiet) && w.g.parties[1].hunt.health == 1000, "none left: one that has just come");
}

// Hundreds of hours: how much of the wild is gone at a time, and whether the hunters live as they did.
void long_run() {
    double gone = 0.0, hurt = 0.0, worst = 0.0;
    int looks = 0, two = 0;
    long long won[2] = {0, 0}, lost[2] = {0, 0}, nothing = 0;
    double gear[2] = {0.0, 0.0};
    for (std::uint32_t seed = 1; seed <= 24u; ++seed)
        for (const bool together : {true, false}) {
            World w(seed, together);
            // Every hunt, not only those of the hunters who are still there in the end.
            const GuildNote count = [&](const std::string &text) {
                won[together] += text.find(" has slain ") != std::string::npos ? 1 : 0;
                lost[together] += text.find(" has lost to ") != std::string::npos ? 1 : 0;
            };
            for (int minute = 0; minute < 200 * 60; ++minute) {
                guild_pass(w.g, 60, false, count);
                if (minute % 60 == 0) for (const GuildHunter &h : w.g.hunters) gear[together] += static_cast<double>(h.weapon + h.armour) / 2.0 / static_cast<double>(w.g.hunters.size()) / (24.0 * 200.0);
                // Half an hour in three out on an expedition of the player's.
                if (together && minute % 90 >= 60) ecology_pass(w.eco, w.regions, w.next_id, 60, {0, -1, {}}, kDay, kName, [](const std::string &, bool) {});
                if (!together || minute % 10 != 0) continue;
                int pairs = 0, out = 0, sore = 0;
                for (const GuildTarget &t : guild_targets())
                    for (const int map : t.maps) {
                        const int health = ecology_prey(w.regions, map, t.kind);
                        ++pairs;
                        out += health == 0 ? 1 : 0;
                        sore += health > 0 && health <= 600 ? 1 : 0;
                    }
                gone += static_cast<double>(out) / pairs;
                hurt += static_cast<double>(sore) / pairs;
                worst = std::max(worst, static_cast<double>(out) / pairs);
                ++looks;
                std::set<std::pair<int, int>> after;
                for (const GuildParty &p : w.g.parties) if (p.state == PartyState::Out && !after.insert({p.hunt.target, guild_hunt_map(p.hunt)}).second) ++two;
            }
            nothing += w.already;
            for (const Region &r : w.regions) {
                std::map<int, int> living;
                for (const Individual &i : r.roster) { check(i.hunted <= w.g.time && i.hp <= i.max_hp && (i.alive ? i.hp > 0 : i.hp <= 0), "a record that cannot be"); living[i.kind] += i.alive ? 1 : 0; }
                for (const auto &[kind, n] : living) check(n <= 1, "two where there was one");
                check(r.roster.size() <= guild_targets().size(), "the dead pile up");
            }
        }
    std::printf("gone at a time: %.1f%% of the monsters, %.1f%% at most; hurt %.1f%%; two parties after one: %d of %d looks; after one that was gone: %lld\n", 100.0 * gone / looks, 100.0 * worst, 100.0 * hurt / looks, two, looks, nothing);
    std::printf("hunters, with the wild and without: won %lld / %lld, lost %lld / %lld, gear level %.1f / %.1f\n", won[1], won[0], lost[1], lost[0], gear[1], gear[0]);
    check(two == 0 && nothing == 0, "never two parties after one that is there, nor one after one that is gone");
    check(gone / looks > 0.02 && gone / looks < 0.25, "how much is gone at a time");
    const double rate[2] = {static_cast<double>(won[0]) / static_cast<double>(won[0] + lost[0]), static_cast<double>(won[1]) / static_cast<double>(won[1] + lost[1])};
    check(std::abs(rate[1] - rate[0]) < 0.05, "they win about as often as before");
    check(std::abs(gear[1] - gear[0]) < 1.5, "and get on as they did");
}

void same_however_cut() {
    World a(5u), b(5u);
    guild_pass(a.g, 72000, false, kQuiet);
    a.play();
    for (int left = 72000, step = 1; left > 0; left -= step, step = step % 97 + 3) { guild_pass(b.g, std::min(step, left), false, kQuiet); b.play(); }
    check(guild_write(a.g) == guild_write(b.g), "the same time in small steps gives the same guild");
    for (std::size_t k = 0; k < a.regions.size(); ++k) {
        check(a.regions[k].roster.size() == b.regions[k].roster.size(), "and the same wild");
        for (std::size_t i = 0; i < a.regions[k].roster.size(); ++i) check(a.regions[k].roster[i].kind == b.regions[k].roster[i].kind && a.regions[k].roster[i].alive == b.regions[k].roster[i].alive && a.regions[k].roster[i].hp == b.regions[k].roster[i].hp, "with the same wounds");
    }
}

}  // namespace

int main() {
    slain_is_gone();
    the_players_own();
    beaten_by_it();
    in_the_players_sight();
    old_news();
    known();
    after_what_is_there();
    same_however_cut();
    long_run();
    std::puts("wild: all checks passed");
    return 0;
}
