#pragma once
// What the console and its Lua scripts know about the running game: addresses
// and layouts from re/symbols.txt, and small helpers on top of them. Only for
// the emulation thread, between frames (codedarms_console_tick).

#include "guest_symbols.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/guest_memory.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace vcs::game {

using psprecomp::GuestMemory;

// --- addresses and layouts (re/symbols.txt) ----------------------------------

constexpr std::uint32_t kPlayers = 0x09BC9074u;           // g_players: Player*[4]
constexpr std::uint32_t kObjMgr = 0x09BDB068u;            // g_objMgr
constexpr std::uint32_t kObjNextSerial = 0x09BDB004u;     // g_objNextSerial
constexpr std::uint32_t kEnemyTypeWords = 0x08A56214u;    // kEnemyTypeWords: u32[93]
constexpr std::uint32_t kEnemyTypeCount = 93u;            // Creature_Setup's search bound
constexpr std::uint32_t kPlayerType = 0x08u;              // kEnemyTypeWords[0]
constexpr std::uint32_t kAmmoReserve = 0x09BE98A4u;       // g_ammoReserve: int[23]
constexpr std::uint32_t kAmmoParamTablePtr = 0x09BE9894u; // g_ammoParamTable (pointer)
constexpr std::uint32_t kAmmoGuns = 23u;
constexpr std::uint32_t kAmmoParamStride = 0x14u;         // max at +0x8 (s16)
constexpr std::uint32_t kDevFlags = 0x09E566B0u;          // g_dev_flags: u8[4]

constexpr std::uint32_t kFnObjMgrSpawnAt = 0x088EC890u;   // (mgr, typeword, pos*, rot*, id)
constexpr std::uint32_t kFnGameObjectKill = 0x088EA96Cu;  // (obj, withSiblings)
constexpr std::uint32_t kFnSdPlayChecked = 0x088F7B9Cu;   // (code, force)

// GameObject
constexpr std::uint32_t kObjPosition = 0x00u;   // vec4
constexpr std::uint32_t kObjNext = 0x84u;       // live list link
constexpr std::uint32_t kObjTypeWord = 0xA0u;   // type << 16 | variant
constexpr std::uint32_t kObjFlags = 0xA4u;      // 0x40 creature, 0x200 gimmick, 0x400 item
constexpr std::uint32_t kObjId = 0xACu;
constexpr std::uint32_t kObjKilled = 0xB6u;     // u8, set by GameObject_Kill
constexpr std::uint32_t kMgrListHead = 0xCCu;
constexpr std::uint32_t kFlagCreature = 0x40u;
constexpr std::uint32_t kFlagGimmick = 0x200u;
constexpr std::uint32_t kFlagItem = 0x400u;
// Creature / Player
constexpr std::uint32_t kHealth = 0x188u;       // float
constexpr std::uint32_t kCreaturePosition = 0x1E0u;
constexpr std::uint32_t kCreaturePreviousPosition = 0x1C0u;  // last frame's (Creature_Collide sweeps from it)
constexpr std::uint32_t kCreatureFramePosition = 0x1B0u;     // another per-frame copy
constexpr std::uint32_t kPlayerLastValidPosition = 0x7C0u;   // Player_StateMain restores from it
constexpr std::uint32_t kCreatureModelMatrix = 0x60u;        // ptr: model world matrix (HumanModel_GetMatrix)
constexpr std::uint32_t kYaw = 0x51Cu;          // radians; 0 faces +Z, pi/2 faces +X
constexpr std::uint32_t kPitch = 0x524u;
constexpr std::uint32_t kMaxHealth = 0x8DAu;    // s16
constexpr std::uint32_t kDeadFlag = 0x95Du;     // u8, set by Player_Die

// Host-only scratch in the top of the 64 MB map, for vectors passed by
// pointer to game functions. Slots rotate so several commands in one tick
// do not overwrite each other's arguments before the calls run.
constexpr std::uint32_t kScratchBase = 0x0BF00000u;
constexpr std::uint32_t kScratchSlot = 0x20u;
constexpr std::uint32_t kScratchSlots = 64u;


inline std::uint32_t g_scratch_next = 0u;

[[noreturn]] inline void fail(const std::string &message) { throw std::runtime_error(message); }

inline std::string trim(const std::string &text) {
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1u);
}

inline bool try_parse_int(const std::string &text, std::int64_t &value) {
    if (text.empty()) return false;
    char *end = nullptr;
    const bool negative = text[0] == '-';
    const char *digits = text.c_str() + (negative || text[0] == '+' ? 1 : 0);
    const bool hex = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
    const unsigned long long magnitude = std::strtoull(hex ? digits + 2 : digits, &end, hex ? 16 : 10);
    if (end == nullptr || *end != '\0' || end == (hex ? digits + 2 : digits)) return false;
    value = negative ? -static_cast<std::int64_t>(magnitude) : static_cast<std::int64_t>(magnitude);
    return true;
}

inline std::int64_t parse_int(const std::string &text) {
    std::int64_t value = 0;
    if (!try_parse_int(text, value)) fail("not a number: " + text);
    return value;
}

inline float parse_float(const std::string &text) {
    char *end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    if (text.empty() || end == nullptr || (*end != '\0' && !(*end == 'f' && end[1] == '\0'))) fail("not a number: " + text);
    return value;
}

// A guest address: a number, or a symbol name with an optional +/-offset
// ("g_players+4", "Player_Die").
inline std::uint32_t parse_address(const std::string &text) {
    std::int64_t number = 0;
    if (try_parse_int(text, number)) return static_cast<std::uint32_t>(number);
    const std::size_t split = text.find_first_of("+-", 1u);
    const std::string name = text.substr(0u, split);
    std::uint32_t address = 0u;
    if (!guest_symbol_address(name, address)) fail("unknown symbol: " + name);
    if (split != std::string::npos) {
        const std::int64_t offset = parse_int(text.substr(split + 1u));
        address += static_cast<std::uint32_t>(text[split] == '-' ? -offset : offset);
    }
    return address;
}

inline std::string hex(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", value);
    return buffer;
}

inline void require_range(const GuestMemory &memory, std::uint32_t address, std::uint32_t length) {
    if (!memory.contains(address, length)) fail("address " + hex(address) + " is outside guest memory");
}

inline float load_float(const GuestMemory &memory, std::uint32_t address) {
    const std::uint32_t bits = memory.load32(address);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

inline void store_float(GuestMemory &memory, std::uint32_t address, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    memory.store32(address, bits);
}

inline std::uint32_t scratch_vector(GuestMemory &memory, float x, float y, float z, float w) {
    const std::uint32_t address = kScratchBase + (g_scratch_next++ % kScratchSlots) * kScratchSlot;
    require_range(memory, address, 16u);
    store_float(memory, address + 0u, x);
    store_float(memory, address + 4u, y);
    store_float(memory, address + 8u, z);
    store_float(memory, address + 12u, w);
    return address;
}

// The local player, or 0 outside a level.
inline std::uint32_t local_player(const GuestMemory &memory) {
    const std::uint32_t player = memory.load32(kPlayers);
    return memory.contains(player, 0x960u) ? player : 0u;
}

inline bool is_player(const GuestMemory &memory, std::uint32_t object) {
    for (std::uint32_t i = 0; i < 4u; ++i)
        if (memory.load32(kPlayers + i * 4u) == object) return true;
    return false;
}

// Live objects in list order (the object manager's priority order).
inline std::vector<std::uint32_t> live_objects(const GuestMemory &memory) {
    std::vector<std::uint32_t> objects;
    const std::uint32_t manager = memory.load32(kObjMgr);
    if (!memory.contains(manager, 0x100u)) return objects;
    std::uint32_t object = memory.load32(manager + kMgrListHead);
    while (object != 0u && objects.size() < 4096u && memory.contains(object, 0x200u)) {
        objects.push_back(object);
        object = memory.load32(object + kObjNext);
    }
    return objects;
}

inline std::uint32_t find_object(const GuestMemory &memory, std::uint32_t id) {
    for (const std::uint32_t object : live_objects(memory))
        if (memory.load32(object + kObjId) == id) return object;
    return 0u;
}

inline void position_of(const GuestMemory &memory, std::uint32_t object, float out[3]) {
    const std::uint32_t base =
        (memory.load32(object + kObjFlags) & kFlagCreature) != 0u ? kCreaturePosition : kObjPosition;
    for (int i = 0; i < 3; ++i) out[i] = load_float(memory, object + base + static_cast<std::uint32_t>(i) * 4u);
}

inline void call_guest(std::uint32_t function, std::uint32_t a0 = 0u, std::uint32_t a1 = 0u, std::uint32_t a2 = 0u,
                std::uint32_t a3 = 0u, std::uint32_t t0 = 0u, std::uint32_t t1 = 0u) {
    GuestCall call{function, a0, a1, a2};
    call.a3 = a3;
    call.t0 = t0;
    call.t1 = t1;
    queue_guest_call(call);
}

inline void heal(GuestMemory &memory, std::uint32_t player) {
    const auto maximum = static_cast<std::int16_t>(memory.load16(player + kMaxHealth));
    if (maximum > 0 && load_float(memory, player + kHealth) < static_cast<float>(maximum))
        store_float(memory, player + kHealth, static_cast<float>(maximum));
}

// Moves an object; a creature (the player too) also has its own copy.
inline void teleport(GuestMemory &memory, std::uint32_t object, const float target[3]) {
    const bool creature = (memory.load32(object + kObjFlags) & kFlagCreature) != 0u;
    const bool player = creature && is_player(memory, object);
    // The model's world matrix (translation at +0x30): the game reads the
    // position back from it on its next logic step.
    const std::uint32_t matrix = creature ? memory.load32(object + kCreatureModelMatrix) : 0u;
    if (matrix != 0u && memory.contains(matrix, 0x40u))
        for (std::uint32_t i = 0; i < 3u; ++i) store_float(memory, matrix + 0x30u + i * 4u, target[i]);
    for (std::uint32_t i = 0; i < 3u; ++i) {
        if (creature) {
            store_float(memory, object + kCreaturePosition + i * 4u, target[i]);
            // The other copies too, or the next collision sweep runs from the
            // old spot and stops at the first wall in between.
            store_float(memory, object + kCreaturePreviousPosition + i * 4u, target[i]);
            store_float(memory, object + kCreatureFramePosition + i * 4u, target[i]);
            if (player) store_float(memory, object + kPlayerLastValidPosition + i * 4u, target[i]);
        }
        store_float(memory, object + kObjPosition + i * 4u, target[i]);
    }
}

inline const char *kind_of(std::uint32_t flags) {
    if (flags & kFlagCreature) return "creature";
    if (flags & kFlagItem) return "item";
    if (flags & kFlagGimmick) return "gimmick";
    return "object";
}

// <exe dir>: where autoexec.cfg and the lua/ folder are looked for first.
std::filesystem::path executable_directory();

// The creature typeword for a spawn request: an index into kEnemyTypeWords,
// or a full typeword (type << 16 | variant). Throws for the player's type.
inline std::uint32_t enemy_typeword(const GuestMemory &memory, std::int64_t which) {
    std::uint32_t typeword = 0u;
    if (which >= 0 && which < static_cast<std::int64_t>(kEnemyTypeCount))
        typeword = memory.load32(kEnemyTypeWords + static_cast<std::uint32_t>(which) * 4u);
    else if (which >= 0x10000 && which <= 0xFFFFFFFF)
        typeword = static_cast<std::uint32_t>(which);
    else
        fail("enemy index is 0.." + std::to_string(kEnemyTypeCount - 1u) + ", or give a full typeword (type<<16|variant)");
    // Entry 0 is the player's own type: a second Player with no controller,
    // weapons or HUD crashes the game in Player_StateMain on its first update.
    if ((typeword >> 16) == kPlayerType) fail("type 08 is the player; it cannot be spawned");
    return typeword;
}

// Queues ObjMgr_SpawnAt for one object at (x, y, z) turned to yaw (radians)
// and returns the id it will have. The object exists from the next frame.
inline std::uint32_t spawn_at(GuestMemory &memory, std::uint32_t typeword, float x, float y, float z, float yaw) {
    const std::uint32_t manager = memory.load32(kObjMgr);
    if (!memory.contains(manager, 0x100u)) fail("no object manager (not in a level)");
    const std::uint32_t position = scratch_vector(memory, x, y, z, 1.0f);
    const std::uint32_t rotation = scratch_vector(memory, 0.0f, yaw, 0.0f, 0.0f);
    const std::uint32_t id = memory.load32(kObjNextSerial);
    memory.store32(kObjNextSerial, id + 1u);
    call_guest(kFnObjMgrSpawnAt, manager, typeword, position, rotation, id);
    return id;
}

// Unit vector the player walks along at this yaw: +Z at 0, +X at pi/2
// (measured by walking forward).
inline void forward_of(float yaw, float &x, float &z) {
    x = std::sin(yaw);
    z = std::cos(yaw);
}

} // namespace vcs::game
