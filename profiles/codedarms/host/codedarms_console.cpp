// Coded Arms' own console commands (god, heal, pos, tp, spawn...), on top of
// the shared console (host/lua/console_commands.cpp: help, exec, peek, poke,
// call, sym, lua, mods...). Names and addresses: re/symbols.txt, through
// codedarms_game.hpp. The adapter registers them at install and calls
// codedarms_console_tick from the game's end-of-frame wait.

#include "console.hpp"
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
#include <stdexcept>
#include <string>
#include <vector>

namespace vcs {
namespace {

using namespace game;
using Runtime = psprecomp::Runtime;

bool g_god = false;
bool g_infinite_ammo = false;

std::uint32_t require_player(Runtime &rt) {
    const std::uint32_t player = local_player(rt.memory());
    if (player == 0u) fail("no player (not in a level)");
    return player;
}

void cmd_god(Runtime &rt, const ConsoleArgs &args) {
    g_god = console_parse_switch(args, g_god);
    console_printf("god %s", g_god ? "on" : "off");
    (void)rt;
}

void cmd_infammo(Runtime &, const ConsoleArgs &args) {
    g_infinite_ammo = console_parse_switch(args, g_infinite_ammo);
    console_printf("infammo %s (reserve ammo stays full)", g_infinite_ammo ? "on" : "off");
}

void cmd_heal(Runtime &rt, const ConsoleArgs &) {
    const std::uint32_t player = require_player(rt);
    if (rt.memory().load8(player + kDeadFlag) != 0u) fail("too late: the player is dead");
    heal(rt.memory(), player);
    console_printf("health %.0f", load_float(rt.memory(), player + kHealth));
}

void cmd_pos(Runtime &rt, const ConsoleArgs &) {
    const std::uint32_t player = require_player(rt);
    float p[3];
    position_of(rt.memory(), player, p);
    constexpr float kDegrees = 57.2957795f;
    console_printf("pos %.2f %.2f %.2f  yaw %.1f  pitch %.1f  health %.0f/%d", p[0], p[1], p[2],
                   load_float(rt.memory(), player + kYaw) * kDegrees, load_float(rt.memory(), player + kPitch) * kDegrees,
                   load_float(rt.memory(), player + kHealth),
                   static_cast<std::int16_t>(rt.memory().load16(player + kMaxHealth)));
}

void cmd_tp(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() != 4u) fail("usage: tp <x> <y> <z>   (~ for relative: tp ~ ~40 ~)");
    const std::uint32_t player = require_player(rt);
    float current[3], target[3];
    position_of(rt.memory(), player, current);
    for (int i = 0; i < 3; ++i) {
        const std::string &word = args[static_cast<std::size_t>(i) + 1u];
        if (!word.empty() && word[0] == '~')
            target[i] = current[i] + (word.size() > 1u ? parse_float(word.substr(1)) : 0.0f);
        else
            target[i] = parse_float(word);
    }
    teleport(rt.memory(), player, target);
    console_printf("teleported to %.2f %.2f %.2f", target[0], target[1], target[2]);
}

void cmd_face(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: face <degrees>   (0 = +Z; ~ for relative: face ~90)");
    const std::uint32_t player = require_player(rt);
    constexpr float kRadians = 0.0174532925f;
    const std::string &word = args[1];
    float yaw = !word.empty() && word[0] == '~'
        ? load_float(rt.memory(), player + kYaw) + (word.size() > 1u ? parse_float(word.substr(1)) : 0.0f) * kRadians
        : parse_float(word) * kRadians;
    yaw = std::remainder(yaw, 6.28318531f);
    store_float(rt.memory(), player + kYaw, yaw);
    console_printf("facing %.1f", yaw / kRadians);
}

void cmd_goto(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: goto <object id>");
    const std::uint32_t player = require_player(rt);
    const std::uint32_t object = find_object(rt.memory(), static_cast<std::uint32_t>(parse_int(args[1])));
    if (object == 0u) fail("no object with id " + args[1]);
    float target[3];
    position_of(rt.memory(), object, target);
    teleport(rt.memory(), player, target);
    console_printf("teleported to %.2f %.2f %.2f", target[0], target[1], target[2]);
}

void cmd_ents(Runtime &rt, const ConsoleArgs &args) {
    const std::string filter = args.size() >= 2u ? args[1] : "actors";
    std::uint32_t mask = kFlagCreature | kFlagItem | kFlagGimmick;
    if (filter == "creatures" || filter == "enemies") mask = kFlagCreature;
    else if (filter == "items") mask = kFlagItem;
    else if (filter == "gimmicks") mask = kFlagGimmick;
    else if (filter == "all") mask = 0u;
    else if (filter != "actors") fail("usage: ents [actors|creatures|items|gimmicks|all]");
    const std::vector<std::uint32_t> objects = live_objects(rt.memory());
    if (objects.empty()) fail("no object manager (not in a level)");
    const std::uint32_t player = local_player(rt.memory());
    float origin[3] = {0, 0, 0};
    if (player != 0u) position_of(rt.memory(), player, origin);
    std::size_t shown = 0u;
    for (const std::uint32_t object : objects) {
        const std::uint32_t flags = rt.memory().load32(object + kObjFlags);
        if (mask != 0u && (flags & mask) == 0u) continue;
        if (rt.memory().load8(object + kObjKilled) != 0u) continue;
        float p[3];
        position_of(rt.memory(), object, p);
        const float distance = std::sqrt((p[0] - origin[0]) * (p[0] - origin[0]) + (p[1] - origin[1]) * (p[1] - origin[1]) +
                                         (p[2] - origin[2]) * (p[2] - origin[2]));
        const std::uint32_t typeword = rt.memory().load32(object + kObjTypeWord);
        char line[256];
        int length = std::snprintf(line, sizeof(line), "id %-5u type %02X:%04X  %-8s at %8.1f %8.1f %8.1f  dist %6.1f",
                                   rt.memory().load32(object + kObjId), typeword >> 16, typeword & 0xFFFFu,
                                   is_player(rt.memory(), object) ? "PLAYER" : kind_of(flags), p[0], p[1], p[2], distance);
        if ((flags & kFlagCreature) != 0u && length > 0 && static_cast<std::size_t>(length) < sizeof(line))
            std::snprintf(line + length, sizeof(line) - static_cast<std::size_t>(length), "  hp %.0f",
                          load_float(rt.memory(), object + kHealth));
        console_print(std::string(line) + "  " + hex(object));
        if (++shown >= 80u) {
            console_print("... (first 80 shown)");
            break;
        }
    }
    if (shown == 0u) console_print("none");
}

void cmd_enemies(Runtime &rt, const ConsoleArgs &) {
    std::string row;
    for (std::uint32_t i = 0; i < kEnemyTypeCount; ++i) {
        const std::uint32_t typeword = rt.memory().load32(kEnemyTypeWords + i * 4u);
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

void cmd_spawn(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() < 2u) fail("usage: spawn <enemy index | 0xTYPEWORD> [distance=60] [count=1]");
    const std::uint32_t player = require_player(rt);
    const std::uint32_t typeword = enemy_typeword(rt.memory(), parse_int(args[1]));
    const float distance = args.size() >= 3u ? parse_float(args[2]) : 60.0f;
    const int count = args.size() >= 4u ? static_cast<int>(std::clamp<std::int64_t>(parse_int(args[3]), 1, 32)) : 1;
    float origin[3];
    position_of(rt.memory(), player, origin);
    const float yaw = load_float(rt.memory(), player + kYaw);
    float forward_x = 0.0f, forward_z = 0.0f;
    forward_of(yaw, forward_x, forward_z);
    const float side_x = -forward_z, side_z = forward_x;
    for (int i = 0; i < count; ++i) {
        const float spread = (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * 20.0f;
        const float x = origin[0] + forward_x * distance + side_x * spread;
        const float z = origin[2] + forward_z * distance + side_z * spread;
        // Facing back at the player.
        const std::uint32_t id = spawn_at(rt.memory(), typeword, x, origin[1], z, yaw + 3.14159265f);
        console_printf("spawned %02X:%04X as id %u at %.1f %.1f %.1f", typeword >> 16, typeword & 0xFFFFu, id, x,
                       origin[1], z);
    }
}

void cmd_remove(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: remove <id | enemies | items>");
    std::vector<std::uint32_t> targets;
    if (args[1] == "enemies" || args[1] == "items") {
        const std::uint32_t mask = args[1] == "enemies" ? kFlagCreature : kFlagItem;
        for (const std::uint32_t object : live_objects(rt.memory()))
            if ((rt.memory().load32(object + kObjFlags) & mask) != 0u && !is_player(rt.memory(), object) &&
                rt.memory().load8(object + kObjKilled) == 0u)
                targets.push_back(object);
    } else {
        const std::uint32_t object = find_object(rt.memory(), static_cast<std::uint32_t>(parse_int(args[1])));
        if (object == 0u) fail("no object with id " + args[1]);
        if (is_player(rt.memory(), object)) fail("that is a player");
        targets.push_back(object);
    }
    for (const std::uint32_t object : targets) call_guest(kFnGameObjectKill, object, 0u);
    console_printf("removed %zu object(s)", targets.size());
}

void cmd_sound(Runtime &, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: sound <code>");
    call_guest(kFnSdPlayChecked, static_cast<std::uint32_t>(parse_int(args[1])), 1u);
}

void cmd_devflags(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() == 5u)
        for (std::uint32_t i = 0; i < 4u; ++i)
            rt.memory().store8(kDevFlags + i, static_cast<std::uint8_t>(parse_int(args[i + 1u])));
    else if (args.size() != 1u)
        fail("usage: devflags [b0 b1 b2 b3]");
    console_printf("g_dev_flags = %u %u %u %u  (0: sector select, 1: level select, 3: all weapons)",
                   rt.memory().load8(kDevFlags), rt.memory().load8(kDevFlags + 1u), rt.memory().load8(kDevFlags + 2u),
                   rt.memory().load8(kDevFlags + 3u));
}

void apply_toggles(Runtime &rt) {
    const std::uint32_t player = local_player(rt.memory());
    if (g_god && player != 0u && rt.memory().load8(player + kDeadFlag) == 0u) heal(rt.memory(), player);
    if (g_infinite_ammo && player != 0u) {
        const std::uint32_t table = rt.memory().load32(kAmmoParamTablePtr);
        if (rt.memory().contains(table, kAmmoGuns * kAmmoParamStride) && rt.memory().contains(kAmmoReserve, kAmmoGuns * 4u)) {
            for (std::uint32_t gun = 0; gun < kAmmoGuns; ++gun) {
                const auto maximum = static_cast<std::int16_t>(rt.memory().load16(table + gun * kAmmoParamStride + 8u));
                const std::uint32_t slot = kAmmoReserve + gun * 4u;
                if (maximum > 0 && static_cast<std::int32_t>(rt.memory().load32(slot)) < maximum)
                    rt.memory().store32(slot, static_cast<std::uint32_t>(maximum));
            }
        }
    }
}

const ConsoleCommand kCodedArmsCommands[] = {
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
    {"devflags", "[b0 b1 b2 b3]", "shows or sets the developer switches", cmd_devflags, false},
};

} // namespace

void codedarms_console_install() {
    console_add_commands(kCodedArmsCommands, sizeof(kCodedArmsCommands) / sizeof(kCodedArmsCommands[0]));
}

// Shared tick (queued commands, command file, Lua), then the toggles.
void codedarms_console_tick(psprecomp::Runtime &runtime) {
    console_tick(runtime);
    apply_toggles(runtime);
}

} // namespace vcs
