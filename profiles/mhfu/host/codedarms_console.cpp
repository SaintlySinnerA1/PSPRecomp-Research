// The console's commands: sandbox tools on top of the game's own functions and
// data, as named in re/symbols.txt. Every command runs on the emulation thread
// between two game frames (codedarms_console_tick); game functions they call
// are queued with queue_guest_call and run right after the tick, in order.

#include "console.hpp"
#include "console_lua.hpp"
#include "codedarms_game.hpp"
#include "guest_symbols.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vcs {

namespace game {
std::filesystem::path executable_directory() {
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length != 0u && length < MAX_PATH) return std::filesystem::path(buffer).parent_path();
#endif
    return std::filesystem::current_path();
}
} // namespace game

namespace {

using namespace game;
using Args = std::vector<std::string>;

struct Context {
    psprecomp::Runtime &runtime;
    GuestMemory &memory;
};

bool g_god = false;
bool g_infinite_ammo = false;
int g_exec_depth = 0;

void execute_line(Context &ctx, const std::string &line);

// --- parsing ----------------------------------------------------------------

Args tokenize(const std::string &text) {
    Args words;
    std::string word;
    bool quoted = false, any = false;
    for (const char c : text) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (any) words.push_back(word);
            word.clear();
            any = false;
        } else {
            word += c;
            any = true;
        }
    }
    if (any) words.push_back(word);
    return words;
}

// Commands separated by ';' (not inside quotes).
std::vector<std::string> split_commands(const std::string &line) {
    std::vector<std::string> commands;
    std::string current;
    bool quoted = false;
    for (const char c : line) {
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) {
            commands.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    commands.push_back(current);
    return commands;
}

bool parse_switch(const Args &args, bool current) {
    if (args.size() < 2u) return !current;
    const std::string &word = args[1];
    if (word == "1" || word == "on" || word == "true") return true;
    if (word == "0" || word == "off" || word == "false") return false;
    fail("expected on or off, got " + word);
}

std::uint32_t require_player(const Context &ctx) {
    const std::uint32_t player = local_player(ctx.memory);
    if (player == 0u) fail("no player (not in a level)");
    return player;
}

// --- commands ---------------------------------------------------------------

struct Command {
    const char *name;
    const char *usage;
    const char *help;
    void (*run)(Context &, const Args &);
    bool symbol_argument;  // Tab completes guest symbol names after the name
};
extern const Command kCommands[];
extern const std::size_t kCommandCount;

const Command *find_command(const std::string &name) {
    for (std::size_t i = 0; i < kCommandCount; ++i)
        if (name == kCommands[i].name) return &kCommands[i];
    return nullptr;
}

void cmd_help(Context &, const Args &args) {
    if (args.size() >= 2u) {
        const Command *command = find_command(args[1]);
        if (command == nullptr) {
            for (const auto &[name, help] : lua_console_commands()) {
                if (name != args[1]) continue;
                console_printf("%s (added by a script)", name.c_str());
                console_printf("  %s", help.c_str());
                return;
            }
            fail("unknown command: " + args[1]);
        }
        console_printf("%s %s", command->name, command->usage);
        console_printf("  %s", command->help);
        return;
    }
    for (std::size_t i = 0; i < kCommandCount; ++i)
        console_printf("%-9s %-34s %s", kCommands[i].name, kCommands[i].usage, kCommands[i].help);
    for (const auto &[name, help] : lua_console_commands())
        console_printf("%-9s %-34s %s", name.c_str(), "(script)", help.c_str());
    console_print("Commands can be chained with ';'. Up/Down: history, Tab: complete, PgUp/PgDn: scroll, Esc: close.");
}

void cmd_clear(Context &, const Args &) { console_clear(); }

void cmd_echo(Context &, const Args &args) {
    std::string text;
    for (std::size_t i = 1; i < args.size(); ++i) text += (i > 1 ? " " : "") + args[i];
    console_print(text);
}

void run_file(Context &ctx, const std::filesystem::path &path, bool quiet_if_missing) {
    std::ifstream in(path);
    if (!in) {
        if (!quiet_if_missing) fail("cannot open " + path.string());
        return;
    }
    if (g_exec_depth >= 8) fail("exec nested too deep");
    ++g_exec_depth;
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) continue;
        execute_line(ctx, line);
    }
    --g_exec_depth;
}

void cmd_exec(Context &ctx, const Args &args) {
    if (args.size() < 2u) fail("usage: exec <file>");
    if (std::filesystem::path(args[1]).extension() == ".lua") return lua_console_run_file(args[1]);
    std::filesystem::path path(args[1]);
    if (path.is_relative() && !std::filesystem::exists(path)) path = executable_directory() / path;
    run_file(ctx, path, false);
}

void cmd_god(Context &ctx, const Args &args) {
    g_god = parse_switch(args, g_god);
    console_printf("god %s", g_god ? "on" : "off");
    (void)ctx;
}

void cmd_infammo(Context &, const Args &args) {
    g_infinite_ammo = parse_switch(args, g_infinite_ammo);
    console_printf("infammo %s (reserve ammo stays full)", g_infinite_ammo ? "on" : "off");
}

void cmd_heal(Context &ctx, const Args &) {
    const std::uint32_t player = require_player(ctx);
    if (ctx.memory.load8(player + kDeadFlag) != 0u) fail("too late: the player is dead");
    heal(ctx.memory, player);
    console_printf("health %.0f", load_float(ctx.memory, player + kHealth));
}

void cmd_pos(Context &ctx, const Args &) {
    const std::uint32_t player = require_player(ctx);
    float p[3];
    position_of(ctx.memory, player, p);
    constexpr float kDegrees = 57.2957795f;
    console_printf("pos %.2f %.2f %.2f  yaw %.1f  pitch %.1f  health %.0f/%d", p[0], p[1], p[2],
                   load_float(ctx.memory, player + kYaw) * kDegrees, load_float(ctx.memory, player + kPitch) * kDegrees,
                   load_float(ctx.memory, player + kHealth),
                   static_cast<std::int16_t>(ctx.memory.load16(player + kMaxHealth)));
}

void cmd_tp(Context &ctx, const Args &args) {
    if (args.size() != 4u) fail("usage: tp <x> <y> <z>   (~ for relative: tp ~ ~40 ~)");
    const std::uint32_t player = require_player(ctx);
    float current[3], target[3];
    position_of(ctx.memory, player, current);
    for (int i = 0; i < 3; ++i) {
        const std::string &word = args[static_cast<std::size_t>(i) + 1u];
        if (!word.empty() && word[0] == '~')
            target[i] = current[i] + (word.size() > 1u ? parse_float(word.substr(1)) : 0.0f);
        else
            target[i] = parse_float(word);
    }
    teleport(ctx.memory, player, target);
    console_printf("teleported to %.2f %.2f %.2f", target[0], target[1], target[2]);
}

void cmd_face(Context &ctx, const Args &args) {
    if (args.size() != 2u) fail("usage: face <degrees>   (0 = +Z; ~ for relative: face ~90)");
    const std::uint32_t player = require_player(ctx);
    constexpr float kRadians = 0.0174532925f;
    const std::string &word = args[1];
    float yaw = !word.empty() && word[0] == '~'
        ? load_float(ctx.memory, player + kYaw) + (word.size() > 1u ? parse_float(word.substr(1)) : 0.0f) * kRadians
        : parse_float(word) * kRadians;
    yaw = std::remainder(yaw, 6.28318531f);
    store_float(ctx.memory, player + kYaw, yaw);
    console_printf("facing %.1f", yaw / kRadians);
}

void cmd_goto(Context &ctx, const Args &args) {
    if (args.size() != 2u) fail("usage: goto <object id>");
    const std::uint32_t player = require_player(ctx);
    const std::uint32_t object = find_object(ctx.memory, static_cast<std::uint32_t>(parse_int(args[1])));
    if (object == 0u) fail("no object with id " + args[1]);
    float target[3];
    position_of(ctx.memory, object, target);
    teleport(ctx.memory, player, target);
    console_printf("teleported to %.2f %.2f %.2f", target[0], target[1], target[2]);
}

void cmd_ents(Context &ctx, const Args &args) {
    const std::string filter = args.size() >= 2u ? args[1] : "actors";
    std::uint32_t mask = kFlagCreature | kFlagItem | kFlagGimmick;
    if (filter == "creatures" || filter == "enemies") mask = kFlagCreature;
    else if (filter == "items") mask = kFlagItem;
    else if (filter == "gimmicks") mask = kFlagGimmick;
    else if (filter == "all") mask = 0u;
    else if (filter != "actors") fail("usage: ents [actors|creatures|items|gimmicks|all]");
    const std::vector<std::uint32_t> objects = live_objects(ctx.memory);
    if (objects.empty()) fail("no object manager (not in a level)");
    const std::uint32_t player = local_player(ctx.memory);
    float origin[3] = {0, 0, 0};
    if (player != 0u) position_of(ctx.memory, player, origin);
    std::size_t shown = 0u;
    for (const std::uint32_t object : objects) {
        const std::uint32_t flags = ctx.memory.load32(object + kObjFlags);
        if (mask != 0u && (flags & mask) == 0u) continue;
        if (ctx.memory.load8(object + kObjKilled) != 0u) continue;
        float p[3];
        position_of(ctx.memory, object, p);
        const float distance = std::sqrt((p[0] - origin[0]) * (p[0] - origin[0]) + (p[1] - origin[1]) * (p[1] - origin[1]) +
                                         (p[2] - origin[2]) * (p[2] - origin[2]));
        const std::uint32_t typeword = ctx.memory.load32(object + kObjTypeWord);
        char line[256];
        int length = std::snprintf(line, sizeof(line), "id %-5u type %02X:%04X  %-8s at %8.1f %8.1f %8.1f  dist %6.1f",
                                   ctx.memory.load32(object + kObjId), typeword >> 16, typeword & 0xFFFFu,
                                   is_player(ctx.memory, object) ? "PLAYER" : kind_of(flags), p[0], p[1], p[2], distance);
        if ((flags & kFlagCreature) != 0u && length > 0 && static_cast<std::size_t>(length) < sizeof(line))
            std::snprintf(line + length, sizeof(line) - static_cast<std::size_t>(length), "  hp %.0f",
                          load_float(ctx.memory, object + kHealth));
        console_print(std::string(line) + "  " + hex(object));
        if (++shown >= 80u) {
            console_print("... (first 80 shown)");
            break;
        }
    }
    if (shown == 0u) console_print("none");
}

void cmd_enemies(Context &ctx, const Args &) {
    std::string row;
    for (std::uint32_t i = 0; i < kEnemyTypeCount; ++i) {
        const std::uint32_t typeword = ctx.memory.load32(kEnemyTypeWords + i * 4u);
        char cell[32];
        std::snprintf(cell, sizeof(cell), "%2u: %02X:%04X   ", i, typeword >> 16, typeword & 0xFFFFu);
        row += cell;
        if (i % 6u == 5u || i + 1u == kEnemyTypeCount) {
            console_print(row);
            row.clear();
        }
    }
    console_print("spawn <index> spawns one in front of you (index into this table).");
}

void cmd_spawn(Context &ctx, const Args &args) {
    if (args.size() < 2u) fail("usage: spawn <enemy index | 0xTYPEWORD> [distance=60] [count=1]");
    const std::uint32_t player = require_player(ctx);
    const std::uint32_t typeword = enemy_typeword(ctx.memory, parse_int(args[1]));
    const float distance = args.size() >= 3u ? parse_float(args[2]) : 60.0f;
    const int count = args.size() >= 4u ? static_cast<int>(std::clamp<std::int64_t>(parse_int(args[3]), 1, 32)) : 1;
    float origin[3];
    position_of(ctx.memory, player, origin);
    const float yaw = load_float(ctx.memory, player + kYaw);
    float forward_x = 0.0f, forward_z = 0.0f;
    forward_of(yaw, forward_x, forward_z);
    const float side_x = -forward_z, side_z = forward_x;
    for (int i = 0; i < count; ++i) {
        const float spread = (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * 20.0f;
        const float x = origin[0] + forward_x * distance + side_x * spread;
        const float z = origin[2] + forward_z * distance + side_z * spread;
        // Facing back at the player.
        const std::uint32_t id = spawn_at(ctx.memory, typeword, x, origin[1], z, yaw + 3.14159265f);
        console_printf("spawned %02X:%04X as id %u at %.1f %.1f %.1f", typeword >> 16, typeword & 0xFFFFu, id, x,
                       origin[1], z);
    }
}

void cmd_remove(Context &ctx, const Args &args) {
    if (args.size() != 2u) fail("usage: remove <id | enemies | items>");
    std::vector<std::uint32_t> targets;
    if (args[1] == "enemies" || args[1] == "items") {
        const std::uint32_t mask = args[1] == "enemies" ? kFlagCreature : kFlagItem;
        for (const std::uint32_t object : live_objects(ctx.memory))
            if ((ctx.memory.load32(object + kObjFlags) & mask) != 0u && !is_player(ctx.memory, object) &&
                ctx.memory.load8(object + kObjKilled) == 0u)
                targets.push_back(object);
    } else {
        const std::uint32_t object = find_object(ctx.memory, static_cast<std::uint32_t>(parse_int(args[1])));
        if (object == 0u) fail("no object with id " + args[1]);
        if (is_player(ctx.memory, object)) fail("that is a player");
        targets.push_back(object);
    }
    for (const std::uint32_t object : targets) call_guest(kFnGameObjectKill, object, 0u);
    console_printf("removed %zu object(s)", targets.size());
}

void cmd_sound(Context &, const Args &args) {
    if (args.size() != 2u) fail("usage: sound <code>");
    call_guest(kFnSdPlayChecked, static_cast<std::uint32_t>(parse_int(args[1])), 1u);
}

void cmd_peek(Context &ctx, const Args &args) {
    if (args.size() < 2u) fail("usage: peek <address|symbol> [count] [b|h|w|f|s]");
    const std::uint32_t address = parse_address(args[1]);
    const std::uint32_t count = args.size() >= 3u ? static_cast<std::uint32_t>(std::clamp<std::int64_t>(parse_int(args[2]), 1, 256)) : 1u;
    const std::string kind = args.size() >= 4u ? args[3] : "w";
    if (kind == "s") {
        require_range(ctx.memory, address, 1u);
        console_printf("%s: \"%s\"", hex(address).c_str(), ctx.memory.read_c_string(address, 512u).c_str());
        return;
    }
    const std::uint32_t size = kind == "b" ? 1u : kind == "h" ? 2u : (kind == "w" || kind == "f") ? 4u : 0u;
    if (size == 0u) fail("type is b, h, w, f or s");
    require_range(ctx.memory, address, count * size);
    const std::uint32_t per_row = 16u / size;
    for (std::uint32_t row = 0; row < count; row += per_row) {
        std::string text = hex(address + row * size) + ":";
        for (std::uint32_t i = row; i < count && i < row + per_row; ++i) {
            const std::uint32_t at = address + i * size;
            char cell[32];
            if (kind == "b") std::snprintf(cell, sizeof(cell), " %02X", ctx.memory.load8(at));
            else if (kind == "h") std::snprintf(cell, sizeof(cell), " %04X", ctx.memory.load16(at));
            else if (kind == "w") std::snprintf(cell, sizeof(cell), " %08X", ctx.memory.load32(at));
            else std::snprintf(cell, sizeof(cell), " %g", static_cast<double>(load_float(ctx.memory, at)));
            text += cell;
        }
        if (row == 0u)
            if (const std::string name = guest_symbol(address); !name.empty()) text += "   <" + name + ">";
        console_print(text);
    }
}

void cmd_poke(Context &ctx, const Args &args) {
    if (args.size() < 3u) fail("usage: poke <address|symbol> <value> [b|h|w|f]");
    const std::uint32_t address = parse_address(args[1]);
    std::string kind = args.size() >= 4u ? args[3] : "";
    if (kind.empty()) kind = args[2].find('.') != std::string::npos ? "f" : "w";
    const std::uint32_t size = kind == "b" ? 1u : kind == "h" ? 2u : (kind == "w" || kind == "f") ? 4u : 0u;
    if (size == 0u) fail("type is b, h, w or f");
    require_range(ctx.memory, address, size);
    if (kind == "f") store_float(ctx.memory, address, parse_float(args[2]));
    else {
        const auto value = static_cast<std::uint32_t>(parse_int(args[2]));
        if (size == 1u) ctx.memory.store8(address, static_cast<std::uint8_t>(value));
        else if (size == 2u) ctx.memory.store16(address, static_cast<std::uint16_t>(value));
        else ctx.memory.store32(address, value);
    }
    console_printf("%s <- %s (%s)", hex(address).c_str(), args[2].c_str(), kind.c_str());
}

void cmd_call(Context &, const Args &args) {
    if (args.size() < 2u || args.size() > 8u) fail("usage: call <function> [up to 6 integer arguments]");
    const std::uint32_t function = parse_address(args[1]);
    if (function < 0x08804000u || function >= 0x09D65580u || (function & 3u) != 0u)
        fail(hex(function) + " is not in the game's code");
    std::uint32_t a[6] = {};
    for (std::size_t i = 2; i < args.size(); ++i) a[i - 2u] = static_cast<std::uint32_t>(parse_address(args[i]));
    call_guest(function, a[0], a[1], a[2], a[3], a[4], a[5]);
    const std::string name = guest_symbol(function);
    console_printf("queued %s%s", hex(function).c_str(), name.empty() ? "" : (" <" + name + ">").c_str());
}

void cmd_sym(Context &, const Args &args) {
    if (args.size() != 2u) fail("usage: sym <name prefix>");
    const std::vector<std::string> names = guest_symbol_names_with_prefix(args[1], 61u);
    for (std::size_t i = 0; i < names.size() && i < 60u; ++i) {
        std::uint32_t address = 0u;
        guest_symbol_address(names[i], address);
        console_printf("%s  %s", hex(address).c_str(), names[i].c_str());
    }
    if (names.size() > 60u) console_print("... (more; type a longer prefix)");
    if (names.empty()) console_print("none");
}

void cmd_where(Context &, const Args &args) {
    if (args.size() != 2u) fail("usage: where <address>");
    const std::uint32_t address = parse_address(args[1]);
    const std::string name = guest_symbol(address);
    console_printf("%s  %s", hex(address).c_str(), name.empty() ? "(unknown)" : name.c_str());
}

void cmd_lua(Context &, const Args &) {
    // Reached only for a bare "lua": execute_line hands "lua <code>" over whole.
    fail("usage: lua <code>   (or =<expression>)");
}

void cmd_luafile(Context &, const Args &args) {
    if (args.size() != 2u) fail("usage: luafile <script>   (from " + lua_console_directory().string() + ")");
    lua_console_run_file(args[1]);
}

void cmd_lua_reset(Context &ctx, const Args &) {
    lua_console_start(ctx.runtime, true);
    console_print("lua: restarted (scripts in " + lua_console_directory().string() + ")");
}

void cmd_mods(Context &, const Args &) {
    const auto mods = lua_console_mods();
    console_print("mods in " + lua_mods_directory().string() +
                  (lua_console_autoreload() ? "  (reloaded when a script changes)" : ""));
    if (mods.empty()) console_print("  none -- a mod is a folder there with a mod.lua in it");
    for (const LuaModInfo &mod : mods)
        console_printf("  %-20s %s", mod.name.c_str(),
                       !mod.enabled ? "disabled" : mod.loaded ? "loaded" : mod.error.empty() ? "enabled (not loaded yet)" : mod.error.c_str());
}

void set_mod(Context &ctx, const Args &args, bool enabled) {
    if (args.size() != 2u) fail(std::string("usage: ") + (enabled ? "mod_enable" : "mod_disable") + " <name>");
    lua_console_set_mod_enabled(args[1], enabled);
    lua_console_start(ctx.runtime, true);
    console_print("lua: " + args[1] + (enabled ? " enabled" : " disabled") + "; scripts reloaded");
}
void cmd_mod_enable(Context &ctx, const Args &args) { set_mod(ctx, args, true); }
void cmd_mod_disable(Context &ctx, const Args &args) { set_mod(ctx, args, false); }

void cmd_mod_autoreload(Context &, const Args &args) {
    lua_console_set_autoreload(parse_switch(args, lua_console_autoreload()));
    console_printf("mod_autoreload %s", lua_console_autoreload() ? "on" : "off");
}

void cmd_devflags(Context &ctx, const Args &args) {
    if (args.size() == 5u)
        for (std::uint32_t i = 0; i < 4u; ++i)
            ctx.memory.store8(kDevFlags + i, static_cast<std::uint8_t>(parse_int(args[i + 1u])));
    else if (args.size() != 1u)
        fail("usage: devflags [b0 b1 b2 b3]");
    console_printf("g_dev_flags = %u %u %u %u  (0: sector select, 1: level select, 3: all weapons)",
                   ctx.memory.load8(kDevFlags), ctx.memory.load8(kDevFlags + 1u), ctx.memory.load8(kDevFlags + 2u),
                   ctx.memory.load8(kDevFlags + 3u));
}

const Command kCommands[] = {
    {"help", "[command]", "lists the commands, or explains one", cmd_help, false},
    {"clear", "", "clears the console (also Ctrl+L)", cmd_clear, false},
    {"echo", "<text>", "prints text", cmd_echo, false},
    {"exec", "<file>", "runs the commands in a file (autoexec.cfg runs at start)", cmd_exec, false},
    {"god", "[on|off]", "keeps your health full", cmd_god, false},
    {"infammo", "[on|off]", "keeps every gun's reserve ammo full", cmd_infammo, false},
    {"heal", "", "fills your health", cmd_heal, false},
    {"pos", "", "prints your position, facing and health", cmd_pos, false},
    {"tp", "<x> <y> <z>", "teleports you (~ = relative, e.g. tp ~ ~40 ~)", cmd_tp, false},
    {"face", "<degrees>", "turns you to a heading (~ = relative)", cmd_face, false},
    {"goto", "<id>", "teleports you to an object (ids from ents)", cmd_goto, false},
    {"ents", "[actors|creatures|items|gimmicks|all]", "lists live objects with id, type and distance", cmd_ents, false},
    {"enemies", "", "lists the enemy types spawn knows", cmd_enemies, false},
    {"spawn", "<index|typeword> [dist] [count]", "spawns enemies in front of you", cmd_spawn, false},
    {"remove", "<id|enemies|items>", "removes objects from the level", cmd_remove, false},
    {"sound", "<code>", "plays a sound effect", cmd_sound, false},
    {"peek", "<addr|symbol> [n] [b|h|w|f|s]", "reads guest memory", cmd_peek, true},
    {"poke", "<addr|symbol> <value> [b|h|w|f]", "writes guest memory", cmd_poke, true},
    {"call", "<function> [args...]", "calls a game function (integer args only)", cmd_call, true},
    {"sym", "<prefix>", "lists named symbols", cmd_sym, true},
    {"where", "<address>", "names the function or data at an address", cmd_where, true},
    {"lua", "<code>", "runs Lua; =<expression> prints a value (=game.pos())", cmd_lua, false},
    {"luafile", "<script>", "runs a script from the lua folder", cmd_luafile, false},
    {"lua_reset", "", "restarts Lua: reruns lua/autorun and the mods", cmd_lua_reset, false},
    {"mods", "", "lists the mods and whether they loaded", cmd_mods, false},
    {"mod_enable", "<name>", "turns a mod on (and reloads the scripts)", cmd_mod_enable, false},
    {"mod_disable", "<name>", "turns a mod off (and reloads the scripts)", cmd_mod_disable, false},
    {"mod_autoreload", "[on|off]", "reloads the scripts when one changes on disk", cmd_mod_autoreload, false},
    {"devflags", "[b0 b1 b2 b3]", "shows or sets the developer switches", cmd_devflags, false},
};
const std::size_t kCommandCount = sizeof(kCommands) / sizeof(kCommands[0]);

void execute_command(Context &ctx, const std::string &text) {
    const Args args = tokenize(text);
    if (args.empty()) return;
    const Command *command = find_command(args[0]);
    if (command == nullptr) {
        if (!lua_console_command(args)) console_print("unknown command: " + args[0] + " (help lists them)");
        return;
    }
    try {
        command->run(ctx, args);
    } catch (const std::exception &error) {
        console_print(std::string("error: ") + error.what());
    }
}

void execute_line(Context &ctx, const std::string &line) {
    // Lua is handed the rest of the line whole: its ';' and quotes are its own.
    const std::string whole = trim(line);
    if (whole.rfind("lua ", 0) == 0 || whole.rfind("=", 0) == 0) {
        console_print("] " + whole);
        try {
            lua_console_eval(whole[0] == '=' ? "return " + whole.substr(1) : whole.substr(4));
        } catch (const std::exception &error) {
            console_print(std::string("error: ") + error.what());
        }
        return;
    }
    for (const std::string &part : split_commands(line)) {
        const std::string command = trim(part);
        if (command.empty()) continue;
        console_print("] " + command);
        execute_command(ctx, command);
    }
}

void apply_toggles(Context &ctx) {
    const std::uint32_t player = local_player(ctx.memory);
    if (g_god && player != 0u && ctx.memory.load8(player + kDeadFlag) == 0u) heal(ctx.memory, player);
    if (g_infinite_ammo && player != 0u) {
        const std::uint32_t table = ctx.memory.load32(kAmmoParamTablePtr);
        if (ctx.memory.contains(table, kAmmoGuns * kAmmoParamStride) && ctx.memory.contains(kAmmoReserve, kAmmoGuns * 4u)) {
            for (std::uint32_t gun = 0; gun < kAmmoGuns; ++gun) {
                const auto maximum = static_cast<std::int16_t>(ctx.memory.load16(table + gun * kAmmoParamStride + 8u));
                const std::uint32_t slot = kAmmoReserve + gun * 4u;
                if (maximum > 0 && static_cast<std::int32_t>(ctx.memory.load32(slot)) < maximum)
                    ctx.memory.store32(slot, static_cast<std::uint32_t>(maximum));
            }
        }
    }
}

// PSPRECOMP_CONSOLE_FILE=<path>: commands written to that file are run and the
// file deleted -- for scripted tests without a keyboard.
void poll_command_file(Context &ctx) {
    static const char *path = std::getenv("PSPRECOMP_CONSOLE_FILE");
    static unsigned ticks = 0u;
    if (path == nullptr || *path == '\0' || ++ticks % 10u != 0u) return;
    std::ifstream in(path);
    if (!in) return;
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    in.close();
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    for (const std::string &text : lines)
        if (!trim(text).empty() && trim(text)[0] != '#') execute_line(ctx, text);
}

} // namespace

std::vector<std::string> console_command_names(const std::string &prefix) {
    std::vector<std::string> names;
    for (std::size_t i = 0; i < kCommandCount; ++i)
        if (std::string(kCommands[i].name).rfind(prefix, 0) == 0) names.emplace_back(kCommands[i].name);
    for (const auto &[name, help] : lua_console_commands())
        if (name.rfind(prefix, 0) == 0) names.push_back(name);
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> console_completions(const std::string &line) {
    const std::vector<std::string> commands = split_commands(line);
    const std::string current = commands.empty() ? std::string{} : commands.back();
    const std::size_t start = current.find_first_not_of(' ');
    if (start == std::string::npos) return console_command_names("");
    const std::string text = current.substr(start);
    const std::size_t space = text.find(' ');
    if (space == std::string::npos) return console_command_names(text);
    const Command *command = find_command(text.substr(0u, space));
    if (command == nullptr || !command->symbol_argument) return {};
    const std::size_t word_start = text.find_last_of(' ') + 1u;
    const std::string word = text.substr(word_start);
    if (word.empty()) return {};
    return guest_symbol_names_with_prefix(word, 200u);
}

void codedarms_console_tick(psprecomp::Runtime &runtime) {
    Context ctx{runtime, runtime.memory()};
    static bool started = false;
    if (!started) {
        started = true;
        console_print("Coded Arms console. ` or F1 opens it; help lists the commands.");
        // Scripts first, so autoexec.cfg can use the commands they add.
        lua_console_start(runtime);
        std::filesystem::path autoexec = executable_directory() / "autoexec.cfg";
        if (const char *custom = std::getenv("PSPRECOMP_CONSOLE_AUTOEXEC"); custom != nullptr && *custom != '\0')
            autoexec = custom;
        try {
            run_file(ctx, autoexec, true);
        } catch (const std::exception &error) {
            console_print(std::string("error: ") + error.what());
        }
    }
    poll_command_file(ctx);
    std::string line;
    for (int budget = 64; budget > 0 && console_take_submitted(line); --budget) execute_line(ctx, line);
    apply_toggles(ctx);
    lua_console_frame(runtime);
}

void console_execute(psprecomp::Runtime &runtime, const std::string &line) {
    Context ctx{runtime, runtime.memory()};
    execute_line(ctx, line);
}

} // namespace vcs
