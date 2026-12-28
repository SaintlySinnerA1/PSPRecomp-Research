// The background hunters in the running game. See mhfu_guild_host.hpp.

#include "mhfu_guild_host.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_world.hpp"
#include "mod_render.hpp"
#include "safe_file.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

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
