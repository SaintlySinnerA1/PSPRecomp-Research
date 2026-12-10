// Coded Arms (USA, ULUS-10019): the game adapter (host/game_adapter.hpp).
// Everything the shared host, test harness and mod SDK know about this game
// comes through here. Addresses: re/symbols.txt and LEARNINGS.md.

#include "game_adapter.hpp"

#include "console.hpp"
#include "display_window.hpp"
#include "framebuffer_capture.hpp"
#include "game_tweaks.hpp"
#include "ge_gpu_backend.hpp"
#include "mod_collision.hpp"
#include "vcs_config.hpp"
#include "vcs_profile.hpp"
#include "psp_host_shared.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>

#ifndef PSPRECOMP_PROFILE_SOURCE_DIR
#define PSPRECOMP_PROFILE_SOURCE_DIR ""
#endif

namespace vcs {
namespace {
// What the moved code read directly while it lived in vcs_profile.cpp.
const std::uint64_t &display_vblank_index = host_display_vblank_index();
const bool &g_mod_input_capture = host_mod_input_captured();
void run_click_navigator(bool gameplay) { host_run_click_navigator(gameplay); }

#include "codedarms_adapter_moved.inc"
} // namespace
// codedarms_console.cpp
void codedarms_console_install();
void codedarms_console_tick(psprecomp::Runtime &runtime);
} // namespace vcs

namespace codedarms {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kTextBegin = 0x08804000u;
constexpr std::uint32_t kTextEnd = 0x08A30740u;          // end of .text
constexpr std::uint32_t kPlayers = 0x09BC9074u;          // g_players: Player*[4]
constexpr std::uint32_t kCreaturePosition = 0x1E0u;      // vec4
constexpr std::uint32_t kYaw = 0x51Cu;                   // radians; 0 faces +Z, pi/2 faces +X
constexpr std::uint32_t kHealth = 0x188u;                // float
constexpr std::uint32_t kMaxHealth = 0x8DAu;             // s16
constexpr std::uint32_t kMainWaitFramesReturn = 0x08837F94u;  // Main_WaitFrames' wait

class CodedArmsAdapter final : public host::GameAdapter {
public:
    const char *id() const override { return "codedarms"; }
    const char *title() const override { return "Coded Arms"; }
    const char *exe_name() const override { return "CodedArmsNative"; }
    std::vector<std::string> required_game_files() const override {
        return {"PSP_GAME/USRDIR/Arc/MAIN.ARC", "PSP_GAME/USRDIR/SOUND/WaveData.bin"};
    }
    host::WorldConventions world() const override {
        return {8.557f, true, true,
                "eye height 15 units / Dragon Age human eye height 1.753 m (MODDING.md, Scale)"};
    }
    host::AddressRange code_range() const override { return {kTextBegin, kTextEnd}; }
    const char *profile_source_dir() const override { return PSPRECOMP_PROFILE_SOURCE_DIR; }

    std::uint32_t capabilities() const override {
        return host::kCapPlayer | host::kCapHealth | host::kCapGameplay | host::kCapCollision;
    }
    bool player_position(host::Vec3 &out) const override {
        const std::uint32_t player = local_player();
        if (player == 0u) return false;
        out = {load_float(player + kCreaturePosition), load_float(player + kCreaturePosition + 4u),
               load_float(player + kCreaturePosition + 8u)};
        return true;
    }
    bool player_yaw(float &yaw) const override {
        const std::uint32_t player = local_player();
        if (player == 0u) return false;
        yaw = load_float(player + kYaw);
        return true;
    }
    bool player_health(float &hp, float &max) const override {
        const std::uint32_t player = local_player();
        if (player == 0u) return false;
        hp = load_float(player + kHealth);
        max = static_cast<float>(static_cast<std::int16_t>(memory().aot_load16(player + kMaxHealth)));
        return true;
    }
    bool set_player_health(float hp) override {
        const std::uint32_t player = local_player();
        if (player == 0u) return false;
        memory().aot_store32(player + kHealth, std::bit_cast<std::uint32_t>(hp));
        return true;
    }
    bool in_gameplay() const override {
        if (runtime_ == nullptr) return false;
        std::uint32_t player = 0u;
        return vcs::coded_arms_player_in_control(memory(), player);
    }

    void install(psprecomp::Runtime &runtime) override {
        runtime_ = &runtime;
        vcs::codedarms_console_install();   // god, spawn, tp... on top of the shared console
    }
    void before_input(GuestMemory &memory) override {
        vcs::apply_game_fps(memory);
        vcs::smooth_look_before_input(memory);
    }
    void on_vblank(GuestMemory &memory) override { vcs::apply_host_look(memory); }
    bool after_frame(GuestMemory &memory) override { return vcs::smooth_look_after_frame(memory); }
    void on_wait_vblank(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) override {
        // The main loop's end-of-frame wait: the console's commands run here,
        // between game frames, on the main thread -- the game functions they
        // call are queued for this thread and start after the wait.
        if (ctx.gpr[31] == kMainWaitFramesReturn) vcs::codedarms_console_tick(runtime);
    }
    void on_mod_collision_changed(psprecomp::Runtime &runtime) override { vcs::mod::collision_hooks_sync(runtime); }
    void on_mod_settings_changed(psprecomp::Runtime &runtime) override { vcs::game_tweaks_sync(runtime); }

private:
    GuestMemory &memory() const { return runtime_->memory(); }
    float load_float(std::uint32_t address) const { return std::bit_cast<float>(memory().aot_load32(address)); }
    std::uint32_t local_player() const {
        if (runtime_ == nullptr) return 0u;
        const std::uint32_t player = memory().aot_load32(kPlayers);
        return (player >= 0x08800000u && player < 0x0A000000u) ? player : 0u;
    }
    psprecomp::Runtime *runtime_{nullptr};
};

} // namespace
} // namespace codedarms

host::GameAdapter &host::profile_game_adapter() {
    static codedarms::CodedArmsAdapter adapter;
    return adapter;
}
