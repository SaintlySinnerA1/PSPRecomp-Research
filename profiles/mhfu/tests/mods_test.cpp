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
    // Without a file nothing is changed from the port as it was.
    Mods mods = mods_parse("");
    check(at(mods, "modern_controls").wanted && !at(mods, "lively_pokke").wanted, "defaults");
    auto set = switches(mods);
    check(!set.contains("PSPRECOMP_MHFU_CONTROLS") && !set.contains("PSPRECOMP_MHFU_MAP_LOOK"), "a mod that is there by itself needs no switch");
    check(set["PSPRECOMP_MHFU_VILLAGE"] == "0", "off is said");

    // The names in the list, once each, and what is needed exists.
    std::set<std::string> ids, names;
    for (const ModInfo &mod : mod_list()) {
        check(ids.insert(mod.id).second, "ids are different");
        for (const ModSwitch &s : mod.switches) if (s.name != nullptr) check(names.insert(s.name).second, "switches are different");
        check(mod.needs == nullptr || mod_index(mod.needs) >= 0, "what is needed is a mod");
    }

    // Written and read again: the same, for every single mod.
    for (std::size_t k = 0; k < mod_list().size(); ++k) {
        Mods one = mods_parse("");
        one.state[k].wanted = !one.state[k].wanted;
        const Mods back = mods_parse(mods_write(one));
        for (std::size_t j = 0; j < mod_list().size(); ++j) check(back.state[j].wanted == one.state[j].wanted, "written and read again");
        check(switches(one) != switches(mods), "its switch changes something");
    }

    // As people write it.
    mods = mods_parse("; a note\r\n  Lively_Pokke =  ON ; yes\r\nliving_world=1\nmodern_controls = off\nlower_lane = maybe\nnew_thing = on ; later\r\n");
    check(at(mods, "lively_pokke").wanted && at(mods, "living_world").wanted && !at(mods, "modern_controls").wanted, "on, 1 and off");
    check(!at(mods, "lower_lane").wanted, "a slip leaves the default");
    check(mods.unknown.size() == 1u && mods_parse(mods_write(mods)).unknown == mods.unknown, "an unknown line is kept, once");
    set = switches(mods);
    check(set["PSPRECOMP_MHFU_CONTROLS"] == "psp" && set["PSPRECOMP_MHFU_MOUSE_CAMERA"] == "0", "the PSP's own controls and camera");

    // What needs another mod waits for it.
    const int field = mod_index("field_hunters");
    check(mod_works(mods, field), "with the Living World on");
    at(mods, "living_world").wanted = false;
    check(!mod_works(mods, field) && at(mods, "field_hunters").wanted, "waits, and the choice stays");

    // Set from outside: that wins, and the file's choice is not touched.
    const std::map<std::string, std::string> outside{{"PSPRECOMP_MHFU_VILLAGE", "0"}, {"PSPRECOMP_MHFU_LIVING_WORLD", "1"}, {"PSPRECOMP_MHFU_CONTROLS", "psp"}, {"PSPRECOMP_MHFU_MAP_LOOK", "1"}};
    mods = mods_parse("lively_pokke = on\n");
    mods_fix(mods, [&](const char *name) { const auto it = outside.find(name); return it == outside.end() ? nullptr : it->second.c_str(); });
    check(!mod_works(mods, mod_index("lively_pokke")) && at(mods, "lively_pokke").wanted, "outside off");
    check(mod_works(mods, mod_index("living_world")) && !mod_works(mods, mod_index("modern_controls")) && mod_works(mods, mod_index("backgrounds")), "outside on");
    check(!switches(mods).contains("PSPRECOMP_MHFU_VILLAGE"), "and is not set again");
    check(!at(mods, "lower_lane").fixed, "the others are not");

    std::printf(g_failed == 0 ? "mods: all passed\n" : "mods: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
