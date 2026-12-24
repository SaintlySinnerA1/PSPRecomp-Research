// The mod manager's list and its file (mhfu_mods.hpp), without the game.

#include "mhfu_mods.hpp"

#include <array>
#include <cctype>
#include <sstream>

namespace mhfu {
namespace {

constexpr std::array<ModInfo, 8> kMods{{
    {"modern_controls", "Modern controls", "Mouse camera, WASD, 1-4 for items, a modern gamepad. Off: the PSP's own.", true, nullptr,
     {{"PSPRECOMP_MHFU_CONTROLS", nullptr, "psp"}, {"PSPRECOMP_MHFU_MOUSE_CAMERA", nullptr, "0"}}},
    {"backgrounds", "Fuller backgrounds", "Sky, house backs and hills where the PSP camera never looked.", true, nullptr,
     {{"PSPRECOMP_MHFU_MAP_LOOK", nullptr, "0"}, {}}},
    {"lively_pokke", "Lively Pokke", "Villagers walk about, hunters come and go, more people to talk to.", false, nullptr,
     {{"PSPRECOMP_MHFU_VILLAGE", "1", "0"}, {}}},
    {"lower_lane", "The Lower Lane", "New streets past the Farm Lift: homes, stalls and hot springs.", false, nullptr,
     {{"PSPRECOMP_MHFU_VILLAGE_LANE", "1", "0"}, {}}},
    {"dining_room", "Guild Hall dining room", "A room behind the Guild Hall, with a cook, a fire and seats.", false, nullptr,
     {{"PSPRECOMP_MHFU_HALL_ROOM", "1", "0"}, {}}},
    {"living_world", "Living World", "Pokke's hunters have lives of their own: quests, gear, luck and loss.", false, nullptr,
     {{"PSPRECOMP_MHFU_LIVING_WORLD", "1", "0"}, {}}},
    {"field_hunters", "Hunters on your quests", "You can meet them out there, and they fight beside you.", true, "living_world",
     {{"PSPRECOMP_MHFU_WORLD_FIELD", nullptr, "0"}, {}}},
    {"guild_list", "Guild list and names", "Their record on the Guild Hall's wall, and names when you stand near.", true, "living_world",
     {{"PSPRECOMP_MHFU_GUILD_BOARD", nullptr, "0"}, {}}},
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

Mods mods_parse(const std::string &text) {
    Mods mods;
    for (const ModInfo &mod : kMods) mods.state.push_back({mod.by_default});
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const std::string whole = line;
        if (const std::size_t note = line.find_first_of(";#"); note != std::string::npos) line.resize(note);
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const int k = mod_index(trimmed(line.substr(0, equals)));
        const std::string value = trimmed(line.substr(equals + 1));
        if (k < 0) {
            mods.unknown.push_back(whole.back() == '\r' ? whole.substr(0, whole.size() - 1) : whole);
            continue;
        }
        // Anything else is a slip of the pen: the default stays.
        if (value == "on" || value == "1" || value == "yes" || value == "true") mods.state[static_cast<std::size_t>(k)].wanted = true;
        if (value == "off" || value == "0" || value == "no" || value == "false") mods.state[static_cast<std::size_t>(k)].wanted = false;
    }
    return mods;
}

std::string mods_write(const Mods &mods) {
    std::string out = "; What this port adds to the game, on or off. F3 in the game shows the same list.\n"
                      "; A change counts from the next start.\n\n";
    for (std::size_t k = 0; k < kMods.size(); ++k)
        out += std::string(kMods[k].id) + " = " + (mods.state[k].wanted ? "on" : "off") + "    ; " + kMods[k].name + ". " + kMods[k].what + "\n";
    if (!mods.unknown.empty()) out += "\n; Not known to this version, kept as they were:\n";
    for (const std::string &line : mods.unknown) out += line + "\n";
    return out;
}

bool mod_works(const Mods &mods, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= mods.state.size()) return false;
    const ModState &s = mods.state[static_cast<std::size_t>(index)];
    if (!(s.fixed ? s.fixed_on : s.wanted)) return false;
    const char *needs = kMods[static_cast<std::size_t>(index)].needs;
    return needs == nullptr || mod_works(mods, mod_index(needs));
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
    std::vector<std::pair<std::string, std::string>> out;
    for (std::size_t k = 0; k < kMods.size(); ++k) {
        if (mods.state[k].fixed) continue;
        for (const ModSwitch &s : kMods[k].switches)
            if (s.name != nullptr)
                if (const char *value = mods.state[k].wanted ? s.on : s.off; value != nullptr) out.emplace_back(s.name, value);
    }
    return out;
}

} // namespace mhfu
