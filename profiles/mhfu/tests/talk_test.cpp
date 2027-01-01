// What people say (mods/living_world/mhfu_talk.hpp), without the game: every line fits the
// box, and what is said is what the guild has on record.

#include "../../../tests/host_check.hpp"
#include "mhfu_stalls.hpp"
#include "mhfu_talk.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <sstream>

using namespace mhfu;
using Role = Talker::Role;

namespace {

bool has(const std::vector<std::string> &lines, const std::string &part) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string &l) { return l.find(part) != std::string::npos; });
}
std::string flat(std::string s) {
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}
// Nothing cut off, no row too long.
void fits(const std::string &text) {
    const std::string rows = talk_rows(text);
    std::string row;
    int n = 0;
    bool narrow = true;
    for (std::istringstream in(rows); std::getline(in, row); ++n) narrow = narrow && row.size() <= static_cast<std::size_t>(talk::kLetters);
    std::string joined = flat(rows), plain;
    joined.erase(std::remove(joined.begin(), joined.end(), ' '), joined.end());
    for (const char c : text) if (c != ' ') plain += c;
    if (joined != plain || !narrow || n > talk::kRows) std::fprintf(stderr, "does not fit: %s\n", text.c_str());
    check(joined == plain && narrow && n <= talk::kRows, "a line fits the talk box");
}

Talker hunter(const GuildHunter &h, bool newest) {
    Talker t;
    t.role = Role::Hunter;
    t.hunter = h.id;
    t.armour = "Extravagant Kushala";   // longer than any set's name
    t.gear = newest ? h.armour : h.armour - 1;
    t.look = h.look;
    t.lane = true;
    t.cottage = h.party == 0 ? 0 : h.party == 2 ? 1 : h.party == 1 ? 2 : 3;
    return t;
}

}  // namespace

int main(int argc, char **) {
    check(talk_set_name("Kut-Ku Vest") == "Kut-Ku" && talk_set_name("Hunter's Mail S") == "Hunter's S" && talk_set_name("Shinobi Suit (Sun)") == "Shinobi" && talk_set_name("MelahoaFlowerJacket").empty(), "a set's name");
    check(talk_rows("one two") == "one two", "a short line stays one row");

    {   // Of the monsters out there: one line each for the two newest, and every name and place fits.
        Talker who;
        for (const char *name : {"Terra Shogun Ceanataur", "Plum Daimyo Hermitaur", "One-Eared Yian Garuga", "Tigrex", "Emerald Congalala", "Black Gravios"})
            for (int map = 0; map < 7; ++map)
                for (const WildWord::What what : {WildWord::What::Gone, WildWord::What::Came, WildWord::What::Hurt}) {
                    const std::vector<std::string> lines = talk_lines(who, nullptr, {{what, map, 75, name, 1}});
                    check(lines.size() == talk_lines(who, nullptr).size() + 1u && has(lines, name) && has(lines, guild_map_name(map)), "a word of the wild");
                    fits(lines.front());
                }
        check(talk_lines(who, nullptr, {{WildWord::What::Gone, 1, 75, "Tigrex", 3}, {WildWord::What::Hurt, 2, 6, "Yian Kut-Ku", 2}, {WildWord::What::Came, 3, 15, "Khezu", 1}}).size() == talk_lines(who, nullptr).size() + 2u, "two at most");
        Guild g;
        g.parties.emplace_back();
        g.parties[0].hunt.target = 0;   // a Giadrome, in the Snowy Mountains
        check(!has(talk_lines(who, &g, {{WildWord::What::Hurt, 0, 77, "Giadrome", 1}}), "still hurt"), "not of what the hunters met");
        check(has(talk_lines(who, &g, {{WildWord::What::Hurt, 1, 77, "Giadrome", 1}}), "still hurt"), "but of one elsewhere");
        g.parties[0].hunt.target = -1;
        g.hunters.emplace_back();
        g.hunters[0].last.target = 0;
        g.hunters[0].last.map = 0;
        g.time = 5000;
        check(!has(talk_lines(who, &g, {{WildWord::What::Hurt, 0, 77, "Giadrome", 1}}), "still hurt"), "nor of what they met before their last hunt");
        g.time = 6000;
        check(has(talk_lines(who, &g, {{WildWord::What::Hurt, 0, 77, "Giadrome", 1}}), "still hurt"), "that is long ago");
    }

    std::set<std::string> said;
    const GuildNote quiet = [](const std::string &) {};
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        Guild g;
        guild_found(g, seed, {3, 2, 2, 2});
        for (int step = 0; step < 150; ++step) {
            // More of them go than would by themselves.
            if (step % 25 == 24 && !g.hunters.empty()) guild_lose(g, g.hunters[static_cast<std::size_t>(step) % g.hunters.size()].id, step % 2 == 0 ? Fate::Died : Fate::Invalid, quiet);
            if (step % 40 == 39)
                for (GuildHunter &h : g.hunters)
                    if (h.fate == Fate::None && g.parties[static_cast<std::size_t>(h.party)].state == PartyState::Home && g.parties[static_cast<std::size_t>(h.party)].opening == 0) { h.fate = Fate::Moved; h.hurt_until = g.time + guild::kPacking; break; }
            // Now and then the player is there on a hunt: helps, watches or goes.
            for (GuildParty &p : g.parties)
                if (p.state == PartyState::Out && (seed + static_cast<std::uint32_t>(step)) % 3u == 0u) {
                    p.hunt.beside = 60;
                    p.hunt.helped = seed % 2u == 0u ? 300 : 0;
                    p.hunt.player_here = seed % 4u == 1u;
                    if (seed % 5u == 0u && step % 4 == 0) guild_end(g, p.id, true, "caught", quiet, true);
                }
            guild_pass(g, 300, false, quiet);
            Guild again;
            check(guild_read(guild_write(g), again), "the save is read");
            for (std::size_t k = 0; k < g.hunters.size(); ++k) {
                const GuildHunter &h = g.hunters[k];
                const std::vector<std::string> on = talk_lines(hunter(h, true), &g), off = talk_lines(hunter(h, false), &g);
                check(talk_lines(hunter(h, true), &again) == on, "memories outlast the program");
                check(!on.empty(), "a hunter always has something to say");
                for (const auto *lines : {&on, &off}) for (const std::string &l : *lines) said.insert(l);
                const bool bought = h.set_at >= 0 && g.time - h.set_at < 7200;
                check(has(on, "I love this") == bought && !has(off, "I love"), "only who bought armour and has it on loves it");
                check(has(off, "I've ordered new armor") == bought && !has(on, "I've ordered"), "bought, not yet seen on it: ordered");
                if (bought) check(has(on, std::to_string(h.set_price * 100) + "z"), "the price is the one it paid");
                const bool fresh = h.last.target >= 0 && g.time - h.last.at < 3600;
                if (fresh && !h.last.won) check(!has(on, "We took down") && !has(on, "We won") && !has(on, "is done for") && !has(on, "never had a chance"), "a lost hunt is not told as won");
                if (fresh && h.last.won) check(!has(on, "We lost") && !has(on, "too much for me") && !has(on, "We had to leave") && !has(on, "been carted"), "a won hunt is not told as lost");
                const bool live = has(on, "alive") || has(on, "snor") || has(on, "A capture!") || has(on, "you caught it") || has(on, "captured instead");
                check(live == (fresh && h.last.caught), "caught alive is told by those who were there, and only then");
                if (fresh && h.last.caught) check(!has(on, "brought down") && !has(on, "We took down") && !has(on, "is done for") && !has(on, "wouldn't go down"), "and not as slain");
                check(has(on, "I owe you one") + has(on, "Thank you!") + has(on, "Hunt with us again") <= (fresh && h.last.won && h.last.player == Company::Helped ? 1 : 0), "thanks only for help");
                check(!has(on, "You left us") || (fresh && !h.last.won && h.last.player == Company::Left), "only who was left says so");
                check(has(on, "I'm leaving Pokke") == (h.fate == Fate::Moved), "only who goes says so");
                check(has(on, "first cottage on the lane") == (h.party == 2) && has(on, "live on the top street") == (h.party == 1) && has(on, "by the great bow") == (h.party == 3), "each speaks of its own cottage");
                const auto lost = std::find_if(g.gone.rbegin(), g.gone.rend(), [&](const GuildGone &o) { return o.party == h.party; });
                const bool mourns = has(on, "I keep a seat free") || has(on, "would still be here") || has(on, "would want us");
                check(!mourns || (lost != g.gone.rend() && lost->how == Fate::Died && g.time - lost->at <= guild::kMourned), "only a dead friend is mourned");
                if (h.last.target >= 0) check(h.last.fell <= 3 && h.last.minutes <= 51, "what it remembers makes sense");
            }
            for (const Role r : {Role::Resident, Role::Family, Role::Keeper, Role::Bather, Role::Guest, Role::Cook, Role::Waiter})
                for (int w = 0; w < 6; ++w) {
                    Talker t;
                    t.role = r;
                    t.wares = w;
                    t.soaked = w % 2 == 0;
                    t.lane = w != 1;
                    if (r == Role::Keeper) {   // who sells does not say it may not
                        Talker open = t;
                        open.sells = true;
                        const std::vector<std::string> offers = talk_lines(open, &g);
                        for (const std::string &l : offers) said.insert(l);
                        check(!has(offers, "not allowed") && has(talk_lines(t, &g), "not allowed"), "only a closed stall says it may not sell");
                    }
                    const std::vector<std::string> lines = talk_lines(t, &g);
                    for (const std::string &l : lines) said.insert(l);
                    check(has(lines, "is dead") == (!g.gone.empty() && g.gone.back().how == Fate::Died && g.time - g.gone.back().at <= guild::kMourned), "the village speaks of its dead");
                    const bool hurt = std::any_of(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return guild_laid_up(g, h); });
                    check(has(lines, "is laid up in bed") == hurt, "they speak of a hurt hunter when there is one");
                    for (const GuildParty &p : g.parties)
                        if (p.state == PartyState::Back)
                            check(!has(lines, guild_a(guild_targets()[static_cast<std::size_t>(p.hunt.target)].name) + " in the") ||
                                      std::any_of(g.parties.begin(), g.parties.end(), [&](const GuildParty &q) { return q.id != p.id && q.hunt.target == p.hunt.target; }),
                                  "no one knows before the Elder");
                }
        }
    }
    // What the stalls sell: only what was on offer, in its order, once, and never nothing.
    const std::vector<std::uint16_t> store{163, 7, 11, 153, 21, 22, 144, 145, 148, 149, 137, 82, 83, 77, 42, 57, 154, 151, 96, 1}, trader{43, 162, 164, 22, 175, 48, 230, 327, 24};
    std::vector<std::uint16_t> both = store;
    both.insert(both.end(), trader.begin(), trader.end());
    for (int w = 0; w < 5; ++w) {
        const std::vector<std::uint16_t> alone = stall_stock(w, store), all = stall_stock(w, both);
        check(!alone.empty() && all.size() > alone.size(), "each stall has something, and more when the trader is in");
        check(std::set<std::uint16_t>(all.begin(), all.end()).size() == all.size(), "nothing twice");
        auto from = both.begin();
        for (const std::uint16_t item : all) {
            from = std::find(from, both.end(), item);
            check(from != both.end(), "only what is on offer, in that order");
            check(item != 153 && item != 96 && item != 1 && item != 42, "no whetstones, shot, books or bomb tools at a food stall or among keepsakes");
        }
    }
    check(stall_stock(-1, both).empty() && stall_stock(5, both).empty() && stall_stock(0, {}).empty(), "no wares, no stock");
    Talker lone;
    lone.role = Role::Hunter;
    lone.armour = "Kut-Ku";
    for (const std::string &l : talk_lines(lone, nullptr)) said.insert(l);
    for (int w = -1; w < 6; ++w) {
        Talker keeper;
        keeper.role = Role::Keeper;
        keeper.wares = w;
        said.insert(talk_goodbye(keeper, nullptr, MarketTrade::None));
    }
    // Today's prices: the road that is open, the one that is shut, the trader's sale; only at the stall that has it.
    {
        Guild g;
        g.market.on = g.market.moves = true;
        guild_found(g, 7u, {3, 2, 2, 2});
        Talker keeper;
        keeper.role = Role::Keeper;
        keeper.wares = 0;
        keeper.sells = true;
        const auto at = [&](int stall, std::set<int> cheaper, std::set<int> from, bool sale = false) {
            keeper.stall = stall;
            keeper.shelf = stall == 1;
            g.market.lane = {stall, sale, std::move(cheaper), std::move(from)};
            const std::vector<std::string> lines = talk_lines(keeper, &g);
            for (const std::string &l : lines) said.insert(l);
            return lines;
        };
        for (int stall = 0; stall < 8; ++stall) {
            g.market.ways = {};
            const auto plain = at(stall, {}, {});
            for (std::size_t map = 0; map < market::kMaps; ++map) {
                const std::string where = guild_map_name(static_cast<int>(map));
                const int m = static_cast<int>(map);
                g.market.ways = {};
                g.market.ways[map] = {20, -1, false};
                check(at(stall, {m}, {}).front().find(where) != std::string::npos, "a bargain is said first");
                g.market.ways[map] = {5, -1, false};
                check(at(stall, {m}, {}).front() == plain.front() && at(stall, {m}, {})[1].find(where) != std::string::npos, "a little off: right after the greeting");
                check(at(stall, {}, {m}) == plain, "nothing off a cheap thing, though a hunt was won: not a word");
                // The player's road is said first, however busy another is.
                g.market.ways[map] = {10, -1, true};
                g.market.ways[(map + 1u) % market::kMaps] = {20, -1, false};
                check(at(stall, {m, (m + 1) % 6}, {}).front().find("You cleared the road to the " + where) == 0u && has(at(stall, {m, (m + 1) % 6}, {}), guild_map_name((m + 1) % 6)), "thanks to the player, then the other");
                g.market.ways = {};
                check(at(stall, {}, {m}).front() == plain.front() && has(at(stall, {}, {m}), "No wagon from the " + where + " of late"), "nobody was there");
                for (std::size_t k = 0; k < guild_targets().size(); ++k) {
                    g.market.ways[map] = {0, static_cast<int>(k), false};
                    const auto lines = at(stall, {}, {m});
                    check(lines.front().find(where) != std::string::npos && lines.front().find("lost to " + guild_a(guild_targets()[k].name)) != std::string::npos, "why nothing came");
                }
                g.market.moves = false;
                g.market.ways = {};
                check(at(stall, {}, {m}) == plain, "the control");
                g.market.moves = true;
                g.market.lane.stall = (stall + 1) % 8;
                check(talk_lines(keeper, &g) == plain, "another stall's keeper has not looked");
            }
            const auto sale = at(stall, {}, {0}, true);
            check(sale.front() == plain.front() && sale.size() == plain.size() + 1u, "the sale, after the greeting");
        }
        // At the hunters' stall only the keeper's own things are meant, and the last of a thing has its reason.
        g.market.opened = true;
        g.market.names[700] = "Ceanataur Shell";
        g.market.shown = {700};
        g.market.lots = {{700, g.hunters.front().id, 9, 3, 0}};
        g.market.percent = {{700, 125}};
        g.market.ways[4] = {20, -1, false};
        check(has(at(1, {4}, {}), "My own wares from there") && !has(at(1, {4}, {}), "What comes from there") && has(at(1, {4}, {}), "One Ceanataur Shell left"), "theirs have a price of their own");
        check(!has(at(4, {4}, {}), "Ceanataur Shell left"), "said at that stall only");
        g.market.percent = {{700, 100}};
        check(!has(at(1, {4}, {}), "Ceanataur Shell left"), "and only when it is dearer");
    }
    // The hunters' goods: the keeper and who brought them speak of what is there and what went.
    {
        Guild g;
        g.market.on = true;
        guild_found(g, 7u, {3, 2, 2, 2});
        Talker keeper, seller;
        keeper.role = Role::Keeper;
        keeper.wares = 1;
        keeper.sells = keeper.shelf = true;
        g.market.opened = true;
        const GuildHunter &who = g.hunters.front();
        check(has(talk_lines(keeper, &g), "Not much today"), "nothing there yet");
        for (std::size_t t = 0; t < guild_targets().size(); ++t)
            for (const int map : guild_targets()[t].maps) {
                g.market.names[700] = "Ceanataur Shell";
                g.market.shown = {700};
                g.market.lots = {{700, who.id, static_cast<int>(t) * 3, map, 0}};
                const std::vector<std::string> lines = talk_lines(keeper, &g);
                check(has(lines, who.name + " leaves me") && has(lines, "Ceanataur Shell") && has(lines, guild_map_name(map)), "whose it is, what and from where");
                for (const std::string &l : lines) said.insert(l);
            }
        g.market.shown.clear();
        check(!has(talk_lines(keeper, &g), "Ceanataur Shell"), "no word of what this player does not see");
        g.market.shown = {700};
        Talker other = keeper;
        other.shelf = false;
        check(!has(talk_lines(other, &g), who.name + " leaves me"), "another stall does not speak of it");
        market_sell(g, 700, 1, 7200);
        check(has(talk_lines(keeper, &g), "sold out"), "all gone");
        check(talk_goodbye(keeper, &g, MarketTrade::PlayerBought).find(who.name) == 0u && talk_goodbye(keeper, &g, MarketTrade::None).find(who.name) == std::string::npos, "a word for the hunter only after a sale");
        seller.role = Role::Hunter;
        seller.hunter = who.id;
        check(has(talk_lines(seller, &g), "Ceanataur Shell"), "who sold it says so");
        seller.hunter = g.hunters.back().id;
        check(!has(talk_lines(seller, &g), "Ceanataur Shell"), "and nobody else");
        for (const GuildHunter &h : g.hunters) {
            g.market.sold = {{h.id, 700, 1, 7200, g.time}};
            seller.hunter = h.id;
            for (const std::string &l : talk_lines(seller, &g)) said.insert(l);
            said.insert(talk_goodbye(keeper, &g, MarketTrade::PlayerBought));
        }
        // Their notes: the keeper and who wrote it say the same, as long as the purse holds.
        g.market.names[800] = "KhezuHide-Cream";   // among the longest
        const Guild before = g;
        for (GuildParty &p : g.parties) p.state = PartyState::Home;
        int asking = 0;
        for (GuildHunter &h : g.hunters)
            for (int from = 0; from < 3 * kGuildMonsters; ++from) {
                h.money = 1000;
                h.fate = Fate::None;
                h.set = -1;
                h.parts.fill(0);
                h.parts[static_cast<std::size_t>(from)] = 2;
                if (!guild_saves_for(h, from)) continue;   // sells what it hunts
                ++asking;
                g.market.wants = {{h.id, from, 800, 2, 17850, g.time}};
                seller.hunter = h.id;
                const std::vector<std::string> asks = talk_lines(keeper, &g), own = talk_lines(seller, &g);
                check(has(asks, h.name + " is looking for KhezuHide-Cream and pays 17850z") && has(own, "Got any KhezuHide-Cream?"), "what it looks for, and for how much");
                for (const std::string &l : asks) said.insert(l);
                for (const std::string &l : own) said.insert(l);
                h.money = 0;
                check(!has(talk_lines(keeper, &g), "is looking for"), "not with an empty purse");
                h.money = 1000;
            }
        check(asking > 0, "some do");
        market_buy(g, 800, 2);
        seller.hunter = g.market.got.empty() ? 0 : g.market.got.back().hunter;
        check(has(talk_lines(seller, &g), "KhezuHide-Cream") && !has(talk_lines(keeper, &g), "is looking for"), "it has it, and asks no more");
        for (const GuildHunter &h : g.hunters) {
            g.market.got = {{h.id, 800, 1, 17850, g.time}};
            seller.hunter = h.id;
            for (const std::string &l : talk_lines(seller, &g)) said.insert(l);
            said.insert(talk_goodbye(keeper, &g, MarketTrade::PlayerSold));
            check(talk_goodbye(keeper, &g, MarketTrade::PlayerSold).find(h.name) == 0u, "a word for who gets it");
        }
        g = before;
        // What they sell each other, and what the player left there.
        g.market.names[800] = "KhezuHide-Cream";
        g.market.lots.clear();
        for (GuildHunter &h : g.hunters)
            for (const int seller_id : {0, g.hunters.front().id, g.hunters.back().id}) {
                if (seller_id == h.id) continue;
                h.set_at = -1;
                g.market.deals = {{h.id, seller_id, 800, 9800, g.time}};
                g.market.names[800] = "Iodrome Hide";
                seller.hunter = h.id;
                check(has(talk_lines(seller, &g), "I found an Iodrome Hide at") && has(talk_lines(keeper, &g), "took an Iodrome Hide"), "an, before a vowel");
                g.market.names[800] = "KhezuHide-Cream";
                seller.hunter = h.id;
                const std::vector<std::string> own = talk_lines(seller, &g), says = talk_lines(keeper, &g);
                check(has(own, "I found a KhezuHide-Cream") && has(says, h.name + " was here and took a KhezuHide-Cream"), "who bought it says so");
                check(has(says, "9800z") == (seller_id != 0) && has(says, "One of yours") == (seller_id == 0), "and whose it was");
                for (const std::string &l : own) said.insert(l);
                for (const std::string &l : says) said.insert(l);
                if (seller_id != 0) {
                    seller.hunter = seller_id;
                    const std::vector<std::string> sold = talk_lines(seller, &g);
                    check(has(sold, h.name + " bought my KhezuHide-Cream"), "as does who sold it");
                    for (const std::string &l : sold) said.insert(l);
                }
                g.time += market::kThanked;
                check(!has(talk_lines(keeper, &g), "was here and took"), "not for ever");
                g.time -= market::kThanked;
            }
        g.market.deals.clear();
        g.market.lots = {{800, 0, 3, 0, g.time}};
        g.market.shown = {800};
        check(has(talk_lines(keeper, &g), "That KhezuHide-Cream you sold me?") && !has(talk_lines(keeper, &g), "carved it off"), "the player's own");
        check(talk_lines(keeper, &g).size() > 2u && talk_lines(keeper, &g)[market_notes(g).empty() ? 0 : 1].find("you sold me?") != std::string::npos, "told before the rumours");
        for (const std::string &l : talk_lines(keeper, &g)) said.insert(l);
        said.insert(talk_goodbye(keeper, &g, MarketTrade::PlayerLeft));
        g.time += 100000;
        for (GuildHunter &h : g.hunters) {
            for (GuildParty &p : g.parties) if (p.id == h.party) { p.state = PartyState::Home; h.guild_paid = p.hunt.started = g.time - 600; }
            seller.hunter = h.id;
            check(has(talk_lines(seller, &g), "Guild paid the rest") || has(talk_lines(seller, &g), "Guild helps out"), "whom the Guild helped says so");
            for (const std::string &l : talk_lines(seller, &g)) said.insert(l);
            h.guild_paid = g.time - 60000;
            check(!has(talk_lines(seller, &g), "Guild helps out") && !has(talk_lines(seller, &g), "Guild paid"), "not of an old hunt");
        }
        g = before;
        g.time += market::kThanked;
        seller.hunter = g.hunters.back().id;
        check(!has(talk_lines(seller, &g), "Ceanataur Shell"), "for a while only");
    }
    for (const std::string &l : said) fits(l);
    if (argc > 1) for (const std::string &l : said) std::printf("%s\n", l.c_str());
    std::printf("%zu different lines\n", said.size());
    return 0;
}
