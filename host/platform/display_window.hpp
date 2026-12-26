#pragma once

#include "framebuffer_capture.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace vcs {

// Optional native presentation window.  The emulation thread only decodes the
// PSP display framebuffer and hands the pixels over; a dedicated UI thread owns
// the HWND so the window keeps repainting and stays draggable even while the
// guest is inside a long synchronous loading phase.
//
// Enabled with PSPRECOMP_WINDOW=1.  PSPRECOMP_WINDOW_SCALE selects the integer
// scale factor (default 2).  Without the variable the host behaves exactly as
// before and stays completely headless.
[[nodiscard]] bool display_window_enabled();

// Opens the window before the guest produces its first framebuffer so the boot
// is visible from the start.  No-op when the window is disabled.
void display_window_start();

// Replaces the status text shown in the title bar and over an empty frame.
void display_window_set_status(const char *status);

// Publishes one PSP display frame.  Safe to call when the window is disabled.
void display_window_present(const psprecomp::GuestMemory &memory,
                            const FramebufferDescription &description);

// Publishes a tightly packed RGBA8 host frame. Used by the experimental true
// internal-resolution Vulkan preview; unlike StretchDIBits this frame was
// rasterized at the supplied dimensions.
void display_window_present_rgba(std::span<const std::byte> rgba,
                                 std::uint32_t width,
                                 std::uint32_t height);

// Pins the next frames to the source aspect, black-barred, whatever
// Display.AspectRatio says.
//
// For full-motion video. The widescreen fix widens the world by widening the
// frustum, which is right for a scene the game renders and wrong for a picture
// that already exists: a 480x272 movie frame has no more image at the sides to
// reveal, so filling a 21:9 panel with it can only stretch it. Pillarboxing
// shows it at the shape it was authored in.
void display_window_set_aspect_lock(bool locked) noexcept;

// Live PSP button mask sampled from the host keyboard, or 0 when the window is
// disabled or unfocused.  This is ORed with the deterministic vblank pulses so
// scripted validation runs keep behaving identically.
[[nodiscard]] std::uint32_t display_window_buttons();

// Analog stick sample derived from the host keyboard (128,128 when centered).
void display_window_analog(std::uint8_t &x, std::uint8_t &y);

// One poll of the host's keyboard, mouse and pad, already reduced to what the
// PSP pad can express -- plus the one thing it cannot.
//
// The PSP has a single stick, so the game has no register to read a camera
// from. camera_x/camera_y carry the mouse motion and the pad's right stick for
// the guest-side hook that gives the camera a second axis; nothing in the
// stock sceCtrl path looks at them.
struct HostInputState {
    std::uint32_t buttons{};
    std::uint8_t analog_x{128u};
    std::uint8_t analog_y{128u};
    // -127..127, zero at rest.
    int camera_x{};
    int camera_y{};
    // Throttle and brake, kept apart from the button mask on purpose. They
    // reach the guest through the vehicle's own accessors rather than through
    // Cross and Square, so that W and S drive a car without sprinting and
    // jumping on foot. See vcs_vehicle_input.hpp.
    bool accelerate{};
    bool brake{};
};
[[nodiscard]] HostInputState display_window_input();

// Whether the player is in control (from the game's own state). Gameplay uses
// the shooter layout and grabs the mouse; everything else gets menu keys
// (arrows move, Enter/Space confirm, Esc/Backspace back) and a free cursor
// whose clicks confirm and back out.
void display_window_set_gameplay(bool gameplay) noexcept;

// Mouse look without the shooter layout: while this is set (by a game whose
// own keys stay as they are, MHFU), holding the right mouse button and moving
// the mouse turns the camera (display_window_take_look). The pointer is not
// grabbed, and the right button does not back out of menus meanwhile.
void display_window_set_mouse_look(bool mouse_look) noexcept;

// A game's own gameplay layout. While gameplay is on and a mapper is set, the
// mapper replaces the built-in shooter layout: the gameplay key table, the
// mouse buttons, WASD and the wheel. The pad, the console and the menu layout
// are unchanged. Called from the controller poll, never from the window
// thread.
// A gamepad at this poll (XInput's layout). Sticks -127..127 outside the dead
// zone, y down positive as on the PSP; triggers 0..255.
struct GameplayPad {
    enum Button : std::uint16_t {
        kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kBack = 0x0020,
        kL3 = 0x0040, kR3 = 0x0080, kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000
    };
    bool connected{false};
    std::uint16_t buttons{};
    std::uint8_t left_trigger{}, right_trigger{};
    int left_x{}, left_y{}, right_x{}, right_y{};
};
struct GameplayKeys {
    // A key or mouse button (Windows virtual-key code) is down. Keys held when
    // the layout switched stay up until released; mouse buttons are up while
    // the mouse is not captured, and the click that captured it is not seen.
    std::function<bool(int)> pressed;
    // Wheel notches since the last poll: positive is away from the player.
    int wheel{};
    GameplayPad pad{};
};
using GameplayMapper = void (*)(const GameplayKeys &keys, HostInputState &input);
// nullptr goes back to the built-in layout. takes_pad: in gameplay the mapper
// also reads the gamepad (keys.pad), and the window adds nothing for it but
// the right stick's look; on menus the pad works as ever.
void display_window_set_gameplay_mapper(GameplayMapper mapper, bool takes_pad = false) noexcept;
// A game's own keys for its menus, in place of the built-in ones; nullptr (the
// default) goes back to those. pressed() is as above, but for the host's own
// key (display_window_reserve_key), which is never down; the wheel and the
// mouse buttons are the mapper's to read. The clicks that choose are not: they
// come with display_window_take_menu_click, and a right click presses circle.
struct MenuMapperResult {
    bool took_wheel{};    // no Up and Down from the wheel
    bool no_back_click{}; // a right click does nothing
};
using MenuMapper = MenuMapperResult (*)(const GameplayKeys &keys, HostInputState &input);
void display_window_set_menu_mapper(MenuMapper mapper) noexcept;
// Whether the last thing touched, on any screen, was the gamepad (and not a
// key, a mouse button, the wheel or a real move of the mouse).
bool display_window_pad_in_use() noexcept;
// The pointer over a menu while its left button may be held: for turning
// something with a drag. down_u and down_v are where the button went down.
// Places go past 0..1 when a drag leaves the picture.
struct HeldPointer {
    float u{}, v{};
    float down_u{}, down_v{};
    bool down{};
    std::uint32_t presses{};  // counts the presses
};
HeldPointer display_window_menu_pointer() noexcept;
// While on, a press on a menu keeps the mouse until it is let go, also outside
// the window (the pointer above).
void display_window_set_menu_drag(bool on) noexcept;
// For scripted tests: the pointer moves there, and its button goes down (press
// 1), up (-1) or stays (0); and notches of the wheel.
void display_window_test_menu_drag(float u, float v, int press) noexcept;
void display_window_test_wheel(int notches) noexcept;
// A key the host keeps for itself on every screen (MHFU's photo key): the menu
// and movie keys leave it alone (START goes from P to O when it is P), and it
// is not seen while the console is open or the window is not in front.
void display_window_reserve_key(int virtual_key) noexcept;
bool display_window_reserved_key_down() noexcept;
int display_window_reserved_key() noexcept;   // 0 for none

// For scripted tests of the PC controls: these virtual keys (and mouse
// buttons) count as held, through the same path as real ones, even with
// PSPRECOMP_HOST_INPUT=0 and without focus; the mouse counts as captured.
// While active, the input is read even with no key held; active false ends
// it. Needs the window (PSPRECOMP_WINDOW=1).
void display_window_set_test_keys(std::span<const int> keys, bool active = true) noexcept;
// The gamepad such a test holds; the real one is not read while a test is on.
void display_window_set_test_pad(const GameplayPad &pad) noexcept;

// In gameplay, let go of the grabbed mouse so the pointer is free (or grab
// it again if it is free), as a game's "cursor" key does. The game keeps
// its gameplay keys; a left click in the window grabs the mouse again.
void display_window_toggle_pointer() noexcept;

// For scripted tests: a menu click (click true) or pointer move at (u, v),
// 0..1 on the game picture, as if the real mouse did it. Needs the window.
void display_window_test_pointer(float u, float v, bool click) noexcept;

// A tool's own pointer in gameplay (the MHFU village editor): while on, the
// mouse is let go and a click does not take it back; the pointer's place and
// its left button are read with display_window_edit_pointer instead of
// reaching menus. Off takes the mouse again.
void display_window_set_edit_pointer(bool on) noexcept;
struct EditPointer {
    float u{0.5f}, v{0.5f};  // 0..1 on the game picture
    bool inside{false};      // over the picture (not the black bars)
    bool down{false};        // left button held
    int presses{0};          // left presses since the last read
};
// False while the edit pointer is off.
bool display_window_edit_pointer(EditPointer &out) noexcept;
// For scripted tests: move the edit pointer to (u, v); press 1 presses the
// left button there, press -1 lets it go, 0 only moves.
void display_window_test_edit_pointer(float u, float v, int press) noexcept;

// Whether the in-game map is up. Only SELECT closes it, so Esc does that
// there instead of its usual back (circle), which the map ignores.
void display_window_set_map(bool map) noexcept;

// The game's Options > Control type (0..3 = A..D) as the running level uses
// it. The PC layout is written for type A; for B, C and D the gameplay input
// is rearranged so that WASD still moves and the arrows still look.
void display_window_set_control_type(int type) noexcept;

// The game's Options > Free look > Invert Y-axis. Mouse and right-stick aiming
// set the pitch directly, past the game's own handling, so they invert here
// when it (or the ini's InvertCameraY) is on.
void display_window_set_game_invert_y(bool invert) noexcept;

// A left click on a menu since the last call, as a position on the game
// picture (0..1 each way). The click navigator walks the selection there.
bool display_window_take_menu_click(float &u, float &v) noexcept;

// The pointer's newest position on a menu (0..1 on the game picture) if it
// moved since the last call. The navigator walks the selection under it
// without confirming.
bool display_window_take_menu_hover(float &u, float &v) noexcept;

// Function keys pressed since the last call, bit n = F(n+1): F2..F9 and F12
// (F1 opens the console, F11 is fullscreen). For mods (the "key" event).
std::uint32_t display_window_take_function_keys() noexcept;

// Camera turn requested since the last call, in radians: mouse motion while
// captured plus the right stick. The guest's own yaw/pitch are written
// directly with it, since the PSP game only knows four look buttons.
// mouse_scale is for the mouse's part alone, not the stick's.
bool display_window_take_look(float &yaw, float &pitch, float mouse_scale = 1.0f) noexcept;
// The same, and leaves it to be taken: what came since the last take.
bool display_window_peek_look(float &yaw, float &pitch, float mouse_scale = 1.0f) noexcept;

// True once the user closed the window or pressed Escape.
[[nodiscard]] bool display_window_close_requested();
// As if the player closed the window.
void display_window_request_close();

void display_window_shutdown();

// Native window handle (HWND on Windows, nullptr elsewhere or before the window
// exists) plus its client size. The Vulkan backend needs these to create a
// surface and size its swapchain; it presents directly instead of reading the
// rendered image back to system memory.
struct DisplayWindowSurface {
    void *window{nullptr};
    void *instance{nullptr};
    std::uint32_t width{};
    std::uint32_t height{};
};
[[nodiscard]] DisplayWindowSurface display_window_surface();

} // namespace vcs
