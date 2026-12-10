// Monster Hunter Freedom Unite (USA, ULUS-10391 v1.01): the game adapter
// (host/game_adapter.hpp). Addresses: README.md ("Camera and positions") and
// LEARNINGS.md.

#include "game_adapter.hpp"

#include "mhfu_hle.hpp"
#include "mhfu_overlays.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef PSPRECOMP_PROFILE_SOURCE_DIR
#define PSPRECOMP_PROFILE_SOURCE_DIR ""
#endif

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kCodeBegin = 0x08804000u;
constexpr std::uint32_t kCodeEnd = 0x09D65580u;       // end of BOOT.BIN's image: overlay regions included
constexpr std::uint32_t kMainTextEnd = 0x08A40000u;   // main .text; no overlay region below it
constexpr std::uint32_t kActiveCamera = 0x089CBD04u;  // -> camera block (village and hunts)
constexpr std::uint32_t kCameraFov = 0x00u;           // float, degrees (30.0)
constexpr std::uint32_t kCameraEye = 0x20u;           // vec4
constexpr std::uint32_t kCameraTarget = 0x30u;        // vec4: the look-at point = the hunter
// Combat (LEARNINGS 2026-12-10, "Hunter and monster HP"); int16 fields.
constexpr std::uint32_t kHunter = 0x08A62D7Cu;        // -> the hunter object
constexpr std::uint32_t kHunterHp = 0x324u;         // the green bar
constexpr std::uint32_t kHunterPosition = 0x80u;     // x, y, z floats
constexpr std::uint32_t kHunterMaxHp = 0x45Eu;      // the bar's frame (100 at the start, up to 150)
constexpr std::uint32_t kMonsterList = 0x09C122B0u;   // -> block whose +0x1220 lists monsters
constexpr std::uint32_t kMonsterSlotsOffset = 0x1220u;
constexpr std::uint32_t kMonsterSlots = 20u;
constexpr std::uint32_t kMonsterHp = 0x2E4u;
constexpr std::uint32_t kMonsterPosition = 0x40u;     // x, y, z floats (+0x5D0: where it was last hit)
constexpr std::uint32_t kMonsterCarves = 0x54Fu;     // byte: carves left (Popo: 3 -> 1, then removed)
constexpr std::uint32_t kMonsterKind = 0x1E8u;       // byte: Popo 0x46

// The game's own block (GameSys): money, the saved hunter, the equipment box.
// Offsets from Pokee (MIT; THIRD_PARTY.md), checked in our RAM dumps
// (LEARNINGS 2026-12-10, "Test money and gear").
constexpr std::uint32_t kGameSysPointer = 0x089CC558u;
constexpr std::uint32_t kZenny = 0x696F0u;            // u32
// Worn: 6 x 12 bytes (weapon, legs, head, chest, arms, waist) in the saved
// hunter (+0x4C0, after its name at +0x4A0) and the hunter record (+0x60),
// which the game refreshes from the saved one.
constexpr std::uint32_t kWornSlots = 0x4C0u;
constexpr std::uint32_t kWornRecordSlots = 0x60u;
constexpr std::uint32_t kEquipmentBox = 0x548u;       // 1000 x 12 bytes
constexpr std::uint32_t kEquipmentBoxSlots = 1000u;
// A slot: u8 used (1), u8 kind (0 legs, 1 head, 2 chest, 3 arms, 4 waist,
// 5 blademaster weapon, 6 gunner weapon), u16 id, 8 bytes (zero: no
// decorations). Data: weapons 24-byte records from 0x0895A0EC (raw attack
// u16 at +10), armor 40-byte records (defense u8 at +8).
// "best" (by those fields): the strongest Sword and Shield, Shining Wyvern
// Blade (471, raw 240), and White Fatalis Z (defense 104 a piece).
struct GearPiece { std::uint8_t kind; std::uint16_t id; };
constexpr GearPiece kBestGear[] = {{5, 471}, {0, 359}, {1, 374}, {2, 358}, {3, 352}, {4, 350}};

bool in_ram(std::uint32_t p) { return p >= 0x08800000u && p < 0x0A000000u; }

// The hunter object, or 0 when there is none (title screen, a max HP out of
// the game's 50..200 range means the pointer is not the hunter yet).
std::uint32_t hunter_object(GuestMemory &m) {
    const std::uint32_t hunter = m.aot_load32(kHunter);
    if (!in_ram(hunter)) return 0u;
    const auto max_hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
    return max_hp >= 50 && max_hp <= 200 ? hunter : 0u;
}

// Live monster objects: each starts with its method table, which lies in the
// module image.
std::vector<std::uint32_t> monster_objects(GuestMemory &m) {
    std::vector<std::uint32_t> out;
    const std::uint32_t list = m.aot_load32(kMonsterList);
    if (!in_ram(list)) return out;
    for (std::uint32_t i = 0; i < kMonsterSlots; ++i) {
        const std::uint32_t monster = m.aot_load32(list + kMonsterSlotsOffset + i * 4u);
        const std::uint32_t methods = in_ram(monster) ? m.aot_load32(monster) : 0u;
        if (methods >= kCodeBegin && methods < kCodeEnd) out.push_back(monster);
    }
    return out;
}

class MhfuAdapter final : public host::GameAdapter {
public:
    const char *id() const override { return "mhfu"; }
    const char *title() const override { return "Monster Hunter Freedom Unite"; }
    const char *exe_name() const override { return "MHFUNative"; }
    std::vector<std::string> required_game_files() const override {
        return {"PSP_GAME/USRDIR/DATA.BIN", "PSP_GAME/SYSDIR/BOOT.BIN"};
    }
    host::WorldConventions world() const override {
        return {0.0f, true, true, "not measured yet (docs/STANDARDS.md)"};
    }
    host::AddressRange code_range() const override { return {kCodeBegin, kCodeEnd}; }
    // Main module only: overlay code is swapped at runtime.
    host::AddressRange hook_range() const override { return {kCodeBegin, kMainTextEnd}; }
    const char *profile_source_dir() const override { return PSPRECOMP_PROFILE_SOURCE_DIR; }

    std::uint32_t capabilities() const override {
        return host::kCapPlayer | host::kCapCamera | host::kCapHealth | host::kCapActors | host::kCapWorldMesh;
    }

    // The area's static collision. MHFU keeps each loaded area's mesh as one
    // array of 56-byte triangles (u32 flags, v0 v1 v2, unit normal, d =
    // -(n.v0)), right after the pointer grid that indexes it (found in RAM
    // dumps, 2026-12-10; LEARNINGS). No fixed pointer to it is known, so
    // RAM is scanned for such arrays and the one with floor under the hunter
    // wins (the largest; old stages can leave meshes behind). Flags are the
    // game's surface types (0x100, 0x10300, 0x80030500 ...). Two exact values
    // are whole-area planes, not ground: 0x500 (over the camp) is left out,
    // 0x2 is a water surface (the area-1 lake at y -50; the hunter stops
    // where the ground dips under it) and is passed on as Kind::Water.
    bool collision_mesh(std::vector<host::CollisionTriangle> &out, std::uint64_t &revision) const override {
        if (runtime_ == nullptr) return false;
        host::Vec3 me;
        if (!player_position(me)) return false;
        GuestMemory &m = runtime_->memory();
        constexpr std::uint32_t kBegin = 0x08800000u, kEnd = 0x0A000000u, kStride = 56u;
        const std::uint8_t *ram = m.raw_pointer(kBegin, kEnd - kBegin);
        if (ram == nullptr) return false;
        const auto valid = [&](std::uint32_t offset) {
            float f[13];
            std::memcpy(f, ram + offset + 4u, sizeof(f));
            const float len = f[9] * f[9] + f[10] * f[10] + f[11] * f[11];
            if (!(len > 0.98f && len < 1.02f)) return false;
            for (int i = 0; i < 9; ++i)
                if (!(std::abs(f[i]) < 1.0e6f)) return false;
            return std::abs(f[12] + f[9] * f[0] + f[10] * f[1] + f[11] * f[2]) <= 2.0f;
        };
        const auto over_floor = [&](std::uint32_t first, std::uint32_t count) {
            for (std::uint32_t i = 0; i < count; ++i) {
                float f[13];
                std::uint32_t flags;
                std::memcpy(&flags, ram + first + i * kStride, 4u);
                std::memcpy(f, ram + first + i * kStride + 4u, sizeof(f));
                if (flags == 0x500u || flags == 0x2u || f[10] < 0.7f) continue;
                const float ax = f[0], az = f[2], bx = f[3], bz = f[5], cx = f[6], cz = f[8];
                const float area = (bx - ax) * (cz - az) - (cx - ax) * (bz - az);
                if (std::abs(area) < 1e-3f) continue;
                const float w0 = ((bx - me.x) * (cz - me.z) - (cx - me.x) * (bz - me.z)) / area;
                const float w1 = ((cx - me.x) * (az - me.z) - (ax - me.x) * (cz - me.z)) / area;
                if (w0 < 0.0f || w1 < 0.0f || w0 + w1 > 1.0f) continue;
                const float y = w0 * f[1] + w1 * f[4] + (1.0f - w0 - w1) * f[7];
                if (std::abs(y - me.y) < 400.0f) return true;
            }
            return false;
        };
        // Keep the last mesh while it is intact and still under the hunter.
        // After a stage swap, look again for a while: the new area's mesh
        // loads after the overlay, and the old one can stay intact in RAM.
        auto &cache = mesh_cache_;
        if (mhfu::overlay_changes() != cache.overlay_changes) {
            cache.overlay_changes = mhfu::overlay_changes();
            cache.rescans = 20u;
        }
        const bool cached = cache.count != 0u && cache.rescans == 0u && valid(cache.first) &&
                            valid(cache.first + (cache.count - 1u) * kStride) &&
                            me.x >= cache.min_x && me.x <= cache.max_x && me.z >= cache.min_z && me.z <= cache.max_z &&
                            (++cache.checks % 30u != 0u || over_floor(cache.first, cache.count));
        if (!cached) {
            if (cache.rescans > 0u) --cache.rescans;
            const std::uint32_t old_first = cache.first, old_count = cache.count;
            cache.count = 0u;
            for (std::uint32_t offset = 0; offset + kStride <= kEnd - kBegin; offset += 4u) {
                if (!valid(offset)) continue;
                std::uint32_t count = 1u;
                while (offset + (count + 1u) * kStride <= kEnd - kBegin && valid(offset + count * kStride)) ++count;
                if (count >= 40u && over_floor(offset, count) && count > cache.count) {
                    cache.first = offset;
                    cache.count = count;
                }
                if (count >= 40u) offset += (count - 1u) * kStride;
            }
            if (cache.count == 0u) return false;
            cache.min_x = cache.min_z = 1e30f;
            cache.max_x = cache.max_z = -1e30f;
            for (std::uint32_t i = 0; i < cache.count; ++i) {
                float f[9];
                std::memcpy(f, ram + cache.first + i * kStride + 4u, sizeof(f));
                for (int k = 0; k < 9; k += 3) {
                    cache.min_x = std::min(cache.min_x, f[k]); cache.max_x = std::max(cache.max_x, f[k]);
                    cache.min_z = std::min(cache.min_z, f[k + 2]); cache.max_z = std::max(cache.max_z, f[k + 2]);
                }
            }
            if (cache.first != old_first || cache.count != old_count) {
                ++cache.revision;
                std::fprintf(stderr, "[mesh] area collision at 0x%08X, %u triangles (revision %llu)\n",
                             static_cast<unsigned>(kBegin + cache.first), cache.count,
                             static_cast<unsigned long long>(cache.revision));
            }
        }
        out.clear();
        for (std::uint32_t i = 0; i < cache.count; ++i) {
            const std::uint8_t *p = ram + cache.first + i * kStride;
            std::uint32_t flags;
            float f[13];
            std::memcpy(&flags, p, 4u);
            std::memcpy(f, p + 4u, sizeof(f));
            if (flags == 0x500u) continue;
            host::CollisionTriangle t;
            t.v[0] = {f[0], f[1], f[2]};
            t.v[1] = {f[3], f[4], f[5]};
            t.v[2] = {f[6], f[7], f[8]};
            t.normal = {f[9], f[10], f[11]};
            t.flags = flags;
            if (flags == 0x2u) t.kind = host::CollisionTriangle::Kind::Water;
            out.push_back(t);
        }
        revision = cache.revision;
        return !out.empty();
    }
    // The camera's look-at point follows the hunter (about 170 units above
    // the skeleton root); good enough for navigation and tests.
    // The hunter object's position; before there is one, the camera's
    // look-at point (which follows the hunter while it moves, but can drift
    // when it stands still).
    bool player_position(host::Vec3 &out) const override {
        if (runtime_ != nullptr) {
            GuestMemory &m = runtime_->memory();
            if (const std::uint32_t hunter = hunter_object(m)) {
                const auto f = [&](std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); };
                out = {f(hunter + kHunterPosition), f(hunter + kHunterPosition + 4u), f(hunter + kHunterPosition + 8u)};
                return true;
            }
        }
        host::CameraState camera;
        if (!this->camera(camera)) return false;
        out = camera.target;
        return true;
    }
    bool camera(host::CameraState &out) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t block = m.aot_load32(kActiveCamera);
        if (block < 0x08800000u || block >= 0x0A000000u) return false;
        const auto f = [&](std::uint32_t offset) { return std::bit_cast<float>(m.aot_load32(block + offset)); };
        out.eye = {f(kCameraEye), f(kCameraEye + 4u), f(kCameraEye + 8u)};
        out.target = {f(kCameraTarget), f(kCameraTarget + 4u), f(kCameraTarget + 8u)};
        out.fov_y_degrees = f(kCameraFov);
        return std::isfinite(out.target.x) && std::isfinite(out.target.z);
    }

    // The overlay manager owns dispatch misses in the overlay regions, so it
    // must be in place before the shared HLE.
    void install_early(psprecomp::Runtime &runtime) override { mhfu::install_overlay_manager(runtime); }
    void install(psprecomp::Runtime &runtime) override {
        runtime_ = &runtime;
        mhfu::install_hle(runtime);
    }

    // Combat test switches (docs/DIAGNOSTICS.md), off unless set:
    //   PSPRECOMP_MHFU_HUNTER_HP=max|N  hold the hunter's HP at max (or N)
    //   PSPRECOMP_MHFU_MONSTER_HP=N     cap every monster's HP at N
    // Monster AI, collision and damage code all still run.
    // Test money and gear (also off unless set):
    //   PSPRECOMP_MHFU_ZENNY=N          keep at least N zenny (buying works)
    //   PSPRECOMP_MHFU_GEAR=best|k:id,...  once a hunter is loaded, wear these
    //     pieces (kind:id) and put them in the equipment box. The hunter's
    //     look and stats follow at the next area load (a quest departure).
    void apply_test_wealth(GuestMemory &m) {
        static const char *zenny_env = std::getenv("PSPRECOMP_MHFU_ZENNY");
        static const char *gear_env = std::getenv("PSPRECOMP_MHFU_GEAR");
        static bool gear_done = false;
        if ((zenny_env == nullptr || *zenny_env == '\0') && (gear_env == nullptr || *gear_env == '\0' || gear_done)) return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        // A hunter is loaded when the worn weapon slot holds a weapon.
        const std::uint8_t weapon_kind = m.aot_load8(sys + kWornSlots + 1u);
        if (m.aot_load8(sys + kWornSlots) != 1u || (weapon_kind != 5u && weapon_kind != 6u)) return;
        if (zenny_env != nullptr && *zenny_env != '\0') {
            static const std::uint32_t want = std::min<std::uint32_t>(
                static_cast<std::uint32_t>(std::strtoul(zenny_env, nullptr, 0)), 99999999u);
            if (m.aot_load32(sys + kZenny) < want) m.aot_store32(sys + kZenny, want);
        }
        // Gear: once the hunter has been live for a second (the save loads
        // over the block before that).
        static int live_frames = 0;
        if (gear_env == nullptr || *gear_env == '\0' || gear_done) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        if (live_frames < 60) return;
        gear_done = true;
        std::vector<GearPiece> pieces;
        if (std::strcmp(gear_env, "best") == 0) {
            pieces.assign(std::begin(kBestGear), std::end(kBestGear));
        } else {
            for (const char *p = gear_env; *p != '\0';) {
                char *end = nullptr;
                const unsigned long kind = std::strtoul(p, &end, 0);
                if (end == p || *end != ':') break;
                const unsigned long id = std::strtoul(end + 1, &end, 0);
                if (kind <= 6u && id > 0u && id < 0x10000u)
                    pieces.push_back({static_cast<std::uint8_t>(kind), static_cast<std::uint16_t>(id)});
                p = *end == ',' ? end + 1 : end;
            }
        }
        const auto write_slot = [&](std::uint32_t slot, const GearPiece &g) {
            m.aot_store8(slot, 1u);
            m.aot_store8(slot + 1u, g.kind);
            m.aot_store16(slot + 2u, g.id);
            for (std::uint32_t i = 4u; i < 12u; ++i) m.aot_store8(slot + i, 0u);
        };
        for (const GearPiece &g : pieces) {
            // Worn: slot 0 is the weapon (either kind), then armor by kind.
            const std::uint32_t worn = (g.kind >= 5u ? 0u : 1u + g.kind) * 12u;
            write_slot(sys + kWornSlots + worn, g);
            write_slot(sys + kWornRecordSlots + worn, g);
            std::uint32_t free_slot = 0u;
            bool boxed = false;
            for (std::uint32_t i = 0; i < kEquipmentBoxSlots && !boxed; ++i) {
                const std::uint32_t slot = sys + kEquipmentBox + i * 12u;
                if (m.aot_load8(slot) != 1u) { if (free_slot == 0u) free_slot = slot; continue; }
                boxed = m.aot_load8(slot + 1u) == g.kind && m.aot_load16(slot + 2u) == g.id;
            }
            if (!boxed && free_slot != 0u) write_slot(free_slot, g);
            std::fprintf(stderr, "[mhfu] test gear: kind %u id %u worn%s\n", g.kind, g.id,
                         boxed ? "" : (free_slot != 0u ? ", added to the box" : ", box full"));
        }
    }

    void on_vblank(GuestMemory &m) override {
        apply_test_wealth(m);
        static const char *hunter_env = std::getenv("PSPRECOMP_MHFU_HUNTER_HP");
        static const char *monster_env = std::getenv("PSPRECOMP_MHFU_MONSTER_HP");
        if (hunter_env != nullptr && *hunter_env != '\0') {
            if (const std::uint32_t hunter = hunter_object(m)) {
                const auto max_hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
                const auto want = std::strcmp(hunter_env, "max") == 0
                                      ? max_hp : static_cast<std::int16_t>(std::atoi(hunter_env));
                if (want > 0) m.aot_store16(hunter + kHunterHp, static_cast<std::uint16_t>(want));
            }
        }
        if (monster_env != nullptr && *monster_env != '\0') {
            static const int cap = std::atoi(monster_env);
            if (cap > 0)
                for (const std::uint32_t monster : monster_objects(m)) {
                    const auto hp = static_cast<std::int16_t>(m.aot_load16(monster + kMonsterHp));
                    if (hp > cap && hp < 30000) m.aot_store16(monster + kMonsterHp, static_cast<std::uint16_t>(cap));
                }
        }
    }

    bool player_health(float &hp, float &max) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = hunter_object(m);
        if (hunter == 0u) return false;
        hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterHp));
        max = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
        return true;
    }
    bool set_player_health(float hp) override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = hunter_object(m);
        if (hunter == 0u) return false;
        m.aot_store16(hunter + kHunterHp, static_cast<std::uint16_t>(std::clamp(hp, 0.0f, 200.0f)));
        return true;
    }
    // Monsters on the current map (big and small); id = guest address.
    bool actors(std::vector<host::Actor> &out) const override {
        out.clear();
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const auto f = [&](std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); };
        for (const std::uint32_t monster : monster_objects(m)) {
            host::Actor actor;
            actor.id = monster;
            actor.kind = m.aot_load8(monster + kMonsterKind);
            actor.position = {f(monster + kMonsterPosition), f(monster + kMonsterPosition + 4u),
                              f(monster + kMonsterPosition + 8u)};
            actor.hp = static_cast<std::int16_t>(m.aot_load16(monster + kMonsterHp));
            actor.carves_left = m.aot_load8(monster + kMonsterCarves);
            out.push_back(actor);
        }
        return true;
    }

private:
    psprecomp::Runtime *runtime_{nullptr};
    struct MeshCache {
        std::uint32_t first{}, count{};  // offset from 0x08800000, triangles
        float min_x{}, max_x{}, min_z{}, max_z{};
        std::uint64_t revision{};
        std::uint32_t checks{};
        std::uint32_t overlay_changes{}, rescans{};
    };
    mutable MeshCache mesh_cache_;
};

} // namespace
} // namespace mhfu

host::GameAdapter &host::profile_game_adapter() {
    static mhfu::MhfuAdapter adapter;
    return adapter;
}
