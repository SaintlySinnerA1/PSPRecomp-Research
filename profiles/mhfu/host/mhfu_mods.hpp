#pragma once
// The mod manager: what this port adds to the game, each part with a switch.
//
// The choices are in mods.ini beside the executable. They are read before
// anything else of the game starts and become the PSPRECOMP_MHFU_* switches
// each part already reads, so a part that is off is really not there. A switch
// set from outside (a launcher, a test) wins over the file. F3 opens the list
// in the game (mhfu_mods_panel.cpp).

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace mhfu {

struct ModSwitch {
    const char *name;   // the environment switch
    const char *on;     // its value with the mod on; nullptr: not set
    const char *off;    // ... and off
};
struct ModInfo {
    const char *id;     // in mods.ini
    const char *name;
    const char *what;   // one line for the list
    bool by_default;
    const char *needs;  // another mod's id, or nullptr
    ModSwitch switches[2];
};
std::span<const ModInfo> mod_list();

struct ModState {
    bool wanted{false};   // as chosen
    bool fixed{false};    // set from outside: the choice waits
    bool fixed_on{false};
};
struct Mods {
    std::vector<ModState> state;        // one per mod_list()
    std::vector<std::string> unknown;   // lines of the file about mods this version has not
};

// ---- The rules, without the game (mhfu_mods_rules.cpp) ----
int mod_index(const std::string &id);
Mods mods_parse(const std::string &text);
std::string mods_write(const Mods &mods);
// On in the game: chosen (or set from outside), and what it needs is on too.
bool mod_works(const Mods &mods, int index);
// Which mods are set from outside. `get` returns a switch's value or nullptr.
void mods_fix(Mods &mods, const std::function<const char *(const char *)> &get);
// The switches to set, name and value.
std::vector<std::pair<std::string, std::string>> mods_switches(const Mods &mods);

// ---- In the game (mhfu_mods.cpp) ----
// Reads the file (written with the defaults the first time) and sets the
// switches. PSPRECOMP_MODS_FILE=<path> uses another file, =0 none at all:
// every test run does that, so what the player chose never changes a test.
void mods_start();
Mods &mods_now();
bool mods_have_file();
// Something is chosen that this run did not start with.
bool mods_changed();
void mods_save();
// Starts the game again and closes this one. What was not saved is lost.
bool mods_restart();

// ---- The list on the picture (mhfu_mods_panel.cpp) ----
void mods_panel_vblank();
bool mods_panel_open();

} // namespace mhfu
