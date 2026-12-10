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
constexpr std::uint32_t kHunterMaxHp = 0x45Eu;      // the bar's frame (100 at the start, up to 150)
constexpr std::uint32_t kMonsterList = 0x09C122B0u;   // -> block whose +0x1220 lists monsters
constexpr std::uint32_t kMonsterSlotsOffset = 0x1220u;
constexpr std::uint32_t kMonsterSlots = 20u;
constexpr std::uint32_t kMonsterHp = 0x2E4u;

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

    std::uint32_t capabilities() const override { return host::kCapPlayer | host::kCapCamera; }
    // The camera's look-at point follows the hunter (about 170 units above
    // the skeleton root); good enough for navigation and tests.
    bool player_position(host::Vec3 &out) const override {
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
    void on_vblank(GuestMemory &m) override {
        static const char *hunter_env = std::getenv("PSPRECOMP_MHFU_HUNTER_HP");
        static const char *monster_env = std::getenv("PSPRECOMP_MHFU_MONSTER_HP");
        const auto in_ram = [](std::uint32_t p) { return p >= 0x08800000u && p < 0x0A000000u; };
        if (hunter_env != nullptr && *hunter_env != '\0') {
            const std::uint32_t hunter = m.aot_load32(kHunter);
            if (in_ram(hunter)) {
                const bool to_max = std::strcmp(hunter_env, "max") == 0;
                const std::int16_t max_hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
                const std::int16_t want = to_max ? max_hp : static_cast<std::int16_t>(std::atoi(hunter_env));
                if (want > 0 && max_hp >= 50 && max_hp <= 200) {  // a sane max = really the hunter
                    m.aot_store16(hunter + kHunterHp, static_cast<std::uint16_t>(want));
                }
            }
        }
        if (monster_env != nullptr && *monster_env != '\0') {
            static const int cap = std::atoi(monster_env);
            const std::uint32_t list = m.aot_load32(kMonsterList);
            if (cap > 0 && in_ram(list)) {
                for (std::uint32_t i = 0; i < kMonsterSlots; ++i) {
                    const std::uint32_t monster = m.aot_load32(list + kMonsterSlotsOffset + i * 4u);
                    // An object starts with its method table, which lies in code.
                    const std::uint32_t methods = in_ram(monster) ? m.aot_load32(monster) : 0u;
                    if (methods < kCodeBegin || methods >= kCodeEnd) continue;
                    const auto hp = static_cast<std::int16_t>(m.aot_load16(monster + kMonsterHp));
                    if (hp > cap && hp < 30000) m.aot_store16(monster + kMonsterHp, static_cast<std::uint16_t>(cap));
                }
            }
        }
    }

private:
    psprecomp::Runtime *runtime_{nullptr};
};

} // namespace
} // namespace mhfu

host::GameAdapter &host::profile_game_adapter() {
    static mhfu::MhfuAdapter adapter;
    return adapter;
}
