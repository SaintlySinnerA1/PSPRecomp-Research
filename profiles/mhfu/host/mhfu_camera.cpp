// Mouse camera for MHFU: the mouse turns the camera around the hunter (with
// the modern controls, mhfu_controls.cpp, always in the field; with the PSP
// layout, while the right button is held).
//
// USA Freedom Unite (ULUS-10391). The camera update is the function at
// 0x08886E50; its argument is a parent object and the camera structure is
// that plus 0xA0. The update eases the yaw it draws with (+0x82) toward a
// target yaw (+0x80), both u16 with 65536 to a full turn; the D-pad turn
// steps the target. These facts are from the Pokee project's notes (MIT,
// see THIRD_PARTY.md, profiles/mhfu/host/camera/game_camera.cpp there); this
// file is our own code. The hook adds the mouse's turn to both yaws just
// before the game's update runs, so the game's own collision, recentre (L)
// and follow logic keep working.

#include "mhfu_camera.hpp"

#include "mhfu_controls.hpp"

#include "display_window.hpp"
#include "psprecomp/runtime.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace mhfu {
namespace {

constexpr std::uint32_t kCameraUpdate = 0x08886E50u;
constexpr std::uint32_t kCameraFromParent = 0xA0u;
constexpr std::uint32_t kYawTarget = 0x80u;
constexpr std::uint32_t kYawCurrent = 0x82u;
constexpr float kUnitsPerRadian = 65536.0f / (2.0f * 3.14159265358979f);

psprecomp::Runtime::RecompiledFunction g_original = nullptr;
// Turn still to apply, in yaw units (fractions kept between frames).
float g_pending = 0.0f;
// Vblank of the last camera update; the mouse look is on while it is recent.
std::uint64_t g_last_update = 0u;
std::uint64_t g_vblank = 0u;

void camera_update_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    g_last_update = g_vblank;
    const std::uint32_t camera = ctx.gpr[4] + kCameraFromParent;
    const float whole = std::trunc(g_pending);
    if (whole != 0.0f && camera >= 0x08800000u && camera < 0x0A000000u) {
        psprecomp::GuestMemory &m = runtime.memory();
        const auto step = static_cast<std::int32_t>(whole);
        m.aot_store16(camera + kYawTarget, static_cast<std::uint16_t>(m.aot_load16(camera + kYawTarget) + step));
        m.aot_store16(camera + kYawCurrent, static_cast<std::uint16_t>(m.aot_load16(camera + kYawCurrent) + step));
        g_pending -= whole;
    }
    g_original(runtime, ctx);
}

}  // namespace

void install_mouse_camera(psprecomp::Runtime &runtime) {
    if (const char *off = std::getenv("PSPRECOMP_MHFU_MOUSE_CAMERA"); off != nullptr && *off == '0') return;
    g_original = runtime.function_at(kCameraUpdate);
    if (g_original == nullptr) {
        std::fprintf(stderr, "[mhfu] camera update 0x%08X not found; no mouse camera\n", kCameraUpdate);
        return;
    }
    runtime.register_function(kCameraUpdate, &camera_update_hook, "mhfu_camera_update_hook");
    // Callers in the same generated unit must leave it to reach the hook.
    runtime.set_guest_hook(kCameraUpdate, true);
}

void mouse_camera_vblank() {
    if (g_original == nullptr) return;
    ++g_vblank;
    // On while the game's camera is running (hunts; the village too).
    const bool active = g_vblank - g_last_update < 10u;
    // With the modern controls the mouse is grabbed in the field and always
    // turns the camera (right click guards); without them, right-drag turns it.
    vcs::display_window_set_mouse_look(active && !modern_controls_enabled());
    float yaw = 0.0f, pitch = 0.0f;
    vcs::display_window_take_look(yaw, pitch);
    // PSPRECOMP_LOOK_FILE=<path>: "yaw pitch" radians added every vblank (as in
    // Coded Arms), for testing without a real mouse. Re-read every 6 vblanks.
    static const char *look_file = std::getenv("PSPRECOMP_LOOK_FILE");
    if (look_file != nullptr) {
        static float file_yaw = 0.0f, file_pitch = 0.0f;
        if (g_vblank % 6u == 0u) {
            std::ifstream file(look_file);
            file_yaw = file_pitch = 0.0f;
            file >> file_yaw >> file_pitch;
        }
        yaw += file_yaw;
        pitch += file_pitch;
    }
    modern_controls_vblank(active, pitch);
    if (!active) {
        g_pending = 0.0f;
        return;
    }
    // take_look's yaw rises as the mouse moves left, and a rising MHFU yaw
    // turns the view left (checked in run mlook2), so the view follows the
    // mouse.
    g_pending += yaw * kUnitsPerRadian;
    // Vertical: MHFU's camera tilts only between fixed presets (D-pad up and
    // down); the modern controls turn mouse Y into those steps.
}

}  // namespace mhfu
