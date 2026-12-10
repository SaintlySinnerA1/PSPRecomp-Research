// Lua scripting for the developer console. See console_lua.hpp and CONSOLE.md.
//
// Lua is compiled as C++ (CMakeLists.txt), so its errors are C++ exceptions
// and unwind the bindings below properly; every binding still turns the
// std::runtime_error the game helpers throw into an ordinary Lua error.

#include "console_lua.hpp"
#include "game_adapter.hpp"

#include "codedarms_game.hpp"
#include "console.hpp"
#include "console_lua_internal.hpp"
#include "mod_hooks.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/runtime.hpp"

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

// The game's lua/ and mods/ folders in the source tree (fallbacks when no
// folder sits beside the executable): <profile_source_dir()>/lua, /mods.
namespace {
const std::string &profile_lua_dir() {
    static const std::string dir = *host::game().profile_source_dir() != '\0'
        ? std::string(host::game().profile_source_dir()) + "/lua" : std::string{};
    return dir;
}
const std::string &profile_mods_dir() {
    static const std::string dir = *host::game().profile_source_dir() != '\0'
        ? std::string(host::game().profile_source_dir()) + "/mods" : std::string{};
    return dir;
}
} // namespace

namespace vcs {
namespace {

using namespace game;

// A script may run this long in one go before it is stopped, so a loop that
// never ends cannot hang the game.
constexpr auto kScriptTimeLimit = std::chrono::seconds(3);
// player_frames value past the level_start point.
constexpr unsigned kLevelStartFramesDone = 1000u;

struct LuaHost {
    lua_State *state{nullptr};
    psprecomp::Runtime *runtime{nullptr};
    std::chrono::steady_clock::time_point deadline{};
    std::uint32_t last_player{0u};
    unsigned player_frames{0u};  // frames the current player has existed
    bool was_dead{false};
    // Reload when a script changes (checked about twice a second).
    bool autoreload{true};
    unsigned watch_frames{0u};
    std::filesystem::file_time_type script_time{};
};

LuaHost &host() {
    static LuaHost instance;
    return instance;
}

std::mutex g_commands_mutex;
std::vector<std::pair<std::string, std::string>> g_commands;  // name, help

GuestMemory &memory() {
    if (host().runtime == nullptr) fail("the game is not running");
    return host().runtime->memory();
}

// --- calling into Lua ---------------------------------------------------------

void watchdog(lua_State *L, lua_Debug *) {
    if (std::chrono::steady_clock::now() > host().deadline)
        luaL_error(L, "stopped: the script ran for over 3 seconds without letting the game continue");
}

int traceback(lua_State *L) {
    const char *message = lua_tostring(L, 1);
    luaL_traceback(L, L, message != nullptr ? message : luaL_tolstring(L, 1, nullptr), 1);
    return 1;
}

// Calls the function under its nargs arguments with a traceback on error,
// which is printed. False on error (nothing left on the stack then).
bool protected_call(lua_State *L, int nargs, int nresults) {
    host().deadline = std::chrono::steady_clock::now() + kScriptTimeLimit;
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, traceback);
    lua_insert(L, base);
    const int status = lua_pcall(L, nargs, nresults, base);
    lua_remove(L, base);
    if (status != LUA_OK) {
        const char *message = lua_tostring(L, -1);
        console_print(std::string("lua error: ") + (message != nullptr ? message : "(no message)"));
        lua_pop(L, 1);
        return false;
    }
    return true;
}

// --- bindings ---------------------------------------------------------------

template <int (*Function)(lua_State *)>
int guarded(lua_State *L) {
    try {
        return Function(L);
    } catch (const std::exception &error) {
        lua_pushstring(L, error.what());
    }
    return lua_error(L);
}

std::uint32_t arg_address(lua_State *L, int index) {
    if (lua_type(L, index) == LUA_TSTRING) return parse_address(lua_tostring(L, index));
    return static_cast<std::uint32_t>(luaL_checkinteger(L, index));
}

std::uint32_t player_or_fail() {
    const std::uint32_t player = local_player(memory());
    if (player == 0u) fail("no player (not in a level)");
    return player;
}

// An object argument: a pointer, or an id; the player when absent.
std::uint32_t arg_object(lua_State *L, int index) {
    if (lua_isnoneornil(L, index)) return player_or_fail();
    const auto value = static_cast<std::uint32_t>(luaL_checkinteger(L, index));
    if (value >= 0x08000000u) {
        require_range(memory(), value, 0x200u);
        return value;
    }
    const std::uint32_t object = find_object(memory(), value);
    if (object == 0u) fail("no object with id " + std::to_string(value));
    return object;
}

template <typename T, T (GuestMemory::*Load)(std::uint32_t) const, std::uint32_t Size>
int read_unsigned(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, Size);
    lua_pushinteger(L, static_cast<lua_Integer>((memory().*Load)(address)));
    return 1;
}

int l_readf(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 4u);
    lua_pushnumber(L, load_float(memory(), address));
    return 1;
}

int l_readstr(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    const auto limit = static_cast<std::size_t>(luaL_optinteger(L, 2, 256));
    require_range(memory(), address, 1u);
    const std::string text = memory().read_c_string(address, std::min<std::size_t>(limit, 4096u));
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

int l_write8(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 1u);
    memory().store8(address, static_cast<std::uint8_t>(luaL_checkinteger(L, 2)));
    return 0;
}

int l_write16(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 2u);
    memory().store16(address, static_cast<std::uint16_t>(luaL_checkinteger(L, 2)));
    return 0;
}

int l_write32(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 4u);
    memory().store32(address, static_cast<std::uint32_t>(luaL_checkinteger(L, 2)));
    return 0;
}

int l_writef(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 4u);
    store_float(memory(), address, static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_sym(lua_State *L) {
    std::uint32_t address = 0u;
    if (guest_symbol_address(luaL_checkstring(L, 1), address)) lua_pushinteger(L, address);
    else lua_pushnil(L);
    return 1;
}

int l_name(lua_State *L) {
    const std::string name = guest_symbol(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)));
    if (name.empty()) lua_pushnil(L);
    else lua_pushlstring(L, name.data(), name.size());
    return 1;
}

int l_call(lua_State *L) {
    const std::uint32_t function = arg_address(L, 1);
    if (!host::game().code_range().contains(function) || (function & 3u) != 0u)
        fail(hex(function) + " is not in the game's code");
    const int count = lua_gettop(L) - 1;
    if (count > 6) fail("at most 6 arguments");
    std::uint32_t a[6] = {};
    for (int i = 0; i < count; ++i) a[i] = arg_address(L, i + 2);
    call_guest(function, a[0], a[1], a[2], a[3], a[4], a[5]);
    return 0;
}

int l_player(lua_State *L) {
    const std::uint32_t player = local_player(memory());
    if (player == 0u) lua_pushnil(L);
    else lua_pushinteger(L, player);
    return 1;
}

void push_entity(lua_State *L, std::uint32_t object) {
    GuestMemory &m = memory();
    const std::uint32_t flags = m.load32(object + kObjFlags);
    const std::uint32_t typeword = m.load32(object + kObjTypeWord);
    float p[3];
    position_of(m, object, p);
    lua_createtable(L, 0, 12);
    lua_pushinteger(L, object), lua_setfield(L, -2, "ptr");
    lua_pushinteger(L, m.load32(object + kObjId)), lua_setfield(L, -2, "id");
    lua_pushinteger(L, typeword), lua_setfield(L, -2, "typeword");
    lua_pushinteger(L, typeword >> 16), lua_setfield(L, -2, "type");
    lua_pushinteger(L, typeword & 0xFFFFu), lua_setfield(L, -2, "variant");
    lua_pushstring(L, kind_of(flags)), lua_setfield(L, -2, "kind");
    lua_pushboolean(L, is_player(m, object)), lua_setfield(L, -2, "player");
    lua_pushnumber(L, p[0]), lua_setfield(L, -2, "x");
    lua_pushnumber(L, p[1]), lua_setfield(L, -2, "y");
    lua_pushnumber(L, p[2]), lua_setfield(L, -2, "z");
    if ((flags & kFlagCreature) != 0u) lua_pushnumber(L, load_float(m, object + kHealth)), lua_setfield(L, -2, "hp");
}

int l_ents(lua_State *L) {
    const std::string filter = luaL_optstring(L, 1, "actors");
    std::uint32_t mask = kFlagCreature | kFlagItem | kFlagGimmick;
    bool enemies_only = false;
    if (filter == "creatures") mask = kFlagCreature;
    else if (filter == "enemies") mask = kFlagCreature, enemies_only = true;
    else if (filter == "items") mask = kFlagItem;
    else if (filter == "gimmicks") mask = kFlagGimmick;
    else if (filter == "all") mask = 0u;
    else if (filter != "actors") fail("ents filter is actors, creatures, enemies, items, gimmicks or all");
    GuestMemory &m = memory();
    lua_newtable(L);
    lua_Integer n = 0;
    for (const std::uint32_t object : live_objects(m)) {
        if (mask != 0u && (m.load32(object + kObjFlags) & mask) == 0u) continue;
        if (m.load8(object + kObjKilled) != 0u) continue;
        if (enemies_only && is_player(m, object)) continue;
        push_entity(L, object);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int l_ent(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    push_entity(L, object);
    return 1;
}

int l_find(lua_State *L) {
    const std::uint32_t object = find_object(memory(), static_cast<std::uint32_t>(luaL_checkinteger(L, 1)));
    if (object == 0u) lua_pushnil(L);
    else lua_pushinteger(L, object);
    return 1;
}

int l_pos(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    float p[3];
    position_of(memory(), object, p);
    lua_pushnumber(L, p[0]);
    lua_pushnumber(L, p[1]);
    lua_pushnumber(L, p[2]);
    return 3;
}

int l_setpos(lua_State *L) {
    // setpos(x, y, z) moves the player; setpos(object, x, y, z) anything.
    const bool has_object = lua_gettop(L) >= 4;
    const std::uint32_t object = has_object ? arg_object(L, 1) : player_or_fail();
    const int first = has_object ? 2 : 1;
    const float target[3] = {static_cast<float>(luaL_checknumber(L, first)),
                             static_cast<float>(luaL_checknumber(L, first + 1)),
                             static_cast<float>(luaL_checknumber(L, first + 2))};
    teleport(memory(), object, target);
    return 0;
}

int l_yaw(lua_State *L) {
    lua_pushnumber(L, load_float(memory(), player_or_fail() + kYaw));
    return 1;
}

int l_setyaw(lua_State *L) {
    // setyaw(yaw) turns the player; setyaw(object, yaw) any creature.
    const bool has_object = lua_gettop(L) >= 2;
    const std::uint32_t object = has_object ? arg_object(L, 1) : player_or_fail();
    const float yaw = std::remainder(static_cast<float>(luaL_checknumber(L, has_object ? 2 : 1)), 6.28318531f);
    store_float(memory(), object + kYaw, yaw);
    return 0;
}

int l_health(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    lua_pushnumber(L, load_float(memory(), object + kHealth));
    if (is_player(memory(), object)) {
        lua_pushinteger(L, static_cast<std::int16_t>(memory().load16(object + kMaxHealth)));
        return 2;
    }
    return 1;
}

int l_sethealth(lua_State *L) {
    // sethealth(value) for the player; sethealth(object, value) for anyone.
    const bool has_object = lua_gettop(L) >= 2;
    const std::uint32_t object = has_object ? arg_object(L, 1) : player_or_fail();
    store_float(memory(), object + kHealth, static_cast<float>(luaL_checknumber(L, has_object ? 2 : 1)));
    return 0;
}

int l_spawn(lua_State *L) {
    // spawn(type, x, y, z [, yaw]) -> id
    const std::uint32_t typeword = enemy_typeword(memory(), luaL_checkinteger(L, 1));
    const std::uint32_t id = spawn_at(memory(), typeword, static_cast<float>(luaL_checknumber(L, 2)),
                                      static_cast<float>(luaL_checknumber(L, 3)),
                                      static_cast<float>(luaL_checknumber(L, 4)),
                                      static_cast<float>(luaL_optnumber(L, 5, 0.0)));
    lua_pushinteger(L, id);
    return 1;
}

int l_remove(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    if (is_player(memory(), object)) fail("that is a player");
    call_guest(kFnGameObjectKill, object, 0u);
    return 0;
}

int l_sound(lua_State *L) {
    call_guest(kFnSdPlayChecked, static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), 1u);
    return 0;
}

int l_time(lua_State *L) {
    lua_pushnumber(L, static_cast<double>(guest_time_us()) / 1.0e6);
    return 1;
}

// game.clock(): wall-clock seconds (steady, for timing scripts).
int l_clock(lua_State *L) {
    static const auto start = std::chrono::steady_clock::now();
    lua_pushnumber(L, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    return 1;
}

int l_forward(lua_State *L) {
    float x = 0.0f, z = 0.0f;
    forward_of(static_cast<float>(luaL_checknumber(L, 1)), x, z);
    lua_pushnumber(L, x);
    lua_pushnumber(L, z);
    return 2;
}

int l_command(lua_State *L) {
    if (host().runtime == nullptr) fail("the game is not running");
    console_execute(*host().runtime, luaL_checkstring(L, 1));
    return 0;
}

int l_register_command(lua_State *L) {
    const std::string name = luaL_checkstring(L, 1);
    const std::string help = luaL_optstring(L, 2, "");
    std::lock_guard<std::mutex> guard(g_commands_mutex);
    auto found = std::find_if(g_commands.begin(), g_commands.end(), [&](const auto &c) { return c.first == name; });
    if (found != g_commands.end()) found->second = help;
    else g_commands.emplace_back(name, help);
    return 0;
}

int l_unregister_command(lua_State *L) {
    const std::string name = luaL_checkstring(L, 1);
    std::lock_guard<std::mutex> guard(g_commands_mutex);
    g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(), [&](const auto &c) { return c.first == name; }),
                     g_commands.end());
    return 0;
}

int l_print(lua_State *L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t length = 0u;
        const char *text = luaL_tolstring(L, i, &length);
        if (i > 1) line += '\t';
        line.append(text, length);
        lua_pop(L, 1);
    }
    console_print(line);
    return 0;
}

const luaL_Reg kGameFunctions[] = {
    {"read8", guarded<read_unsigned<std::uint8_t, &GuestMemory::load8, 1u>>},
    {"read16", guarded<read_unsigned<std::uint16_t, &GuestMemory::load16, 2u>>},
    {"read32", guarded<read_unsigned<std::uint32_t, &GuestMemory::load32, 4u>>},
    {"readf", guarded<l_readf>},
    {"readstr", guarded<l_readstr>},
    {"write8", guarded<l_write8>},
    {"write16", guarded<l_write16>},
    {"write32", guarded<l_write32>},
    {"writef", guarded<l_writef>},
    {"sym", guarded<l_sym>},
    {"name", guarded<l_name>},
    {"call_later", guarded<l_call>},
    {"player", guarded<l_player>},
    {"ents", guarded<l_ents>},
    {"ent", guarded<l_ent>},
    {"find", guarded<l_find>},
    {"pos", guarded<l_pos>},
    {"setpos", guarded<l_setpos>},
    {"yaw", guarded<l_yaw>},
    {"setyaw", guarded<l_setyaw>},
    {"health", guarded<l_health>},
    {"sethealth", guarded<l_sethealth>},
    {"spawn", guarded<l_spawn>},
    {"remove", guarded<l_remove>},
    {"sound", guarded<l_sound>},
    {"time", guarded<l_time>},
    {"clock", guarded<l_clock>},
    {"forward", guarded<l_forward>},
    {"command", guarded<l_command>},
    {"__register_command", guarded<l_register_command>},
    {"__unregister_command", guarded<l_unregister_command>},
    {nullptr, nullptr},
};

// hook / timer / async / command, written in Lua on top of the bindings.
// The host calls __frame once per game frame and __event on level start,
// level end and the player's death.
constexpr const char *kPrelude = R"LUA(
local game = game

function game.spawn_front(kind, distance)
  local x, y, z = game.pos()
  local yaw = game.yaw()
  local fx, fz = game.forward(yaw)
  distance = distance or 60
  return game.spawn(kind, x + fx * distance, y, z + fz * distance, yaw + math.pi)
end

hook = {}
local hooks = {}
function hook.add(event, name, fn)
  hooks[event] = hooks[event] or {}
  hooks[event][name] = fn
end
function hook.remove(event, name)
  if hooks[event] then hooks[event][name] = nil end
end
function hook.run(event, ...)
  local list = hooks[event]
  if not list then return end
  local names = {}
  for name in pairs(list) do names[#names + 1] = name end
  for _, name in ipairs(names) do
    local fn = list[name]
    if fn then
      local ok, err = xpcall(fn, debug.traceback, ...)
      if not ok then
        list[name] = nil
        print("lua error in hook " .. event .. "/" .. tostring(name) .. " (hook removed): " .. tostring(err))
      end
    end
  end
end

timer = {}
local timers = {}
function timer.simple(delay, fn)
  timers[{}] = {at = game.time() + delay, reps = 1, fn = fn, name = "timer.simple"}
end
function timer.create(name, interval, reps, fn)
  timers[name] = {at = game.time() + interval, interval = interval, reps = reps or 0, fn = fn, name = name}
end
function timer.remove(name) timers[name] = nil end
function timer.exists(name) return timers[name] ~= nil end

local threads = {}
local function resume(co, ...)
  local ok, wake = coroutine.resume(co, ...)
  if not ok then
    threads[co] = nil
    print("lua error in async: " .. debug.traceback(co, tostring(wake)))
  elseif coroutine.status(co) == "dead" then
    threads[co] = nil
  else
    threads[co] = wake or 0
  end
end
function async(fn, ...)
  local co = coroutine.create(fn)
  threads[co] = 0
  resume(co, ...)
  return co
end
function wait(seconds)
  return coroutine.yield(game.time() + (seconds or 0))
end

command = {}
local commands = {}
function command.add(name, fn, help)
  commands[name] = fn
  game.__register_command(name, help)
end
function command.remove(name)
  commands[name] = nil
  game.__unregister_command(name)
end
function __command(name, ...)
  local fn = commands[name]
  if not fn then return false end
  fn(...)
  return true
end

function __frame()
  local now = game.time()
  local due = {}
  for key, t in pairs(timers) do
    if now >= t.at then due[#due + 1] = key end
  end
  for _, key in ipairs(due) do
    local t = timers[key]
    if t then
      if t.reps == 1 then
        timers[key] = nil
      else
        if t.reps > 1 then t.reps = t.reps - 1 end
        t.at = now + t.interval
      end
      local ok, err = xpcall(t.fn, debug.traceback)
      if not ok then
        timers[key] = nil
        print("lua error in timer " .. tostring(t.name) .. " (timer removed): " .. tostring(err))
      end
    end
  end
  local ready = {}
  for co, at in pairs(threads) do
    if now >= at then ready[#ready + 1] = co end
  end
  for _, co in ipairs(ready) do
    if threads[co] then resume(co) end
  end
  hook.run("frame")
  if __ui_frame then __ui_frame() end  -- the mod menus, over everything
end

function __event(name, ...)
  hook.run(name, ...)
end

-- Loads mods/<name>/mod.lua in its own environment: a mod's globals stay its
-- own, and everything global (game, hook, ...) is still visible through it.
-- MOD.file(path) names a file in the mod's folder; MOD.require(name) loads
-- one of its other scripts once, in the same environment.
function __load_mod(name, dir)
  local env = setmetatable({}, {__index = _G})
  local mod = {name = name, dir = dir}
  function mod.file(path) return dir .. "/" .. path end
  local loaded = {}
  function mod.require(module)
    if loaded[module] == nil then
      local path = dir .. "/" .. (module:gsub("%.", "/")) .. ".lua"
      local fn, err = loadfile(path, "t", env)
      if not fn then error(err, 2) end
      loaded[module] = fn(module)
      if loaded[module] == nil then loaded[module] = true end
    end
    return loaded[module]
  end
  env.MOD = mod
  local fn, err = loadfile(dir .. "/mod.lua", "t", env)
  if not fn then error(err, 0) end
  fn()
end
)LUA";

void remove_field(lua_State *L, const char *table, const char *field) {
    if (lua_getglobal(L, table) == LUA_TTABLE) {
        lua_pushnil(L);
        lua_setfield(L, -2, field);
    }
    lua_pop(L, 1);
}

void run_chunk(lua_State *L, int load_status) {
    if (load_status != LUA_OK) {
        console_print(std::string("lua error: ") + lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    protected_call(L, 0, 0);
}

std::filesystem::path script_path(const std::string &name) {
    std::filesystem::path path(name);
    std::error_code ec;
    if (path.is_absolute() || std::filesystem::exists(path, ec)) return path;
    path = lua_console_directory() / name;
    if (!path.has_extension()) path += ".lua";
    return path;
}

void raise_event(lua_State *L, const char *name, const char *argument = nullptr) {
    lua_getglobal(L, "__event");
    lua_pushstring(L, name);
    if (argument != nullptr) lua_pushstring(L, argument);
    protected_call(L, argument != nullptr ? 2 : 1, 0);
}

// --- mods ---------------------------------------------------------------------

std::vector<void (*)()> &reset_handlers() {
    static std::vector<void (*)()> handlers;
    return handlers;
}

std::filesystem::path disabled_list_path() { return lua_mods_directory() / "disabled.txt"; }

std::vector<std::string> read_disabled() {
    std::vector<std::string> names;
    std::ifstream in(disabled_list_path());
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        if (!line.empty() && line[0] != '#') names.push_back(line);
    }
    return names;
}

// Every mod folder (one holding a mod.lua), by name.
std::vector<std::pair<std::string, std::filesystem::path>> scan_mods() {
    std::vector<std::pair<std::string, std::filesystem::path>> mods;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(lua_mods_directory(), ec)) {
        std::error_code exists_ec;
        if (entry.is_directory(exists_ec) && std::filesystem::exists(entry.path() / "mod.lua", exists_ec))
            mods.emplace_back(entry.path().filename().string(), entry.path());
    }
    std::sort(mods.begin(), mods.end());
    return mods;
}

// The newest change to any script Lua loads at start (autorun and mods, and
// the mods' disabled list), so an edit can reload them.
std::filesystem::file_time_type newest_script_time() {
    std::filesystem::file_time_type newest{};
    std::error_code ec;
    const auto consider = [&](const std::filesystem::path &path) {
        std::error_code time_ec;
        const auto time = std::filesystem::last_write_time(path, time_ec);
        if (!time_ec && time > newest) newest = time;
    };
    for (const auto &entry : std::filesystem::directory_iterator(lua_console_directory() / "autorun", ec))
        if (entry.path().extension() == ".lua") consider(entry.path());
    ec.clear();
    consider(disabled_list_path());
    const std::filesystem::path mods = lua_mods_directory();
    for (auto it = std::filesystem::recursive_directory_iterator(mods, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() > 4) it.disable_recursion_pending();
        const auto extension = it->path().extension();
        if (extension == ".lua") consider(it->path());
    }
    return newest;
}

struct ModState {
    std::string name;
    bool loaded{false};
    std::string error;
};
std::vector<ModState> g_mod_states;

void load_mods(lua_State *L) {
    g_mod_states.clear();
    const std::vector<std::string> disabled = read_disabled();
    for (const auto &[name, dir] : scan_mods()) {
        if (std::find(disabled.begin(), disabled.end(), name) != disabled.end()) continue;
        console_print("lua: loading mod " + name);
        ModState state{name};
        lua_getglobal(L, "__load_mod");
        lua_pushstring(L, name.c_str());
        lua_pushstring(L, dir.generic_string().c_str());
        state.loaded = protected_call(L, 2, 0);
        if (!state.loaded) state.error = "failed to load (see the error above)";
        g_mod_states.push_back(std::move(state));
    }
}

} // namespace

void lua_console_on_reset(void (*handler)()) { reset_handlers().push_back(handler); }

std::filesystem::path lua_mods_directory() {
    std::error_code ec;
    if (const char *env = std::getenv("PSPRECOMP_MODS_DIR"); env != nullptr && *env != '\0') return env;
    const std::filesystem::path beside = executable_directory() / "mods";
    if (std::filesystem::is_directory(beside, ec)) return beside;
    if (!profile_mods_dir().empty() && std::filesystem::is_directory(profile_mods_dir(), ec))
        return profile_mods_dir();
    return beside;
}

std::vector<LuaModInfo> lua_console_mods() {
    const std::vector<std::string> disabled = read_disabled();
    std::vector<LuaModInfo> mods;
    for (const auto &[name, dir] : scan_mods()) {
        LuaModInfo info;
        info.name = name;
        info.directory = dir;
        info.enabled = std::find(disabled.begin(), disabled.end(), name) == disabled.end();
        for (const ModState &state : g_mod_states) {
            if (state.name != name) continue;
            info.loaded = state.loaded;
            info.error = state.error;
        }
        mods.push_back(std::move(info));
    }
    return mods;
}

void lua_console_set_mod_enabled(const std::string &name, bool enabled) {
    const auto mods = scan_mods();
    if (std::none_of(mods.begin(), mods.end(), [&](const auto &mod) { return mod.first == name; }))
        fail("no mod named " + name + " in " + lua_mods_directory().string());
    std::vector<std::string> disabled = read_disabled();
    disabled.erase(std::remove(disabled.begin(), disabled.end(), name), disabled.end());
    if (!enabled) disabled.push_back(name);
    std::ofstream out(disabled_list_path(), std::ios::trunc);
    if (!out) fail("cannot write " + disabled_list_path().string());
    out << "# Mods listed here are not loaded (mod_enable / mod_disable edit this file).\n";
    for (const std::string &entry : disabled) out << entry << "\n";
}

void lua_console_set_autoreload(bool on) { host().autoreload = on; }
bool lua_console_autoreload() { return host().autoreload; }

std::filesystem::path lua_console_directory() {
    std::error_code ec;
    if (const char *env = std::getenv("PSPRECOMP_LUA_DIR"); env != nullptr && *env != '\0') return env;
    const std::filesystem::path beside = executable_directory() / "lua";
    if (std::filesystem::is_directory(beside, ec)) return beside;
    if (!profile_lua_dir().empty() && std::filesystem::is_directory(profile_lua_dir(), ec))
        return profile_lua_dir();
    return beside;
}

void lua_console_start(psprecomp::Runtime &runtime, bool reset) {
    LuaHost &h = host();
    h.runtime = &runtime;
    if (h.state != nullptr && !reset) return;
    if (h.state != nullptr) {
        // Hooks into the game, drawings and sounds that the old scripts set up
        // go with them.
        for (void (*handler)() : reset_handlers()) handler();
        lua_detail::mod_api_reset();
        mod::remove_all_hooks(runtime);
        lua_close(h.state);
        h.state = nullptr;
        std::lock_guard<std::mutex> guard(g_commands_mutex);
        g_commands.clear();
    }
    static bool hooks_installed = false;
    if (!hooks_installed) {
        mod::install_mod_hooks(runtime);
        hooks_installed = true;
    }
    lua_State *L = luaL_newstate();
    if (L == nullptr) {
        console_print("lua error: cannot create a Lua state");
        return;
    }
    h.state = L;
    luaL_openlibs(L);
    // Scripts are code like any mod, but nothing in a game script needs to
    // start programs or quit the game out from under the player.
    remove_field(L, "os", "execute");
    remove_field(L, "os", "exit");
    remove_field(L, "io", "popen");
    lua_register(L, "print", l_print);
    luaL_newlib(L, kGameFunctions);
    lua_detail::open_mod_api(L);
    lua_setglobal(L, "game");
    const std::string directory = lua_console_directory().generic_string();
    if (lua_getglobal(L, "package") == LUA_TTABLE) {
        const std::string path = directory + "/?.lua;" + directory + "/?/init.lua";
        lua_pushlstring(L, path.data(), path.size());
        lua_setfield(L, -2, "path");
    }
    lua_pop(L, 1);
    lua_sethook(L, watchdog, LUA_MASKCOUNT, 100000);
    run_chunk(L, luaL_loadbufferx(L, kPrelude, std::char_traits<char>::length(kPrelude), "=prelude", "t"));
    lua_detail::run_mod_prelude(L);
    lua_detail::run_ui_prelude(L);

    // lua/autorun/*.lua, in name order.
    std::vector<std::filesystem::path> autorun;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(lua_console_directory() / "autorun", ec))
        if (entry.path().extension() == ".lua") autorun.push_back(entry.path());
    std::sort(autorun.begin(), autorun.end());
    for (const auto &path : autorun) {
        console_print("lua: running autorun/" + path.filename().string());
        run_chunk(L, luaL_loadfilex(L, path.string().c_str(), "t"));
    }
    load_mods(L);
    h.script_time = newest_script_time();
    h.watch_frames = 0u;
    // A level already running when Lua (re)starts has started for its scripts.
    h.last_player = local_player(runtime.memory());
    h.player_frames = h.last_player != 0u ? kLevelStartFramesDone : 0u;
    h.was_dead = false;
}

void lua_console_eval(const std::string &code) {
    lua_State *L = host().state;
    if (L == nullptr) fail("Lua is not running");
    const int top = lua_gettop(L);
    // Like the stand-alone interpreter: an expression prints its value.
    const std::string as_expression = "return " + code;
    if (luaL_loadbufferx(L, as_expression.data(), as_expression.size(), "=console", "t") != LUA_OK) {
        lua_pop(L, 1);
        if (luaL_loadbufferx(L, code.data(), code.size(), "=console", "t") != LUA_OK) {
            console_print(std::string("lua error: ") + lua_tostring(L, -1));
            lua_pop(L, 1);
            return;
        }
    }
    if (!protected_call(L, 0, LUA_MULTRET)) return;
    const int results = lua_gettop(L) - top;
    if (results > 0) {
        lua_getglobal(L, "print");
        lua_insert(L, top + 1);
        protected_call(L, results, 0);
    }
    lua_settop(L, top);
}

void lua_console_run_file(const std::string &name) {
    lua_State *L = host().state;
    if (L == nullptr) fail("Lua is not running");
    const std::filesystem::path path = script_path(name);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) fail("no script " + path.string());
    run_chunk(L, luaL_loadfilex(L, path.string().c_str(), "t"));
}

void lua_console_frame(psprecomp::Runtime &runtime) {
    LuaHost &h = host();
    lua_State *L = h.state;
    if (L == nullptr) return;
    h.runtime = &runtime;
    mod::object_hooks_frame(runtime);
    lua_detail::mod_api_frame(runtime);
    if (h.autoreload && ++h.watch_frames >= 30u) {
        h.watch_frames = 0u;
        if (newest_script_time() != h.script_time) {
            console_print("lua: a script changed -- reloading");
            lua_console_start(runtime, true);
            L = h.state;
            if (L == nullptr) return;
        }
    }
    GuestMemory &m = runtime.memory();
    const std::uint32_t player = local_player(m);
    // The player object exists a while before the level places it (its
    // position reads 0,0,0 until then), so level_start waits for that -- or
    // ~10 s, for a level that really starts at the origin.
    constexpr unsigned kLevelStartGiveUpFrames = 600u;
    h.player_frames = player != 0u && player == h.last_player ? h.player_frames + 1u : 0u;
    if (player != 0u && h.player_frames < kLevelStartFramesDone) {
        float p[3];
        position_of(m, player, p);
        if (p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f || h.player_frames >= kLevelStartGiveUpFrames) {
            h.player_frames = kLevelStartFramesDone;
            raise_event(L, "level_start");
        }
    }
    if (player == 0u && h.last_player != 0u) raise_event(L, "level_end");
    // Player_Die sets the flag, but some deaths (damage messages from mods)
    // reach GAME OVER without it: health at 0 in a started level counts too.
    const bool dead = player != 0u && (m.load8(player + kDeadFlag) != 0u ||
        (h.player_frames >= kLevelStartFramesDone && load_float(m, player + kHealth) <= 0.0f));
    if (dead && !h.was_dead) raise_event(L, "death");
    h.last_player = player;
    h.was_dead = dead;
    // Function keys (F2..F9, F12) for mods: hook.add("key", ...) gets "f2".
    const std::uint32_t keys = mod_input_take_function_keys();
    for (int bit = 0; bit < 24; ++bit) {
        if ((keys & (1u << bit)) == 0u) continue;
        const std::string name = "f" + std::to_string(bit + 1);
        raise_event(L, "key", name.c_str());
    }
    lua_getglobal(L, "__frame");
    protected_call(L, 0, 0);
}

bool lua_console_command(const std::vector<std::string> &args) {
    lua_State *L = host().state;
    if (L == nullptr || args.empty()) return false;
    {
        std::lock_guard<std::mutex> guard(g_commands_mutex);
        if (std::none_of(g_commands.begin(), g_commands.end(), [&](const auto &c) { return c.first == args[0]; }))
            return false;
    }
    lua_getglobal(L, "__command");
    for (const std::string &arg : args) lua_pushlstring(L, arg.data(), arg.size());
    protected_call(L, static_cast<int>(args.size()), 0);
    return true;
}

std::vector<std::pair<std::string, std::string>> lua_console_commands() {
    std::lock_guard<std::mutex> guard(g_commands_mutex);
    return g_commands;
}

namespace lua_detail {
psprecomp::Runtime &runtime() {
    if (host().runtime == nullptr) fail("the game is not running");
    return *host().runtime;
}
psprecomp::GuestMemory &memory() { return vcs::memory(); }
bool protected_call(lua_State *L, int nargs, int nresults) { return vcs::protected_call(L, nargs, nresults); }
std::uint32_t arg_address(lua_State *L, int index) { return vcs::arg_address(L, index); }
std::uint32_t arg_object(lua_State *L, int index) { return vcs::arg_object(L, index); }
lua_State *state() { return host().state; }
} // namespace lua_detail

} // namespace vcs
