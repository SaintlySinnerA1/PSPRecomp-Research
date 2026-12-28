// The background hunters in the running game. See mhfu_guild_host.hpp.

#include "mhfu_guild_host.hpp"
#include "mhfu_asks_host.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_world.hpp"
#include "mod_render.hpp"
#include "safe_file.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using psprecomp::GuestMemory;

namespace mhfu {
namespace {

Guild g_guild;
bool g_changed = false;
bool g_held = false;     // the file could not be read: this run's guild is not written over it
int g_watched = 0;       // vblanks the village still counts as on screen
int g_part = 0;          // vblanks, not yet a whole second

std::filesystem::path file() { return world_save_folder() / "guild.txt"; }

void save() {
    if (g_held) return;
    static std::string said;
    std::string why;
    if (vcs::write_kept(file(), guild_write(g_guild), &why)) {
        g_changed = false;
        said.clear();
    } else if (why != said) {   // tried again soon; the file from before is whole
        said = why;
        std::fprintf(stderr, "[guild] guild.txt was not written: %s\n", why.c_str());
    }
}

void load() {
    // PSPRECOMP_MHFU_GUILD_LIVES=0: none of them ever goes (a control).
    if (const char *lives = std::getenv("PSPRECOMP_MHFU_GUILD_LIVES"); lives != nullptr && *lives == '0') g_guild.lives = false;
    // PSPRECOMP_MHFU_GUILD_MORE=0: the monsters only on the first of their maps, as before 2026-12-26 (a control).
    if (const char *more = std::getenv("PSPRECOMP_MHFU_GUILD_MORE"); more != nullptr && *more == '0') g_guild.more = false;
    // PSPRECOMP_MHFU_MARKET=0: they sell nothing (a control); 2 (test): the player knows every item.
    const char *market = std::getenv("PSPRECOMP_MHFU_MARKET");
    g_guild.market.on = market == nullptr || *market != '0';
    // PSPRECOMP_MHFU_LANE_PRICES=0: the lane's stalls ask the game's prices (a control).
    const char *moves = std::getenv("PSPRECOMP_MHFU_LANE_PRICES");
    g_guild.market.moves = moves == nullptr || *moves != '0';
    // PSPRECOMP_MHFU_PACKS=0: beaten hunters leave no pack behind (a control).
    const char *packs = std::getenv("PSPRECOMP_MHFU_PACKS");
    g_guild.packs.on = packs == nullptr || *packs != '0';
    // PSPRECOMP_MHFU_WORLD_QUESTS=0: nobody asks the player for anything (a control).
    const char *asks = std::getenv("PSPRECOMP_MHFU_WORLD_QUESTS");
    g_guild.asks.on = asks == nullptr || *asks != '0';
    const char *fresh = std::getenv("PSPRECOMP_MHFU_WORLD_FRESH");
    std::string from = "founded";
    if (!(fresh != nullptr && *fresh == '1')) {
        switch (vcs::read_kept(file(), [](const std::string &text) { return guild_read(text, g_guild); })) {
        case vcs::Kept::Nothing: break;
        case vcs::Kept::File: from = "read from the save"; break;
        case vcs::Kept::OldCopy: from = "read from the copy before (guild.txt was lost or damaged)"; break;
        case vcs::Kept::Unreadable: from = "founded (a save this build cannot read is kept as guild.txt.bak)"; break;
        case vcs::Kept::Held:
            g_held = true;
            from = "guild.txt is held by another program; nothing is written this time";
            break;
        }
    }
    if (g_guild.hunters.empty()) {
        // PSPRECOMP_MHFU_GUILD_SEED: the same first guild each time (tests).
        const char *seed = std::getenv("PSPRECOMP_MHFU_GUILD_SEED");
        guild_found(g_guild, seed != nullptr ? static_cast<std::uint32_t>(std::strtoul(seed, nullptr, 0)) : std::random_device{}(), {3, 2, 2, 2});
        g_changed = true;
    }
    // PSPRECOMP_MHFU_PACK="area,told[,x,y,z]" (test): the first party has just lost its pack there; told 1: the Elder knows.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_PACK"); text != nullptr && g_guild.packs.on) {
        GuildPack p;
        int told = 0;
        const int n = std::sscanf(text, "%d,%d,%d,%d,%d", &p.area, &told, &p.x, &p.y, &p.z);
        p.party = g_guild.parties.front().id;
        p.map = map_of(p.area);
        p.target = 0;
        p.at = g_guild.time;
        p.told = told != 0 ? std::max(1ll, g_guild.time) : 0;
        p.placed = n == 5;
        for (const GuildHunter &h : g_guild.hunters) if (h.party == p.party) p.who.push_back(h.id);
        if (n >= 2 && p.map >= 0) { g_guild.packs.all.clear(); g_guild.packs.all.push_back(p); }
    }
    // PSPRECOMP_MHFU_WORLD_QUEST="map,target[,1]" (test): the first party has just told the Elder of a hunt lost to
    // that one (numbers in hunt_maps() and guild_targets()), and asks for help; 1: it cost one of them.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_WORLD_QUEST"); text != nullptr && g_guild.asks.on) {
        AskLoss l;
        int cost = 0;
        if (std::sscanf(text, "%d,%d,%d", &l.map, &l.target, &cost) >= 2 && ask_quest(l.map, l.target) != 0) {
            GuildParty &p = g_guild.parties.front();
            l.party = p.id;
            l.at = g_guild.time;
            l.cost = cost != 0;
            p.state = PartyState::Home;
            p.won = p.caught = false;
            p.due = g_guild.time + 3600;
            p.hunt = {};
            p.hunt.target = l.target;
            p.hunt.area = hunt_maps()[static_cast<std::size_t>(l.map)].camp;
            p.hunt.started = g_guild.time;
            for (GuildHunter &h : g_guild.hunters) if (h.party == p.id) { h.last = {}; h.last.target = l.target; h.last.map = l.map; h.last.at = l.at; h.last.minutes = 20; h.last.fell = 1; h.along = false; }
            g_guild.asks.open = l;
        } else std::fprintf(stderr, "[asks] PSPRECOMP_MHFU_WORLD_QUEST: no such request\n");
    }
    std::fprintf(stderr, "[guild] %s: %zu hunters in %zu parties, %lld s played\n", from.c_str(), g_guild.hunters.size(), g_guild.parties.size(), g_guild.time);
}

// PSPRECOMP_MHFU_GUILD_TEST="V:N;V:N": at vblank V of play, N seconds pass at
// once; at 0, before the village is first made up. "V:-N": hunter N dies in a
// hunt that is lost.
void test_time(std::uint64_t vblank) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_GUILD_TEST");
    for (const char *p = text; p != nullptr && *p != '\0';) {
        unsigned long long when = 0;
        int seconds = 0, used = 0;
        if (std::sscanf(p, "%llu:%d%n", &when, &seconds, &used) != 2) return;
        if (when == vblank) {
            std::fprintf(stderr, seconds < 0 ? "[guild] test: hunter %d does not come back\n" : "[guild] test: %d s pass\n", std::abs(seconds));
            if (seconds < 0) guild_lose(g_guild, -seconds, Fate::Died, guild_note());
            else guild_pass(g_guild, seconds, g_watched > 0, guild_note());
        }
        p += used;
        if (*p == ';') ++p;
    }
}

void panel() {
    static bool open = false, was_down = false;
    const bool down = modern_controls_vk_down(VK_F7);
    if (down && !was_down) open = !open;
    was_down = down;
    if (!open) return;
    const std::uint32_t white = vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), gold = vcs::mod::pack_rgba(1.0f, 0.85f, 0.4f, 1.0f);
    float y = 8.0f;
    const auto line = [&](const std::string &text, std::uint32_t rgba) {
        vcs::mod::hud_text(8.0f, y, text, 8.0f, rgba);
        y += 9.0f;
    };
    vcs::mod::hud_rect(4.0f, 4.0f, 300.0f, 9.0f * static_cast<float>(1u + g_guild.parties.size() + g_guild.hunters.size()) + 10.0f, vcs::mod::pack_rgba(0.0f, 0.0f, 0.0f, 0.7f));
    line("Hunters of Pokke  (F7)   played " + std::to_string(g_guild.time / 60) + " min", gold);
    for (const GuildParty &p : g_guild.parties) {
        std::string text = "Party " + std::to_string(p.id + 1);
        if (p.state == PartyState::Home) text += ": home, sets off in " + std::to_string(std::max(0ll, p.due - g_guild.time) / 60) + " min";
        else if (p.state == PartyState::Back) text += std::string(": back, ") + (p.won ? "won against " : "lost to ") + guild_hunt_text(p.hunt);
        else text += ": after " + guild_hunt_text(p.hunt) + ", area " + std::to_string(p.hunt.area) + ", " + std::to_string(p.hunt.health / 10) + "% left, carts " + std::to_string(p.hunt.carts);
        line(text, gold);
        for (const GuildHunter &h : g_guild.hunters)
            if (h.party == p.id)
                line("    " + h.name + "  weapon " + std::to_string(h.weapon) + "  armour " + std::to_string(h.armour) + "  skill " + std::to_string(h.skill) + "  won " +
                     std::to_string(h.won) + " lost " + std::to_string(h.lost) + (h.fate != Fate::None ? "  (gone soon)" : guild_fit(g_guild, h) ? "" : "  (laid up)"), white);
    }
}

}  // namespace

const GuildNote &guild_note() {
    static const GuildNote note = [](const std::string &text) {
        g_changed = true;
        std::fprintf(stderr, "[guild] at %lld s: %s\n", g_guild.time, text.c_str());
    };
    return note;
}

Guild *guild_live() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_GUILD");
        if (!world_enabled() || (v != nullptr && *v == '0')) return false;
        load();
        test_time(0u);
        return true;
    }();
    return on ? &g_guild : nullptr;
}

void guild_watched() { g_watched = 3; }

namespace {
constexpr std::uint32_t kQuestObject = 0x08A62D9Cu;
int g_quest_map = -1;            // where the player is out, and since when
long long g_quest_began = 0;

// What fell and what was caught, a halfword a kind, of the big ones; a party's own left out.
std::map<int, int> players_kills(const GuestMemory &m, const Guild &g, bool *any = nullptr) {
    constexpr std::uint32_t kSlain = 0x29Cu, kCaught = 0x350u;
    // The game's own list of the big ones (0x0886D644).
    constexpr std::uint8_t kBig[] = {1, 6, 8, 11, 14, 15, 17, 20, 21, 22, 26, 27, 28, 31, 33, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 51, 52, 53, 54, 59, 60, 64, 65, 67, 68, 75, 77, 78, 81, 82, 83, 84, 85, 86, 87, 89};
    const std::uint32_t quest = m.load32(kQuestObject);
    std::map<int, int> fell;
    if (quest < 0x08800000u || quest >= 0x0A000000u) return fell;
    for (const std::uint32_t kind : kBig) for (const std::uint32_t list : {kSlain, kCaught}) if (const int n = m.load16(quest + list + 2u * kind); n > 0) fell[static_cast<int>(kind)] += n;
    if (any != nullptr) *any = !fell.empty();
    return market_players_kills(g, g_quest_map, g_quest_began, std::move(fell));
}
// Was it what the hunters had asked for?
void asked_for(Guild &g, const std::map<int, int> &kills) {
    const int target = g.asks.open.target;
    if (!ask_fell(g, g_quest_map, kills)) return;
    guild_note()(std::string("the player brought down the ") + guild_targets()[static_cast<std::size_t>(target)].name + " they had asked for");
}
}  // namespace

void guild_player_trip(const GuestMemory &m) {
    Guild *g = guild_live();
    if (g == nullptr || g_quest_map < 0) return;
    const std::map<int, int> kills = players_kills(m, *g);
    // It opens the road like a quest's: the stall keepers would still speak of the monster else.
    if (std::any_of(kills.begin(), kills.end(), [](const auto &k) { return k.second > 0; })) {
        std::fprintf(stderr, "[guild] the player's trip on map %d: %s\n", g_quest_map, market_road_player(*g, g_quest_map) ? "a big one less, that opens the road" : "a big one less, no road opens by it");
        g_changed = true;
    }
    asked_for(*g, kills);
}

void guild_player_quest(const GuestMemory &m, bool hunt, int area) {
    // The quest's state (+0x2E of the game's data): 2 while it runs, 3 and 4 cleared, 5 to 7 not.
    // In the village it keeps its last value.
    constexpr std::uint32_t kGame = 0x089CC558u;
    static bool ran = false;
    int &map = g_quest_map;
    Guild *g = guild_live();
    if (g == nullptr || !hunt) { ran = false; map = -1; return; }
    const std::uint32_t game = m.load32(kGame), quest = m.load32(kQuestObject);
    if (game < 0x08800000u || game >= 0x0A000000u || quest < 0x08800000u || quest >= 0x0A000000u) return;
    const int state = m.load8(game + 0x2Eu);
    if (state == 2) {
        if (!ran) g_quest_began = g->time;
        ran = true;
        if (const int here = map_of(area); here >= 0) map = here;
        return;
    }
    if (!ran || (state != 3 && state != 4)) { if (state > 4) ran = false; return; }
    ran = false;
    if ((m.load32(game + 0x6AF14u) & 4u) != 0u) return;   // the training school's arena
    bool any = false;
    const std::map<int, int> kills = players_kills(m, *g, &any);
    int own = 0;
    for (const auto &[kind, number] : kills) own += number;
    const bool opened = own > 0 && market_road_player(*g, map);
    if (own > 0) g_changed = true;
    asked_for(*g, kills);
    if (const int quest_of_theirs = asks_quest(); quest_of_theirs != 0) { ask_cleared(*g, quest_of_theirs); g_changed = true; }   // a party's hand can have done it
    std::fprintf(stderr, "[guild] the player's quest is cleared on map %d, %d big ones, %s: %s\n", map, own, !any ? "none fell" : own == 0 ? "a party brought it down" : "by the player", opened ? "that opens the road" : "no road opens by it");
}

void guild_vblank(bool playing, bool hunt) {
    Guild *g = guild_live();
    if (g == nullptr) return;
    static bool was_playing = false, was_hunt = false;
    static std::uint64_t vblank = 0u;
    if (playing) {
        ++vblank;
        test_time(vblank);
        if (++g_part >= 60) {
            g_part = 0;
            guild_pass(*g, 1, g_watched > 0, guild_note());
        }
        if (!hunt) panel();
    }
    if (g_watched > 0) --g_watched;
    // At every load, and once a minute.
    if (playing != was_playing || hunt != was_hunt || (playing && (vblank % 3600u == 0u || (g_changed && vblank % 300u == 0u)))) save();
    was_playing = playing;
    was_hunt = hunt;
}

}  // namespace mhfu
