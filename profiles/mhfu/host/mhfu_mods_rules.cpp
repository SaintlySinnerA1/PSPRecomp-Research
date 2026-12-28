// The mod manager's list, files and menu cursor (mhfu_mods.hpp), without the game.

#include "mhfu_mods.hpp"

#include <array>
#include <cctype>
#include <sstream>

namespace mhfu {
namespace {

constexpr ModSwitch kBackgrounds{"PSPRECOMP_MHFU_MAP_LOOK", nullptr, "0"};   // where the PSP's camera never looked
constexpr std::array<ModInfo, 2> kMods{{
    {"living_world", "Living World",
     "A livelier and bigger Pokke: villagers and hunters who walk, talk and shop, the Lower Lane with its hot springs, a dining room in the "
     "Guild Hall, hunters who live, quest and fight beside you, and warmer light with real shadows.",
     false,
     // The hunters on a quest and the guild's list come with the first.
     {{"PSPRECOMP_MHFU_LIVING_WORLD", "1", "0"}, {"PSPRECOMP_MHFU_VILLAGE", "1", "0"}, {"PSPRECOMP_MHFU_VILLAGE_LANE", "1", "0"}, {"PSPRECOMP_MHFU_HALL_ROOM", "1", "0"}, kBackgrounds}},
    {"modern_controls", "Modern controls",
     "The mouse turns the camera, WASD to walk, items on 1 to 4 and the wheel, menus by mouse, and a modern gamepad layout. Without it the controls are the PSP's own.", true,
     {{"PSPRECOMP_MHFU_CONTROLS", nullptr, "psp"}, {"PSPRECOMP_MHFU_MOUSE_CAMERA", nullptr, "0"}, kBackgrounds, {}, {}}},
}};

std::string trimmed(const std::string &text) {
    std::size_t from = 0, to = text.size();
    while (from < to && std::isspace(static_cast<unsigned char>(text[from]))) ++from;
    while (to > from && std::isspace(static_cast<unsigned char>(text[to - 1]))) --to;
    std::string out = text.substr(from, to - from);
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

std::span<const ModInfo> mod_list() { return kMods; }

int mod_index(const std::string &id) {
    for (std::size_t k = 0; k < kMods.size(); ++k)
        if (id == kMods[k].id) return static_cast<int>(k);
    return -1;
}

Mods mods_by_default() {
    Mods mods;
    for (const ModInfo &mod : kMods) {
        ModState state;
        state.wanted = mod.by_default;
        mods.state.push_back(state);
    }
    return mods;
}

bool mod_ini_active(const std::string &text, bool before) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (const std::size_t note = line.find_first_of(";#"); note != std::string::npos) line.resize(note);
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos || trimmed(line.substr(0, equals)) != "active") continue;
        // Anything else is a slip of the pen: as before.
        const std::string value = trimmed(line.substr(equals + 1));
        if (value == "yes" || value == "1" || value == "on" || value == "true") before = true;
        if (value == "no" || value == "0" || value == "off" || value == "false") before = false;
    }
    return before;
}

std::string mod_ini_text(const ModInfo &mod, bool active) {
    return std::string("; ") + mod.name + "\n; " + mod.what + "\n;\n; The same choice is in the game: Game Menu, MODS. It counts from the next start.\n\nactive = " +
           (active ? "yes" : "no") + "\n";
}

bool mod_works(const Mods &mods, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= mods.state.size()) return false;
    const ModState &s = mods.state[static_cast<std::size_t>(index)];
    return s.fixed ? s.fixed_on : s.installed && s.wanted;
}

MenuMove menu_move(std::uint32_t cursor, std::uint32_t pressed) {
    constexpr std::uint32_t kUp = 0x10u, kDown = 0x40u;
    const bool up = (pressed & kUp) != 0u, down = !up && (pressed & kDown) != 0u;
    if (cursor == kModsLine) return {up ? 4u : down ? 3u : cursor, pressed};
    // The game takes one off for up and only looks for less than none: from 7 it comes to 6.
    if ((down && cursor == 3u) || (up && cursor == 4u)) return {kModsLine + 1u, (pressed & ~kDown) | kUp};
    return {cursor, pressed};
}

int menu_row(std::uint32_t cursor) {
    if (cursor == kModsLine) return 4;
    return static_cast<int>(cursor) + (cursor >= 4u ? 1 : 0);
}

void mods_fix(Mods &mods, const std::function<const char *(const char *)> &get) {
    for (std::size_t k = 0; k < kMods.size(); ++k) {
        ModState &s = mods.state[k];
        s.fixed = s.fixed_on = false;
        const ModSwitch &first = kMods[k].switches[0];
        const char *value = get(first.name);
        if (value == nullptr || *value == '\0') continue;
        s.fixed = true;
        // The off value turns it off; for a part that is there unless told, any other leaves it on.
        s.fixed_on = std::string(value) != first.off && (first.on == nullptr || *value != '0');
    }
}

std::vector<std::pair<std::string, std::string>> mods_switches(const Mods &mods) {
    const auto off_elsewhere = [&](const char *name) {   // no other mod that has it is on
        for (std::size_t k = 0; k < kMods.size(); ++k)
            for (const ModSwitch &s : kMods[k].switches)
                if (s.name != nullptr && std::string(s.name) == name && mod_works(mods, static_cast<int>(k))) return false;
        return true;
    };
    std::vector<std::pair<std::string, std::string>> out;
    for (std::size_t k = 0; k < kMods.size(); ++k) {
        if (mods.state[k].fixed) continue;
        for (const ModSwitch &s : kMods[k].switches) {
            if (s.name == nullptr) continue;
            const char *value = mod_works(mods, static_cast<int>(k)) ? s.on : off_elsewhere(s.name) ? s.off : nullptr;
            if (value == nullptr) continue;
            bool there = false;
            for (const auto &[name, before] : out) there = there || name == s.name;
            if (!there) out.emplace_back(s.name, value);
        }
    }
    return out;
}

} // namespace mhfu
