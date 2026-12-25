#pragma once
// The mod manager: what this port adds to the game, as two mods, each active
// or not: the Living World and the modern controls.
//
// Each has a folder of its own beside the executable, mods/<id>, with a
// mod.ini that says whether it is active (and what else is the mod's, as
// modern_controls/keys.ini). A mod without its folder is not installed. They
// are read before anything else of the game starts and become the
// PSPRECOMP_MHFU_* switches the parts already read, so a mod that is not
// active is really not there. A switch set from outside (a launcher, a test)
// wins. The Game Menu has a page for them, MODS (mhfu_mods_menu.cpp).
//
// The mods' code is in profiles/mhfu/mods/<id>.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

struct ModSwitch {
    const char *name;   // the environment switch
    const char *on;     // its value with the mod active; nullptr: not set
    const char *off;    // ... and not
};
struct ModInfo {
    const char *id;     // its folder
    const char *name;
    const char *what;   // for the page
    bool by_default;
    // The first tells whether the mod is set from outside. One that two mods
    // share is off only when both are.
    ModSwitch switches[5];
};
std::span<const ModInfo> mod_list();

struct ModState {
    bool wanted{false};      // as chosen
    bool installed{true};    // its folder is there
    bool fixed{false};       // set from outside: the choice waits
    bool fixed_on{false};
};
struct Mods { std::vector<ModState> state; };   // one per mod_list()

// ---- The rules, without the game (mhfu_mods_rules.cpp) ----
int mod_index(const std::string &id);
Mods mods_by_default();
// A mod.ini: is the mod active? What is not said stays as it was.
bool mod_ini_active(const std::string &text, bool before);
std::string mod_ini_text(const ModInfo &mod, bool active);
// Active in the game: installed and chosen, or set from outside.
bool mod_works(const Mods &mods, int index);
// Which mods are set from outside. `get` returns a switch's value or nullptr.
void mods_fix(Mods &mods, const std::function<const char *(const char *)> &get);
// The switches to set, name and value.
std::vector<std::pair<std::string, std::string>> mods_switches(const Mods &mods);

// The Game Menu's cursor with MODS as a line of its own, between OPTIONS (3)
// and DOWNLOAD (4). The game moves its cursor itself, 0 to 5 round, with its
// sound; it is given one from which that move ends on the right line.
inline constexpr std::uint32_t kModsLine = 6u;   // the cursor's value there: past the game's own
struct MenuMove { std::uint32_t cursor, pressed; };
MenuMove menu_move(std::uint32_t cursor, std::uint32_t pressed);
int menu_row(std::uint32_t cursor);   // where that line is, from the top

// ---- In the game (mhfu_mods.cpp) ----
// Reads the folders (made with the defaults if there is no mods folder at
// all) and sets the switches. PSPRECOMP_MHFU_MODS_DIR=<folder> uses another
// one, =0 none at all: every test run does that, so what the player chose
// never changes a test.
void mods_start();
Mods &mods_now();
bool mods_have_folder();
std::filesystem::path executable_folder();
std::filesystem::path mod_folder(const std::string &id);   // empty: not installed
// Something is chosen that this run did not start with.
bool mods_changed();
void mod_save(int index);
// Starts the game again and closes this one.
bool mods_restart();

// ---- The Game Menu (mhfu_mods_menu.cpp) ----
void install_mods_menu(psprecomp::Runtime &runtime);
void mods_menu_overlay_loaded(psprecomp::GuestMemory &memory, std::uint32_t base);
// The pointer over the Game Menu or the page (480 x 272). False: neither is there.
bool mods_menu_pointer(psprecomp::GuestMemory &memory, float x, float y, bool click);

} // namespace mhfu
