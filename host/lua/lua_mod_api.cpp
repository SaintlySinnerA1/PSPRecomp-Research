// The modding half of the Lua API: calling game functions and reading their
// results, hooks on game functions, per-object overrides, mod memory, world
// queries (raycasts) and damage. The media half (models, drawing, sound, HUD)
// is in lua_media_api.cpp. Documented in MODDING.md.

#include "codedarms_game.hpp"
#include "game_adapter.hpp"
#include "console.hpp"
#include "console_lua_internal.hpp"
#include "mod_hooks.hpp"
#include "vcs_profile.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace vcs::lua_detail {
void open_media_api(lua_State *L);
void media_api_frame(psprecomp::Runtime &runtime);
void media_api_reset();

namespace {

using namespace game;

// Game functions the API uses (re/engine_notes.md).
constexpr std::uint32_t kFnObjMgrHitTestActors = 0x088EC0B0u;  // (mgr, list, p0*, p1*, mask, excludeId)
constexpr std::uint32_t kFnHitListReset = 0x088D61E4u;         // (list)
constexpr std::uint32_t kFnHitListCount = 0x088D61DCu;         // (list)
constexpr std::uint32_t kFnHitListGet = 0x088D61ECu;           // (list, i) -> record*
constexpr std::uint32_t kFnGameMsgAlloc = 0x088EC388u;         // (mgr) -> msg or 0
constexpr std::uint32_t kFnGameMsgSend3 = 0x088EC268u;         // (mgr, msg, id, sender, targetId, delay, targetObj)
constexpr std::uint32_t kFnGameMsgSetPayloadEnd = 0x088ED58Cu; // (msg, end)
constexpr std::uint32_t kFnHitPackPayload = 0x088EA3CCu;
constexpr std::uint32_t kFnObjIdAllocLocal = 0x088EB22Cu;
constexpr std::uint32_t kMgrHitList = 0x14Cu;

// Small vectors scripts pass to game functions (game.vec): a ring in mod
// memory, valid until the end of the frame.
constexpr std::uint32_t kTempBytes = 0x4000u;
std::uint32_t g_temp_base = 0u;
std::uint32_t g_temp_used = 0u;

std::uint32_t temp_alloc(std::uint32_t size) {
    size = (size + 15u) & ~15u;
    if (g_temp_base == 0u) {
        g_temp_base = mod::mod_alloc(runtime(), kTempBytes);
        if (g_temp_base == 0u) fail("mod memory full");
    }
    if (g_temp_used + size > kTempBytes) fail("too many game.vec values in one frame");
    const std::uint32_t address = g_temp_base + g_temp_used;
    g_temp_used += size;
    for (std::uint32_t i = 0; i < size; i += 4u) memory().store32(address + i, 0u);
    return address;
}

std::uint32_t temp_vec(float x, float y, float z, float w = 1.0f) {
    const std::uint32_t address = temp_alloc(16u);
    store_float(memory(), address, x);
    store_float(memory(), address + 4u, y);
    store_float(memory(), address + 8u, z);
    store_float(memory(), address + 12u, w);
    return address;
}

GuestCallResult call_now(std::uint32_t function, std::initializer_list<std::uint32_t> args,
                         std::initializer_list<float> fargs = {}, std::initializer_list<std::uint32_t> stack = {}) {
    GuestCallNow call;
    call.function = function;
    int i = 0;
    for (const std::uint32_t a : args) call.args[i++] = a;
    i = 0;
    for (const float f : fargs) call.fargs[i++] = f;
    for (const std::uint32_t s : stack) call.stack_args[call.stack_count++] = s;
    return call_guest_now(runtime(), call);
}

std::uint32_t object_manager() {
    const std::uint32_t manager = memory().load32(kObjMgr);
    if (!memory().contains(manager, 0x200u)) fail("no object manager (not in a level)");
    return manager;
}

float float_arg(lua_State *L, int index) { return static_cast<float>(luaL_checknumber(L, index)); }

// --- game.call ------------------------------------------------------------------

// game.call(fn, ...): integers (and symbol names) fill a0-a3,t0-t3 then the
// stack; Lua floats (1.0, not 1) fill f12-f19. Returns v0, f0, v1.
int l_call(lua_State *L) {
    GuestCallNow call;
    call.function = arg_address(L, 1);
    if (!host::game().code_range().contains(call.function) || (call.function & 3u) != 0u)
        fail(hex(call.function) + " is not in the game's code");
    int ints = 0, floats = 0;
    for (int i = 2; i <= lua_gettop(L); ++i) {
        if (lua_type(L, i) == LUA_TNUMBER && !lua_isinteger(L, i)) {
            if (floats >= 8) fail("at most 8 float arguments");
            call.fargs[floats++] = static_cast<float>(lua_tonumber(L, i));
            continue;
        }
        std::uint32_t value = 0u;
        if (lua_type(L, i) == LUA_TBOOLEAN) value = lua_toboolean(L, i) ? 1u : 0u;
        else if (!lua_isnil(L, i)) value = arg_address(L, i);
        if (ints < 8) call.args[ints++] = value;
        else if (call.stack_count < 8u) call.stack_args[call.stack_count++] = value;
        else fail("too many arguments");
    }
    const GuestCallResult result = call_guest_now(runtime(), call);
    lua_pushinteger(L, result.v0);
    lua_pushnumber(L, result.f0);
    lua_pushinteger(L, result.v1);
    return 3;
}

// --- memory ---------------------------------------------------------------------

int l_alloc(lua_State *L) {
    const lua_Integer size = luaL_checkinteger(L, 1);
    if (size <= 0 || size > 0x400000) fail("size out of range");
    const std::uint32_t address = mod::mod_alloc(runtime(), static_cast<std::uint32_t>(size));
    if (address == 0u) fail("mod memory full");
    lua_pushinteger(L, address);
    return 1;
}

int l_free(lua_State *L) {
    mod::mod_free(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_vec(lua_State *L) {
    lua_pushinteger(L, temp_vec(float_arg(L, 1), float_arg(L, 2), float_arg(L, 3),
                                static_cast<float>(luaL_optnumber(L, 4, 1.0))));
    return 1;
}

int l_readvec(lua_State *L) {
    const std::uint32_t address = arg_address(L, 1);
    require_range(memory(), address, 12u);
    for (std::uint32_t i = 0; i < 3u; ++i) lua_pushnumber(L, load_float(memory(), address + i * 4u));
    return 3;
}

// --- hooks ----------------------------------------------------------------------

const char *const kArgNames[8] = {"a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3"};
const char *const kFloatNames[4] = {"f12", "f13", "f14", "f15"};

// The table a handler gets: the arguments by register name, sp and ra, and
// after the call v0/v1/f0. What the handler writes back to a0-t3/f12-f15
// changes the arguments the game's function sees.
void push_call_table(lua_State *L, const psprecomp::AllegrexContext &ctx) {
    lua_createtable(L, 0, 20);
    for (int i = 0; i < 8; ++i) {
        lua_pushinteger(L, ctx.gpr[4 + i]);
        lua_setfield(L, -2, kArgNames[i]);
    }
    for (int i = 0; i < 4; ++i) {
        lua_pushnumber(L, ctx.fpr[12 + i]);
        lua_setfield(L, -2, kFloatNames[i]);
    }
    lua_pushinteger(L, ctx.gpr[29]);
    lua_setfield(L, -2, "sp");
    lua_pushinteger(L, ctx.gpr[31]);
    lua_setfield(L, -2, "ra");
    lua_pushinteger(L, ctx.gpr[2]);
    lua_setfield(L, -2, "v0");
    lua_pushinteger(L, ctx.gpr[3]);
    lua_setfield(L, -2, "v1");
    lua_pushnumber(L, ctx.fpr[0]);
    lua_setfield(L, -2, "f0");
}

void read_back_args(lua_State *L, int table, psprecomp::AllegrexContext &ctx) {
    for (int i = 0; i < 8; ++i) {
        lua_getfield(L, table, kArgNames[i]);
        if (lua_isinteger(L, -1)) ctx.set_gpr(4 + i, static_cast<std::uint32_t>(lua_tointeger(L, -1)));
        lua_pop(L, 1);
    }
    for (int i = 0; i < 4; ++i) {
        lua_getfield(L, table, kFloatNames[i]);
        if (lua_type(L, -1) == LUA_TNUMBER) ctx.fpr[12 + i] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
}

// A handler's return value as the function's result: an integer is v0, a
// float f0, true means "skip, leave v0 as is".
void apply_result(lua_State *L, int index, psprecomp::AllegrexContext &ctx) {
    if (lua_isinteger(L, index)) ctx.set_gpr(2, static_cast<std::uint32_t>(lua_tointeger(L, index)));
    else if (lua_type(L, index) == LUA_TNUMBER) ctx.fpr[0] = static_cast<float>(lua_tonumber(L, index));
}

bool function_hook_callback(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx, std::uint32_t address,
                            mod::HookPhase phase) {
    lua_State *L = state();
    if (L == nullptr) return false;
    const int top = lua_gettop(L);
    lua_getglobal(L, "__hook_dispatch");
    lua_pushinteger(L, address);
    lua_pushstring(L, phase == mod::HookPhase::before ? "before" : "after");
    push_call_table(L, ctx);
    const int table = lua_gettop(L);
    lua_pushvalue(L, table);
    lua_insert(L, top + 1);  // keep a reference below the call
    bool skip = false;
    if (protected_call(L, 3, 1)) {
        const int result = lua_gettop(L);
        if (phase == mod::HookPhase::before) {
            read_back_args(L, top + 1, ctx);
            if (!lua_isnil(L, result) && !(lua_isboolean(L, result) && !lua_toboolean(L, result))) {
                skip = true;
                apply_result(L, result, ctx);
            }
        } else if (!lua_isnil(L, result)) {
            apply_result(L, result, ctx);
        }
    }
    lua_settop(L, top);
    return skip;
}

bool object_hook_callback(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx, std::uint32_t object, int slot,
                          std::uint32_t original) {
    lua_State *L = state();
    if (L == nullptr) return false;
    const int top = lua_gettop(L);
    lua_getglobal(L, "__override_dispatch");
    lua_pushinteger(L, object);
    if (slot < 0) lua_pushstring(L, "state");
    else lua_pushinteger(L, slot);
    push_call_table(L, ctx);
    lua_pushinteger(L, object);
    lua_setfield(L, -2, "object");
    lua_pushinteger(L, original);
    lua_setfield(L, -2, "original");
    lua_pushvalue(L, -1);
    lua_insert(L, top + 1);
    bool skip = false;
    if (protected_call(L, 3, 1)) {
        const int result = lua_gettop(L);
        read_back_args(L, top + 1, ctx);
        if (!lua_isnil(L, result) && !(lua_isboolean(L, result) && !lua_toboolean(L, result))) {
            skip = true;
            apply_result(L, result, ctx);
        }
    }
    lua_settop(L, top);
    return skip;
}

int l_hook_install(lua_State *L) {
    mod::hook_function(runtime(), arg_address(L, 1), lua_toboolean(L, 2) != 0);
    lua_pushinteger(L, memory().canonical(arg_address(L, 1)));
    return 1;
}

int l_hook_uninstall(lua_State *L) {
    mod::unhook_function(runtime(), arg_address(L, 1));
    return 0;
}

int l_override_install(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    if (lua_type(L, 2) == LUA_TSTRING && std::strcmp(lua_tostring(L, 2), "state") == 0)
        mod::override_object_state(runtime(), object);
    else mod::override_object_method(runtime(), object, static_cast<int>(luaL_checkinteger(L, 2)));
    lua_pushinteger(L, object);
    return 1;
}

int l_override_uninstall(lua_State *L) {
    const std::uint32_t object = arg_object(L, 1);
    if (lua_isnoneornil(L, 2)) mod::restore_object(runtime(), object, -1, true);
    else if (lua_type(L, 2) == LUA_TSTRING) mod::restore_object(runtime(), object, -1, false);
    else mod::restore_object(runtime(), object, static_cast<int>(luaL_checkinteger(L, 2)), false);
    return 0;
}

// --- world ----------------------------------------------------------------------

// game.raycast(x1,y1,z1, x2,y2,z2 [, mask [, exclude]]) -> nil, or the
// nearest hit: x, y, z, nx, ny, nz, id (of the object hit; the level is one
// too), typeword. mask: 0x208 level and doors/props (default), | 0x40 creatures.
int l_raycast(lua_State *L) {
    const float p0[3] = {float_arg(L, 1), float_arg(L, 2), float_arg(L, 3)};
    const float p1[3] = {float_arg(L, 4), float_arg(L, 5), float_arg(L, 6)};
    const std::uint32_t mask = static_cast<std::uint32_t>(luaL_optinteger(L, 7, 0x208));
    std::uint32_t exclude = 0u;
    if (!lua_isnoneornil(L, 8)) exclude = memory().load32(arg_object(L, 8) + kObjId);
    const std::uint32_t manager = object_manager();
    // The manager holds a pointer to the shared hit list (Actor_RaycastLevel
    // does the same load).
    const std::uint32_t list = memory().load32(manager + kMgrHitList);
    if (!memory().contains(list, 0x10Cu)) fail("no hit list (not in a level)");
    call_now(kFnHitListReset, {list});
    const std::uint32_t a = temp_vec(p0[0], p0[1], p0[2]);
    const std::uint32_t b = temp_vec(p1[0], p1[1], p1[2]);
    const GuestCallResult hit = call_now(kFnObjMgrHitTestActors, {manager, list, a, b, mask, exclude});
    if (hit.v0 == 0u) {
        call_now(kFnHitListReset, {list});
        return 0;
    }
    const std::uint32_t count = call_now(kFnHitListCount, {list}).v0;
    std::uint32_t best = 0u;
    float best_distance = 0.0f;
    for (std::uint32_t i = 0; i < count && i < 128u; ++i) {
        const std::uint32_t record = call_now(kFnHitListGet, {list, i}).v0;
        if (!memory().contains(record, 0x80u)) continue;
        float d = 0.0f;
        for (std::uint32_t k = 0; k < 3u; ++k) {
            const float delta = load_float(memory(), record + 0x10u + k * 4u) - p0[k];
            d += delta * delta;
        }
        if (best == 0u || d < best_distance) {
            best = record;
            best_distance = d;
        }
    }
    if (best == 0u) {
        call_now(kFnHitListReset, {list});
        return 0;
    }
    for (std::uint32_t k = 0; k < 3u; ++k) lua_pushnumber(L, load_float(memory(), best + 0x10u + k * 4u));
    for (std::uint32_t k = 0; k < 3u; ++k) lua_pushnumber(L, load_float(memory(), best + 0x20u + k * 4u));
    lua_pushinteger(L, memory().load32(best + 0x74u));
    lua_pushinteger(L, memory().load32(best + 0x78u));
    // The list is shared with the game: leave it empty as the game expects.
    call_now(kFnHitListReset, {list});
    return 8;
}

// --- damage ---------------------------------------------------------------------

// game.damage(target, attack [, attacker [, kind]]): hits like a bullet does:
// a game "hit" message, so health, hurt reactions, sounds and death follow the
// game's own rules (armour lowers it; see Actor_ApplyDamage). attacker is an
// object (default the player); kind a bullet kind for the reaction (default 0).
int l_damage(lua_State *L) {
    GuestMemory &m = memory();
    const std::uint32_t target = arg_object(L, 1);
    const lua_Integer attack = luaL_checkinteger(L, 2);
    if (attack < 0 || attack > 32767) fail("attack out of range (0-32767)");
    const std::uint32_t player = local_player(m);
    const std::uint32_t attacker = lua_isnoneornil(L, 3) ? player : arg_object(L, 3);
    const lua_Integer kind = luaL_optinteger(L, 4, 0);
    const std::uint32_t source_type = 0x340000u | (static_cast<std::uint32_t>(kind) & 0xFFFFu);
    const std::uint32_t manager = object_manager();
    const std::uint32_t message = call_now(kFnGameMsgAlloc, {manager}).v0;
    if (message == 0u) fail("the game's message pool is full this frame");
    const std::uint32_t sender = call_now(kFnObjIdAllocLocal, {}).v0;
    float target_position[3], attacker_position[3] = {0, 0, 0};
    position_of(m, target, target_position);
    if (attacker != 0u) position_of(m, attacker, attacker_position);
    float dir[3] = {target_position[0] - attacker_position[0], target_position[1] - attacker_position[1],
                    target_position[2] - attacker_position[2]};
    const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (length > 0.001f) for (float &d : dir) d /= length;
    else dir[0] = dir[1] = 0.0f, dir[2] = 1.0f;
    const std::uint32_t attacker_id = attacker != 0u ? m.load32(attacker + kObjId) : 0u;
    // Enemies ignore "friendly fire" from a non-player (slot < 0): hitting an
    // enemy is always done as player slot 0.
    const std::int32_t attacker_slot = is_player(m, target) && !is_player(m, attacker) ? -1 : 0;
    std::uint32_t dir_z_bits;
    std::memcpy(&dir_z_bits, &dir[2], 4);
    const GuestCallResult end = call_now(
        kFnHitPackPayload,
        {message, source_type, 0u, static_cast<std::uint32_t>(attack), 0u, 12u, 0u, source_type},
        {target_position[0], target_position[1] + 10.0f, target_position[2], dir[0], dir[1], dir[2], dir[0], dir[1]},
        {dir_z_bits, attacker_id, static_cast<std::uint32_t>(attacker_slot)});
    call_now(kFnGameMsgSetPayloadEnd, {message, end.v0});
    call_now(kFnGameMsgSend3, {manager, message, 4u, sender, m.load32(target + kObjId), 0u, target});
    return 0;
}

const luaL_Reg kModFunctions[] = {
    {"call", guarded<l_call>},
    {"alloc", guarded<l_alloc>},
    {"free", guarded<l_free>},
    {"vec", guarded<l_vec>},
    {"readvec", guarded<l_readvec>},
    {"raycast", guarded<l_raycast>},
    {"damage", guarded<l_damage>},
    {"__hook_install", guarded<l_hook_install>},
    {"__hook_uninstall", guarded<l_hook_uninstall>},
    {"__override_install", guarded<l_override_install>},
    {"__override_uninstall", guarded<l_override_uninstall>},
    {nullptr, nullptr},
};

// hook / override bookkeeping in Lua: several named handlers per function.
constexpr const char *kModPrelude = R"LUA(
local game = game
local hooks = {}      -- address -> {before = {name = fn}, after = {...}}
local function address_of(fn)
  if type(fn) == "string" then return game.sym(fn) end
  return fn
end

-- game.hook(fn, name, handler [, "after"]): fn is an address or a name from
-- re/symbols.txt. A "before" handler gets the call table (a0..t3, f12..f15,
-- sp, ra); changing a0..t3/f12..f15 changes the arguments; returning a value
-- skips the game's function and returns that (integer -> v0, float -> f0,
-- true -> skip with v0 untouched). An "after" handler also sees v0/v1/f0 and
-- may return a replacement result.
function game.hook(fn, name, handler, phase)
  phase = phase or "before"
  assert(phase == "before" or phase == "after", "phase must be \"before\" or \"after\"")
  assert(type(handler) == "function", "handler must be a function")
  local address = game.__hook_install(address_of(fn), phase == "after")
  hooks[address] = hooks[address] or {before = {}, after = {}}
  hooks[address][phase][name] = handler
  return address
end

function game.unhook(fn, name)
  local address = address_of(fn)
  local entry = hooks[address]
  if not entry then return end
  entry.before[name] = nil
  entry.after[name] = nil
  if next(entry.before) == nil and next(entry.after) == nil then
    hooks[address] = nil
    game.__hook_uninstall(address)
  end
end

function __hook_dispatch(address, phase, call)
  local entry = hooks[address]
  if not entry then return nil end
  local list = entry[phase]
  local names = {}
  for name in pairs(list) do names[#names + 1] = name end
  table.sort(names, function(a, b) return tostring(a) < tostring(b) end)
  local result
  for _, name in ipairs(names) do
    local fn = list[name]
    local ok, value = xpcall(fn, debug.traceback, call)
    if not ok then
      list[name] = nil
      print("lua error in hook " .. game.name(address) .. "/" .. tostring(name) .. " (removed): " .. tostring(value))
    elseif value ~= nil and result == nil then
      result = value
      if phase == "after" then
        if math.type(value) == "integer" then call.v0 = value else call.f0 = value end
      end
    end
  end
  return result
end

-- game.override(obj, slot | "state", handler): this one object's vtable
-- slot (message n = slot n + 5) or its per-frame state function runs
-- handler(call) instead -- call.object, call.original (the game's code) and
-- the registers. Return nil/false to let the game's code run after it,
-- anything else to skip it. game.restore(obj [, slot]) undoes it.
local overrides = {}  -- object -> {slot = fn}
function game.override(obj, slot, handler)
  assert(type(handler) == "function", "handler must be a function")
  local object = game.__override_install(obj, slot)
  overrides[object] = overrides[object] or {}
  overrides[object][slot] = handler
  return object
end

function game.restore(obj, slot)
  local object = obj
  if obj and obj < 0x08000000 then object = game.find(obj) end
  if not object then return end
  game.__override_uninstall(object, slot)
  if overrides[object] then
    if slot == nil then overrides[object] = nil else overrides[object][slot] = nil end
  end
end

function __override_dispatch(object, slot, call)
  local list = overrides[object]
  local fn = list and list[slot]
  if not fn then return nil end
  local ok, value = xpcall(fn, debug.traceback, call)
  if not ok then
    list[slot] = nil
    print("lua error in override " .. tostring(slot) .. " (game code runs again): " .. tostring(value))
    return nil
  end
  return value
end

-- Forget overrides of objects that are gone.
hook.add("frame", "__overrides", function()
  for object, list in pairs(overrides) do
    if not game.__alive(object) then overrides[object] = nil end
  end
end)

-- game.ground(x, y, z [, down]) -> the floor height below (or nil).
function game.ground(x, y, z, down)
  local hx, hy, hz, nx, ny = game.raycast(x, y + 15, z, x, y - (down or 400), z)
  if hx and ny > 0 then return hy end
  return nil
end

-- game.los(a, b) -> true when nothing solid is between objects a and b.
function game.los(a, b, height)
  height = height or 15
  local ax, ay, az = game.pos(a)
  local bx, by, bz = game.pos(b)
  local hit = game.raycast(ax, ay + height, az, bx, by + height, bz)
  return hit == nil
end
)LUA";

int l_alive(lua_State *L) {
    const auto object = static_cast<std::uint32_t>(luaL_checkinteger(L, 1));
    bool alive = false;
    for (const std::uint32_t o : live_objects(memory()))
        if (o == object) alive = true;
    lua_pushboolean(L, alive);
    return 1;
}

} // namespace

void open_mod_api(lua_State *L) {
    // `game` is on the top of the stack.
    luaL_setfuncs(L, kModFunctions, 0);
    lua_pushcfunction(L, guarded<l_alive>);
    lua_setfield(L, -2, "__alive");
    mod::set_function_hook_callback(function_hook_callback);
    mod::set_object_hook_callback(object_hook_callback);
    open_media_api(L);
}

// Runs once the prelude (hook, timer, ...) exists: called from the host after it.
void run_mod_prelude(lua_State *L) {
    if (luaL_loadbufferx(L, kModPrelude, std::char_traits<char>::length(kModPrelude), "=mod_prelude", "t") != LUA_OK) {
        console_print(std::string("lua error: ") + lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    protected_call(L, 0, 0);
}

void mod_api_frame(psprecomp::Runtime &runtime) {
    g_temp_used = 0u;
    host::game().on_mod_settings_changed(runtime);
    media_api_frame(runtime);
}

void mod_api_reset() {
    g_temp_base = 0u;  // the mod heap is cleared with the hooks
    g_temp_used = 0u;
    media_api_reset();
}

} // namespace vcs::lua_detail
