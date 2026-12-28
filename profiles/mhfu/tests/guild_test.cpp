// The village's hunters in the background (mods/living_world/mhfu_guild.hpp), without the game.

#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"

#include <sstream>
#include <algorithm>
#include <map>
#include <set>

using namespace mhfu;
using namespace mhfu::guild;

namespace {

const GuildNote kQuiet = [](const std::string &) {};
const std::vector<int> kSizes = {3, 2, 2, 2};

// One party of `size` with this gear, sent out until `hunts` are done.
struct Tally { int won = 0, lost = 0; long long minutes = 0; };
Tally send(std::uint32_t seed, int size, int gear, int skill, int target, int rank, int hunts) {
    Tally out;
    for (int k = 0; k < hunts; ++k) {
        Guild g;
        guild_found(g, seed + static_cast<std::uint32_t>(k) * 7919u, {size});
        for (GuildHunter &h : g.hunters) { h.weapon = h.armour = gear; h.skill = skill; }
        check(guild_set_off(g, 0, kQuiet), "a party at home sets off");
        g.parties[0].hunt.target = target;
        g.parties[0].hunt.rank = rank;
        const long long from = g.time;
        while (g.parties[0].state == PartyState::Out) {
            guild_pass(g, kTick, true, kQuiet);
            check(g.time - from <= kTimeLimit + kTick, "no hunt goes on past the time limit");
        }
        ++(g.parties[0].won ? out.won : out.lost);
        out.minutes += (g.time - from) / 60;
    }
    return out;
}

void same_however_cut() {
    Guild a, b;
    guild_found(a, 5u, kSizes);
    guild_found(b, 5u, kSizes);
    guild_pass(a, 36000, false, kQuiet);
    for (int left = 36000, step = 1; left > 0; left -= step, step = step % 97 + 3) guild_pass(b, std::min(step, left), false, kQuiet);
    check(guild_write(a) == guild_write(b), "the same time in small steps gives the same guild");
    Guild c;
    guild_found(c, 6u, kSizes);
    guild_pass(c, 36000, false, kQuiet);
    check(guild_write(a) != guild_write(c), "another seed gives another");
}

void strength_counts() {
    const Tally even = send(1u, 2, 4, 40, 2, 0, 200), better = send(1u, 2, 9, 40, 2, 0, 200), worse = send(1u, 2, 0, 10, 5, 0, 200), three = send(1u, 3, 4, 40, 2, 0, 200),
                old_hand = send(1u, 2, 4, 95, 2, 0, 200);
    check(better.won > even.won && even.won > worse.won, "better gear wins more often");
    check(better.minutes < even.minutes && three.minutes < even.minutes && old_hand.minutes < even.minutes, "gear, company and skill make it shorter");
    check(even.won > 100 && worse.lost > 100, "an even party mostly wins, one far too weak mostly loses");
}

// A hunter's skill is its own, whatever it hunts: whoever has more is carted less.
void skill_is_the_hunters() {
    for (const int target : {0, 2, 5}) {
        int hurt[2] = {0, 0};
        for (int master = 0; master < 2; ++master)
            for (std::uint32_t seed = 0; seed < 200u; ++seed) {
                Guild g;
                guild_found(g, 31u + seed * 7919u, {2});
                for (GuildHunter &o : g.hunters) { o.weapon = o.armour = 4; o.skill = master ? 95 : 10; }
                check(guild_set_off(g, 0, kQuiet), "sets off");
                g.parties[0].hunt.target = target;
                g.parties[0].hunt.rank = 0;
                while (g.parties[0].state == PartyState::Out) guild_pass(g, kTick, true, kQuiet);
                for (const GuildHunter &o : g.hunters) hurt[master] += o.carts;
            }
        check(hurt[1] < hurt[0], "a master is carted less, against any of them");
    }
}

void maps_hold() {
    std::set<int> days, nights;
    for (std::size_t k = 0; k < hunt_maps().size(); ++k) {
        const HuntMap &m = hunt_maps()[k];
        const int map = static_cast<int>(k);
        check(map_of(m.camp) == map && m.links.count(m.camp) == 0, "the camp is on its map, and no hunt goes there");
        for (const auto &[area, links] : m.links) {
            check(days.insert(area).second && map_of(area) == map, "an area is on one map");
            check(!links.empty() && links == map_links(map, area), "every area leads on");
            for (const int to : links) check(m.links.count(to) != 0 && to != area, "to an area of the map, not the camp");
            // To the camp by the exits there are, and no way round.
            int at = area, steps = 0;
            for (; at != m.camp && steps < 20; ++steps) {
                const int next = map_toward_camp(at);
                check(next == m.camp ? std::find(m.by_camp.begin(), m.by_camp.end(), at) != m.by_camp.end() : std::find(m.links.at(at).begin(), m.links.at(at).end(), next) != m.links.at(at).end(), "one exit at a time");
                at = next;
            }
            check(at == m.camp && steps < 8, "from everywhere there is a way back to the camp");
        }
        for (const int a : m.starts) {   // from any start a hunt can go anywhere
            std::set<int> seen{a};
            std::vector<int> open{a};
            while (!open.empty()) {
                const int from = open.back();
                open.pop_back();
                for (const int to : map_links(map, from)) if (seen.insert(to).second) open.push_back(to);
            }
            check(m.links.count(a) != 0 && seen.size() == m.links.size(), "every area can be reached");
        }
        for (const auto &[night, day] : m.nights) {
            check(nights.insert(night).second && days.count(night) == 0 && map_by_day(night) == day && map_of(night) == map, "a night area is one day area's");
            if (day == m.camp || m.links.count(day) != 0) check(map_toward_camp(night) == map_toward_camp(day), "and leads the same way");
        }
        for (const int to : map_links(map, 0)) check(m.links.count(to) != 0, "an unknown area leads to where a hunt starts");
    }
    check(map_of(0) == -1 && map_of(139) == -1 && map_of(46) == -1, "Pokke and the Farm are no hunting maps");
    check(map_toward_camp(99) == 98 && map_toward_camp(94) == 95 && map_toward_camp(51) == 144 && map_toward_camp(47) == 140, "the ways as they are in the game");
    check(map_toward_camp(144) == 147 && map_toward_camp(50) == 147 && map_toward_camp(48) == 143, "the Desert's camp leads to 144, but there is no exit back");
    check(map_of(120) == 2 && map_of(4) == 2 && map_toward_camp(26) == 115, "the Jungle, by night too");
    check(map_of(69) == 3 && map_by_day(75) == 160 && map_toward_camp(73) == 157 && map_toward_camp(44) == 151, "the Swamp too");
    check(map_of(247) == 6 && map_of(256) == 6 && map_by_day(262) == 252 && map_toward_camp(255) == 254 && map_toward_camp(254) == 253 && map_toward_camp(263) == 247, "the Great Forest, by night ten further on");
    check(guild_targets().size() == static_cast<std::size_t>(kGuildMonsters), "as many monsters as places for their parts");
    check(guild_a("Khezu") == "a Khezu" && guild_a("Iodrome") == "an Iodrome", "a and an");
    for (const GuildTarget &t : guild_targets()) {
        check(!t.maps.empty(), "every monster has a map");
        for (const int map : t.maps) check(map >= 0 && map < static_cast<int>(hunt_maps().size()), "that there is");
    }
    Guild g;
    guild_found(g, 9u, kSizes);
    std::vector<int> area(4, -1);
    int moves = 0;
    for (int k = 0; k < 20000; ++k) {
        guild_pass(g, kTick, false, kQuiet);
        for (std::size_t p = 0; p < 4u; ++p) {
            const GuildParty &party = g.parties[p];
            if (party.state != PartyState::Out) { area[p] = -1; continue; }
            if (area[p] >= 0 && area[p] != party.hunt.area) {
                const auto &links = map_links(guild_hunt_map(party.hunt), area[p]);
                check(std::find(links.begin(), links.end(), party.hunt.area) != links.end(), "a monster goes only where the map leads");
                ++moves;
            }
            area[p] = party.hunt.area;
        }
    }
    check(moves > 100, "monsters move about");
}

void seen_and_unseen() {
    Guild g;
    guild_found(g, 3u, kSizes);
    guild_pass(g, 7200, true, kQuiet);
    for (const GuildParty &p : g.parties) check(p.state == PartyState::Home, "on screen no party leaves by itself");
    check(guild_set_off(g, 1, kQuiet) && !guild_set_off(g, 1, kQuiet), "it leaves once");
    while (g.parties[1].state == PartyState::Out) guild_pass(g, kTick, true, kQuiet);
    guild_pass(g, 7200, true, kQuiet);
    check(g.parties[1].state == PartyState::Back, "on screen the news waits to be told");
    const int before = g.hunters[3].money;
    guild_told(g, 1);
    check(g.parties[1].state == PartyState::Home && g.parties[1].due > g.time, "told: home, with a rest");
    check(g.hunters[3].money <= before, "and the money is spent at home, not on the way");
    guild_pass(g, 3600, false, kQuiet);
    int hunts = 0;
    for (const GuildHunter &h : g.hunters) hunts += h.won + h.lost;
    check(hunts > 4, "unseen they come and go by themselves");
}

void hurt_stay_behind() {
    Guild g;
    guild_found(g, 4u, {3});
    g.hunters[1].hurt_until = 100;
    check(guild_set_off(g, 0, kQuiet) && g.hunters[0].along && !g.hunters[1].along, "one laid up stays behind");
    while (g.parties[0].state == PartyState::Out) guild_pass(g, kTick, true, kQuiet);
    check(g.hunters[1].won + g.hunters[1].lost == 0 && g.hunters[0].won + g.hunters[0].lost == 1, "and has no part in it, well again or not");
    Guild two;
    guild_found(two, 4u, {2});
    two.hunters[0].hurt_until = 100000;
    check(!guild_set_off(two, 0, kQuiet), "of two, the other waits");
}

void long_run() {
    int won = 0, lost = 0;
    for (std::uint32_t seed = 1; seed <= 10u; ++seed) {
        Guild g;
        guild_found(g, seed, kSizes);
        g.lives = false;
        std::vector<int> worn;
        for (const GuildHunter &h : g.hunters) worn.push_back(h.armour);
        guild_pass(g, 72000, false, kQuiet);
        bool grew = false;
        for (std::size_t k = 0; k < g.hunters.size(); ++k) {
            const GuildHunter &h = g.hunters[k];
            check(h.armour >= worn[k] && h.armour <= kTopLevel && h.money >= 0 && h.skill <= 100, "gear only gets better, within its bounds");
            grew = grew || h.armour > worn[k];
            won += h.won;
            lost += h.lost;
        }
        check(grew, "in 20 hours someone has new armour");
    }
    check(won > 2 * lost && lost * 12 > won, "over a long time most hunts are won, not all");
}

// The owner's design: plain clothes for most, by the place; a monster's armour
// is made of that monster.
void clothes() {
    int heads[3] = {}, plain = 0, warm = 0, all = 0, made = 0;
    for (std::uint32_t seed = 1; seed <= 60u; ++seed) {
        Guild g;
        guild_found(g, seed, kSizes);
        g.lives = false;
        for (const GuildHunter &h : g.hunters) {
            const GuildOutfit snow = guild_outfit(h, true), sand = guild_outfit(h, false);
            ++all;
            plain += h.set < 0 ? 1 : 0;
            warm += snow.name == "Mafumofu" ? 1 : 0;
            check(sand.name != "Mafumofu", "nobody wears Pokke's furs in the desert");
            check(h.set < 0 || snow.name == sand.name, "a monster's set goes anywhere");
            const std::string town = guild_outfit(h, true, true).head;
            ++heads[town == "-" ? 0 : town.empty() ? 1 : 2];
            check(snow.head != "-" && sand.head != "-", "nobody hunts bareheaded");
            check(sand.head != "Mafumofu", "no fur hat in the desert");
            check(town == "-" || town == snow.head, "a hunter keeps to its own way");
        }
        std::vector<int> had;
        for (const GuildHunter &h : g.hunters) had.push_back(h.set);
        guild_pass(g, 36000, false, [&](const std::string &s) { if (s.find(" set made") != std::string::npos) ++made; });
        for (std::size_t k = 0; k < g.hunters.size(); ++k)
            check(g.hunters[k].set == had[k] || g.hunters[k].won >= 3, "no new monster's set without three kills");
    }
    check(plain * 10 > all * 7, "most start in plain armour");
    check(warm * 2 > all, "and most of all in Mafumofu, in the snow");
    for (const int n : heads) check(n * 5 > all, "bareheaded, its set's helmet and another are all common");
    check(made > 0, "in time some have a monster's set made");
}

void save() {
    Guild g, back;
    guild_found(g, 11u, kSizes);
    guild_pass(g, 5000, false, kQuiet);
    check(guild_read(guild_write(g), back) && guild_write(back) == guild_write(g), "a save reads back the same");
    guild_pass(g, 5000, false, kQuiet);
    guild_pass(back, 5000, false, kQuiet);
    check(guild_write(back) == guild_write(g), "and goes on the same");
    const std::string kept = guild_write(g);
    check(!guild_read("mhfu-guild 2\ntime 0 1\n", g) && !guild_read("", g) && !guild_read("mhfu-guild 1\ntime 5 1\nparty 0 1 0 0 99 0 94 5 0 0 0 0 0\n", g), "another version or a broken save is refused");
    check(guild_write(g) == kept, "and leaves the guild as it was");
}

}  // namespace

// A hunt the game itself has part of (mhfu_field.cpp).
void shared_with_the_game() {
    const auto out = [](std::uint32_t seed) {
        Guild g;
        guild_found(g, seed, {3});
        check(guild_set_off(g, 0, kQuiet), "sets off");
        g.parties[0].hunt.found_at = g.time;
        return g;
    };
    // The game has the monster: it goes nowhere by itself, but its health still goes.
    Guild both = out(11u);
    both.parties[0].hunt.by = GuildHunt::By::Both;
    const int area = both.parties[0].hunt.area;
    guild_pass(both, 60, false, kQuiet);
    check(both.parties[0].hunt.health < kFull && both.parties[0].hunt.area == area, "out of sight they go on where the monster is");
    // Before the player: nothing by dice, but the time runs out all the same.
    Guild field = out(11u);
    field.parties[0].hunt.by = GuildHunt::By::Field;
    guild_pass(field, 1200, false, kQuiet);
    check(field.parties[0].hunt.health == kFull && field.parties[0].state == PartyState::Out, "on screen only blows that land count");
    check(guild_might(field.hunters[0], field.parties[0].hunt) > 0.0, "they do hurt it");
    // Released, the dice take it from there.
    field.parties[0].hunt.health = 700;
    guild_release(field, 0);
    check(field.parties[0].hunt.by == GuildHunt::By::Guild && field.parties[0].hunt.found_at > field.time && field.parties[0].hunt.health == 700, "the background goes on from there");
    // Seen at home (in the Guild Hall), nobody of theirs sets off; after that they do.
    Guild seen = out(11u);
    guild_end(seen, 0, true, "a test", kQuiet);
    guild_told(seen, 0);
    seen.parties[0].seen_until = seen.time + 40000;
    guild_pass(seen, 39990, false, kQuiet);
    check(seen.parties[0].state == PartyState::Home, "nobody is on a quest and at the table at once");
    guild_pass(seen, 60, false, kQuiet);
    check(seen.parties[0].state == PartyState::Out, "and once out of sight they go");
    // Three carts end it, whoever they were.
    Guild lost = out(12u);
    lost.parties[0].hunt.by = GuildHunt::By::Field;
    int blows = 0, carted = 0;
    while (lost.parties[0].state == PartyState::Out && ++blows < 1000) carted += guild_hurt(lost, 1 + blows % 3, 100, kQuiet) ? 1 : 0;
    check(carted == kCarts && !lost.parties[0].won && lost.parties[0].state == PartyState::Back, "three carts end the hunt");
    check(!guild_hurt(lost, 1, 1000, kQuiet), "no one is hurt in a hunt that is over");
    // The game says it is slain.
    Guild won = out(13u);
    won.parties[0].hunt.by = GuildHunt::By::Field;
    guild_end(won, 0, true, "slain", kQuiet);
    check(won.parties[0].won && won.parties[0].hunt.by == GuildHunt::By::Guild && won.hunters[0].won == 1, "slain with the player there is a hunt won");
    // Caught by the player: a win, and the player's help, whatever it took off.
    Guild caught = out(13u);
    caught.parties[0].hunt.by = GuildHunt::By::Field;
    guild_end(caught, 0, true, "caught", kQuiet, true);
    check(caught.parties[0].won && caught.parties[0].caught && caught.hunters[0].won == 1 && caught.hunters[0].parts == won.hunters[0].parts, "a capture is a hunt won");
    check(caught.hunters[0].last.caught && caught.hunters[0].last.player == Company::Helped && !won.hunters[0].last.caught, "and remembered as the player's");
    Guild next_day;
    check(guild_read(guild_write(caught), next_day) && next_day.parties[0].won && next_day.parties[0].caught && next_day.hunters[0].last.won && next_day.hunters[0].last.caught, "the day after too");
    check(guild_read(guild_write(won), next_day) && next_day.parties[0].won && !next_day.parties[0].caught && !next_day.hunters[0].last.caught, "a slain one stays slain");
    // Saved in the middle, it is the background's again when read.
    Guild read;
    check(guild_read(guild_write(both), read) && read.parties[0].hunt.by == GuildHunt::By::Guild, "a save leaves it to the background");
}

// Whether the player helped, watched or went is remembered, and outlasts the program.
void who_was_there() {
    struct Case { int beside, helped; bool here; Company then; };
    for (const Case &c : {Case{0, 0, false, Company::None}, Case{kMetFor - 1, 0, true, Company::None}, Case{kMetFor, 0, true, Company::Watched}, Case{300, 0, false, Company::Left},
                          Case{300, kHelp, false, Company::Helped}, Case{5, kFull, true, Company::Helped}, Case{300, kHelp - 1, true, Company::Watched}}) {
        Guild g;
        guild_found(g, 21u, {3});
        check(guild_set_off(g, 0, kQuiet), "sets off");
        GuildHunt &h = g.parties[0].hunt;
        h.beside = c.beside;
        h.helped = c.helped;
        h.player_here = c.here;
        Guild read;
        check(guild_read(guild_write(g), read) && read.parties[0].hunt.beside == c.beside && read.parties[0].hunt.helped == c.helped, "saved in the middle of a hunt");
        guild_end(g, 0, true, "slain", kQuiet);
        check(g.hunters[0].last.player == c.then, "what the player did is what they remember");
        check(guild_read(guild_write(g), read) && read.hunters[2].last.player == c.then, "and still do the next day");
        // The next hunt starts afresh.
        g.parties[0].state = PartyState::Home;
        check(guild_set_off(g, 0, kQuiet) && g.parties[0].hunt.beside == 0 && g.parties[0].hunt.helped == 0, "a new hunt, no company yet");
    }
    // Gone from its area when the quest is over: left.
    Guild g;
    guild_found(g, 22u, {2});
    check(guild_set_off(g, 0, kQuiet), "sets off");
    g.parties[0].hunt.by = GuildHunt::By::Field;
    g.parties[0].hunt.beside = 200;
    g.parties[0].hunt.player_here = true;
    guild_release(g, 0);
    guild_end(g, 0, false, "", kQuiet);
    check(g.hunters[0].last.player == Company::Left, "who goes before the end has left");
}

// The owner's design: they can die, get on slowly, and are never more than the
// village's few.
void lives() {
    int ended[4] = {}, plain = 0, all = 0, top = 0;
    for (std::uint32_t seed = 1; seed <= 20u; ++seed) {
        Guild g, kept;
        guild_found(g, seed * 7919u, kSizes);
        guild_found(kept, seed * 7919u, kSizes);
        kept.lives = false;
        std::map<int, std::string> names;
        for (int hour = 0; hour < 500; ++hour) {
            std::map<int, GuildHunter> before;
            for (const GuildHunter &h : g.hunters) before[h.id] = h;
            guild_pass(g, 3600, false, kQuiet);
            check(g.hunters.size() <= 9u && g.hunters.size() >= 5u, "nine at the most, and a place each party at the most is free");
            std::set<std::string> now;
            for (const GuildHunter &h : g.hunters) {
                check(!h.name.empty() && now.insert(h.name).second, "no two of the same name");
                check(names.emplace(h.id, h.name).first->second == h.name, "a number is one hunter's for good");
                if (before.count(h.id) == 0) check(h.came >= 0 && h.set < 0 && h.weapon <= 6 && h.won <= 3, "who comes is a beginner");
                check(h.slain <= h.won && (h.slain > 0) == (h.best >= 0), "its best is one of those it brought down");
            }
            for (const GuildParty &p : g.parties) {
                const int n = static_cast<int>(std::count_if(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.party == p.id; }));
                check(n == kSizes[static_cast<std::size_t>(p.id)] - (p.opening != 0 ? 1 : 0), "one place free at a time");
            }
        }
        guild_pass(kept, 500 * 3600, false, kQuiet);
        check(kept.hunters.size() == 9u && kept.gone.empty(), "the control: nobody goes");
        for (int k = 1; k < 4; ++k) ended[k] += g.ended[static_cast<std::size_t>(k)];
        const std::vector<GuildEntry> list = guild_list(g);
        check(list.size() == g.hunters.size() + g.gone.size(), "everyone is on the guild's list");
        for (const GuildHunter &h : g.hunters) { ++all; plain += h.set < 0 ? 1 : 0; top += guild_rank(h) == 2 ? 1 : 0; }
        Guild back;
        check(guild_read(guild_write(g), back) && guild_write(back) == guild_write(g) && back.gone.size() == g.gone.size(), "who is gone stays gone");
    }
    std::printf("500 hours, 20 worlds: %d dead, %d hurt for good, %d moved on; %d of %d in plain armour, %d in G rank\n", ended[1], ended[2], ended[3], plain, all, top);
    check(ended[1] >= 60 && ended[1] <= 300 && ended[2] >= 60 && ended[2] <= 300 && ended[3] >= 60, "some die, some are hurt, some move on; not every week");
    check(plain * 2 > all && top * 8 < all, "most never get beyond plain armour, few to the top");

    // The player's help brings everyone home, and one on screen goes only when the Elder has heard.
    int saved = 0, died = 0;
    for (std::uint32_t seed = 1; seed <= 4000u; ++seed)
        for (const bool help : {false, true}) {
            Guild g;
            guild_found(g, seed, {3});
            for (GuildHunter &h : g.hunters) h.armour = h.weapon = 0;
            check(guild_set_off(g, 0, kQuiet), "sets off");
            g.parties[0].hunt.target = 5;
            g.parties[0].hunt.rank = 0;
            g.parties[0].hunt.by = GuildHunt::By::Field;
            g.parties[0].hunt.helped = help ? kHelp : 0;
            for (int blow = 0; g.parties[0].state == PartyState::Out; ++blow) guild_hurt(g, 1 + blow % 3, 100, kQuiet);
            const bool lost = std::any_of(g.hunters.begin(), g.hunters.end(), [](const GuildHunter &h) { return h.fate != Fate::None; });
            (help ? saved : died) += lost ? 1 : 0;
            if (!lost) continue;
            check(g.hunters.size() == 3u && g.gone.empty(), "nobody knows before the Elder");
            for (const GuildEntry &e : guild_list(g)) check(e.fate == Fate::None && e.now == GuildEntry::Now::Hunting, "nor does the list");
            guild_told(g, 0);
            check(g.hunters.size() == 2u && g.gone.size() == 1u && g.parties[0].opening > g.time, "then it is gone, and its place free");
            guild_pass(g, kGapMost + 60, true, kQuiet);
            check(g.hunters.size() == 2u, "no one new comes while the player looks");
        }
    check(died > 10 && saved == 0, "who is helped comes home");
    // A save from before there were names.
    Guild g, old;
    guild_found(g, 5u, kSizes);
    guild_pass(g, 36000, false, kQuiet);
    std::string text = guild_write(g), without;
    for (std::size_t at = 0, end = 0; at < text.size(); at = end + 1) {
        end = text.find('\n', at);
        const std::string line = text.substr(at, end - at);
        if (line.rfind("name", 0) != 0 && line.rfind("gone", 0) != 0 && line.rfind("ended", 0) != 0 && line.rfind("life", 0) != 0 && line.rfind("opening", 0) != 0) without += line + "\n";
    }
    check(guild_read(without, old) && !old.hunters[0].name.empty() && old.hunters[0].slain == old.hunters[0].won, "an old save's hunters get names");
}

// The guild of a seed is the same from build to build, unless its rules are changed on purpose: then
// these are written anew (recorded 2026-12-26, before the maps had a table of their own).
void same_as_ever() {
    for (const auto &[seed, wanted] : std::initializer_list<std::pair<std::uint32_t, std::uint64_t>>{{1u, 0x450F4DC76A4E28F7ull}, {7u, 0xDAE0E9CB85A8FDFEull}, {2026u, 0x3954A2E92ABB558Dull}}) {
        Guild g;
        g.more = false;
        guild_found(g, seed, kSizes);
        guild_pass(g, 40 * 3600, false, kQuiet);
        std::uint64_t h = 1469598103934665603ull;
        for (const char c : guild_write(g)) { h ^= static_cast<unsigned char>(c); h *= 1099511628211ull; }
        check(h == wanted, "a seed's guild after 40 hours is what it was");
    }
}

// A save from when there were fewer monsters: its lines have fewer numbers.
void fewer_monsters() {
    Guild g, back;
    guild_found(g, 11u, kSizes);
    guild_pass(g, 90000, false, kQuiet);
    std::string text = guild_write(g), shorter;
    for (std::size_t at = 0, end = 0; at < text.size(); at = end + 1) {
        end = text.find('\n', at);
        std::string line = text.substr(at, end - at);
        if (line.rfind("sets", 0) == 0) {   // the hunter, and three numbers a monster
            std::istringstream in(line);
            std::string word;
            line.clear();
            for (int k = 0; k < 2 + 3 * kFirstMonsters && in >> word; ++k) line += (k > 0 ? " " : "") + word;
        }
        shorter += line + "\n";
    }
    check(guild_read(shorter, back) && back.hunters.size() == g.hunters.size() && back.gone.size() == g.gone.size(), "it is read");
    for (std::size_t k = 0; k < g.hunters.size(); ++k)
        for (std::size_t n = 0; n < g.hunters[k].parts.size(); ++n)
            check(back.hunters[k].parts[n] == (n < 3u * static_cast<std::size_t>(kFirstMonsters) ? g.hunters[k].parts[n] : 0), "what it does not have is none");
    check(!guild_read("mhfu-guild 1\ntime 5 1\nsets 1 0 4 x\n" + text.substr(text.find("party")), back), "but no nonsense");
}

// A monster that lives on several maps is hunted on each of them, and who was there knows where.
void several_maps() {
    std::map<std::pair<int, int>, int> hunts;   // target, map
    std::map<int, long long> out;               // how long some party is on each map
    int elsewhere = 0, texts = 0;
    long long ticks = 0;
    for (std::uint32_t seed = 1; seed <= 6u; ++seed) {
        Guild g;
        guild_found(g, seed, kSizes);
        for (int k = 0; k < 20000; ++k, ++ticks) {
            guild_pass(g, kTick, false, kQuiet);
            std::set<int> now;
            for (const GuildParty &p : g.parties) {
                if (p.state != PartyState::Out) continue;
                const std::vector<int> &maps = guild_targets()[static_cast<std::size_t>(p.hunt.target)].maps;
                const int map = guild_hunt_map(p.hunt);
                check(std::find(maps.begin(), maps.end(), map) != maps.end(), "a hunt is where its monster lives");
                now.insert(map);
                if (p.hunt.started == g.time) ++hunts[{p.hunt.target, map}];
                check(p.hunt.rank >= guild_targets()[static_cast<std::size_t>(p.hunt.target)].least, "and nobody hunts what the game does not have at that rank");
                if (map == 2) { ++texts; check(guild_hunt_text(p.hunt).find("Jungle") != std::string::npos, "and is called by that place"); }
            }
            for (const int map : now) ++out[map];
        }
        Guild back;
        check(guild_read(guild_write(g), back) && guild_write(back) == guild_write(g), "it is saved");
        for (std::size_t k = 0; k < g.hunters.size(); ++k) {
            check(back.hunters[k].last.map == g.hunters[k].last.map, "and remembered with the right map");
            if (g.hunters[k].last.map == 2) { ++elsewhere; check(guild_place(back.hunters[k].last) == "Jungle", "by its name"); }
        }
    }
    for (std::size_t t = 0; t < guild_targets().size(); ++t)
        for (const int map : guild_targets()[t].maps) check(hunts[{static_cast<int>(t), map}] > 0 || guild_targets()[t].level > 7, "each of its maps has its turn");
    check(out[3] > 0, "and in the Swamp");
    check(out[6] > 0, "and in the Great Forest");
    check(texts > 0 && elsewhere > 0, "some were in the Jungle");
    for (const auto &[map, n] : out) std::printf("%s: a party there %lld%% of the time\n", guild_map_name(map), 100 * n / ticks);
}

int main() {
    several_maps();
    same_as_ever();
    fewer_monsters();
    lives();
    who_was_there();
    shared_with_the_game();
    same_however_cut();
    strength_counts();
    skill_is_the_hunters();
    maps_hold();
    seen_and_unseen();
    hurt_stay_behind();
    long_run();
    clothes();
    save();
    return 0;
}
