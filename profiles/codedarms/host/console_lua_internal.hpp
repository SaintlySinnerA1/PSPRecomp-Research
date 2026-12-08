#pragma once
// Shared between console_lua.cpp (the Lua host, the `game` basics) and the
// files adding more of the scripting API (lua_mod_api.cpp, ...). Not for use
// outside the Lua host.

#include "psprecomp/runtime.hpp"

#include "lauxlib.h"
#include "lua.h"

#include <cstdint>
#include <exception>

namespace vcs::lua_detail {

psprecomp::Runtime &runtime();
psprecomp::GuestMemory &memory();
// Calls the function under its nargs arguments; prints the error with a
// traceback and returns false if it fails.
bool protected_call(lua_State *L, int nargs, int nresults);
// An address argument: a number or a symbol name ("g_players+4").
std::uint32_t arg_address(lua_State *L, int index);
// An object argument: pointer or id; the player when absent.
std::uint32_t arg_object(lua_State *L, int index);
// The Lua state (null before the first start).
lua_State *state();

// Turns a C++ exception from a binding into a Lua error.
template <int (*Function)(lua_State *)>
int guarded(lua_State *L) {
    try {
        return Function(L);
    } catch (const std::exception &error) {
        lua_pushstring(L, error.what());
    }
    return lua_error(L);
}

// Adds the modding API (hooks, calls, memory, world queries, damage, ...) to
// the `game` table on the top of the stack, and the other tables (render,
// sound, hud, model) as globals. Defined in lua_mod_api.cpp.
void open_mod_api(lua_State *L);
// The Lua half of the modding API (game.hook, game.override, ...); run after
// the main prelude.
void run_mod_prelude(lua_State *L);
void run_ui_prelude(lua_State *L);  // lua_ui.cpp: the F2 / F3 mod menus
// Once per frame and on reset, for the parts of the API that keep state.
void mod_api_frame(psprecomp::Runtime &runtime);
void mod_api_reset();

} // namespace vcs::lua_detail
