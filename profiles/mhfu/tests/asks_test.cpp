// Requests out of the world (mods/living_world/mhfu_asks.hpp), without the game: when the
// beaten ask the player, for what, how often, when it is over, and what is said of it.
#include "../../../tests/host_check.hpp"
#include "mhfu_guild.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_talk.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <string>

using namespace mhfu;

namespace {
const GuildNote kQuiet = [](const std::string &) {};
const auto kAll = [](int) { return true; };
int star(int quest) { return (quest - 10001) / 100 + 1; }

Guild founded(std::uint32_t seed, bool asks) {
    Guild g;
    g.prices.potion = 66;
    g.prices.whetstone = 80;
    g.prices.hot = 250;
    g.prices.cool = 300;
    for (int from = 0; from < 3 * kGuildMonsters; ++from) g.prices.bodies[from] = {3, {{70, from % 3 == 0 ? 600 : from % 3 == 1 ? 1300 : 3400}, {30, 700}}};
    g.market.on = true;
    g.asks.on = asks;
    guild_found(g, seed, {3, 2, 2, 2});
    return g;
}
std::string without(const std::string &save) {
    std::string out, line;
    for (std::istringstream in(save); std::getline(in, line);) if (line.rfind("ask", 0) != 0) out += line + "\n";
    return out;
}
std::string own(const std::string &save) {
    std::string out, line;
    for (std::istringstream in(save); std::getline(in, line);) if (line.rfind("ask", 0) == 0) out += line + "\n";
    return out;
}
bool says(const std::vector<std::string> &lines, const std::string &part) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string &l) { return l.find(part) != std::string::npos; });
}
std::vector<std::string> talk_of(const Guild &g, int hunter) {
    Talker t;
    t.role = hunter > 0 ? Talker::Role::Hunter : Talker::Role::Resident;
    t.hunter = hunter;
    t.stall = -1;
    const std::vector<std::string> out = talk_lines(t, &g);
    for (const std::string &l : out) {
        if (l.find("request") == std::string::npos && l.find("brought down that") == std::string::npos && l.find("You did it!") == std::string::npos) continue;
        int rows = 0;
        std::string row;
        for (std::istringstream in(talk_rows(l)); std::getline(in, row); ++rows) check(row.size() <= static_cast<std::size_t>(talk::kLetters), "a row too long");
        check(rows <= talk::kRows, "a line too long");
    }
    return out;
}
void paper(const Guild &g) {
    const AskWords w = ask_words(g);
    check(w.title.size() <= 27u && w.title.find('%') == std::string::npos && w.client.size() <= 20u && w.words.size() < 198u, "the paper's words are too long");
    int rows = 0;
    std::string row;
    for (std::istringstream in(w.words); std::getline(in, row); ++rows) check(row.size() <= 30u, "a row of the paper is too long");
    check(rows <= 7, "too many rows on the paper");
}
}  // namespace

int main() {
    // Every monster with a quest lives there for the hunters too.
    int pairs = 0;
    std::set<int> quests;
    for (int t = 0; t < static_cast<int>(guild_targets().size()); ++t)
        for (int map = 0; map < static_cast<int>(hunt_maps().size()); ++map)
            if (const int q = ask_quest(map, t); q != 0) {
                ++pairs;
                quests.insert(q);
                const auto &maps = guild_targets()[static_cast<std::size_t>(t)].maps;
                check(q > 10100 && q < 10500, "not one of the village's");
                if (std::find(maps.begin(), maps.end(), map) == maps.end()) std::printf("quest %d: the hunters never go there for it\n", q);
            }
    check(pairs == 17 && quests.size() == 17u, "a pair is missing, or a quest is there twice");
    check(ask_quest(0, -1) == 0 && ask_quest(9, 0) == 0 && ask_quest(0, 99) == 0, "a quest for nothing");

    // What the Elder has been told, noted beside the rules; `leak`: the control, a loss counts before it is told.
    const auto early = [&](std::uint32_t seed, bool leak) {
        Guild g = founded(seed, true);
        int wrong = 0, offers = 0;
        long long last_open = -1;
        for (int k = 0; k < 3000; ++k) {
            guild_pass(g, 60, false, kQuiet);
            if (leak) for (const GuildParty &p : g.parties) if (p.state == PartyState::Back && !p.won) ask_told(g, p, p.due - guild::kNewsFor, false);
            std::set<int> untold;
            for (const GuildParty &p : g.parties) if (p.state == PartyState::Back) untold.insert(p.id);
            ask_lay_out(g, kAll);
            if (g.asks.open.target < 0 || g.asks.open.at == last_open) continue;
            last_open = g.asks.open.at;
            ++offers;
            for (const GuildParty &p : g.parties)
                if (p.id == g.asks.open.party && untold.count(p.id) != 0u && p.due - guild::kNewsFor == g.asks.open.at) ++wrong;
        }
        return std::pair{offers, wrong};
    };
    int found = 0;
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        const auto [offers, wrong] = early(seed, false);
        check(offers > 0 && wrong == 0, "asked before the Elder was told");
        found += early(seed, true).second;
    }
    check(found > 0, "the test would not see it if they asked too early");

    // The hunts are the same with and without; one at a time, never twice the same in a row, and time between.
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        Guild with = founded(seed, true), bare = founded(seed, false);
        AskLoss was;
        long long over = -1;
        for (int k = 0; k < 3 * 150; ++k) {
            guild_pass(with, 1200, false, kQuiet);
            guild_pass(bare, 1200, false, kQuiet);
            if (with.asks.open.target < 0 && was.target >= 0) { over = with.asks.over_at; check(over >= 0, "over, and nobody knows when"); }
            ask_lay_out(with, kAll);
            ask_lay_out(bare, kAll);
            const AskLoss &o = with.asks.open;
            check(with.asks.shown == (o.target >= 0), "there, and not on the list");
            if (o.target >= 0) {
                check(with.time - o.at < asking::kFor, "asked for ever");
                check(with.asks.won_at[static_cast<std::size_t>(o.map)] < o.at || (was.target == o.target && was.map == o.map), "asked for one that is slain");
                if (o.target != was.target || o.map != was.map) {
                    check(over < 0 || with.time - over >= asking::kBetween, "one right after the other");
                    check(o.map != with.asks.last_map || o.target != with.asks.last_target, "the same twice");
                    paper(with);
                }
            }
            was = o;
            if (k % 10 == 0) {
                Guild back;
                back.asks.on = back.market.on = true;
                const std::string save = guild_write(with);
                check(guild_read(save, back) && guild_write(back) == save, "it is not read as it was written");
            }
        }
        check(without(guild_write(with)) == guild_write(bare), "the hunts are others because of the requests");
        Guild once = founded(seed, true), bits = founded(seed, true);
        guild_pass(once, 60000, false, kQuiet);
        for (int k = 0; k < 20000; ++k) guild_pass(bits, 3, false, kQuiet);
        check(guild_write(once) == guild_write(bits), "it depends on how the time passes");
    }

    // How often, by the stars the player has done: a visit home every half hour, for fifty hours.
    double rate[6] = {}, there[6] = {};
    int cost = 0;
    for (int stars = 2; stars <= 5; ++stars) {
        const auto may = [&](int q) { return star(q) <= stars; };
        int news = 0, visits = 0, up = 0;
        for (std::uint32_t seed = 1; seed <= 40; ++seed) {
            Guild g = founded(seed, true);
            AskLoss was;
            for (int k = 0; k < 100; ++k) {
                guild_pass(g, 1800, false, kQuiet);
                ask_lay_out(g, may);
                const AskLoss &o = g.asks.open;
                ++visits;
                up += g.asks.shown ? 1 : 0;
                if (o.target >= 0 && (o.target != was.target || o.map != was.map)) {
                    ++news;
                    cost += o.cost ? 1 : 0;
                    check(star(ask_quest(o.map, o.target)) <= stars, "too hard for this one");
                }
                was = o;
            }
        }
        rate[stars] = news / (40.0 * 50.0);
        there[stars] = 100.0 * up / visits;
        std::printf("%d stars: a new request every %.1f hours, one is there on %.0f%% of the visits\n", stars, 1.0 / rate[stars], there[stars]);
    }
    std::printf("%d of them after one was lost for good\n", cost);
    check(rate[2] < rate[3] && rate[3] < rate[5] && rate[5] > 0.1 && rate[5] < 0.4 && there[5] < 65.0 && cost > 0, "too many, or none");

    // How it ends, and what is said.
    int thanked = 0, later = 0, by_party = 0, unseen = 0;
    for (std::uint32_t seed = 30; seed < 60; ++seed) {
        Guild g = founded(seed, true);
        for (int k = 0; k < 600 && g.asks.open.target < 0; ++k) { guild_pass(g, 600, false, kQuiet); ask_lay_out(g, kAll); }
        check(g.asks.open.target >= 0, "nobody ever asks");
        const AskLoss o = g.asks.open;
        const std::string name = guild_targets()[static_cast<std::size_t>(o.target)].name;
        const int kind = guild_targets()[static_cast<std::size_t>(o.target)].kind;
        check(says(talk_of(g, 0), "request with the Elder: that " + name), "the village does not tell of it");
        const auto asks = [&](const Guild &of) { int n = 0; for (const GuildHunter &h : of.hunters) { const auto l = talk_of(of, h.id); n += says(l, "Our request is on") || says(l, "has our request") ? 1 : 0; } return n; };
        const auto glad = [&](const Guild &of) { int n = 0; for (const GuildHunter &h : of.hunters) { const auto l = talk_of(of, h.id); n += says(l, "You did it! That") || says(l, "So it was you who brought down") ? 1 : 0; } return n; };
        const int asking = asks(g);
        for (const GuildHunter &h : g.hunters)
            if (const auto l = talk_of(g, h.id); says(l, "Our request is on") || says(l, "has our request")) check(h.party == o.party && h.came <= o.at, "one who was not beaten asks");
        {   // Another kind, or elsewhere: still there. The right one: thanks, and gone.
            Guild c = g;
            check(!ask_fell(c, o.map, {{kind + 100, 1}}) && !ask_fell(c, (o.map + 1) % 6, {{kind, 1}}) && !ask_fell(c, o.map, {{kind, 0}}) && !ask_fell(c, -1, {{kind, 1}}) && c.asks.open.target == o.target, "it is over for something else");
            check(ask_fell(c, o.map, {{kind, 1}}) && c.asks.open.target < 0 && !c.asks.shown && c.asks.done.target == o.target, "it is not over when it is brought down");
            check(!ask_fell(c, o.map, {{kind, 1}}), "it is over twice");
            check(says(talk_of(c, 0), "You brought down that " + name) && !says(talk_of(c, 0), "request with the Elder"), "nobody in the village thanks the player");
            check(asks(c) == 0 && glad(c) == asking, "the beaten do not thank the player");
            thanked += glad(c);
            {
                Guild kept;
                kept.asks.on = kept.market.on = true;
                check(guild_read(guild_write(c), kept) && guild_write(kept) == guild_write(c) && says(talk_of(kept, 0), "You brought down that " + name), "the thanks are not read as they were written");
                kept.asks.theirs = false;
                check(!says(talk_of(kept, 0), "You brought down that") && glad(kept) == 0, "another character is thanked");
                // The hunts go on: who loses to such a one again does not say it is gone.
                Guild d = c;
                for (int k = 0; k < 100; ++k) {
                    guild_pass(d, 60, false, kQuiet);
                    for (const GuildHunter &h : d.hunters) {
                        const std::vector<std::string> l = talk_of(d, h.id);
                        if (!says(l, "You did it! That") && !says(l, "So it was you who brought down")) continue;
                        ++later;
                        check(h.last.won || h.last.target != o.target || h.last.map != o.map || h.last.at <= d.asks.done.at, "beaten again, and glad");
                        check((!says(l, "We'll be back for it") && !says(l, "is going to pay for it")) || h.last.target != o.target || h.last.map != o.map, "of two minds");
                        check(h.party == o.party, "the wrong ones give thanks");
                    }
                }
            }
            ask_lay_out(c, kAll);
            check(c.asks.open.target < 0, "the next one comes at once");
            // A loss of before that, told later, is no reason to ask.
            GuildParty late = c.parties.front();
            late.hunt.target = o.target;
            late.hunt.rank = 0;
            late.hunt.area = hunt_maps()[static_cast<std::size_t>(o.map)].camp;
            late.won = false;
            if (guild_hunt_map(late.hunt) == o.map) {
                const std::size_t had = c.asks.heard.size();
                ask_told(c, late, c.time - 60, false);
                check(c.asks.heard.size() == had, "an old loss is news again");
                ask_told(c, late, c.time + 60, false);
                check(c.asks.heard.size() == had + 1u, "a new loss is no news");
            }
            c.time += asking::kThanked;
            check(!says(talk_of(c, 0), "You brought down that " + name) && glad(c) == 0, "thanks for ever");
        }
        {   // The quest was cleared by a party's hand: over, and no thanks.
            Guild c = g;
            ask_cleared(c, 10101);
            check(c.asks.open.target == o.target, "over by another quest");
            ask_cleared(c, ask_quest(o.map, o.target));
            check(c.asks.open.target < 0 && !says(talk_of(c, 0), "You brought down that") && glad(c) == 0, "thanked for what a party did");
        }
        {   // Another character of the same world, who has not done that quest: nothing of it anywhere.
            Guild c = g;
            check(!ask_lay_out(c, [](int) { return false; }) && c.asks.open.target == o.target && !c.asks.shown, "shown to one it is not for");
            check(!says(talk_of(c, 0), "request with") && asks(c) == 0, "spoken of to one it is not for");
            ask_fell(c, o.map, {{kind, 1}});
            check(c.asks.open.target < 0 && c.asks.done.target < 0, "thanked for what nobody asked");
            ++unseen;
        }
        {   // The hunters do it themselves after all, or the time runs out.
            Guild c = g;
            for (int k = 0; k < 3000 && c.asks.open.target >= 0; ++k) { guild_pass(c, 10, false, kQuiet); if (k % 60 == 59) ask_lay_out(c, kAll); }
            check(c.asks.open.target < 0, "it never ends");
            check(c.asks.done.target < 0, "the player is thanked for nothing");
            by_party += c.asks.won_at[static_cast<std::size_t>(o.map)] > o.at ? 1 : 0;
        }
    }
    std::printf("%d thanks, %d done by the hunters themselves, %d not for this character\n", thanked, by_party, unseen);
    std::printf("%d thanks in the two hours after\n", later);
    check(later > 0 && thanked > 0 && by_party > 0, "too few to tell");

    // Lines that make no sense are passed over.
    Guild g = founded(3, true);
    guild_pass(g, 40000, false, kQuiet);
    const std::string save = guild_write(g);
    Guild back;
    back.asks.on = back.market.on = true;
    check(guild_read(save + "ask\naskopen 0 1 0 5 0\naskopen 0 99 0 5 0\naskopen 0 0 0 99999999 0\naskopen 9 0 0 5 0\naskwon 8 5\naskwon -1 5\naskwon 0 99999999\naskdone 0 0\naskover x\naskloss 0 1 0 5 0\n", back) && own(guild_write(back)) == own(save), "nonsense is read");
    Guild none = founded(3, false);
    guild_pass(none, 40000, false, kQuiet);
    check(own(guild_write(none)).empty(), "off, and still written");
    std::printf("asks: all passed\n");
}
