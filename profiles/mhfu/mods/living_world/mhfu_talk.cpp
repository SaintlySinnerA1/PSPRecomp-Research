// What people say. See mhfu_talk.hpp.

#include "mhfu_talk.hpp"

#include <algorithm>
#include <sstream>

namespace mhfu {
namespace {

using namespace guild;
using Role = Talker::Role;

std::string number(long long n) {
    static const char *const words[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve"};
    return n >= 0 && n < 13 ? words[n] : std::to_string(n);
}
std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
std::string monster(int target) { return guild_targets()[static_cast<std::size_t>(target)].name; }
// The guild counts in small coin; people speak of zenny.
std::string zenny(int money) { return std::to_string(money * 100) + "z"; }

// Party mates have each their own way of putting it.
template <std::size_t N>
std::string one_of(const GuildHunter &h, const std::string (&ways)[N]) { return ways[static_cast<std::size_t>(h.id) % N]; }

int party_size(const Guild &g, int party) {
    int n = 0;
    for (const GuildHunter &h : g.hunters) n += h.party == party ? 1 : 0;
    return n;
}

// The last thing of its own the player bought of late, null none.
const MarketSale *sale_of(const Guild &g, int hunter) {
    for (auto s = g.market.sold.rbegin(); s != g.market.sold.rend(); ++s) if (s->hunter == hunter && g.time - s->time < market::kThanked) return &*s;
    return nullptr;
}
std::string thing(const Guild &g, int item) {
    const auto name = g.market.names.find(item);
    return name == g.market.names.end() ? "" : name->second;
}
std::string hunter_called(const Guild &g, int id) {
    for (const GuildHunter &h : g.hunters) if (h.id == id) return h.name;
    return "";
}
bool of_theirs(const GuildPack &p, int hunter) { return std::find(p.who.begin(), p.who.end(), hunter) != p.who.end(); }
// Who of those hunters did not live to see it come home, "" nobody.
std::string pack_mourned(const Guild &g, const GuildPack &p) {
    for (const GuildGone &o : g.gone) if (o.how == Fate::Died && o.at >= p.at && o.at <= std::max(p.home, p.told) && of_theirs(p, o.id)) return o.name;
    return "";
}
// A piece out of that pack, on the counter; null none.
const MarketLot *pack_piece(const Guild &g, const GuildPack &p) {
    if (!p.laid) return nullptr;
    for (const MarketLot &l : g.market.lots) if (market_of_a_pack(l) && l.map == p.map && of_theirs(p, l.hunter) && g.market.shown.count(l.item) != 0u) return &l;
    return nullptr;
}

void pack_lines(std::vector<std::string> &out, const Guild &g, const GuildHunter &h) {
    // The one that lies there, and the newest the player brought home.
    const GuildPack *lies = nullptr, *home = nullptr;
    for (const GuildPack &p : g.packs.all) {
        if (p.told == 0 || !of_theirs(p, h.id)) continue;
        if (p.home == 0) lies = &p;
        else if (pack_spoken_of(g, p) && (home == nullptr || p.home >= home->home)) home = &p;
    }
    if (lies != nullptr) {
        const std::string where = pack_place_name(*lies);
        if (home != nullptr) out.push_back(lies->at > home->at ? "You brought our pack home, and now we've left another in the " + where + "!" : "You brought our pack home! One more of ours still lies in the " + where + ".");
        else
            out.push_back(one_of(h, {"We had to leave our pack in the " + where + ". If you find it, take what you need!", "Our pack still lies in the " + where + ". Going there? Then help yourself to some of it!",
                                     "Carted, and no pack! It's in the " + where + ". Whoever brings it home may keep some."}));
    } else if (home != nullptr) {
        const std::string lost = pack_mourned(g, *home);
        if (!lost.empty()) out.push_back("You brought our pack home. " + lost + " would have thanked you too.");
        else if (h.id % 3 == 0 && pack_piece(g, *home) != nullptr) out.push_back("You found our pack! Keep what you took. The rest is at the stall by the bridge.");
        else out.push_back(one_of(h, {"Our pack! I thought I'd never see it again. Keep what you took. You've earned it.", "You carried our pack all the way home? Thank you! I owe you a drink."}));
    }
}

// What the keeper has to say of the hunters' goods; how many of the lines are news.
std::size_t shelf_lines(std::vector<std::string> &out, const Guild &g) {
    const Market &m = g.market;
    std::vector<std::string> notes;
    for (const MarketWant &w : market_notes(g))
        if (const std::string who = hunter_called(g, w.hunter), what = thing(g, w.item); !who.empty() && !what.empty())
            notes.push_back(who + " is looking for " + what + " and pays " + std::to_string(w.each) + "z for one. Sell it to me, I'll pass it on.");
    if (!notes.empty()) out.push_back(notes.front());
    if (!m.deals.empty() && g.time - m.deals.back().time < market::kThanked) {
        const MarketDeal &d = m.deals.back();
        if (const std::string who = hunter_called(g, d.buyer), what = thing(g, d.item); !who.empty() && !what.empty())
            out.push_back(who + " was here and took " + guild_a(what) + (d.seller == 0 ? ". One of yours, I think! It's for a set of armor." : " for " + std::to_string(d.zenny) + "z. It's for a set of armor."));
    }
    if (const auto yours = std::find_if(m.lots.rbegin(), m.lots.rend(), [&](const MarketLot &l) { return l.hunter == 0 && m.shown.count(l.item) != 0u; }); yours != m.lots.rend())
        if (const std::string what = thing(g, yours->item); !what.empty()) out.push_back("That " + what + " you sold me? It's on the counter. Somebody will be glad of it.");
    bool told = false;   // of one that came home
    for (const GuildPack &p : g.packs.all) {
        if (p.home == 0 && p.told != 0) out.push_back("The hunters had to leave a pack in the " + std::string(guild_map_name(p.map)) + ". Whoever finds it may have some of it, they say.");
        const MarketLot *l = !told && pack_spoken_of(g, p) ? pack_piece(g, p) : nullptr;
        if (const std::string who = l != nullptr ? hunter_called(g, l->hunter) : "", what = l != nullptr ? thing(g, l->item) : ""; !who.empty() && !what.empty()) {
            out.push_back("You brought the hunters' pack home! " + who + " asked me to sell the rest of it.");
            out.push_back("That " + what + "? It was in the pack you brought home. Every zenny goes to " + who + ".");
            told = true;
        }
    }
    const std::size_t news = out.size();
    if (!notes.empty()) out.insert(out.end(), notes.begin() + 1, notes.end());
    const auto newest = std::find_if(m.lots.rbegin(), m.lots.rend(), [&](const MarketLot &l) { return l.from >= 0 && l.hunter != 0 && m.shown.count(l.item) != 0u; });
    if (newest != m.lots.rend()) {
        const std::string who = hunter_called(g, newest->hunter), what = thing(g, newest->item);
        if (!who.empty()) out.push_back(who + " leaves me a thing or two after a hunt. Every zenny goes to the hunter.");
        if (!who.empty() && !what.empty()) out.push_back("That " + what + "? " + who + " carved it off " + guild_a(monster(newest->from / 3)) + " in the " + guild_map_name(newest->map) + ".");
    } else if (m.lots.empty() && !m.sold.empty()) out.push_back("The hunters' things are sold out! Once they win again, they'll bring me more.");
    else if (m.opened) out.push_back("The hunters bring me what they can spare. Not much today, I'm afraid.");
    return news;
}

// What the keeper asks the player for, and its thanks (mhfu_errand.hpp).
void errand_lines(std::vector<std::string> &out, const Talker &t, const Guild &g) {
    if (!t.sells || t.stall < 0) return;
    if (const Errand &o = g.errands.open; g.errands.on && o.stall == t.stall)
        if (const ErrandGood *e = errand_good(o.item, o.wares); e != nullptr) {
            const std::string where = guild_map_name(o.map), price = std::to_string(o.each) + "z";
            const std::string count = number(o.left) + (o.left == 1 ? " more " : " ") + (o.left == 1 ? e->one : e->many);
            if (o.left < o.asked) out.push_back("Thank you! Only " + number(o.left) + " more " + (o.left == 1 ? e->one : e->many) + ", and I'm all set. It's still " + price + " for each.");
            else out.push_back((g.market.ways[static_cast<std::size_t>(o.map)].off > 0 ? "A wagon came from the " + where + ", but " : "No wagon from the " + where + ", and ") + e->why + ". Bring me " + count + "? I pay " + price + " for each!");
            out.push_back(e->pick ? "You'll need a pickaxe in the " + where + ". And sell it here, to me. The store won't pay you half as much!"
                                  : "Have a good look around in the " + where + ". And sell it here, to me. The store won't pay you half as much!");
        }
    if (const ErrandDone *d = errand_thanks(g, t.stall); d != nullptr)
        if (const ErrandGood *e = errand_good(d->item, t.wares); e != nullptr)
            out.push_back("Those " + std::string(e->many) + " came just in time! For you my own wares are a little cheaper today.");
}

// Why today's prices are what they are, where the stall has something of it. first: what is
// worth hearing before all else; more: the rest. Eight keepers do not all say it alike.
void price_lines(std::vector<std::string> &first, std::vector<std::string> &more, const Talker &t, const Guild &g) {
    const MarketLane &here = g.market.lane;
    const auto way = [&](int map) -> const MarketWay & { return g.market.ways[static_cast<std::size_t>(map)]; };
    const auto say = [&](const std::string (&ways)[3]) { return ways[static_cast<std::size_t>(t.stall) % 3u]; };
    // At the hunters' stall their goods lie on top, at prices of their own.
    const std::string what = t.shelf ? "My own wares from there are" : "What comes from there is";
    int best = -1, shut = -1, quiet = -1;
    for (const int map : here.cheaper) {
        if (way(map).player) first.push_back("You cleared the road to the " + std::string(guild_map_name(map)) + "! " + what + " cheaper now, thanks to you.");
        else if (best < 0 || way(map).off > way(best).off) best = map;
    }
    for (const int map : here.from) {
        if (way(map).off != 0) continue;
        if (way(map).lost_to >= 0) shut = shut < 0 ? map : shut;
        else quiet = quiet < 0 ? map : quiet;
    }
    if (best >= 0) {
        const std::string where = guild_map_name(best);
        if (way(best).off >= 20) first.push_back(say({"One wagon after another from the " + where + "! " + what + " a real bargain today.",
                                                      "The hunters keep the road to the " + where + " clear. " + what + " as cheap as it gets!",
                                                      "Look at all this from the " + where + "! " + what + " a fifth cheaper today."}));
        else more.push_back(say({"The hunters won in the " + where + ", so a wagon got through. " + what + " a little cheaper.",
                                 "There was a wagon from the " + where + ", thanks to our hunters. " + what + " a bit cheaper.",
                                 "Good news from the " + where + ", and a wagon right behind it! " + what + " cheaper today."}));
    }
    if (here.sale) more.push_back(say({"The trader has her sale today, so I go along with her price. I can't let her have all the customers!",
                                       "Half price at the trader's, half price here. Whatever she has on sale, I do too.",
                                       "Sale day! What the trader sells for half, I sell for half."}));
    if (shut >= 0) {
        const std::string where = guild_map_name(shut), who = guild_a(monster(way(shut).lost_to));
        first.push_back(say({"No wagon from the " + where + ". The hunters lost to " + who + " there, so I can't go any lower.",
                             "The road from the " + where + " is shut. Our hunters lost to " + who + " there. Maybe you could try?",
                             "Nothing came from the " + where + ". The hunters lost to " + who + " there, and no driver dares to go."}));
    } else if (best < 0 && first.empty() && !here.sale && g.market.moves && quiet >= 0)
        more.push_back("No wagon from the " + std::string(guild_map_name(quiet)) + " of late. " + what + (t.shelf ? " at their usual price." : " at its usual price."));
    // Why the last one of a thing is dearer.
    if (t.shelf) for (const auto &[item, percent] : g.market.percent)
        if (percent > 100 && market_left(g, item) == 1 && g.market.shown.count(item) != 0u && g.market.names.count(item) != 0u) {
            more.push_back("One " + g.market.names.at(item) + " left, and a hunter needs it for armor. So it costs a little more.");
            break;
        }
}

bool thanked(const Guild &g) { return g.asks.done.target >= 0 && g.asks.theirs && g.time - g.asks.done.at < asking::kThanked; }
void hunter_lines(std::vector<std::string> &out, const Talker &t, const Guild &g, const GuildHunter &h) {
    const GuildParty *p = nullptr;
    for (const GuildParty &q : g.parties) if (q.id == h.party) p = &q;
    if (p == nullptr) return;
    const GuildMemory &last = h.last;
    const bool hunted = last.target >= 0, fresh = hunted && g.time - last.at < 3600;
    const std::string name = hunted ? monster(last.target) : "", where = hunted ? guild_place(last) : "";
    if (p->state == PartyState::Back && fresh)
        out.push_back(p->won ? one_of(h, {"We're just back, and with good news! The Elder should hear it first, though.", "Phew, home at last! Let us see the Elder first, then I'll tell you everything."})
                             : one_of(h, {"We're just back. It... didn't go well. The Elder should hear it first.", "Not now, please. We have to tell the Elder that we failed."}));
    // Its party lost to that one and asked for help. It may have been on another hunt since.
    const auto asked = [&](int party, long long at) { return h.party == party && p->state != PartyState::Back && h.came <= at; };
    if (const AskLoss &o = g.asks.open; g.asks.shown && asked(o.party, o.at))
        out.push_back(one_of(h, {"We couldn't beat that " + monster(o.target) + ". Our request is on the Elder's list. Would you?", "The Elder has our request, for that " + monster(o.target) + " in the " + guild_map_name(o.map) + ". You'd do us a big favor!"}));
    const AskDone &d = g.asks.done;
    const bool that_one = hunted && !last.won && last.target == d.target && last.map == d.map;
    const bool thanks = thanked(g) && asked(d.party, d.at) && !(that_one && last.at > d.at);
    if (thanks) out.push_back(one_of(h, {"You did it! That " + monster(d.target) + " won't send anybody home any more. Thank you!", "So it was you who brought down that " + monster(d.target) + "? We owe you one!"}));
    pack_lines(out, g, h);
    // The player bought what it brought home.
    if (const MarketSale *s = sale_of(g, h.id))
        if (const std::string what = thing(g, s->item); !what.empty())
            out.push_back(one_of(h, {"You bought my " + what + "? Every zenny goes into my gear. Thank you!", "So it was you who took that " + what + ". Use it well, will you?", "My " + what + " is sold! That's one step closer to better armor."}));
    // What the player sold it, and what it still looks for.
    for (auto s = g.market.got.rbegin(); s != g.market.got.rend(); ++s)
        if (s->hunter == h.id && g.time - s->time < market::kThanked && h.set_at < s->time && !thing(g, s->item).empty()) {   // until it is made
            out.push_back(one_of(h, {"That " + thing(g, s->item) + " you sold me is at the smith's already. My new armor is coming along!", "You had just the " + thing(g, s->item) + " I needed! The smith is happy, and so am I."}));
            break;
        }
    // What they sell each other.
    for (auto d = g.market.deals.rbegin(); d != g.market.deals.rend(); ++d) {
        const std::string what = thing(g, d->item);
        if (g.time - d->time >= market::kThanked || what.empty()) continue;
        if (d->buyer == h.id && h.set_at < d->time) {   // until it is made
            const std::string from = hunter_called(g, d->seller);
            out.push_back("I found " + guild_a(what) + " at the stall by the bridge! " + (d->seller == 0 ? "Somebody must have sold it there. Lucky me!" : from.empty() ? "Just what my armor needs." : "It was " + from + "'s. Just what my armor needs."));
            break;
        }
        if (const std::string who = hunter_called(g, d->buyer); d->seller == h.id && !who.empty()) {
            out.push_back(who + " bought my " + what + " at the stall. Good to know where it goes!");
            break;
        }
    }
    // It could not pay for all it took along, on the hunt it is back from.
    if (h.guild_paid >= 0 && h.guild_paid == p->hunt.started && p->state != PartyState::Out && g.time - h.guild_paid < 7200)
        out.push_back(one_of(h, {"My zenny didn't stretch to everything for the last hunt. The Guild paid the rest. I'll make it up to them!", "I came up short before the last hunt. Good thing the Guild helps out with supplies."}));
    for (const MarketWant &w : market_notes(g))
        if (w.hunter == h.id && !thing(g, w.item).empty())
            out.push_back(std::string("I'm saving up for ") + guild_targets()[static_cast<std::size_t>(w.from / 3)].armour + " armor. Got any " + thing(g, w.item) + "? Leave it at the stall by the bridge, I pay double!");
    // The player was there.
    if (fresh && last.caught)
        out.push_back(one_of(h, {"You caught that " + name + " alive! We softened it up for you, eh?", "A whiff of that bomb and the " + name + " was snoring! Teach me that some time.", "A capture! And I was ready to swing again. That was your " + name + ", friend."}));
    else if (fresh && last.player == Company::Helped)
        out.push_back(last.won ? one_of(h, {"It's you! You fought beside us against that " + name + ". Thank you!", "That " + name + " had its eyes on me, and there you were. I owe you one!", "You hit that " + name + " hard! Hunt with us again, okay?"})
                               : one_of(h, {"You did what you could against that " + name + ". So did we. Next time!", "Even with your help that " + name + " was too strong. Thanks all the same."}));
    else if (fresh && last.player == Company::Watched)
        out.push_back(last.won ? one_of(h, {"You were there! Did you see how we brought down that " + name + "?", "You just stood and watched us fight that " + name + ". Did you like the show?"})
                               : one_of(h, {"You saw that " + name + " beat us. You could have lent a hand, you know.", "Why did you only watch? That " + name + " was all over us..."}));
    else if (fresh && last.player == Company::Left)
        out.push_back(last.won ? one_of(h, {"Where did you run off to? You missed how that " + name + " fell!", "One moment you were there, then you were gone. We got the " + name + " anyway."})
                               : one_of(h, {"You left us alone with that " + name + ". I had hoped you'd stay.", "I saw you leave. That " + name + " was still standing, and we weren't."}));
    // The hunt it came home from.
    if (fresh && last.caught) {
        if (last.fell > 0) out.push_back("The " + name + " sent me back to camp before you caught it. Sleep tight, you brute!");
        else out.push_back(one_of(h, {"They took the " + name + " from the " + where + " alive. It snored the whole way, I bet.", "We went to the " + where + " to slay " + guild_a(name) + ", and it was captured instead. Fine by me!"}));
    } else if (fresh && last.won) {
        if (last.fell > 1) out.push_back("That " + name + " sent me back to camp " + number(last.fell) + " times. But who's standing here now? Me!");
        else if (last.fell == 1) out.push_back("The " + name + " got me once. I woke up in camp and ran all the way back. We won!");
        else if (last.minutes <= 10) out.push_back(one_of(h, {capital(number(last.minutes)) + " minutes! That's all the " + name + " lasted. You should have seen it!", "Was that really " + guild_a(name) + "? It was over so fast, I hardly broke a sweat."}));
        else if (last.minutes >= 25) out.push_back(one_of(h, {"That " + name + " just wouldn't go down. " + std::to_string(last.minutes) + " minutes! My arms still hurt.", "We chased that " + name + " all over the " + where + ". I need a nap."}));
        else out.push_back(one_of(h, {"We took down " + guild_a(name) + " in the " + where + ". What a hunt!", "The " + name + " is done for! And not a scratch on me. Well, not many.", "You should have seen us in the " + where + "! That " + name + " never had a chance."}));
    } else if (fresh && !(thanks && that_one)) {   // no "we'll be back for it" after that
        if (last.fell > 0) out.push_back(one_of(h, {"The " + name + " was too much for me. All I remember is the cart. We'll be back for it.", "Ever been carted? It's a bumpy ride. That " + name + " is going to pay for it."}));
        else if (last.minutes * 60 >= kTimeLimit - 60) out.push_back("Fifty minutes, and that " + name + " still got away. I don't want to talk about it.");
        else out.push_back(one_of(h, {"We lost to " + guild_a(name) + " in the " + where + ". I should have watched my friends' backs.", "We had to leave the " + name + " in the " + where + ". Next time we'll bring traps."}));
    }
    // Who is no more among them, and who is new.
    for (const GuildHunter &o : g.hunters)
        if (o.party == h.party && o.id != h.id && (o.fate == Fate::Died || o.fate == Fate::Invalid))
            out.push_back(o.fate == Fate::Died ? o.name + " didn't make it back. I... The Elder has to hear it from us." : o.name + " is hurt badly. The doctor says no more hunting. Ever.");
    if (h.fate == Fate::Moved) out.push_back("I'm leaving Pokke soon. A bigger town, bigger monsters! I'll miss the snow, though.");
    for (auto it = g.gone.rbegin(); it != g.gone.rend(); ++it) {
        if (it->party != h.party || g.time - it->at > kMourned || (h.came >= 0 && h.came > it->at)) continue;
        if (it->how == Fate::Died) out.push_back(one_of(h, {"I keep a seat free for " + it->name + ". Silly, isn't it?", "If only I had been faster, " + it->name + " would still be here.", it->name + " would want us to go on hunting. So we do."}));
        else if (it->how == Fate::Invalid) out.push_back(it->name + " can't hunt any more. We still talk about the old hunts every night.");
        else out.push_back(it->name + " left for a bigger town. I hope there will be letters.");
        break;
    }
    if (h.came >= 0 && g.time - h.came < kMourned) {
        out.push_back(one_of(h, {"I'm " + h.name + ". I'm new here! Fame and fortune are up in those mountains, they say.", "I only just came to Pokke. Is it always this cold?", "My first village as a hunter! The name's " + h.name + ". Remember it!"}));
    } else
        for (const GuildHunter &o : g.hunters)
            if (o.party == h.party && o.id != h.id && o.came >= 0 && g.time - o.came < kMourned && o.came > h.came) {
                out.push_back("We have a new one with us, " + o.name + ". Reminds me of my own first hunt.");
                break;
            }
    for (const GuildHunter &o : g.hunters)
        if (o.party == h.party && o.id != h.id && guild_laid_up(g, o) && o.last.target >= 0) {
            out.push_back(o.name + " is still in bed. That " + monster(o.last.target) + " hit hard. I bring soup every day.");
            break;
        }
    if (guild_fit(g, h) && !guild_laid_up(g, h) && h.hurt_until > 0 && g.time - h.hurt_until < 1800) out.push_back("I'm finally out of bed! No more lying around. Let's hunt something!");
    // What it bought. New armour is only shown, and spoken of so, after a load.
    if (h.set_at >= 0 && g.time - h.set_at < 7200) {
        const bool on = t.gear == h.armour && t.look == h.look;
        const std::string set = on && !t.armour.empty() ? "this " + t.armour + " set" : "my new armor";
        if (!on) out.push_back("I've ordered new armor! The smith wanted " + zenny(h.set_price) + ". I can't wait to try it on.");
        else {
            static const char *const ends[] = {" The smith had it done in no time. Cost me ", " The smith said a week, and then hurried. Had to pay ", " I'm broke now, but look at it! It was "};
            const std::size_t k = static_cast<std::size_t>(h.id + h.armour) % 3u;
            out.push_back("I love " + set + "!" + ends[k] + zenny(h.set_price) + (k == 1u ? " for it." : "."));
        }
    }
    if (h.weapon_at >= 0 && g.time - h.weapon_at < 7200) out.push_back("See my new weapon? " + capital(zenny(h.weapon_price)) + ", and worth every zenny.");
    const int turn = h.id % 3;   // these not from each of them
    if (hunted && turn != 1) out.push_back(guild_targets()[static_cast<std::size_t>(last.target)].advice);
    // What it wants.
    const int next = guild_price(h);
    if (h.money < next && h.set_at < 0 && h.weapon_at < 0) out.push_back("I'm saving up for better gear. Only " + zenny(next - h.money) + " to go!");
    if (h.won + h.lost == 0) out.push_back("We haven't been on a hunt together yet. Is it that obvious?");
    else if (h.won + h.lost >= 3) {
        const std::string tally = capital(number(h.won)) + (h.won == 1 ? " hunt won, " : " hunts won, ") + (h.lost == 0 ? "none" : number(h.lost)) + " lost. ";
        out.push_back(tally + (h.won >= 3 * h.lost ? "Not bad, eh?" : h.won >= h.lost ? "I'm getting better at this." : "Don't tell anyone, okay?"));
    }
    if (turn != 0 && p->state == PartyState::Home && party_size(g, h.party) > 1) out.push_back("We'll be off again soon. Someone still has to pack the potions.");
    if (t.cottage == 1) out.push_back("The first cottage on the lane is ours. Come by any time, but knock the snow off your boots!");
    else if (t.cottage == 2) out.push_back("We live on the top street now. It's a long way up after a hunt, but what a view!");
    else if (t.cottage == 3) out.push_back("The cottage by the great bow is ours. If anything comes over that wall, we hear it first.");
    if (t.lane && turn != 2) out.push_back("After a hunt there's nothing like the springs down the lane. Every bruise just melts away.");
}

// What the village has heard of the hunters. Only what is true, and only
// what the Elder has been told.
void rumours(std::vector<std::string> &out, const Guild &g, int stall) {   // the speaker's own, -1 none
    if (const AskLoss &l = g.asks.open; g.asks.shown)
        out.push_back("The hunters left a request with the Elder: that " + monster(l.target) + " in the " + guild_map_name(l.map) + ". Will you go?");
    if (const AskDone &d = g.asks.done; thanked(g))
        out.push_back("You brought down that " + monster(d.target) + " in the " + guild_map_name(d.map) + "! The hunters can't stop talking about it.");
    if (const Errand &o = g.errands.open; g.errands.on && o.stall >= 0 && o.stall != stall)
        if (const ErrandGood *e = errand_good(o.item, o.wares); e != nullptr)
            out.push_back(capital(errand_stall(o.stall)) + " needs " + e->many + " from the " + guild_map_name(o.map) + ". Are you going that way?");
    if (!g.gone.empty() && g.time - g.gone.back().at <= kMourned) {
        const GuildGone &o = g.gone.back();
        const std::string beast = o.target >= 0 ? monster(o.target) : "monster";
        if (o.how == Fate::Died) out.push_back("Have you heard? " + o.name + " is dead. " + capital(guild_a(beast)) + ". The whole village is so quiet.");
        else if (o.how == Fate::Invalid) out.push_back(o.name + " will never hunt again. Our old village hunter knows how that feels.");
        else out.push_back(o.name + " has left us for a bigger town. They all start small here, you know.");
    }
    for (const GuildHunter &h : g.hunters)
        if (h.came >= 0 && g.time - h.came < kMourned) {
            out.push_back("There's a new hunter in the village, " + h.name + ". Be kind, will you?");
            break;
        }
    for (const GuildParty &p : g.parties) {
        const int size = party_size(g, p.id);
        if (p.hunt.target < 0 || size == 0) continue;
        const std::string name = monster(p.hunt.target), where = guild_map_name(guild_hunt_map(p.hunt));
        if (p.state == PartyState::Out) {
            int went = 0;
            for (const GuildHunter &h : g.hunters) went += h.party == p.id && h.along ? 1 : 0;
            out.push_back((went == 1 ? "One hunter" : capital(number(went)) + " hunters") + " went to the " + where + " after " + guild_a(name) + ". I hope they come back.");
        } else if (p.state == PartyState::Home && g.time - p.hunt.started < 5400) {
            if (p.caught) out.push_back("A live " + name + "! They say you caught it in the " + where + " with our hunters. Is that true?");
            else if (p.won && guild_company(p.hunt) == Company::Helped) out.push_back("The hunters say you helped them with that " + name + ". Pokke is lucky to have you!");
            else if (p.won) out.push_back("Did you hear? Our hunters brought down " + guild_a(name) + " in the " + where + "!");
            else if (!(g.asks.shown && g.asks.open.target == p.hunt.target && g.asks.open.map == guild_hunt_map(p.hunt)) &&   // said above
                     !(thanked(g) && g.asks.done.target == p.hunt.target && g.asks.done.map == guild_hunt_map(p.hunt) && p.hunt.started < g.asks.done.at)) out.push_back("The hunters came back from the " + where + " without the " + name + ". Be nice to them.");
        }
    }
    bool brought = false;
    for (const GuildPack &p : g.packs.all) {
        const auto gone = [&](int id) { return std::none_of(g.hunters.begin(), g.hunters.end(), [&](const GuildHunter &h) { return h.id == id; }); };
        if (p.home == 0 && p.told != 0)
            out.push_back(std::none_of(p.who.begin(), p.who.end(), gone) ? "They say the hunters left a pack in the " + std::string(guild_map_name(p.map)) + ". At least they came home themselves."
                                                                         : "The hunters lost a pack in the " + std::string(guild_map_name(p.map)) + ". All that work, and nothing to show for it!");
        else if (!brought && pack_spoken_of(g, p)) {
            out.push_back("You brought the hunters' pack home, didn't you? That was kind of you.");
            brought = true;
        }
    }
    for (const GuildHunter &h : g.hunters)
        if (guild_laid_up(g, h) && h.last.target >= 0) {
            out.push_back(h.name + " the hunter is laid up in bed. " + capital(guild_a(monster(h.last.target))) + ", they say.");
            break;
        }
}

// The monsters themselves, the two newest things known. Nothing of one the village's hunters
// are after or have met there of late: that is told above, and may be another animal.
void wild_lines(std::vector<std::string> &out, const Guild *g, const std::vector<WildWord> &wild) {
    int said = 0;
    for (const WildWord &w : wild) {
        const auto same = [&](int target, int map) { return target >= 0 && map == w.map && guild_targets()[static_cast<std::size_t>(target)].kind == w.kind; };
        if (g != nullptr && (std::any_of(g->parties.begin(), g->parties.end(), [&](const GuildParty &p) { return p.hunt.target >= 0 && same(p.hunt.target, guild_hunt_map(p.hunt)); }) ||
                             std::any_of(g->hunters.begin(), g->hunters.end(), [&](const GuildHunter &h) { return h.last.target >= 0 && g->time - h.last.at < 5400 && same(h.last.target, h.last.map); }) ||
                             (g->asks.shown && same(g->asks.open.target, g->asks.open.map)) || (thanked(*g) && same(g->asks.done.target, g->asks.done.map)))) continue;
        const std::string where = guild_map_name(w.map);
        if (w.what == WildWord::What::Gone) out.push_back("It's so quiet in the " + where + " without that " + w.name + ". Another one will come. They always do.");
        else if (w.what == WildWord::What::Came) out.push_back("Be careful in the " + where + "! They say another " + w.name + " has moved in.");
        else out.push_back("That " + w.name + " in the " + where + " is still hurt, they say. It won't be for long.");
        if (++said == 2) break;
    }
}

}  // namespace

namespace {
std::vector<std::string> all_lines(const Talker &t, const Guild *g, const std::vector<WildWord> &wild) {
    std::vector<std::string> out;
    std::size_t news = 0u;   // of the counter
    if (t.role == Role::Hunter) {
        if (g != nullptr) for (const GuildHunter &h : g->hunters) if (h.id == t.hunter) hunter_lines(out, t, *g, h);
        if (out.empty()) {
            if (!t.armour.empty()) out.push_back("Admiring my " + t.armour + " set? Go on, look closer!");
            out.push_back("You're the hunter with the house here, right? Nice place, Pokke.");
            out.push_back("Hot Drinks! I always forget the Hot Drinks...");
        }
        return out;
    }
    switch (t.role) {
    case Role::Keeper:
        if (t.wares == 3) out.push_back("Hot spring eggs! Simmered slowly in the spring's own steam. The bathers love them.");
        else if (t.wares == 4) out.push_back("Cold milk! Hand on your hip, head back, and all in one go. That's how you do it after a bath.");
        else if (t.wares == 5) out.push_back("Mind the sparks! The old smithy was full to the roof, so they gave me a fire of my own.");
        else if (t.wares == 1) out.push_back("Keepsakes from Pokke! The little figures are carved by hand. No two are alike.");
        else out.push_back("Steam, snow, and something hot to eat. Can you think of anything better?");
        if (t.shelf && g != nullptr && g->market.on) {
            std::vector<std::string> goods;
            news = shelf_lines(goods, *g);
            out.insert(out.begin(), goods.begin(), goods.end());
        }
        if (g != nullptr) {
            std::vector<std::string> asked;
            errand_lines(asked, t, *g);
            out.insert(out.begin(), asked.begin(), asked.end());
            news += asked.size();
        }
        if (t.sells && g != nullptr && g->market.lane.stall == t.stall && t.stall >= 0) {
            std::vector<std::string> first, more;
            price_lines(first, more, t, *g);
            // The rest after the stall's own greeting, or the counter's news; the village's talk comes after that.
            const std::size_t rest = std::max<std::size_t>(news, 1u);
            out.insert(out.begin() + static_cast<std::ptrdiff_t>(rest), more.begin(), more.end());
            out.insert(out.begin() + static_cast<std::ptrdiff_t>(news), first.begin(), first.end());
            news = more.empty() ? news + first.size() : rest + first.size() + more.size();
        }
        if (!t.sells) out.push_back("Sorry, I'm not allowed to sell to hunters yet. Guild rules, they tell me.");
        else if (t.wares == 3) out.push_back("Off into the snow? Take something warm along. You'll thank me up there.");
        else if (t.wares == 4) out.push_back("Milk for the bathers, and potions for the hunters. The Guild has no quarrel with that!");
        else if (t.wares == 1) out.push_back("Nets, bait, a flute, a fang or two. Everything a trip needs, and a bit it doesn't.");
        else if (t.wares == 5) out.push_back("Bring me ore and bone, and I'll make something of it. Same work as up the hill, same price.");
        else if (t.wares == 2) out.push_back("Fresh this morning! Some of it was still kicking, I tell you.");
        else out.push_back("Herbs, seeds, mushrooms! The trader brings me new ones, so come back tomorrow.");
        out.push_back(t.wares == 5 ? "Hear that ring? A good blade tells you when it's done." : "Sitting here all day, you see everyone go by. It's a good spot.");
        break;
    case Role::Cook:
        out.push_back("Stew's nearly done, meow! Don't you poke it.");
        out.push_back("The old kitchen had room for one pot. Here I have six, meow!");
        out.push_back("Hunters who eat first come home, meow. Most of them.");
        break;
    case Role::Waiter:
        out.push_back("Hot plates, coming through, meow!");
        out.push_back("A table by the fire? Everyone wants the table by the fire, meow.");
        out.push_back("They never tip. But they come back, and that's better, meow.");
        break;
    case Role::Bather:
        out.push_back(t.soaked ? "Ahh... My shoulders haven't felt this good in years." : "I can't wait to get into that water!");
        out.push_back("Three big pools down the great steps, and the water runs from one to the next.");
        out.push_back("Hop in! But leave the armor outside, please.");
        break;
    case Role::Guest:
        out.push_back("We came all this way for the hot springs. It was worth every step!");
        out.push_back("I bought far too many keepsakes. How will I carry it all home?");
        out.push_back("Don't tell anyone at home, but I ate four of those eggs.");
        if (t.hollow) out.insert(out.begin(), "My room is on the gallery of the guesthouse, down in the hollow. You wake up to the woods.");
        break;
    case Role::Family:
        out.push_back("We live down here on the lane. You fall asleep to the sound of the stream.");
        out.push_back("The fence is new. Nobody wants to be stared at in the bath, you know.");
        break;
    default:
        if (t.hollow) {
            out.push_back("We live down in the hollow. No wind, good water, and the bunkhouse keeps it lively!");
            out.push_back("Four Felyne families next door. You never have a mouse, and never a fish left either.");
        }
        if (t.top) {
            out.push_back("We live on the top street. More snow to shovel, but sit on our bench and you look right down the lane.");
            out.push_back("Have you met our snowman? The children gave him my good bucket.");
        }
        if (t.lane) out.push_back("Have you been down the new lane? The springs are lovely, but mind the steps.");
        out.push_back("Popo stew tonight! The secret is to let it simmer all day.");
        out.push_back("Cold? This? You should have been here last winter.");
        break;
    }
    // News first when there is any, then their own; who works or bathes the
    // other way round, and the keeper after what is new on the counter.
    std::vector<std::string> heard;
    if (g != nullptr) rumours(heard, *g, t.stall);
    wild_lines(heard, g, wild);
    out.insert(t.role == Role::Resident || t.role == Role::Family ? out.begin() : out.begin() + static_cast<std::ptrdiff_t>(std::max<std::size_t>(news, 1u)), heard.begin(), heard.end());
    return out;
}
}  // namespace

// Each line once: what comes next is found by what was said last.
std::vector<std::string> talk_lines(const Talker &t, const Guild *g, const std::vector<WildWord> &wild) {
    std::vector<std::string> out;
    for (std::string &l : all_lines(t, g, wild)) if (std::find(out.begin(), out.end(), l) == out.end()) out.push_back(std::move(l));
    return out;
}

std::string talk_goodbye(const Talker &who, const Guild *g, MarketTrade trade) {
    if (who.shelf && trade == MarketTrade::PlayerSold && g != nullptr && !g->market.got.empty())
        if (const std::string name = hunter_called(*g, g->market.got.back().hunter); !name.empty()) return name + " has been waiting for that! I'll pass it on right away.";
    if (who.sells && trade == MarketTrade::PlayerErrand && g != nullptr) {
        const Errand &o = g->errands.open;
        return o.stall == who.stall ? "Just what I needed! " + capital(number(o.left)) + " more would be perfect." : "That's all I needed! For you my own wares are cheaper now. Have a look!";
    }
    if (who.shelf && trade == MarketTrade::PlayerLeft) return "I'll put that on the counter. Our hunters look here first, you know!";
    if (who.shelf && trade == MarketTrade::PlayerBought && g != nullptr && !g->market.sold.empty())
        if (const std::string name = hunter_called(*g, g->market.sold.back().hunter); !name.empty()) return name + " will be over the moon! Come back any time.";
    switch (who.wares) {
    case 1: return "Come back any time! And don't lose that little figure in the snow.";
    case 2: return "Eat well, hunt well! See you.";
    case 3: return "Stay warm out there, won't you?";
    case 5: return "Keep it dry, keep it sharp. Off you go!";
    case 4: return "Bye now! And mind the steps, they're wet.";
    default: return "Thank you! Come again tomorrow.";
    }
}

std::string talk_rows(const std::string &text) {
    std::istringstream in(text);
    std::string word, row, out;
    int rows = 1;
    while (in >> word) {
        if (!row.empty() && row.size() + 1u + word.size() > static_cast<std::size_t>(talk::kLetters)) {
            if (++rows > talk::kRows) return out;
            out += '\n';
            row.clear();
        }
        if (!row.empty()) { row += ' '; out += ' '; }
        row += word;
        out += word;
    }
    return out;
}

std::string talk_set_name(const std::string &chest) {
    // The words the game has for what is worn on the chest.
    static const char *const pieces[] = {"Armor", "Mail", "Vest", "Breastplate", "Cover", "Jacket", "Body", "Suit", "Torso", "Chest", "Hide", "Skin", "Cape", "Cista", "Vise", "Guards", "Camise",
                                         "Raiment", "Haori", "Costume", "T-Shirt", "Stalk", "Scale", "Petto", "Pectus", "Muscle", "Heart", "Aegis", "Plate", "Necklace"};
    std::istringstream in(chest);
    std::string out, w;
    while (in >> w) {
        if (std::find(std::begin(pieces), std::end(pieces), w) != std::end(pieces)) {
            if (!out.empty() && in >> w && w.size() == 1u) out += " " + w;   // S, U, X, Z, D
            return out;
        }
        out += (out.empty() ? "" : " ") + w;
    }
    return "";
}

}  // namespace mhfu
