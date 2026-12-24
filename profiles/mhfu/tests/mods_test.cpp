// The mod manager's list and file, without the game.
#include "mhfu_mods.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

using namespace mhfu;

namespace {
int g_failed = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAILED: %s\n", what); ++g_failed; }
}
std::map<std::string, std::string> switches(const Mods &mods) {
    std::map<std::string, std::string> out;
    for (const auto &[name, value] : mods_switches(mods)) out[name] = value;
    return out;
}
ModState &at(Mods &mods, const char *id) { return mods.state.at(static_cast<std::size_t>(mod_index(id))); }
} // namespace

// The game's own move of its cursor (demo_task, 0x09A61618).
std::uint32_t game_moves(MenuMove m) {
    if ((m.pressed & 0x10u) != 0u) return static_cast<std::int32_t>(m.cursor - 1u) >= 0 ? m.cursor - 1u : 5u;
    if ((m.pressed & 0x40u) != 0u) return static_cast<std::int32_t>(m.cursor + 1u) < 6 ? m.cursor + 1u : 0u;
    return m.cursor;
}

int main() {
    // As installed the first time: the port as it was, its controls and not its world.
    Mods mods = mods_by_default();
    check(mod_list().size() == 2u && at(mods, "modern_controls").wanted && !at(mods, "living_world").wanted, "two mods and their defaults");
    auto set = switches(mods);
    const std::map<std::string, std::string> no_world{{"PSPRECOMP_MHFU_LIVING_WORLD", "0"}, {"PSPRECOMP_MHFU_VILLAGE", "0"}, {"PSPRECOMP_MHFU_VILLAGE_LANE", "0"}, {"PSPRECOMP_MHFU_HALL_ROOM", "0"}};
    check(set == no_world, "the whole world off; the controls and the backgrounds need no switch");

    // The world active: every part of it.
    at(mods, "living_world").wanted = true;
    set = switches(mods);
    check(set.size() == 4u && set["PSPRECOMP_MHFU_LIVING_WORLD"] == "1" && set["PSPRECOMP_MHFU_VILLAGE"] == "1" && set["PSPRECOMP_MHFU_VILLAGE_LANE"] == "1" && set["PSPRECOMP_MHFU_HALL_ROOM"] == "1", "the whole world on");

    // The backgrounds go only with the last mod.
    at(mods, "modern_controls").wanted = false;
    set = switches(mods);
    check(set["PSPRECOMP_MHFU_CONTROLS"] == "psp" && set["PSPRECOMP_MHFU_MOUSE_CAMERA"] == "0" && !set.contains("PSPRECOMP_MHFU_MAP_LOOK"), "the PSP's controls in the living world");

    // Its folder gone: as if it were not active, and chosen all the same.
    at(mods, "living_world").installed = false;
    check(!mod_works(mods, mod_index("living_world")) && at(mods, "living_world").wanted, "not installed");
    set = switches(mods);
    check(set["PSPRECOMP_MHFU_MAP_LOOK"] == "0" && set.size() == 7u, "none left: the game as it was, each switch once");

    // Each mod's own file, written and read again, and as people write it.
    for (const ModInfo &mod : mod_list())
        for (const bool active : {true, false}) check(mod_ini_active(mod_ini_text(mod, active), !active) == active, "written and read again");
    check(mod_ini_active("; a note\r\n  Active =  ON ; yes\r\n", false), "on");
    check(!mod_ini_active("active = 0\n", true) && !mod_ini_active("active=no", true), "0 and no");
    check(mod_ini_active("active = maybe\nother = no\n; active = no\n", true) && !mod_ini_active("", false), "a slip, another line, a note and nothing change nothing");

    // Set from outside: that wins, and the choice is not touched.
    const std::map<std::string, std::string> outside{{"PSPRECOMP_MHFU_LIVING_WORLD", "0"}, {"PSPRECOMP_MHFU_CONTROLS", "psp"}};
    mods = mods_by_default();
    at(mods, "living_world").wanted = true;
    mods_fix(mods, [&](const char *name) { const auto it = outside.find(name); return it == outside.end() ? nullptr : it->second.c_str(); });
    check(!mod_works(mods, 0) && at(mods, "living_world").wanted && !mod_works(mods, 1), "outside off");
    check(switches(mods).empty(), "and is not set again");
    mods_fix(mods, [](const char *name) { return std::string(name) == "PSPRECOMP_MHFU_LIVING_WORLD" ? "1" : nullptr; });
    check(mod_works(mods, 0) && at(mods, "living_world").fixed && !at(mods, "modern_controls").fixed, "outside on, the other free");

    // The Game Menu: seven lines from the top down and round, and back up.
    std::uint32_t cursor = 0u;
    for (int step = 0; step < 14; ++step) {
        check(menu_row(cursor) == step % 7, "down, line by line");
        cursor = game_moves(menu_move(cursor, 0x40u));
    }
    for (int step = 14; step > 0; --step) {
        check(menu_row(cursor) == step % 7, "up, line by line");
        cursor = game_moves(menu_move(cursor, 0x10u));
    }
    for (std::uint32_t c = 0; c <= kModsLine; ++c) check(game_moves(menu_move(c, 0x4000u)) == c, "no move without a direction");
    check(menu_row(3u) == 3 && menu_row(kModsLine) == 4 && menu_row(4u) == 5, "after OPTIONS, before DOWNLOAD");

    std::printf(g_failed == 0 ? "mods: all passed\n" : "mods: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
