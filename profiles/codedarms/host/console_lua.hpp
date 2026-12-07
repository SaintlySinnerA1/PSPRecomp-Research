#pragma once
// Lua scripting for the developer console (third_party/lua, Lua 5.5).
//
// One Lua state, owned by the emulation thread and only touched between game
// frames from codedarms_console_tick -- the same place console commands run,
// so a script sees and changes the game exactly like a command does. The API
// it gets (the `game` table, hook/timer/async/command) is described in
// CONSOLE.md and set up in console_lua.cpp.

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp {
class Runtime;
}

namespace vcs {

// Creates the state on first use and runs every lua/autorun/*.lua. Later
// calls do nothing. `reset` closes the state first (the lua_reset command).
void lua_console_start(psprecomp::Runtime &runtime, bool reset = false);

// Runs a line typed at the console. An expression prints its value(s).
void lua_console_eval(const std::string &code);

// Runs a script file. A relative name is looked up in the scripts folder,
// with ".lua" added if missing. Throws std::runtime_error when not found.
void lua_console_run_file(const std::string &name);

// Once per game frame: level start/end and death events, timers, coroutines
// and "frame" hooks.
void lua_console_frame(psprecomp::Runtime &runtime);

// Runs a command a script added with command.add. False if there is none
// with args[0] as its name.
bool lua_console_command(const std::vector<std::string> &args);

// Names and help of script commands. Any thread.
std::vector<std::pair<std::string, std::string>> lua_console_commands();

// Mods: every folder in the mods folder holding a mod.lua, loaded after
// lua/autorun in name order, each in its own environment (see CONSOLE.md).
struct LuaModInfo {
    std::string name;
    std::filesystem::path directory;
    bool enabled{true};
    bool loaded{false};
    std::string error;
};
std::vector<LuaModInfo> lua_console_mods();
// Writes mods/disabled.txt; takes effect at the next reload.
void lua_console_set_mod_enabled(const std::string &name, bool enabled);
// PSPRECOMP_MODS_DIR, <exe dir>/mods, or the profile's mods/ in the source tree.
std::filesystem::path lua_mods_directory();
// Reloading every script when one changes on disk (default on).
void lua_console_set_autoreload(bool on);
bool lua_console_autoreload();
// Called just before the Lua state is thrown away (lua_reset, a reload), so
// host-side things scripts made -- game hooks, drawings, sounds -- go too.
void lua_console_on_reset(void (*handler)());

// The folder scripts are loaded from (PSPRECOMP_LUA_DIR, <exe dir>/lua, or the
// profile's lua/ in the source tree).
std::filesystem::path lua_console_directory();

} // namespace vcs
