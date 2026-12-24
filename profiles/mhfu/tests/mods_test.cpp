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

int main() {
    // Without a file nothing is changed from the port as it was: its controls, not its world.
    Mods mods = mods_parse("");
    check(mod_list().size() == 2u && at(mods, "modern_controls").wanted && !at(mods, "living_world").wanted, "two mods and their defaults");
    auto set = switches(mods);
    const std::map<std::string, std::string> no_world{{"PSPRECOMP_MHFU_LIVING_WORLD", "0"}, {"PSPRECOMP_MHFU_VILLAGE", "0"}, {"PSPRECOMP_MHFU_VILLAGE_LANE", "0"}, {"PSPRECOMP_MHFU_HALL_ROOM", "0"}};
    check(set == no_world, "the whole world off; the controls and the backgrounds need no switch");

    // The world on: every part of it.
    at(mods, "living_world").wanted = true;
    set = switches(mods);
    check(set.size() == 4u && set["PSPRECOMP_MHFU_LIVING_WORLD"] == "1" && set["PSPRECOMP_MHFU_VILLAGE"] == "1" && set["PSPRECOMP_MHFU_VILLAGE_LANE"] == "1" && set["PSPRECOMP_MHFU_HALL_ROOM"] == "1", "the whole world on");

    // The backgrounds go only with the last mod.
    at(mods, "modern_controls").wanted = false;
    set = switches(mods);
    check(set["PSPRECOMP_MHFU_CONTROLS"] == "psp" && set["PSPRECOMP_MHFU_MOUSE_CAMERA"] == "0" && !set.contains("PSPRECOMP_MHFU_MAP_LOOK"), "the PSP's controls in the living world");
    at(mods, "living_world").wanted = false;
    set = switches(mods);
    check(set["PSPRECOMP_MHFU_MAP_LOOK"] == "0" && set.size() == 7u, "both off: the game as it was, each switch once");

    // Written and read again: the same, for each mod.
    const Mods plain = mods_parse("");
    for (std::size_t k = 0; k < mod_list().size(); ++k) {
        Mods one = plain;
        one.state[k].wanted = !one.state[k].wanted;
        const Mods back = mods_parse(mods_write(one));
        for (std::size_t j = 0; j < mod_list().size(); ++j) check(back.state[j].wanted == one.state[j].wanted, "written and read again");
        check(switches(one) != switches(plain), "its switch changes something");
    }

    // As people write it.
    mods = mods_parse("; a note\r\n  Living_World =  ON ; yes\r\nmodern_controls = 0\nnew_thing = on ; later\r\n");
    check(at(mods, "living_world").wanted && !at(mods, "modern_controls").wanted, "on and 0");
    check(mods.unknown.size() == 1u && mods_parse(mods_write(mods)).unknown == mods.unknown, "an unknown line is kept, once");
    check(at(mods = mods_parse("modern_controls = maybe\n"), "modern_controls").wanted, "a slip leaves the default");

    // Set from outside: that wins, and the file's choice is not touched.
    const std::map<std::string, std::string> outside{{"PSPRECOMP_MHFU_LIVING_WORLD", "0"}, {"PSPRECOMP_MHFU_CONTROLS", "psp"}};
    mods = mods_parse("living_world = on\n");
    mods_fix(mods, [&](const char *name) { const auto it = outside.find(name); return it == outside.end() ? nullptr : it->second.c_str(); });
    check(!mod_works(mods, 0) && at(mods, "living_world").wanted && !mod_works(mods, 1), "outside off");
    check(switches(mods).empty(), "and is not set again");
    mods_fix(mods, [](const char *name) { return std::string(name) == "PSPRECOMP_MHFU_LIVING_WORLD" ? "1" : nullptr; });
    check(mod_works(mods, 0) && at(mods, "living_world").fixed && !at(mods, "modern_controls").fixed, "outside on, the other free");

    std::printf(g_failed == 0 ? "mods: all passed\n" : "mods: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
