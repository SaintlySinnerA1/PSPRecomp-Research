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
//
// The village and the halls have no turnable camera: each spot has a fixed
// view, and the D-pad does nothing there. There the free camera turns the
// picture instead. MHFU sends the GE an identity view and bakes its camera
// into every world matrix, so as each world matrix arrives
// (ge_set_world_adjust) it is turned, in camera space, about the hunter: by
// the mouse's turn around the world's up axis, then by its tilt around the
// camera's own x axis. That draws the scene as if the camera had swung round
// the hunter. The hunter's place in camera space and the up axis come from
// the game's camera block ([0x089CBD04]: eye +0x20, look-at target +0x30, the
// hunter). Writing a new eye into that block did not move the picture: the
// game builds its matrices elsewhere. The keys move the
// hunter relative to the turned view (mhfu_controls.cpp turns the stick by
// the same angle). The game still culls with its own view, so a full turn may
// show gaps where it dropped objects behind its camera.

#include "mhfu_camera.hpp"
#include "mhfu_stage_edit.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_overlays.hpp"

#include "display_window.hpp"
#include "ge_renderer.hpp"
#include "psp_host_shared.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace mhfu {
namespace {

constexpr std::uint32_t kCameraUpdate = 0x08886E50u;
constexpr std::uint32_t kCameraFromParent = 0xA0u;
constexpr std::uint32_t kYawTarget = 0x80u;
constexpr std::uint32_t kYawCurrent = 0x82u;
constexpr float kUnitsPerRadian = 65536.0f / (2.0f * 3.14159265358979f);
constexpr float kPi = 3.14159265358979f;
constexpr std::uint32_t kActiveCamera = 0x089CBD04u;
constexpr std::uint32_t kEye = 0x20u;
constexpr std::uint32_t kTarget = 0x30u;
// The free camera's height, as the angle of the eye above the hunter: from
// about level to nearly straight down.
constexpr float kMinElevation = -0.10f;
constexpr float kMaxElevation = 1.15f;

psprecomp::Runtime::RecompiledFunction g_original = nullptr;
// Turn still to apply, in yaw units (fractions kept between frames).
float g_pending = 0.0f;
// Vblank of the last camera update; the mouse look is on while it is recent.
std::uint64_t g_last_update = 0u;
std::uint64_t g_vblank = 0u;

// Free camera (village, halls): turn and tilt added to the fixed view.
float g_free_yaw = 0.0f;
float g_free_pitch = 0.0f;
// Hunts: tilt added to the game's own camera height.
float g_hunt_pitch = 0.0f;
// The game's own elevation of its view, for the limits above.
std::atomic<float> g_game_elevation{0.3f};
// What the GE thread applies.
std::atomic<bool> g_view_on{false};
std::atomic<float> g_view_yaw{0.0f}, g_view_pitch{0.0f};
// The hunter in camera space and the world's up axis in camera space, from
// the camera block (the game's view looks down -z, as gluLookAt).
std::atomic<float> g_pivot_z{0.0f};
std::atomic<float> g_up_x{0.0f}, g_up_y{1.0f}, g_up_z{0.0f};

// Which way the picture turns for a rising yaw or pitch (checked by screenshots).
constexpr float kFreeYawSign = 1.0f;
constexpr float kFreePitchSign = 1.0f;

// MHFU marks the selected menu item with a green bar: about (20, 135, 65)
// on the START menu and lists, (15, 100, 15) on Yes/No buttons (screenshots
// free_cam2, interact_f2). Village grass is a yellower green with much more
// red (64..96), so it does not count.
bool menu_highlight(int r, int g, int b) { return g >= 85 && r < 60 && g - r >= 60 && g - b >= 30; }

bool in_ram(std::uint32_t address) { return address >= 0x08800000u && address < 0x0A000000u; }

float load_float(psprecomp::GuestMemory &m, std::uint32_t address) {
    return std::bit_cast<float>(m.aot_load32(address));
}

// A GE world matrix is 4x3, column-major: entry c * 3 + r is row r, column c
// of the rotation, and 9..11 the translation. Here it maps a model straight
// to camera space. The new matrix is A * W, A = turn about the hunter.
void adjust_world(std::array<float, 12> &w, const std::array<float, 16> &projection) {
    if (!g_view_on.load(std::memory_order_relaxed)) return;
    // Only perspective draws (the 3D scene); flat overlays keep their place.
    if (projection[15] != 0.0f) return;
    const float yaw = g_view_yaw.load(std::memory_order_relaxed);
    const float pitch = g_view_pitch.load(std::memory_order_relaxed);
    if (yaw == 0.0f && pitch == 0.0f) return;
    const float pivot[3] = {0.0f, 0.0f, g_pivot_z.load(std::memory_order_relaxed)};
    // Turn about the up axis (Rodrigues), then tilt about x: rot = X * U.
    const float ax = g_up_x.load(std::memory_order_relaxed), ay = g_up_y.load(std::memory_order_relaxed),
                az = g_up_z.load(std::memory_order_relaxed);
    const float c = std::cos(yaw), s = std::sin(yaw), k = 1.0f - c;
    const float u[3][3] = {{c + ax * ax * k, ax * ay * k - az * s, ax * az * k + ay * s},
                           {ay * ax * k + az * s, c + ay * ay * k, ay * az * k - ax * s},
                           {az * ax * k - ay * s, az * ay * k + ax * s, c + az * az * k}};
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float x[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, cp, -sp}, {0.0f, sp, cp}};
    float rot[3][3];
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            rot[row][col] = x[row][0] * u[0][col] + x[row][1] * u[1][col] + x[row][2] * u[2][col];
    float r[3][3], tr[3];
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) r[row][col] = w[col * 3 + row];
        tr[row] = w[9 + row] - pivot[row];
    }
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            w[col * 3 + row] = rot[row][0] * r[0][col] + rot[row][1] * r[1][col] + rot[row][2] * r[2][col];
        w[9 + row] = rot[row][0] * tr[0] + rot[row][1] * tr[1] + rot[row][2] * tr[2] + pivot[row];
    }
}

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
    // The hunter (the look-at target) and the game's own view height, for
    // the free camera.
    psprecomp::GuestMemory &m = runtime.memory();
    if (const std::uint32_t block = m.aot_load32(kActiveCamera); in_ram(block)) {
        const float tx = load_float(m, block + kTarget), ty = load_float(m, block + kTarget + 4u),
                    tz = load_float(m, block + kTarget + 8u);
        const float dx = load_float(m, block + kEye) - tx, dy = load_float(m, block + kEye + 4u) - ty,
                    dz = load_float(m, block + kEye + 8u) - tz;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (const float flat = std::sqrt(dx * dx + dz * dz); flat > 1.0f && distance > 1.0f) {
            g_game_elevation.store(std::atan2(dy, flat), std::memory_order_relaxed);
            // Camera axes as gluLookAt: forward f = (target - eye) / |...|,
            // side s = f x up / |...|, up' = s x f; camera-space rows s, up', -f.
            const float f[3] = {-dx / distance, -dy / distance, -dz / distance};
            float sx = -f[2], sz = f[0];  // f x (0,1,0) = (-f.z, 0, f.x)
            const float sl = std::sqrt(sx * sx + sz * sz);
            sx /= sl;
            sz /= sl;
            const float uy = sz * f[0] - sx * f[2];  // (s x f).y
            // The world's up (0,1,0) in camera space: (s.y, up'.y, -f.y).
            g_up_x.store(0.0f, std::memory_order_relaxed);
            g_up_y.store(uy, std::memory_order_relaxed);
            g_up_z.store(-f[1], std::memory_order_relaxed);
            g_pivot_z.store(-distance, std::memory_order_relaxed);
        }
    }
    static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
    if (log && g_vblank % 60u == 0u && camera >= 0x08800000u && camera < 0x0A000000u) {
        std::fprintf(stderr, "[camera] vblank=%llu obj=0x%08X yaw target %u current %u; free yaw %.2f pitch %.2f\n",
                     static_cast<unsigned long long>(g_vblank), ctx.gpr[4], m.aot_load16(camera + kYawTarget),
                     m.aot_load16(camera + kYawCurrent), g_free_yaw, g_free_pitch);
    }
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
    vcs::ge_set_world_adjust(&adjust_world);
    // Point-and-click menus: the shared navigator finds the green bar and
    // steps the D-pad to the item under the pointer (click = also confirm).
    vcs::host_set_menu_highlight(&menu_highlight);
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
    // PSPRECOMP_LOOK_FILE=<path>: "yaw pitch [until [from]]" radians added
    // every vblank (as in Coded Arms), for testing without a real mouse; with
    // "until", only up to that vblank, and with "from", only from that one.
    // Re-read every 6 vblanks.
    static const char *look_file = std::getenv("PSPRECOMP_LOOK_FILE");
    if (look_file != nullptr) {
        static float file_yaw = 0.0f, file_pitch = 0.0f;
        static std::uint64_t file_until = 0u, file_from = 0u;
        if (g_vblank % 6u == 0u) {
            std::ifstream file(look_file);
            file_yaw = file_pitch = 0.0f;
            file_until = file_from = 0u;
            file >> file_yaw >> file_pitch >> file_until >> file_from;
        }
        if ((file_until == 0u || g_vblank <= file_until) && g_vblank >= file_from) {
            yaw += file_yaw;
            pitch += file_pitch;
        }
    }
    // The village editor drags pieces with the mouse while a button is held.
    if (stage_edit_take_mouse(yaw, pitch)) yaw = pitch = 0.0f;
    // On a hunt the game's own camera turns; elsewhere (village, halls) the
    // free camera above.
    const bool hunt = std::strstr(resident_overlay(0), "game_task") != nullptr;
    // The village camera never turns (it keeps one heading and slides with
    // the hunter; turning its yaw, as on a hunt, changes nothing drawn: runs
    // vcal_0 / vcal_a, vt_ctl / vt_m1 / vt_m2), so off a hunt the picture is
    // turned and the stick re-aimed (W follows the view: runs dir_0 / dir_p /
    // dir_n / dir_run, by the hunter's world position).
    const bool free_camera = active && !hunt && modern_controls_enabled();
    // On hunts the game turns the camera, and the picture is only tilted
    // (smooth up/down instead of the game's fixed heights).
    const bool hunt_tilt = active && hunt && modern_controls_enabled();
    g_view_on.store(free_camera || hunt_tilt, std::memory_order_relaxed);
    // A menu or dialogue over the field frees the pointer; the view stays.
    const bool menu = modern_controls_menu_open();
    // One line per change, so a play log shows which camera was in charge.
    {
        static int last = -1;
        const int now = (active ? 1 : 0) | (hunt ? 2 : 0) | (free_camera ? 4 : 0) | (menu ? 8 : 0);
        if (now != last) {
            last = now;
            std::fprintf(stderr, "[camera] vblank %llu: %s%s%s%s\n", static_cast<unsigned long long>(g_vblank),
                         active ? "field" : "no field", hunt ? ", hunt" : "", free_camera ? ", free camera" : "",
                         menu ? ", menu open" : "");
        }
    }
    // With the modern layout no mouse Y goes to the game's tilt steps.
    modern_controls_vblank(active, hunt && !menu && !hunt_tilt ? pitch : 0.0f);
    // The mouse on menus (modern layout only: the PSP layout never frees the
    // pointer for menus, so a click in the field would read as one).
    vcs::host_run_click_navigator(!modern_controls_enabled() || (active && !menu));
    modern_controls_set_view_turn(free_camera ? g_free_yaw : 0.0f);
    if (!active || menu) {
        g_pending = 0.0f;
        return;
    }
    if (free_camera) {
        // The same senses as the hunt camera: the view follows the mouse, and
        // moving the mouse down raises the camera.
        // take_look's yaw rises as the mouse moves left; a falling free yaw
        // turns the view left (run free_cam14).
        g_free_yaw = std::remainder(g_free_yaw - yaw, 2.0f * kPi);
        const float game = g_game_elevation.load(std::memory_order_relaxed);
        g_free_pitch = std::clamp(g_free_pitch + pitch, kMinElevation - game, kMaxElevation - game);
        g_view_yaw.store(kFreeYawSign * g_free_yaw, std::memory_order_relaxed);
        g_view_pitch.store(kFreePitchSign * g_free_pitch, std::memory_order_relaxed);
        modern_controls_set_view_turn(g_free_yaw);
        return;
    }
    // take_look's yaw rises as the mouse moves left, and a rising MHFU yaw
    // turns the view left (checked in run mlook2), so the view follows the
    // mouse.
    // Aiming a bow or bowgun: the mouse steers the aim (mhfu_controls.cpp)
    // and the camera holds; the tilt eases back to level so the game's flat
    // crosshair stays over what it aims at.
    const bool aiming = modern_controls_aiming();
    modern_controls_set_aim_motion(aiming ? yaw : 0.0f, aiming ? pitch : 0.0f);
    if (!aiming) g_pending += yaw * kUnitsPerRadian;
    if (hunt_tilt) {
        const float game = g_game_elevation.load(std::memory_order_relaxed);
        if (!aiming) g_hunt_pitch = std::clamp(g_hunt_pitch + pitch, kMinElevation - game, kMaxElevation - game);
        static float shown = 0.0f;
        shown += ((aiming ? 0.0f : g_hunt_pitch) - shown) * 0.2f;
        g_view_yaw.store(0.0f, std::memory_order_relaxed);
        g_view_pitch.store(kFreePitchSign * shown, std::memory_order_relaxed);
    }
    // Vertical: MHFU's camera tilts only between fixed presets (D-pad up and
    // down); the modern controls turn mouse Y into those steps.
}

}  // namespace mhfu
