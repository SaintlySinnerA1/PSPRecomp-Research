#include "display_window.hpp"
#include "console.hpp"
#include "game_adapter.hpp"
#include "dx12_presenter.hpp"
#include "ge_gpu_backend.hpp"
#include "vcs_config.hpp"
#include "vcs_runtime_log.hpp"
#include "vcs_vehicle_input.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <iostream>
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
#include <windowsx.h>

#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <thread>

namespace vcs {
namespace {

// UTF-8 -> UTF-16 for window titles (the adapter's names are UTF-8).
std::wstring widen(const std::string &text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}
std::wstring game_title() { return widen(host::game().title()); }
std::wstring game_exe() { return widen(host::game().exe_name()); }

constexpr std::uint32_t kPspSelect = 0x000001u;
constexpr std::uint32_t kPspStart = 0x000008u;
constexpr std::uint32_t kPspUp = 0x000010u;
constexpr std::uint32_t kPspRight = 0x000020u;
constexpr std::uint32_t kPspDown = 0x000040u;
constexpr std::uint32_t kPspLeft = 0x000080u;
constexpr std::uint32_t kPspLTrigger = 0x000100u;
constexpr std::uint32_t kPspRTrigger = 0x000200u;
constexpr std::uint32_t kPspTriangle = 0x001000u;
constexpr std::uint32_t kPspCircle = 0x002000u;
constexpr std::uint32_t kPspCross = 0x004000u;
constexpr std::uint32_t kPspSquare = 0x008000u;

constexpr UINT kMessagePresent = WM_APP + 1u;
// Posted by the guest thread when gameplay starts or stops: the cursor clip
// has to be set from the window's own thread.
constexpr UINT kMessageCapture = WM_APP + 2u;
constexpr UINT kMessageRelease = WM_APP + 3u;

struct KeyBinding {
    int virtual_key;
    std::uint32_t psp_button;
};

// Coded Arms on a PC keyboard and mouse.
//
// The game's default "Control type A" (Options > Control type): analog moves;
// triangle/cross/square/circle look up/down/left/right; R attacks, L jumps;
// D-pad up zooms, down reloads, left/right switch weapon; SELECT toggles the
// map and START pauses. On the PSP the same face buttons also confirm and
// back out of menus, which is fine on a pad and awful on a keyboard (Down
// confirms, Enter looks at the floor). So the keyboard has two layouts and
// the game's own state picks one: while the player is in control,
// kGameplayBindings; on every menu, pause screen and title, kMenuBindings.
// Aiming with the mouse does not go through the face buttons at all; see
// display_window_take_look.
constexpr KeyBinding kGameplayBindings[] = {
    {VK_UP, kPspTriangle},     // Look up (keyboard-only aiming)
    {VK_DOWN, kPspCross},      // Look down
    {VK_LEFT, kPspSquare},     // Look left
    {VK_RIGHT, kPspCircle},    // Look right
    {VK_SPACE, kPspLTrigger},  // Jump
    {VK_LCONTROL, kPspRTrigger}, // Attack
    {'Q', kPspLeft},           // Previous weapon
    {'E', kPspRight},          // Next weapon
    {'R', kPspDown},           // Reload
    {'Z', kPspUp},             // Zoom in/out
    {VK_ESCAPE, kPspStart},    // Pause
    {VK_TAB, kPspSelect},      // Map on/off
    {'M', kPspSelect},
};

constexpr KeyBinding kMenuBindings[] = {
    {VK_UP, kPspUp},           // Move the selection
    {VK_DOWN, kPspDown},
    {VK_LEFT, kPspLeft},
    {VK_RIGHT, kPspRight},
    {'W', kPspUp},
    {'S', kPspDown},
    {'A', kPspLeft},
    {'D', kPspRight},
    {VK_RETURN, kPspCross},    // Confirm
    {VK_SPACE, kPspCross},
    {'E', kPspCross},          // So does E (MHFU: E, F and Space advance a dialogue)
    {'F', kPspCross},          // The interact key confirms too
    {VK_ESCAPE, kPspCircle},   // Back (and resume from the pause screen)
    {VK_BACK, kPspCircle},
    {'I', kPspCircle},         // The inventory key closes what it opened
    {'Q', kPspLTrigger},       // Page left/right where a screen has pages
    {'E', kPspRTrigger},
    {VK_TAB, kPspSelect},      // Leave the map
    {'M', kPspSelect},
    {'P', kPspStart},          // START itself, for the screens that want it
};

constexpr KeyBinding kGameplayMouseBindings[] = {
    {VK_LBUTTON, kPspRTrigger},  // Attack
    {VK_RBUTTON, kPspUp},        // Zoom in/out
};

constexpr int kMoveForward = 'W';
constexpr int kMoveBack = 'S';
constexpr int kMoveLeft = 'A';
constexpr int kMoveRight = 'D';

// Polls a short press (a menu click, a wheel notch) is held for, so the game
// sees it even when it reads the pad less often than the host polls.
constexpr int kPulsePolls = 4;


struct WindowState {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable ready_signal;
    std::vector<std::uint32_t> pixels;  // 0x00RRGGBB, top-down
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint64_t frame_index{};
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> ready{false};
    std::atomic<bool> focused{false};
    std::atomic<bool> close_requested{false};
    // Raw mouse motion accumulated by the window thread and drained by the
    // guest's controller poll. Raw input rather than cursor position: the
    // cursor stops at the screen edge, and a camera that stops turning when
    // the pointer reaches the edge of a 3440-wide monitor is unusable.
    std::atomic<std::int32_t> mouse_dx{0};
    std::atomic<std::int32_t> mouse_dy{0};
    std::atomic<std::int32_t> wheel{0};
    // Motion for display_window_take_look, kept apart from mouse_dx/dy
    // because the two are drained by different callers at different rates.
    std::atomic<std::int32_t> look_dx{0};
    std::atomic<std::int32_t> look_dy{0};
    // Right stick as last read by the controller poll, for the same.
    std::atomic<int> right_stick_x{0};
    std::atomic<int> right_stick_y{0};
    // True while the player is in control (set from the game's own state by
    // display_window_set_gameplay). Picks the key layout and grabs the mouse.
    std::atomic<bool> gameplay{false};
    // Right-drag mouse look (display_window_set_mouse_look).
    std::atomic<bool> mouse_look{false};
    // A game's own gameplay layout (display_window_set_gameplay_mapper).
    std::atomic<GameplayMapper> gameplay_mapper{nullptr};
    // display_window_reserve_key: the host's own key, and whether it is held.
    std::atomic<int> reserved_key{0};
    std::atomic<bool> reserved_down{false};
    std::atomic<bool> mapper_takes_pad{false};
    // A game's own menu keys (display_window_set_menu_mapper).
    std::atomic<MenuMapper> menu_mapper{nullptr};
    // display_window_pad_in_use, and the mouse's motion since the pad was touched.
    std::atomic<bool> pad_in_use{false};
    std::atomic<std::int32_t> moved_since_pad{0};
    // display_window_menu_pointer.
    std::atomic<bool> menu_drag{false};
    std::atomic<bool> menu_down{false};
    std::atomic<std::uint32_t> menu_presses{0u};
    std::atomic<float> menu_u{0.0f};
    std::atomic<float> menu_v{0.0f};
    std::atomic<float> menu_down_u{0.0f};
    std::atomic<float> menu_down_v{0.0f};
    // The in-game map is up (display_window_set_map).
    std::atomic<bool> map{false};
    // Options > Control type, 0..3, and Free look > Invert Y-axis
    // (display_window_set_control_type, display_window_set_game_invert_y).
    std::atomic<int> control_type{0};
    std::atomic<bool> game_invert_y{false};
    // Function keys pressed for mods (bit n = F(n+1)), taken by
    // display_window_take_function_keys. F1 is the console's, F10 the
    // system's and F11 fullscreen.
    std::atomic<std::uint32_t> function_keys{0u};
    // Clicks in the client area while the mouse is free, as menu presses.
    // menu_clicks are plain presses (movies); a positioned click goes to
    // click_u/v (0..1 across the game picture) for display_window_take_menu_click.
    std::atomic<int> menu_clicks{0};
    std::atomic<int> menu_back_clicks{0};
    std::atomic<bool> click_pending{false};
    std::atomic<float> click_u{0.0f};
    std::atomic<float> click_v{0.0f};
    // The pointer moving over a menu, for display_window_take_menu_hover.
    std::atomic<bool> hover_pending{false};
    std::atomic<float> hover_u{0.0f};
    std::atomic<float> hover_v{0.0f};
    std::atomic<LPARAM> last_mouse_position{-1};
    // The edit pointer (display_window_set_edit_pointer).
    std::atomic<bool> edit_pointer{false};
    std::atomic<bool> edit_inside{false};
    std::atomic<bool> edit_down{false};
    std::atomic<int> edit_presses{0};
    std::atomic<float> edit_u{0.5f};
    std::atomic<float> edit_v{0.5f};
    // Set while a movie is on screen; see display_window_set_aspect_lock.
    // Atomic because the guest thread raises it and the window thread paints.
    std::atomic<bool> aspect_lock{false};
    // Mouse look and mouse buttons only act while the mouse is captured (click
    // in the window; a menu or losing focus releases it), so a stray nudge cannot
    // press cross/triangle and confirm something in a menu.
    std::atomic<bool> mouse_captured{false};
    // The click that captures is not an attack: ignore LMB until released.
    std::atomic<bool> swallow_left_button{false};
    std::string status{"booting"};
    DisplayConfiguration configuration{};
    int client_width{480};
    int client_height{272};
    // Back buffer for WM_PAINT. Filling the window black and then stretching
    // into it directly made the whole client flash black every frame, which is
    // very visible once the client is desktop sized.
    HDC back_buffer_dc{nullptr};
    HBITMAP back_buffer_bitmap{nullptr};
    HGDIOBJ back_buffer_previous{nullptr};
    int back_buffer_width{};
    int back_buffer_height{};
};

constexpr UINT_PTR kStatusTimer = 1u;

void hands_on_keys(WindowState &state) { state.pad_in_use.store(false, std::memory_order_relaxed); }
void menu_pointer_down(WindowState &state, float u, float v) {
    state.menu_u.store(u, std::memory_order_relaxed);
    state.menu_v.store(v, std::memory_order_relaxed);
    state.menu_down_u.store(u, std::memory_order_relaxed);
    state.menu_down_v.store(v, std::memory_order_relaxed);
    state.menu_presses.fetch_add(1u, std::memory_order_relaxed);
    state.menu_down.store(true, std::memory_order_release);
}

WindowState &window_state() {
    static WindowState state;
    return state;
}

// display_window_set_test_keys.
std::array<std::atomic<bool>, 256> g_test_keys{};
std::atomic<bool> g_test_keys_active{false};
std::atomic<std::uint32_t> g_test_keys_set{0u};   // how often they were set

bool key_down(int virtual_key) noexcept {
    // A scripted test sees only its own keys, never the real keyboard.
    if (g_test_keys_active.load(std::memory_order_relaxed))
        return virtual_key > 0 && virtual_key < 256 &&
               g_test_keys[static_cast<std::size_t>(virtual_key)].load(std::memory_order_relaxed);
    // GetAsyncKeyState reads the physical mouse buttons; with Windows set to
    // swap them (left-handed) the logical left button -- the one WM_LBUTTONDOWN
    // reports and the player thinks of as "left" -- is the physical right.
    if ((virtual_key == VK_LBUTTON || virtual_key == VK_RBUTTON) && GetSystemMetrics(SM_SWAPBUTTON) != 0)
        virtual_key = virtual_key == VK_LBUTTON ? VK_RBUTTON : VK_LBUTTON;
    return (GetAsyncKeyState(virtual_key) & 0x8000) != 0;
}

// XInput, loaded at run time. Linking it would make the executable refuse to
// start on a machine without the redistributable, for a feature that is
// optional by definition -- a missing gamepad is not an error.
struct XInputGamepad {
    std::uint16_t buttons;
    std::uint8_t left_trigger;
    std::uint8_t right_trigger;
    std::int16_t lx, ly, rx, ry;
};
struct XInputStatePacket {
    std::uint32_t packet;
    XInputGamepad gamepad;
};
using PfnXInputGetState = std::uint32_t(WINAPI *)(std::uint32_t, XInputStatePacket *);

constexpr std::uint16_t kPadDpadUp = 0x0001u;
constexpr std::uint16_t kPadDpadDown = 0x0002u;
constexpr std::uint16_t kPadDpadLeft = 0x0004u;
constexpr std::uint16_t kPadDpadRight = 0x0008u;
constexpr std::uint16_t kPadStart = 0x0010u;
constexpr std::uint16_t kPadBack = 0x0020u;
constexpr std::uint16_t kPadLeftShoulder = 0x0100u;
constexpr std::uint16_t kPadRightShoulder = 0x0200u;
constexpr std::uint16_t kPadA = 0x1000u;
constexpr std::uint16_t kPadB = 0x2000u;
constexpr std::uint16_t kPadX = 0x4000u;
constexpr std::uint16_t kPadY = 0x8000u;

[[nodiscard]] PfnXInputGetState xinput_get_state() noexcept {
    // Newest first: 1_4 ships with Windows 8 and later, 9_1_0 is the version
    // present on every machine since Vista, and 1_3 covers the old SDK
    // redistributable.
    static PfnXInputGetState resolved = [] () -> PfnXInputGetState {
        for (const wchar_t *name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            if (HMODULE module = LoadLibraryW(name)) {
                if (auto function = reinterpret_cast<PfnXInputGetState>(
                        reinterpret_cast<void *>(GetProcAddress(module, "XInputGetState"))))
                    return function;
            }
        }
        return nullptr;
    }();
    return resolved;
}

// Analog sticks arrive as signed 16-bit and leave as the PSP's 0..255 with 128
// at rest. The dead zone is applied before the rescale so the rest position is
// exactly 128 rather than a value that drifts by a unit or two.
[[nodiscard]] std::uint8_t stick_to_psp(std::int16_t value, bool invert) noexcept {
    constexpr int kDeadZone = 7849;  // XInput's own documented left-stick figure
    int magnitude = std::abs(static_cast<int>(value));
    if (magnitude <= kDeadZone) return 128u;
    magnitude = (magnitude - kDeadZone) * 32767 / (32767 - kDeadZone);
    int signed_value = value < 0 ? -magnitude : magnitude;
    if (invert) signed_value = -signed_value;
    return static_cast<std::uint8_t>(std::clamp(128 + signed_value * 127 / 32767, 0, 255));
}

// The pad a test holds (display_window_set_test_pad).
std::mutex g_test_pad_mutex;
GameplayPad g_test_pad;

// The first pad now; not connected without one.
[[nodiscard]] GameplayPad read_pad(bool test) noexcept {
    if (test) {
        const std::lock_guard lock(g_test_pad_mutex);
        return g_test_pad;
    }
    GameplayPad pad;
    XInputStatePacket packet{};
    const PfnXInputGetState get_state = xinput_get_state();
    if (get_state == nullptr || get_state(0u, &packet) != 0u) return pad;
    const XInputGamepad &g = packet.gamepad;
    pad.connected = true;
    pad.buttons = g.buttons;
    pad.left_trigger = g.left_trigger;
    pad.right_trigger = g.right_trigger;
    // PSP Y grows downwards, the stick's grows upwards.
    pad.left_x = stick_to_psp(g.lx, false) - 128;
    pad.left_y = stick_to_psp(g.ly, true) - 128;
    pad.right_x = stick_to_psp(g.rx, false) - 128;
    pad.right_y = stick_to_psp(g.ry, true) - 128;
    return pad;
}

// Swaps the analog stick with four buttons (left, right, up, down; up is the
// stick pushed away, a falling PSP Y). Buttons become full deflection; the
// stick becomes a button past half way. swap_y false leaves Y alone.
void swap_stick_with_buttons(HostInputState &input, std::uint32_t left, std::uint32_t right,
                             std::uint32_t up, std::uint32_t down, bool swap_y) noexcept {
    constexpr int kHalf = 64;
    const int stick_x = static_cast<int>(input.analog_x) - 128;
    const int stick_y = static_cast<int>(input.analog_y) - 128;
    const std::uint32_t held = input.buttons;
    const auto axis = [held](std::uint32_t minus, std::uint32_t plus) {
        return ((held & plus) != 0u ? 127 : 0) - ((held & minus) != 0u ? 127 : 0);
    };
    input.buttons &= ~(left | right);
    input.analog_x = static_cast<std::uint8_t>(128 + axis(left, right));
    if (stick_x < -kHalf) input.buttons |= left;
    if (stick_x > kHalf) input.buttons |= right;
    if (!swap_y) return;
    input.buttons &= ~(up | down);
    input.analog_y = static_cast<std::uint8_t>(128 + axis(up, down));
    if (stick_y < -kHalf) input.buttons |= up;
    if (stick_y > kHalf) input.buttons |= down;
}

// The gameplay layout is written for Control type A (analog moves, face
// buttons look, D-pad zooms/reloads/switches arms). The other types move the
// same jobs to other inputs -- checked in a level, keys held one at a time:
//   B: analog X turns and square/circle strafe (analog Y and triangle/cross
//      as in A);
//   C: analog looks, face buttons move;
//   D: D-pad moves, analog zooms/reloads/switches arms, face buttons look.
// So for those the reading is rearranged to match: WASD keeps moving, the
// arrows and the mouse keep aiming, Q/E/R/Z keep their jobs, whatever the
// type. Mouse and right-stick aiming turn the player directly and are not
// affected by the type at all.
void remap_for_control_type(HostInputState &input, int type) noexcept {
    switch (type) {
    case 1: swap_stick_with_buttons(input, kPspSquare, kPspCircle, 0u, 0u, false); break;
    case 2: swap_stick_with_buttons(input, kPspSquare, kPspCircle, kPspTriangle, kPspCross, true); break;
    case 3: swap_stick_with_buttons(input, kPspLeft, kPspRight, kPspUp, kPspDown, true); break;
    default: break;
    }
}

int legacy_configured_scale() {
    const char *text = std::getenv("PSPRECOMP_WINDOW_SCALE");
    if (text == nullptr || *text == '\0') return 0;
    char *end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < 1 || value > 16) return 0;
    return static_cast<int>(value);
}

void resolve_client_size(WindowState &state) {
    const int desktop_width = std::max(1, GetSystemMetrics(SM_CXSCREEN));
    const int desktop_height = std::max(1, GetSystemMetrics(SM_CYSCREEN));

    if (state.configuration.fullscreen ||
        state.configuration.resolution_mode == DisplayResolutionMode::Desktop) {
        state.client_width = desktop_width;
        state.client_height = desktop_height;
    } else if (state.configuration.resolution_mode == DisplayResolutionMode::Custom) {
        state.client_width = static_cast<int>(state.configuration.custom_width);
        state.client_height = static_cast<int>(state.configuration.custom_height);
    } else {
        state.client_width = 480;
        state.client_height = 272;
    }

    // Backwards compatibility with the stage scripts that predate VCSNative.ini.
    // An explicit legacy scale overrides the windowed client dimensions only.
    if (!state.configuration.fullscreen) {
        const int legacy_scale = legacy_configured_scale();
        if (legacy_scale != 0) {
            state.client_width = 480 * legacy_scale;
            state.client_height = 272 * legacy_scale;
        }
    }
}

void clip_cursor_to_client(HWND window) {
    RECT client{};
    GetClientRect(window, &client);
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT *>(&client), 2u);
    ClipCursor(&client);
}

// F11 / Alt+Enter: borderless fullscreen on the window's monitor and back.
// The DX12 swapchain follows the client size by itself.
void toggle_borderless_fullscreen(HWND window, WindowState &state) {
    static WINDOWPLACEMENT windowed{sizeof(WINDOWPLACEMENT)};
    static bool have_windowed = false;
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    if ((style & WS_POPUP) == 0) {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        have_windowed = GetWindowPlacement(window, &windowed) != FALSE;
        SetWindowLongPtrW(window, GWL_STYLE, (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        SetWindowPos(window, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
                     monitor.rcMonitor.right - monitor.rcMonitor.left,
                     monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        SetWindowLongPtrW(window, GWL_STYLE, (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
        if (have_windowed) {
            SetWindowPlacement(window, &windowed);
            SetWindowPos(window, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            // Started fullscreen, so there is no window to go back to, and the
            // configured size is the whole desktop: a window that size plus
            // its frame would hang off the screen. Use the largest multiple
            // of 480x272 that fits the monitor's work area, centred.
            MONITORINFO monitor{sizeof(MONITORINFO)};
            RECT work{80, 80, 80 + state.client_width, 80 + state.client_height};
            if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) work = monitor.rcWork;
            RECT frame{0, 0, 0, 0};
            AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
            const int frame_w = frame.right - frame.left, frame_h = frame.bottom - frame.top;
            const int room_w = (work.right - work.left) - frame_w, room_h = (work.bottom - work.top) - frame_h;
            int width = state.client_width, height = state.client_height;
            if (width > room_w || height > room_h) {
                const int scale = std::max(1, std::min(room_w / 480, room_h / 272));
                width = 480 * scale;
                height = 272 * scale;
            }
            const int work_w = static_cast<int>(work.right - work.left);
            const int work_h = static_cast<int>(work.bottom - work.top);
            const int x = static_cast<int>(work.left) + std::max(0, (work_w - (width + frame_w)) / 2);
            const int y = static_cast<int>(work.top) + std::max(0, (work_h - (height + frame_h)) / 2);
            SetWindowPos(window, nullptr, x, y, width + frame_w, height + frame_h,
                         SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
    }
    if (state.mouse_captured.load(std::memory_order_relaxed)) clip_cursor_to_client(window);
}

// A client-area mouse position as a place on the game picture (0..1 each way),
// through the same letterboxing the presenter uses. False on the black bars.
bool client_to_picture(HWND window, LPARAM lparam, float &u, float &v) {
    RECT client{};
    GetClientRect(window, &client);
    const DisplayConfiguration &display = vcs_configuration().display;
    const PresentationRectangle rect = calculate_presentation_rectangle(
        static_cast<std::uint32_t>(std::max(1L, client.right)),
        static_cast<std::uint32_t>(std::max(1L, client.bottom)), 480u, 272u,
        display.aspect_mode, display.integer_scale);
    u = (static_cast<float>(GET_X_LPARAM(lparam)) - static_cast<float>(rect.x)) /
        static_cast<float>(std::max(1, rect.width));
    v = (static_cast<float>(GET_Y_LPARAM(lparam)) - static_cast<float>(rect.y)) /
        static_cast<float>(std::max(1, rect.height));
    return u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f;
}

// PSPRECOMP_HOST_INPUT=0: the window takes no keyboard, mouse or pad input and
// never takes the focus -- for scripted tests (the ctrl file drives the game),
// so someone using the computer meanwhile cannot steer the game by accident.
bool host_input_enabled() {
    static const bool enabled = [] {
        const char *text = std::getenv("PSPRECOMP_HOST_INPUT");
        return text == nullptr || std::string(text) != "0";
    }();
    return enabled;
}

bool is_input_message(UINT message) {
    switch (message) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_DEADCHAR: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    case WM_SYSCHAR: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MOUSEMOVE: case WM_MOUSEWHEEL: case WM_INPUT:
        return true;
    default:
        return message == kMessageCapture;
    }
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    WindowState &state = window_state();
    if (!host_input_enabled() && is_input_message(message))
        return message == WM_INPUT ? DefWindowProcW(window, message, wparam, lparam) : 0;
    // The console sees every message first; while it is open it takes the
    // keyboard, and the mouse goes back to being a pointer.
    {
        const bool was_open = console_ui_is_open();
        const bool consumed = console_ui_message(window, message, static_cast<std::uintptr_t>(wparam),
                                                 static_cast<std::intptr_t>(lparam));
        const bool open = console_ui_is_open();
        if (open && !was_open && state.mouse_captured.exchange(false, std::memory_order_relaxed)) ClipCursor(nullptr);
        if (!open && was_open && state.gameplay.load(std::memory_order_relaxed))
            PostMessageW(window, kMessageCapture, 0, 0);
        if (consumed) return 0;
    }
    switch (message) {
    case kMessagePresent:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_SETFOCUS:
        state.focused.store(true, std::memory_order_relaxed);
        return 0;
    case WM_KILLFOCUS:
        state.focused.store(false, std::memory_order_relaxed);
        state.mouse_captured.store(false, std::memory_order_relaxed);
        state.menu_down.store(false, std::memory_order_relaxed);
        ClipCursor(nullptr);
        return 0;
    case kMessageCapture:
        if (!state.mouse_captured.load(std::memory_order_relaxed) && !console_ui_is_open() &&
            state.focused.load(std::memory_order_relaxed) && GetForegroundWindow() == window) {
            clip_cursor_to_client(window);
            state.mouse_captured.store(true, std::memory_order_relaxed);
            // A button already down (the click that closed the pause screen)
            // must not fire on arrival.
            if (key_down(VK_LBUTTON)) state.swallow_left_button.store(true, std::memory_order_relaxed);
        }
        return 0;
    case kMessageRelease:
        if (state.mouse_captured.load(std::memory_order_relaxed)) {
            state.mouse_captured.store(false, std::memory_order_relaxed);
            ClipCursor(nullptr);
        }
        return 0;
    case WM_LBUTTONDOWN:
        hands_on_keys(state);
        // The edit pointer: a press for the tool, the mouse stays free.
        if (state.edit_pointer.load(std::memory_order_relaxed) && state.gameplay.load(std::memory_order_relaxed) &&
            !state.mouse_captured.load(std::memory_order_relaxed)) {
            float u = 0.0f, v = 0.0f;
            const bool inside = client_to_picture(window, lparam, u, v);
            state.edit_u.store(u, std::memory_order_relaxed);
            state.edit_v.store(v, std::memory_order_relaxed);
            state.edit_inside.store(inside, std::memory_order_relaxed);
            if (inside) {
                state.edit_down.store(true, std::memory_order_relaxed);
                state.edit_presses.fetch_add(1, std::memory_order_relaxed);
                SetCapture(window);  // the release, even outside the window
            }
            return 0;
        }
        // In gameplay a click takes the mouse (that click does not fire); on
        // a menu it confirms.
        if (!state.mouse_captured.load(std::memory_order_relaxed)) {
            if (state.gameplay.load(std::memory_order_relaxed)) {
                clip_cursor_to_client(window);
                state.swallow_left_button.store(true, std::memory_order_relaxed);
                state.mouse_captured.store(true, std::memory_order_relaxed);
            } else if (state.aspect_lock.load(std::memory_order_relaxed)) {
                state.menu_clicks.fetch_add(1, std::memory_order_relaxed);  // skip the movie
            } else {
                float u = 0.0f, v = 0.0f;
                if (client_to_picture(window, lparam, u, v)) {
                    menu_pointer_down(state, u, v);
                    if (state.menu_drag.load(std::memory_order_relaxed)) SetCapture(window);
                    state.click_u.store(u, std::memory_order_relaxed);
                    state.click_v.store(v, std::memory_order_relaxed);
                    state.click_pending.store(true, std::memory_order_release);
                }
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (state.menu_down.exchange(false, std::memory_order_relaxed) && GetCapture() == window) ReleaseCapture();
        if (state.edit_down.exchange(false, std::memory_order_relaxed)) {
            ReleaseCapture();
            return 0;
        }
        break;
    case WM_MOUSEMOVE: {
        if (state.edit_pointer.load(std::memory_order_relaxed) && !state.mouse_captured.load(std::memory_order_relaxed)) {
            float u = 0.0f, v = 0.0f;
            state.edit_inside.store(client_to_picture(window, lparam, u, v), std::memory_order_relaxed);
            state.edit_u.store(u, std::memory_order_relaxed);
            state.edit_v.store(v, std::memory_order_relaxed);
        }
        // Menu hover. Windows also sends WM_MOUSEMOVE when nothing moved (the
        // pointer reappearing, a window activating), so only a new position
        // counts; positions seen while the mouse aims are remembered too, so
        // the pointer showing up again on the pause screen is not a hover.
        const LPARAM previous = state.last_mouse_position.exchange(lparam, std::memory_order_relaxed);
        if (previous == lparam || state.mouse_captured.load(std::memory_order_relaxed) ||
            state.gameplay.load(std::memory_order_relaxed) || state.aspect_lock.load(std::memory_order_relaxed))
            break;
        float u = 0.0f, v = 0.0f;
        const bool inside = client_to_picture(window, lparam, u, v);
        state.menu_u.store(u, std::memory_order_relaxed);
        state.menu_v.store(v, std::memory_order_relaxed);
        if (inside) {
            state.hover_u.store(u, std::memory_order_relaxed);
            state.hover_v.store(v, std::memory_order_relaxed);
            state.hover_pending.store(true, std::memory_order_release);
        }
        break;
    }
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
        hands_on_keys(state);
        break;
    case WM_RBUTTONDOWN:
        hands_on_keys(state);
        if (!state.mouse_captured.load(std::memory_order_relaxed) &&
            !state.mouse_look.load(std::memory_order_relaxed) &&
            !state.gameplay.load(std::memory_order_relaxed))
            state.menu_back_clicks.fetch_add(1, std::memory_order_relaxed);
        return 0;
    case WM_SYSKEYDOWN:
        if (wparam == VK_RETURN && (lparam & (1 << 29)) != 0) {
            // Bit 30: auto-repeat of a held key -- one toggle per press.
            if ((lparam & (1 << 30)) == 0) toggle_borderless_fullscreen(window, state);
            return 0;
        }
        // Left Alt is the walk modifier and F10 is free: neither may open the
        // window menu, which would swallow the next keys. Alt+F4 still closes.
        if (wparam == VK_MENU || wparam == VK_F10) return 0;
        break;
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0u) == SC_KEYMENU) return 0;
        break;
    case WM_KEYDOWN:
        // (Not the gamepad's buttons, which newer Windows also reports as keys.)
        if (wparam < 0xC3u || wparam > 0xDAu) hands_on_keys(state);
        if (wparam == VK_F11 && (lparam & (1 << 30)) == 0) toggle_borderless_fullscreen(window, state);
        if (((wparam >= VK_F2 && wparam <= VK_F9) || wparam == VK_F12) && (lparam & (1 << 30)) == 0)
            state.function_keys.fetch_or(1u << (wparam - VK_F1), std::memory_order_relaxed);
        // Escape pauses (and backs out of menus); Alt+F4 and the window's
        // close box close.
        return 0;
    case WM_INPUT: {
        // Raw mouse deltas. Sized from the message rather than assumed: the
        // header is followed by a union whose size differs between builds.
        UINT size = 0u;
        GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT, nullptr,
                        &size, sizeof(RAWINPUTHEADER));
        if (size != 0u && size <= 256u) {
            alignas(8) std::byte buffer[256];
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT, buffer,
                                &size, sizeof(RAWINPUTHEADER)) == size) {
                const RAWINPUT *raw = reinterpret_cast<const RAWINPUT *>(buffer);
                if (raw->header.dwType == RIM_TYPEMOUSE &&
                    (raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                    state.mouse_dx.fetch_add(raw->data.mouse.lLastX, std::memory_order_relaxed);
                    state.mouse_dy.fetch_add(raw->data.mouse.lLastY, std::memory_order_relaxed);
                    // A knock on the desk is not a hand on the mouse.
                    constexpr std::int32_t kRealMove = 60;
                    const std::int32_t moved = std::abs(raw->data.mouse.lLastX) + std::abs(raw->data.mouse.lLastY);
                    if (state.focused.load(std::memory_order_relaxed) &&
                        state.moved_since_pad.fetch_add(moved, std::memory_order_relaxed) + moved >= kRealMove) {
                        state.moved_since_pad.store(kRealMove, std::memory_order_relaxed);
                        hands_on_keys(state);
                    }
                    if (state.mouse_captured.load(std::memory_order_relaxed) ||
                        (state.mouse_look.load(std::memory_order_relaxed) && key_down(VK_RBUTTON))) {
                        state.look_dx.fetch_add(raw->data.mouse.lLastX, std::memory_order_relaxed);
                        state.look_dy.fetch_add(raw->data.mouse.lLastY, std::memory_order_relaxed);
                    }
                }
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        // Touchpads and smooth-scrolling wheels send deltas smaller than one
        // notch (120); they add up to notches instead of each rounding to 0.
        static int partial = 0;
        partial += GET_WHEEL_DELTA_WPARAM(wparam);
        const int notches = partial / WHEEL_DELTA;
        partial -= notches * WHEEL_DELTA;
        hands_on_keys(state);
        if (notches != 0) state.wheel.fetch_add(notches, std::memory_order_relaxed);
        return 0;
    }
    case WM_MOVE:
    case WM_SIZE:
        // Snapping, a resolution change or a DPI change moves the client area;
        // a captured pointer must stay clipped to where it is now.
        if (state.mouse_captured.load(std::memory_order_relaxed)) clip_cursor_to_client(window);
        break;
    case WM_SETCURSOR:
        // Hide the pointer over the client area: the mouse is aiming the
        // camera, not pointing at anything. Answering WM_SETCURSOR rather than
        // calling ShowCursor avoids its counter, which has to be balanced
        // exactly and leaves the cursor invisible everywhere if it is not.
        // The non-client area keeps its arrow so the title bar stays usable.
        if (LOWORD(lparam) == HTCLIENT && state.mouse_captured.load(std::memory_order_relaxed)) {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER: {
        if (wparam != kStatusTimer) break;
        // Players see a plain title (plus how to aim with the mouse);
        // PSPRECOMP_TITLE_STATUS=1 restores the runtime counters.
        static const bool title_status = std::getenv("PSPRECOMP_TITLE_STATUS") != nullptr;
        if (!title_status) {
            static const std::wstring title_plain = game_title();
            static const std::wstring title_captured = title_plain + L" — F2 scenarios, F3 mod menu, Esc pause";
            static const std::wstring title_gameplay = title_plain + L" — click in the window to aim with the mouse";
            const std::wstring &plain = state.mouse_captured.load(std::memory_order_relaxed) ? title_captured
                : state.gameplay.load(std::memory_order_relaxed) ? title_gameplay
                : title_plain;
            SetWindowTextW(window, plain.c_str());
            return 0;
        }
        std::wstring title = game_exe() + L" — " + game_title() + L" — ";
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            title.append(state.status.begin(), state.status.end());
        }
        title += L" — ";
        title += std::to_wstring(state.client_width);
        title += L"x";
        title += std::to_wstring(state.client_height);
        title += state.configuration.upscale_filter == DisplayUpscaleFilter::Bilinear
                     ? L" bilinear" : L" nearest";
        SetWindowTextW(window, title.c_str());
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC window_context = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        // Once DirectX 12 owns presentation there is no GDI back buffer to
        // repaint. Begin/EndPaint still validates the update region; DWM keeps
        // the last flip-model swapchain image visible between presents.
        if (dx12_presenter_active()) {
            EndPaint(window, &paint);
            return 0;
        }
        const int client_w = std::max(1L, client.right - client.left);
        const int client_h = std::max(1L, client.bottom - client.top);
        std::lock_guard<std::mutex> guard(state.mutex);
        if (state.back_buffer_dc == nullptr || state.back_buffer_width != client_w ||
            state.back_buffer_height != client_h) {
            if (state.back_buffer_dc != nullptr) {
                SelectObject(state.back_buffer_dc, state.back_buffer_previous);
                DeleteObject(state.back_buffer_bitmap);
                DeleteDC(state.back_buffer_dc);
            }
            state.back_buffer_dc = CreateCompatibleDC(window_context);
            state.back_buffer_bitmap =
                CreateCompatibleBitmap(window_context, client_w, client_h);
            state.back_buffer_previous =
                SelectObject(state.back_buffer_dc, state.back_buffer_bitmap);
            state.back_buffer_width = client_w;
            state.back_buffer_height = client_h;
        }
        HDC context = state.back_buffer_dc != nullptr ? state.back_buffer_dc : window_context;
        if (state.width != 0u && state.height != 0u && !state.pixels.empty()) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = static_cast<LONG>(state.width);
            // Negative height selects a top-down DIB, matching our row order.
            info.bmiHeader.biHeight = -static_cast<LONG>(state.height);
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            FillRect(context, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            const PresentationRectangle output = calculate_presentation_rectangle(
                static_cast<std::uint32_t>(std::max(0L, client.right - client.left)),
                static_cast<std::uint32_t>(std::max(0L, client.bottom - client.top)),
                state.width, state.height,
                state.aspect_lock.load(std::memory_order_relaxed)
                    ? DisplayAspectMode::Preserve
                    : state.configuration.aspect_mode,
                state.configuration.integer_scale);
            // HALFTONE is expensive and buys nothing when the blit is 1:1,
            // which is the normal case once the internal target matches the
            // client size.
            const bool scaling = output.width != static_cast<int>(state.width) ||
                                 output.height != static_cast<int>(state.height);
            if (scaling && state.configuration.upscale_filter == DisplayUpscaleFilter::Bilinear) {
                SetStretchBltMode(context, HALFTONE);
                SetBrushOrgEx(context, 0, 0, nullptr);
            } else {
                SetStretchBltMode(context, COLORONCOLOR);
            }
            StretchDIBits(context,
                          output.x, output.y, output.width, output.height,
                          0, 0, static_cast<int>(state.width), static_cast<int>(state.height),
                          state.pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        } else {
            FillRect(context, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            const std::wstring message(state.status.begin(), state.status.end());
            SetBkMode(context, TRANSPARENT);
            SetTextColor(context, RGB(200, 200, 200));
            DrawTextW(context, message.c_str(), -1, &client,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (context != window_context)
            BitBlt(window_context, 0, 0, client_w, client_h, context, 0, 0, SRCCOPY);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_CLOSE:
        state.close_requested.store(true, std::memory_order_relaxed);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void window_thread_main() {
    WindowState &state = window_state();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = window_procedure;
    window_class.hInstance = instance;
    // The project does not define UNICODE, so IDC_ARROW expands to the ANSI
    // MAKEINTRESOURCE form; select the wide one explicitly.
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    static const std::wstring class_name = game_exe() + L"Display";
    window_class.lpszClassName = class_name.c_str();
    RegisterClassExW(&window_class);

    resolve_client_size(state);
    const DWORD style = state.configuration.fullscreen ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    RECT bounds{0, 0, state.client_width, state.client_height};
    int window_x = 0;
    int window_y = 0;
    if (!state.configuration.fullscreen) {
        AdjustWindowRect(&bounds, style, FALSE);
        // Desktop resolution mode asks for a client as large as the monitor, and
        // the frame AdjustWindowRect adds on top of it made the window larger
        // than the screen. Placed at CW_USEDEFAULT it was also offset, so the
        // right and bottom of the client sat outside the monitor: the radar was
        // halved and the money/weapon icons were clipped by the screen edge, not
        // by the renderer. Fit the whole window inside the work area instead and
        // shrink the client by whatever the frame costs.
        RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int frame_width = (bounds.right - bounds.left) - state.client_width;
        const int frame_height = (bounds.bottom - bounds.top) - state.client_height;
        const int available_width =
            static_cast<int>(std::max(1L, work.right - work.left)) - frame_width;
        const int available_height =
            static_cast<int>(std::max(1L, work.bottom - work.top)) - frame_height;
        state.client_width = std::clamp(state.client_width, 1, std::max(1, available_width));
        state.client_height = std::clamp(state.client_height, 1, std::max(1, available_height));
        bounds = RECT{0, 0, state.client_width, state.client_height};
        AdjustWindowRect(&bounds, style, FALSE);
        window_x = static_cast<int>(work.left);
        window_y = static_cast<int>(work.top);
    }
    const HWND window = CreateWindowExW(
        0, window_class.lpszClassName, (game_exe() + L" — " + game_title()).c_str(),
        style, window_x, window_y,
        bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    state.window.store(window, std::memory_order_release);
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.ready.store(true, std::memory_order_release);
    }
    state.ready_signal.notify_all();
    if (window == nullptr) return;

    if (host_input_enabled()) {
        ShowWindow(window, SW_SHOW);
        UpdateWindow(window);
        SetForegroundWindow(window);
        state.focused.store(true, std::memory_order_relaxed);
    } else {
        ShowWindow(window, SW_SHOWNOACTIVATE);
        UpdateWindow(window);
    }
    SetTimer(window, kStatusTimer, 250u, nullptr);
    console_ui_attach(window);

    // Raw mouse input for the camera. Registered on this window rather than
    // with RIDEV_INPUTSINK, so the game stops turning when you tab away.
    const RAWINPUTDEVICE mouse{0x01u, 0x02u, 0u, window};
    RegisterRawInputDevices(&mouse, 1u, sizeof(mouse));

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    state.window.store(nullptr, std::memory_order_release);
}

void ensure_window_started() {
    WindowState &state = window_state();
    static std::once_flag once;
    std::call_once(once, [&state] {
        // Per-monitor DPI awareness: otherwise Windows scales the window on a
        // 125%/150% display, so fullscreen is 1536x864 stretched to 1080p and
        // every frame is blurred. Looked up at run time for older Windows.
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
            using SetContextFn = BOOL(WINAPI *)(HANDLE);
            if (auto set_context = reinterpret_cast<SetContextFn>(
                    GetProcAddress(user32, "SetProcessDpiAwarenessContext"))) {
                set_context(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4))); // PER_MONITOR_AWARE_V2
            } else if (auto set_aware = reinterpret_cast<BOOL(WINAPI *)()>(
                           GetProcAddress(user32, "SetProcessDPIAware"))) {
                set_aware();
            }
        }
        state.configuration = vcs_configuration().display;
        // Detached: the UI thread outlives every emulation stop path, and a
        // function-local static std::thread must never be destroyed joinable.
        state.thread = std::thread(window_thread_main);
        state.thread.detach();
        std::unique_lock<std::mutex> guard(state.mutex);
        state.ready_signal.wait(guard, [&state] { return state.ready.load(std::memory_order_acquire); });
    });
}

} // namespace

bool display_window_enabled() {
    static const bool enabled = [] {
        const char *text = std::getenv("PSPRECOMP_WINDOW");
        if (text != nullptr && *text != '\0') return std::string(text) != "0";
        const VcsConfiguration &configuration = vcs_configuration();
        return configuration.initialized && configuration.display.enabled;
    }();
    return enabled;
}

void display_window_start() {
    if (!display_window_enabled()) return;
    ensure_window_started();
    if (vcs_configuration().rendering.backend != RenderingBackend::DirectX12) return;

    WindowState &state = window_state();
    HWND window = state.window.load(std::memory_order_acquire);
    if (ge_gpu_backend_active()) {
        // Native GE owns the D3D12 queue/swapchain. Avoid creating a second
        // presenter/device for the same HWND.
        ge_gpu_backend_set_native_window(window);
        return;
    }

    // Native GE may have been intentionally disabled or may have failed its
    // feature probe. In non-strict play mode the stable software GE can still
    // be shown through the standalone D3D12 presenter.
    std::string error;
    if (window == nullptr || !dx12_presenter_initialize(window, error)) {
        runtime_log_error("dx12 initialize", error.empty() ? "window unavailable" : error);
        std::cerr << "[dx12] initialize failed at startup: "
                  << (error.empty() ? "window unavailable" : error) << "\n";
        return;
    }
    const Dx12PresenterStatus dx = dx12_presenter_status();
    std::cout << "DirectX 12 presenter:  " << dx.adapter_name
              << " / " << dx.frames_in_flight << " frames in flight"
              << (dx.tearing_supported ? " / tearing" : "") << "\n";
}

void display_window_set_aspect_lock(bool locked) noexcept {
    if (!display_window_enabled()) return;
    window_state().aspect_lock.store(locked, std::memory_order_relaxed);
}

void display_window_set_status(const char *status) {
    if (!display_window_enabled() || status == nullptr) return;
    WindowState &state = window_state();
    if (!state.ready.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> guard(state.mutex);
    state.status = status;
}

void display_window_present(const psprecomp::GuestMemory &memory,
                            const FramebufferDescription &description) {
    if (!display_window_enabled()) return;
    ensure_window_started();
    if (description.address == 0u || description.width == 0u || description.height == 0u ||
        description.stride == 0u) {
        return;
    }
    WindowState &state = window_state();
    const HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr) return;

    if (ge_gpu_backend_active() && ge_gpu_backend_cpu_presentation()) {
        // Native GE owns a flip-model swapchain on this window: route CPU
        // frames (movies) through it, a GDI paint would never be seen.
        try {
            std::vector<std::byte> rgba = decode_framebuffer_rgba(memory, description);
            // Movies change about 30 times a second; re-presenting an identical
            // frame every vblank only adds swapchain back-pressure.
            static std::vector<std::byte> last_presented;
            static std::uint64_t last_gpu_frames = 0u;
            const std::uint64_t gpu_frames = ge_gpu_backend_report().game_frames;
            if (gpu_frames != last_gpu_frames) last_presented.clear();
            last_gpu_frames = gpu_frames;
            if (rgba == last_presented) return;
            if (ge_gpu_backend_present_cpu_frame(rgba, description.width, description.height)) {
                last_presented = std::move(rgba);
                return;
            }
        } catch (const std::exception &error) {
            runtime_log_error("dx12 framebuffer decode", error.what());
        }
    }
    if (vcs_configuration().rendering.backend == RenderingBackend::DirectX12 &&
        !vcs_configuration().rendering.dx12_ge_color) {
        if (!dx12_presenter_active()) {
            std::string error;
            if (!dx12_presenter_initialize(window, error)) {
                runtime_log_error("dx12 initialize", error);
                std::cerr << "[dx12] initialize failed: " << error << "\n";
            }
        }
        if (dx12_presenter_active()) {
            try {
                std::vector<std::byte> rgba = decode_framebuffer_rgba(memory, description);
                std::string error;
                if (!dx12_presenter_present_rgba(
                        rgba, description.width, description.height, state.configuration,
                        state.aspect_lock.load(std::memory_order_relaxed), error)) {
                    runtime_log_error("dx12 present", error);
                    std::cerr << "[dx12] present failed: " << error << "\n";
                    dx12_presenter_shutdown();
                } else {
                    return;
                }
            } catch (const std::exception &error) {
                runtime_log_error("dx12 framebuffer decode", error.what());
                std::cerr << "[dx12] framebuffer decode failed: " << error.what() << "\n";
                return;
            }
        }
    }

    std::vector<std::uint8_t> rgb;
    try {
        rgb = decode_framebuffer_rgb(memory, description);
    } catch (const std::exception &) {
        // A transient framebuffer pointer outside EDRAM must never take the
        // host down; the previous frame simply stays on screen.
        return;
    }

    const std::size_t pixel_count = static_cast<std::size_t>(description.width) * description.height;
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.width = description.width;
        state.height = description.height;
        state.pixels.resize(pixel_count);
        for (std::size_t index = 0; index < pixel_count; ++index) {
            const std::uint32_t red = rgb[index * 3u + 0u];
            const std::uint32_t green = rgb[index * 3u + 1u];
            const std::uint32_t blue = rgb[index * 3u + 2u];
            state.pixels[index] = (red << 16u) | (green << 8u) | blue;
        }
        ++state.frame_index;
    }
    PostMessageW(window, kMessagePresent, 0, 0);
}

void display_window_present_rgba(std::span<const std::byte> rgba,
                                 std::uint32_t width,
                                 std::uint32_t height) {
    if (!display_window_enabled() || width == 0u || height == 0u) return;
    const std::size_t pixel_count = static_cast<std::size_t>(width) * height;
    if (rgba.size() < pixel_count * 4u) return;
    ensure_window_started();
    WindowState &state = window_state();
    const HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr) return;
    if (vcs_configuration().rendering.backend == RenderingBackend::DirectX12 &&
        !vcs_configuration().rendering.dx12_ge_color) {
        if (!dx12_presenter_active()) {
            std::string error;
            if (!dx12_presenter_initialize(window, error)) {
                runtime_log_error("dx12 initialize", error);
                std::cerr << "[dx12] initialize failed: " << error << "\n";
            }
        }
        if (dx12_presenter_active()) {
            std::string error;
            if (!dx12_presenter_present_rgba(
                    rgba, width, height, state.configuration,
                    state.aspect_lock.load(std::memory_order_relaxed), error)) {
                runtime_log_error("dx12 present", error);
                std::cerr << "[dx12] present failed: " << error << "\n";
                dx12_presenter_shutdown();
            } else {
                return;
            }
        }
    }
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.width = width;
        state.height = height;
        state.pixels.resize(pixel_count);
        // One 32-bit load and a red/blue swap per pixel. The byte-at-a-time
        // version cost several milliseconds per frame once the internal target
        // reached desktop resolution (a 3440x1440 frame is 4.95M pixels).
        for (std::size_t index = 0u; index < pixel_count; ++index) {
            std::uint32_t source = 0u;
            std::memcpy(&source, rgba.data() + index * 4u, sizeof(source));
            state.pixels[index] = (source & 0x0000FF00u) |
                                  ((source & 0x000000FFu) << 16u) |
                                  ((source >> 16u) & 0x000000FFu);
        }
        ++state.frame_index;
    }
    PostMessageW(window, kMessagePresent, 0, 0);
}

DisplayWindowSurface display_window_surface() {
    if (!display_window_enabled()) return {};
    ensure_window_started();
    WindowState &state = window_state();
    HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr) return {};
    RECT client{};
    GetClientRect(window, &client);
    return {window, GetModuleHandleW(nullptr),
            static_cast<std::uint32_t>(std::max(0L, client.right - client.left)),
            static_cast<std::uint32_t>(std::max(0L, client.bottom - client.top))};
}

std::uint32_t display_window_buttons() {
    // Shares one reading with the analog path. Doing its own pass over
    // kKeyBindings is what left the mouse out entirely: the mouse buttons and
    // the wheel live in the reading below, so punching and tuning the radio
    // never reached the guest while the keyboard worked fine.
    return display_window_input().buttons;
}

void display_window_analog(std::uint8_t &x, std::uint8_t &y) {
    const HostInputState input = display_window_input();
    x = input.analog_x;
    y = input.analog_y;
}

HostInputState display_window_input() {
    // The buttons and the analog stick are fetched by separate callers within
    // one controller poll, and the mouse deltas can only be drained once -- so
    // the reading is cached for a few milliseconds and both callers get the
    // same one. Shorter than a frame, so nothing here is ever perceptibly old.
    static std::mutex cache_mutex;
    static HostInputState cached{};
    static std::chrono::steady_clock::time_point cached_at{};
    // A test runs many frames in those milliseconds: new test keys are read at once.
    static std::uint32_t cached_set = 0u;
    const std::lock_guard<std::mutex> guard(cache_mutex);
    const auto now = std::chrono::steady_clock::now();
    const std::uint32_t keys_set = g_test_keys_set.load(std::memory_order_acquire);
    if (cached_at.time_since_epoch().count() != 0 && keys_set == cached_set &&
        now - cached_at < std::chrono::milliseconds(4))
        return cached;
    cached_at = now;
    cached_set = keys_set;
    cached = HostInputState{};

    HostInputState input{};
    const auto publish = [&]() -> HostInputState & { cached = input; return cached; };
    if (!display_window_enabled()) return publish();
    WindowState &state = window_state();
    if (!state.ready.load(std::memory_order_acquire)) return publish();

    // The mouse keeps accumulating while the window is not focused, so the
    // deltas are drained either way. Leaving them to pile up made the camera
    // whip round on the frame focus came back.
    const std::int32_t mouse_dx = state.mouse_dx.exchange(0, std::memory_order_relaxed);
    const std::int32_t mouse_dy = state.mouse_dy.exchange(0, std::memory_order_relaxed);
    const std::int32_t wheel = state.wheel.exchange(0, std::memory_order_relaxed);
    const bool test_keys = g_test_keys_active.load(std::memory_order_relaxed);
    state.reserved_down.store(false, std::memory_order_relaxed);
    if ((!state.focused.load(std::memory_order_relaxed) || !host_input_enabled()) && !test_keys) return publish();

    // The console is open: its keys are text, not buttons.
    const bool console = console_ui_is_open();
    const bool gameplay = !console && state.gameplay.load(std::memory_order_relaxed);
    const bool movie = !console && state.aspect_lock.load(std::memory_order_relaxed);
    const int reserved = state.reserved_key.load(std::memory_order_relaxed);
    state.reserved_down.store(!console && reserved != 0 && key_down(reserved), std::memory_order_relaxed);
    // A key held while the layout changes keeps its old meaning in the
    // player's head, not the new one: Escape pressed to resume would still be
    // down when gameplay comes back and pause again as START, Space confirming
    // "resume" would jump. So every key down at a switch is ignored until it
    // is released. (Walking with WASD carries on: the movement below reads
    // the keys directly.)
    static int last_layout = -1;
    static std::array<bool, 256> latched{};
    const int layout = console ? 3 : gameplay ? 0 : movie ? 1 : 2;
    if (layout != last_layout) {
        // (Not on the first reading: nothing was pressed for another layout.)
        if (last_layout != -1)
            for (int key = 1; key < 256; ++key) latched[key] = key_down(key);
        last_layout = layout;
    }
    const auto pressed = [&](int key) {
        if (!key_down(key)) {
            latched[key & 0xFF] = false;
            return false;
        }
        // Alt+Enter toggles fullscreen: that Enter must not also confirm a
        // menu item or skip a movie, even if Alt is let go first. Likewise
        // the Tab of Alt+Tab must not open the map on the way out.
        if ((key == VK_RETURN || key == VK_TAB) && key_down(VK_MENU)) latched[key] = true;
        return !latched[key & 0xFF];
    };
    const GameplayPad pad = read_pad(test_keys);
    if (pad.connected && (pad.buttons != 0u || pad.left_trigger > 64u || pad.right_trigger > 64u || pad.left_x != 0 ||
                          pad.left_y != 0 || pad.right_x != 0 || pad.right_y != 0)) {
        state.moved_since_pad.store(0, std::memory_order_relaxed);
        state.pad_in_use.store(true, std::memory_order_relaxed);
    }
    MenuMapperResult menu_result;
    const GameplayMapper mapper = gameplay ? state.gameplay_mapper.load(std::memory_order_relaxed) : nullptr;
    if (gameplay && mapper == nullptr) {
        for (const KeyBinding &binding : kGameplayBindings)
            if (pressed(binding.virtual_key)) input.buttons |= binding.psp_button;
    } else if (gameplay) {
        // Left for the mapper, below (it needs the capture state first).
    } else if (movie) {
        // A movie is playing, and only START skips one: let every confirm or
        // back key do it (clicks are handled with the pulses below).
        for (const int key : {VK_RETURN, VK_SPACE, VK_ESCAPE, VK_BACK, int{'P'}})
            if (key != reserved && pressed(key)) input.buttons |= kPspStart;
    } else if (const MenuMapper menu_mapper = state.menu_mapper.load(std::memory_order_relaxed);
               !console && menu_mapper != nullptr) {
        GameplayKeys keys;
        keys.wheel = wheel;
        keys.pad = pad;
        keys.pressed = [&](int key) { return key != reserved && pressed(key); };
        menu_result = menu_mapper(keys, input);
    } else if (!console) {
        const bool map = state.map.load(std::memory_order_relaxed);
        for (const KeyBinding &binding : kMenuBindings) {
            // START moves over to O when P is taken.
            const int key = binding.virtual_key != reserved ? binding.virtual_key : binding.psp_button == kPspStart ? 'O' : 0;
            if (key != 0 && pressed(key))
                input.buttons |= map && binding.virtual_key == VK_ESCAPE ? kPspSelect : binding.psp_button;
        }
    }
    const bool captured = state.mouse_captured.load(std::memory_order_relaxed);
    if (state.swallow_left_button.load(std::memory_order_relaxed) && !key_down(VK_LBUTTON))
        state.swallow_left_button.store(false, std::memory_order_relaxed);
    if (mapper != nullptr) {
        GameplayKeys keys;
        keys.wheel = wheel;
        keys.pad = pad;
        keys.pressed = [&](int key) {
            const bool mouse = key == VK_LBUTTON || key == VK_RBUTTON || key == VK_MBUTTON ||
                               key == VK_XBUTTON1 || key == VK_XBUTTON2;
            if (mouse && !captured && !test_keys) return false;
            if (key == VK_LBUTTON && state.swallow_left_button.load(std::memory_order_relaxed)) return false;
            return pressed(key);
        };
        mapper(keys, input);
    } else if (captured && gameplay) {
        for (const KeyBinding &binding : kGameplayMouseBindings) {
            if (binding.virtual_key == VK_LBUTTON &&
                state.swallow_left_button.load(std::memory_order_relaxed)) continue;
            // pressed(): a right click that backed out of the pause screen
            // must not zoom on the way in.
            if (pressed(binding.virtual_key)) input.buttons |= binding.psp_button;
        }
    }

    if (gameplay && mapper == nullptr) {
        int move_x = 0;
        int move_y = 0;
        if (key_down(kMoveLeft)) move_x -= 1;
        if (key_down(kMoveRight)) move_x += 1;
        if (key_down(kMoveForward)) move_y -= 1;
        if (key_down(kMoveBack)) move_y += 1;
        // Left Alt walks: half deflection instead of full.
        const int reach = key_down(VK_LMENU) ? 60 : 127;
        input.analog_x = static_cast<std::uint8_t>(std::clamp(128 + move_x * reach, 0, 255));
        input.analog_y = static_cast<std::uint8_t>(std::clamp(128 + move_y * reach, 0, 255));
    }

    // Short presses -- a wheel notch, a menu click -- are held across a few
    // polls: a press that starts and ends inside one poll is never seen by
    // the game. In gameplay the wheel switches arms; on a menu it moves the
    // selection, left click confirms and right click backs out.
    // Wheel notches queue up (a few at most) and each one is a separate press
    // and release: restarting one long hold per notch made a quick scroll a
    // single weapon switch or menu step.
    static int pulse_hold = 0;
    static int pulse_gap = 0;
    static int pending_wheel = 0;
    static std::uint32_t pulse_button = 0u;
    static int pulse_layout = -1;
    if (pulse_layout != layout) {
        // A pulse belongs to the layout it was made in: the right click that
        // backed out of the pause screen must not go on holding Circle (look
        // right) in gameplay, nor a menu notch become a weapon switch.
        pulse_layout = layout;
        pulse_hold = 0;
        pending_wheel = 0;
    }
    constexpr int kMaxPendingNotches = 3;
    if (mapper == nullptr && !menu_result.took_wheel)
        pending_wheel = std::clamp(pending_wheel + wheel, -kMaxPendingNotches, kMaxPendingNotches);
    const int clicks = state.menu_clicks.exchange(0, std::memory_order_relaxed);
    const int back_clicks = state.menu_back_clicks.exchange(0, std::memory_order_relaxed);
    std::uint32_t pulse = 0u;
    if (!gameplay && clicks != 0) pulse = movie ? kPspStart : kPspCross;
    if (!gameplay && back_clicks != 0 && !menu_result.no_back_click) pulse = movie ? kPspStart : kPspCircle;
    if (pulse == 0u && pending_wheel != 0 && pulse_hold == 0 && pulse_gap == 0) {
        const bool up = pending_wheel > 0;
        pulse = gameplay ? (up ? kPspLeft : kPspRight) : (up ? kPspUp : kPspDown);
        pending_wheel += up ? -1 : 1;
    }
    if (pulse != 0u) {
        pulse_button = pulse;
        pulse_hold = kPulsePolls;
        pulse_gap = 0;
    }
    if (pulse_hold > 0) {
        input.buttons |= pulse_button;
        if (--pulse_hold == 0) pulse_gap = kPulsePolls;  // released before the next one
    } else if (pulse_gap > 0) {
        --pulse_gap;
    }
    (void)mouse_dx;
    (void)mouse_dy;

    const ControlsConfiguration &controls = vcs_configuration().controls;
    state.right_stick_x.store(0, std::memory_order_relaxed);
    state.right_stick_y.store(0, std::memory_order_relaxed);
    if (pad.connected) {
        if (mapper == nullptr || !state.mapper_takes_pad.load(std::memory_order_relaxed)) {
            const std::uint16_t b = pad.buttons;
            if (b & kPadA) input.buttons |= kPspCross;
            if (b & kPadB) input.buttons |= kPspCircle;
            if (b & kPadX) input.buttons |= kPspSquare;
            if (b & kPadY) input.buttons |= kPspTriangle;
            if (b & kPadLeftShoulder) input.buttons |= kPspLeft;    // previous weapon
            if (b & kPadRightShoulder) input.buttons |= kPspRight;  // next weapon
            if (b & kPadStart) input.buttons |= kPspStart;
            if (b & kPadBack) input.buttons |= kPspSelect;
            if (b & kPadDpadUp) input.buttons |= kPspUp;
            if (b & kPadDpadDown) input.buttons |= kPspDown;
            if (b & kPadDpadLeft) input.buttons |= kPspLeft;
            if (b & kPadDpadRight) input.buttons |= kPspRight;
            if (pad.left_trigger > 64u) input.buttons |= kPspLTrigger;
            if (pad.right_trigger > 64u) input.buttons |= kPspRTrigger;  // fire
            if (pad.left_x != 0 || pad.left_y != 0) {
                input.analog_x = static_cast<std::uint8_t>(pad.left_x + 128);
                input.analog_y = static_cast<std::uint8_t>(pad.left_y + 128);
            }
        }
        {
            // Right stick: in gameplay it aims directly (see
            // display_window_take_look); on menus it is a second D-pad.
            const int look_x = pad.right_x;
            int look_y = -pad.right_y;  // up is positive
            if (gameplay) {
                // Inverted aiming only: on menus up stays up.
                if (controls.invert_camera_y || state.game_invert_y.load(std::memory_order_relaxed)) look_y = -look_y;
                state.right_stick_x.store(look_x, std::memory_order_relaxed);
                state.right_stick_y.store(look_y, std::memory_order_relaxed);
            } else {
                constexpr int kMenuThreshold = 64;
                if (look_x > kMenuThreshold) input.buttons |= kPspRight;
                if (look_x < -kMenuThreshold) input.buttons |= kPspLeft;
                if (look_y > kMenuThreshold) input.buttons |= kPspUp;
                if (look_y < -kMenuThreshold) input.buttons |= kPspDown;
            }
        }
    }
    if (gameplay) remap_for_control_type(input, state.control_type.load(std::memory_order_relaxed));
    return publish();
}

void display_window_set_gameplay(bool gameplay) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    // Called once per vblank from the game thread. The mouse is grabbed only
    // once gameplay has held for two game frames: closing the Escape Gate
    // prompt hands control back for one frame (3 vblanks) before the
    // level-end flag is set, and grabbing then would hide, clip and release
    // the pointer in a blink. Letting go is immediate.
    constexpr unsigned kCaptureSettleVblanks = 6u;
    static unsigned gameplay_vblanks = 0u;
    const HWND window = state.window.load(std::memory_order_acquire);
    if (state.gameplay.exchange(gameplay, std::memory_order_relaxed) != gameplay) {
        // Motion made on a menu must not turn the player on the way back.
        state.look_dx.store(0, std::memory_order_relaxed);
        state.look_dy.store(0, std::memory_order_relaxed);
        gameplay_vblanks = 0u;
        if (!gameplay && window != nullptr) PostMessageW(window, kMessageRelease, 0, 0);
    }
    if (gameplay && gameplay_vblanks < kCaptureSettleVblanks && ++gameplay_vblanks == kCaptureSettleVblanks &&
        window != nullptr)
        PostMessageW(window, kMessageCapture, 0, 0);
}

void display_window_set_test_keys(std::span<const int> keys, bool active) noexcept {
    // A function key that goes down counts as pressed, as from the keyboard.
    for (const int key : keys)
        if (key >= VK_F2 && key <= VK_F9 && !g_test_keys[static_cast<std::size_t>(key)].load(std::memory_order_relaxed))
            window_state().function_keys.fetch_or(1u << (key - VK_F1), std::memory_order_relaxed);
    for (auto &key : g_test_keys) key.store(false, std::memory_order_relaxed);
    for (const int key : keys)
        if (key > 0 && key < 256) g_test_keys[static_cast<std::size_t>(key)].store(true, std::memory_order_relaxed);
    g_test_keys_active.store(active, std::memory_order_relaxed);
    if (!keys.empty()) hands_on_keys(window_state());
    g_test_keys_set.fetch_add(1u, std::memory_order_release);
}

void display_window_set_test_pad(const GameplayPad &pad) noexcept {
    const std::lock_guard lock(g_test_pad_mutex);
    g_test_pad = pad;
}

void display_window_reserve_key(int key) noexcept { window_state().reserved_key.store(key, std::memory_order_relaxed); }
int display_window_reserved_key() noexcept { return window_state().reserved_key.load(std::memory_order_relaxed); }
bool display_window_reserved_key_down() noexcept { return window_state().reserved_down.load(std::memory_order_relaxed); }

void display_window_set_gameplay_mapper(GameplayMapper mapper, bool takes_pad) noexcept {
    window_state().mapper_takes_pad.store(takes_pad, std::memory_order_relaxed);
    window_state().gameplay_mapper.store(mapper, std::memory_order_relaxed);
}

void display_window_set_menu_mapper(MenuMapper mapper) noexcept {
    window_state().menu_mapper.store(mapper, std::memory_order_relaxed);
}

bool display_window_pad_in_use() noexcept { return window_state().pad_in_use.load(std::memory_order_relaxed); }

HeldPointer display_window_menu_pointer() noexcept {
    const WindowState &state = window_state();
    HeldPointer out;
    out.down = state.menu_down.load(std::memory_order_acquire);
    out.presses = state.menu_presses.load(std::memory_order_relaxed);
    out.u = state.menu_u.load(std::memory_order_relaxed);
    out.v = state.menu_v.load(std::memory_order_relaxed);
    out.down_u = state.menu_down_u.load(std::memory_order_relaxed);
    out.down_v = state.menu_down_v.load(std::memory_order_relaxed);
    return out;
}

void display_window_set_menu_drag(bool on) noexcept { window_state().menu_drag.store(on, std::memory_order_relaxed); }

void display_window_test_menu_drag(float u, float v, int press) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    hands_on_keys(state);
    if (press > 0) {
        menu_pointer_down(state, u, v);
        display_window_test_pointer(u, v, true);
        return;
    }
    state.menu_u.store(u, std::memory_order_relaxed);
    state.menu_v.store(v, std::memory_order_relaxed);
    if (press < 0) state.menu_down.store(false, std::memory_order_relaxed);
    else if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) display_window_test_pointer(u, v, false);
}

void display_window_test_wheel(int notches) noexcept {
    hands_on_keys(window_state());
    window_state().wheel.fetch_add(notches, std::memory_order_relaxed);
}

void display_window_set_mouse_look(bool mouse_look) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    if (state.mouse_look.exchange(mouse_look, std::memory_order_relaxed) != mouse_look) {
        state.look_dx.store(0, std::memory_order_relaxed);
        state.look_dy.store(0, std::memory_order_relaxed);
    }
}

void display_window_set_map(bool map) noexcept {
    if (!display_window_enabled()) return;
    window_state().map.store(map, std::memory_order_relaxed);
}

void display_window_set_control_type(int type) noexcept {
    if (!display_window_enabled()) return;
    window_state().control_type.store(type, std::memory_order_relaxed);
}

void display_window_set_game_invert_y(bool invert) noexcept {
    if (!display_window_enabled()) return;
    window_state().game_invert_y.store(invert, std::memory_order_relaxed);
}

void display_window_toggle_pointer() noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    const HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr || !state.gameplay.load(std::memory_order_relaxed)) return;
    PostMessageW(window, state.mouse_captured.load(std::memory_order_relaxed) ? kMessageRelease : kMessageCapture, 0, 0);
}

void display_window_test_pointer(float u, float v, bool click) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    if (click) {
        state.click_u.store(u, std::memory_order_relaxed);
        state.click_v.store(v, std::memory_order_relaxed);
        state.click_pending.store(true, std::memory_order_release);
    } else {
        state.hover_u.store(u, std::memory_order_relaxed);
        state.hover_v.store(v, std::memory_order_relaxed);
        state.hover_pending.store(true, std::memory_order_release);
    }
}

void display_window_set_edit_pointer(bool on) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    if (state.edit_pointer.exchange(on, std::memory_order_relaxed) == on) return;
    if (!on) state.edit_down.store(false, std::memory_order_relaxed);
    const HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr) return;
    if (on)
        PostMessageW(window, kMessageRelease, 0, 0);
    else if (state.gameplay.load(std::memory_order_relaxed))
        PostMessageW(window, kMessageCapture, 0, 0);
}

bool display_window_edit_pointer(EditPointer &out) noexcept {
    if (!display_window_enabled()) return false;
    WindowState &state = window_state();
    if (!state.edit_pointer.load(std::memory_order_relaxed)) return false;
    out.u = state.edit_u.load(std::memory_order_relaxed);
    out.v = state.edit_v.load(std::memory_order_relaxed);
    out.inside = state.edit_inside.load(std::memory_order_relaxed);
    out.down = state.edit_down.load(std::memory_order_relaxed);
    out.presses = state.edit_presses.exchange(0, std::memory_order_relaxed);
    return true;
}

void display_window_test_edit_pointer(float u, float v, int press) noexcept {
    if (!display_window_enabled()) return;
    WindowState &state = window_state();
    state.edit_u.store(u, std::memory_order_relaxed);
    state.edit_v.store(v, std::memory_order_relaxed);
    state.edit_inside.store(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f, std::memory_order_relaxed);
    if (press > 0) {
        state.edit_down.store(true, std::memory_order_relaxed);
        state.edit_presses.fetch_add(1, std::memory_order_relaxed);
    } else if (press < 0) {
        state.edit_down.store(false, std::memory_order_relaxed);
    }
}

bool display_window_take_menu_click(float &u, float &v) noexcept {
    // PSPRECOMP_CLICK_FILE=<path>: a file holding "u v" is taken as one click
    // there and deleted -- for testing without a real mouse.
    static const char *click_file = std::getenv("PSPRECOMP_CLICK_FILE");
    if (click_file != nullptr) {
        FILE *file = std::fopen(click_file, "r");
        if (file != nullptr) {
            const int read = std::fscanf(file, "%f %f", &u, &v);
            std::fclose(file);
            std::remove(click_file);
            if (read == 2) return true;
        }
    }
    if (!display_window_enabled()) return false;
    WindowState &state = window_state();
    if (!state.click_pending.exchange(false, std::memory_order_acquire)) return false;
    u = state.click_u.load(std::memory_order_relaxed);
    v = state.click_v.load(std::memory_order_relaxed);
    return true;
}

std::uint32_t display_window_take_function_keys() noexcept {
    // PSPRECOMP_KEY_FILE=<path>: a file naming keys ("f2", "f3 f5") is taken
    // as those presses and deleted -- for testing without a real keyboard.
    static const char *key_file = std::getenv("PSPRECOMP_KEY_FILE");
    std::uint32_t keys = 0u;
    if (key_file != nullptr) {
        FILE *file = std::fopen(key_file, "r");
        if (file != nullptr) {
            char name[16];
            int number = 0;
            while (std::fscanf(file, " %15s", name) == 1)
                if ((name[0] == 'f' || name[0] == 'F') && std::sscanf(name + 1, "%d", &number) == 1 && number >= 1 && number <= 24)
                    keys |= 1u << (number - 1);
            std::fclose(file);
            std::remove(key_file);
        }
    }
    if (!display_window_enabled()) return keys;
    return keys | window_state().function_keys.exchange(0u, std::memory_order_relaxed);
}

bool display_window_take_menu_hover(float &u, float &v) noexcept {
    // PSPRECOMP_HOVER_FILE=<path>: like PSPRECOMP_CLICK_FILE, a pointer move.
    static const char *hover_file = std::getenv("PSPRECOMP_HOVER_FILE");
    if (hover_file != nullptr) {
        FILE *file = std::fopen(hover_file, "r");
        if (file != nullptr) {
            const int read = std::fscanf(file, "%f %f", &u, &v);
            std::fclose(file);
            std::remove(hover_file);
            if (read == 2) return true;
        }
    }
    if (!display_window_enabled()) return false;
    WindowState &state = window_state();
    if (!state.hover_pending.exchange(false, std::memory_order_acquire)) return false;
    u = state.hover_u.load(std::memory_order_relaxed);
    v = state.hover_v.load(std::memory_order_relaxed);
    return true;
}

static bool look_turn(bool take, float &yaw, float &pitch, float mouse_scale) noexcept {
    yaw = 0.0f;
    pitch = 0.0f;
    // A test's pad looks too, a vblank's worth each call; its real mouse does not.
    const bool test = g_test_keys_active.load(std::memory_order_relaxed);
    if (!display_window_enabled() || (!host_input_enabled() && !test)) return false;
    WindowState &state = window_state();
    std::int32_t dx = take ? state.look_dx.exchange(0, std::memory_order_relaxed) : state.look_dx.load(std::memory_order_relaxed);
    std::int32_t dy = take ? state.look_dy.exchange(0, std::memory_order_relaxed) : state.look_dy.load(std::memory_order_relaxed);
    if (test && !take) return false;   // a vblank's worth each take, nothing between
    if (test) dx = dy = 0;
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    const float dt = test ? 1.0f / 60.0f
        : last.time_since_epoch().count() == 0
        ? 0.0f
        : std::min(0.05f, std::chrono::duration<float>(now - last).count());
    if (take) last = now;
    if (!state.focused.load(std::memory_order_relaxed) && !test) return false;

    const ControlsConfiguration &controls = vcs_configuration().controls;
    // MouseSensitivity 12 (the default) turns 0.0018 rad (about 0.1 degree)
    // per mouse count: a full turn in roughly 11 cm at 800 DPI.
    const float per_count = mouse_scale * 0.00015f * static_cast<float>(std::max(1u, controls.mouse_sensitivity));
    // Mouse right turns right, which is a falling yaw in Coded Arms; mouse
    // down looks down, which is a rising pitch.
    yaw -= static_cast<float>(dx) * per_count;
    // Inverted by either the ini (InvertCameraY) or the game's own Options >
    // Free look > Invert Y-axis, which the arrow keys already obey in game.
    const bool invert = controls.invert_camera_y || state.game_invert_y.load(std::memory_order_relaxed);
    pitch += static_cast<float>(invert ? -dy : dy) * per_count;

    // The stick turns at up to 3 rad/s, with a squared curve for fine aim.
    const auto curve = [](int value) {
        const float v = std::clamp(static_cast<float>(value) / 127.0f, -1.0f, 1.0f);
        return v * std::abs(v);
    };
    yaw -= curve(state.right_stick_x.load(std::memory_order_relaxed)) * 3.0f * dt;
    pitch -= curve(state.right_stick_y.load(std::memory_order_relaxed)) * 2.0f * dt;
    return yaw != 0.0f || pitch != 0.0f;
}
bool display_window_take_look(float &yaw, float &pitch, float mouse_scale) noexcept { return look_turn(true, yaw, pitch, mouse_scale); }
bool display_window_peek_look(float &yaw, float &pitch, float mouse_scale) noexcept { return look_turn(false, yaw, pitch, mouse_scale); }

bool display_window_close_requested() {
    if (!display_window_enabled()) return false;
    return window_state().close_requested.load(std::memory_order_relaxed);
}

void display_window_request_close() { window_state().close_requested.store(true, std::memory_order_relaxed); }

// Keeps the last rendered frame on screen after the guest stops so the run can
// be inspected.  PSPRECOMP_WINDOW_HOLD=0 closes immediately instead.
void display_window_shutdown() {
    if (!display_window_enabled()) {
        dx12_presenter_shutdown();
        return;
    }
    WindowState &state = window_state();
    const HWND window = state.window.load(std::memory_order_acquire);
    if (window == nullptr) return;
    const char *hold = std::getenv("PSPRECOMP_WINDOW_HOLD");
    if (hold != nullptr && std::string(hold) == "0") {
        dx12_presenter_shutdown();
        PostMessageW(window, WM_CLOSE, 0, 0);
        return;
    }
    SetWindowTextW(window, (game_exe() + L" — stopped (close this window)").c_str());
    while (!state.close_requested.load(std::memory_order_relaxed) &&
           state.window.load(std::memory_order_acquire) != nullptr) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    dx12_presenter_shutdown();
}

} // namespace vcs

#else

namespace vcs {

bool display_window_enabled() { return false; }
void display_window_start() {}
void display_window_set_status(const char *) {}
void display_window_set_aspect_lock(bool) noexcept {}
void display_window_present(const psprecomp::GuestMemory &, const FramebufferDescription &) {}
void display_window_present_rgba(std::span<const std::byte>, std::uint32_t, std::uint32_t) {}
DisplayWindowSurface display_window_surface() { return {}; }
std::uint32_t display_window_buttons() { return 0u; }
void display_window_analog(std::uint8_t &x, std::uint8_t &y) { x = 128u; y = 128u; }
HostInputState display_window_input() { return {}; }
void display_window_set_gameplay(bool) noexcept {}
void display_window_set_mouse_look(bool) noexcept {}
void display_window_set_gameplay_mapper(GameplayMapper, bool) noexcept {}
void display_window_set_menu_mapper(MenuMapper) noexcept {}
bool display_window_pad_in_use() noexcept { return false; }
HeldPointer display_window_menu_pointer() noexcept { return {}; }
void display_window_set_menu_drag(bool) noexcept {}
void display_window_test_menu_drag(float, float, int) noexcept {}
void display_window_test_wheel(int) noexcept {}
void display_window_reserve_key(int) noexcept {}
bool display_window_reserved_key_down() noexcept { return false; }
int display_window_reserved_key() noexcept { return 0; }
void display_window_set_test_pad(const GameplayPad &) noexcept {}
void display_window_set_test_keys(std::span<const int>, bool) noexcept {}
void display_window_set_map(bool) noexcept {}
void display_window_set_control_type(int) noexcept {}
void display_window_set_game_invert_y(bool) noexcept {}
void display_window_toggle_pointer() noexcept {}
void display_window_test_pointer(float, float, bool) noexcept {}
bool display_window_take_menu_click(float &, float &) noexcept { return false; }
void display_window_set_edit_pointer(bool) noexcept {}
bool display_window_edit_pointer(EditPointer &) noexcept { return false; }
void display_window_test_edit_pointer(float, float, int) noexcept {}
bool display_window_take_menu_hover(float &, float &) noexcept { return false; }
std::uint32_t display_window_take_function_keys() noexcept { return 0u; }
bool display_window_take_look(float &yaw, float &pitch, float) noexcept { yaw = pitch = 0.0f; return false; }
bool display_window_close_requested() { return false; }
void display_window_request_close() {}
void display_window_shutdown() {}

} // namespace vcs

#endif
