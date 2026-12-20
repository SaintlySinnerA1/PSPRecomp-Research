// Modern keyboard and mouse controls for MHFU.
//
// The PSP layout put everything on four face buttons, two shoulders and a
// D-pad. On a PC the hunter moves with WASD relative to the camera, the mouse
// turns the camera (mhfu_camera.cpp) and the attacks sit on the mouse
// buttons, as in other third-person action games. This file only decides
// which PSP buttons a key presses; the game's own code does the rest, so
// every weapon keeps its moves, holds and combos.
//
// Default layout (the field: village, halls, hunts):
//   WASD move (Left Alt walks,    Mouse 1  main attack (triangle; hold to charge)
//     Left Shift sprints: R)      Mouse 2  guard, charge or aim (R)
//   (a drawn bowgun swaps them: Mouse 1 fires (circle), E reloads (triangle))
//   Space roll (cross)            Mouse 3  camera behind the hunter (L)
//   E second attack (circle)      Q, wheel down  next item (L + circle)
//   F interact                    wheel up       previous item (L + square)
//   R use item (square)           Esc, I   menu (START)
//   Tab map (SELECT)              arrows: the D-pad
// F is the one key for everything you use or talk to: square in the village
// and the halls (talk, doors, bed, item box), circle on a hunt (gather, carve,
// supply box).
// With a menu or dialogue box open the window's menu keys apply instead (the
// pointer is freed and the camera holds still): WASD or arrows move, Enter,
// Space or F confirm (cross), Esc, Backspace or I go back (circle).
// On a hunt a sword swing goes where the camera looks: an attack started with
// no movement key held pushes the stick forward for a moment, so the hunter
// turns to the view first (face_camera = off in the ini turns that off).
//
// Every key can be changed in mhfu_keys.ini next to the executable (or the
// file PSPRECOMP_MHFU_KEYS names): lines like "attack = Mouse1, Ctrl". See
// profiles/mhfu/config/mhfu_keys.ini for the list.

#include "mhfu_controls.hpp"

#include "display_window.hpp"
#include "mhfu_overlays.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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

namespace mhfu {
namespace {

// PSP pad bits (sceCtrl).
constexpr std::uint32_t kSelect = 0x0001u, kStart = 0x0008u;
constexpr std::uint32_t kUp = 0x0010u, kRight = 0x0020u, kDown = 0x0040u, kLeft = 0x0080u;
constexpr std::uint32_t kL = 0x0100u, kR = 0x0200u;
constexpr std::uint32_t kTriangle = 0x1000u, kCircle = 0x2000u, kCross = 0x4000u, kSquare = 0x8000u;

// Pseudo keys for the wheel, outside the virtual-key range.
constexpr int kWheelUp = 0x1001;
constexpr int kWheelDown = 0x1002;

enum Action : int {
    MoveForward, MoveBack, MoveLeft, MoveRight, Walk, Sprint,
    Attack, Special, Attack2, Roll, Interact, UseItem, Sheathe, ItemNext, ItemPrev,
    Recenter, Map, Menu, DpadUp, DpadDown, DpadLeft, DpadRight, Cursor,
    kActionCount
};

struct ActionInfo {
    const char *name;
    const char *defaults;
    const char *what;
};
constexpr std::array<ActionInfo, kActionCount> kActions{{
    {"move_forward", "W", "move (stick up)"},
    {"move_back", "S", "move (stick down)"},
    {"move_left", "A", "move (stick left)"},
    {"move_right", "D", "move (stick right)"},
    {"walk", "LAlt", "half stick: walk"},
    {"sprint", "LShift", "sprint, R (weapon sheathed)"},
    {"attack", "Mouse1", "main attack, triangle"},
    {"special", "Mouse2", "guard / charge / aim, R"},
    {"attack2", "Mouse4, C", "second attack, circle"},
    {"roll", "Space", "roll, cross"},
    {"interact", "F", "use / talk: square + cross in the village and halls, circle on a hunt"},
    {"use_item", "E", "use the selected item, square (in a dialogue it also advances)"},
    {"sheathe", "Q", "draw or put away the weapon: triangle to draw, square to put it away"},
    {"item_next", "WheelDown", "next item on the bar, L + circle"},
    {"item_prev", "WheelUp", "previous item on the bar, L + square"},
    {"recenter", "Mouse3", "camera behind the hunter, L"},
    {"map", "Tab", "map, SELECT"},
    {"menu", "Esc, I", "menu, START (in a menu these keys go back)"},
    {"dpad_up", "Up", "D-pad up"},
    {"dpad_down", "Down", "D-pad down"},
    {"dpad_left", "Left", "D-pad left"},
    {"dpad_right", "Right", "D-pad right"},
    {"cursor", "LCtrl", "free the mouse pointer; again (or a click) goes back to the camera"},
}};

std::array<std::vector<int>, kActionCount> g_keys;
bool g_enabled = false;
std::atomic<bool> g_on_hunt{false};
std::atomic<bool> g_bowgun_drawn{false};
std::atomic<bool> g_ranged_drawn{false};
std::atomic<bool> g_weapon_drawn{false};
std::atomic<bool> g_aiming{false};
// The mouse's motion in the last vblank (radians), for the aim stick.
std::atomic<float> g_aim_yaw{0.0f}, g_aim_pitch{0.0f};
// aim_speed in the ini: stick units per radian of mouse motion per vblank,
// times this. At 1, 0.02 rad in one vblank (a brisk flick) is full stick.
float g_aim_speed = 1.0f;
constexpr float kAimStickPerRadian = 127.0f / 0.02f;
// Camera tilt steps asked for by the mouse (+ down, - up), taken by the poll.
std::atomic<int> g_tilt_steps{0};
std::atomic<bool> g_menu_open{false};
std::atomic<float> g_view_turn{0.0f};
// face_camera in the ini: attacks begin toward the view on a hunt.
bool g_face_camera = true;
// Vblanks the stick is held forward after such an attack starts.
constexpr std::uint64_t kFaceVblanks = 8u;

#if defined(_WIN32)
struct KeyName {
    const char *name;
    int key;
};
constexpr KeyName kKeyNames[] = {
    {"mouse1", VK_LBUTTON}, {"lmb", VK_LBUTTON}, {"mouse2", VK_RBUTTON}, {"rmb", VK_RBUTTON},
    {"mouse3", VK_MBUTTON}, {"mmb", VK_MBUTTON}, {"mouse4", VK_XBUTTON1}, {"mouse5", VK_XBUTTON2},
    {"wheelup", kWheelUp}, {"wheeldown", kWheelDown},
    {"space", VK_SPACE}, {"enter", VK_RETURN}, {"return", VK_RETURN}, {"tab", VK_TAB},
    {"esc", VK_ESCAPE}, {"escape", VK_ESCAPE}, {"backspace", VK_BACK},
    {"shift", VK_SHIFT}, {"lshift", VK_LSHIFT}, {"rshift", VK_RSHIFT},
    {"ctrl", VK_CONTROL}, {"lctrl", VK_LCONTROL}, {"rctrl", VK_RCONTROL},
    {"alt", VK_MENU}, {"lalt", VK_LMENU}, {"ralt", VK_RMENU}, {"capslock", VK_CAPITAL},
    {"up", VK_UP}, {"down", VK_DOWN}, {"left", VK_LEFT}, {"right", VK_RIGHT},
    {"insert", VK_INSERT}, {"delete", VK_DELETE}, {"home", VK_HOME}, {"end", VK_END},
    {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},
    {"comma", VK_OEM_COMMA}, {"period", VK_OEM_PERIOD}, {"slash", VK_OEM_2}, {"semicolon", VK_OEM_1},
    {"quote", VK_OEM_7}, {"lbracket", VK_OEM_4}, {"rbracket", VK_OEM_6}, {"backslash", VK_OEM_5},
    {"minus", VK_OEM_MINUS}, {"equals", VK_OEM_PLUS}, {"grave", VK_OEM_3},
    {"num0", VK_NUMPAD0}, {"num1", VK_NUMPAD1}, {"num2", VK_NUMPAD2}, {"num3", VK_NUMPAD3},
    {"num4", VK_NUMPAD4}, {"num5", VK_NUMPAD5}, {"num6", VK_NUMPAD6}, {"num7", VK_NUMPAD7},
    {"num8", VK_NUMPAD8}, {"num9", VK_NUMPAD9},
};
#endif

std::string lower_trimmed(std::string text) {
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), not_space));
    text.erase(std::find_if(text.rbegin(), text.rend(), not_space).base(), text.end());
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// "w" -> 'W', "mouse1" -> VK_LBUTTON; 0 if unknown.
int parse_key(const std::string &raw) {
    const std::string name = lower_trimmed(raw);
    if (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0])))
        return std::toupper(static_cast<unsigned char>(name[0]));
#if defined(_WIN32)
    for (const KeyName &entry : kKeyNames)
        if (name == entry.name) return entry.key;
    if (name.size() >= 2 && name[0] == 'f' && std::isdigit(static_cast<unsigned char>(name[1]))) {
        // F1, F10 and F11 belong to the console, the system and fullscreen.
        const int n = std::atoi(name.c_str() + 1);
        if (n >= 2 && n <= 12 && n != 10 && n != 11) return VK_F1 + n - 1;
    }
#endif
    return 0;
}

std::vector<int> parse_keys(const std::string &list, const char *where) {
    std::vector<int> keys;
    std::size_t start = 0;
    while (start <= list.size()) {
        const std::size_t comma = list.find(',', start);
        const std::string part = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!lower_trimmed(part).empty() && lower_trimmed(part) != "none") {
            if (const int key = parse_key(part)) keys.push_back(key);
            else std::fprintf(stderr, "[mhfu] controls: unknown key \"%s\" in %s\n", lower_trimmed(part).c_str(), where);
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return keys;
}

std::filesystem::path keys_file() {
    if (const char *path = std::getenv("PSPRECOMP_MHFU_KEYS"); path != nullptr && *path != '\0') return path;
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length != 0u && length < MAX_PATH) return std::filesystem::path(buffer).parent_path() / "mhfu_keys.ini";
#endif
    return "mhfu_keys.ini";
}

// The first line of a key file written by this version. A file without it
// was written with an older default layout: it is kept as .old and replaced.
constexpr const char *kLayoutMark = "; MHFU keys, layout 3";

void load_keys() {
    for (int a = 0; a < kActionCount; ++a) g_keys[a] = parse_keys(kActions[a].defaults, "the defaults");
    const std::filesystem::path path = keys_file();
    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        std::ifstream in(path);
        std::string first;
        std::getline(in, first);
        in.close();
        if (first.rfind(kLayoutMark, 0) != 0) {
            std::filesystem::path old = path;
            old += ".old";
            std::filesystem::rename(path, old, error);
            std::fprintf(stderr, "[mhfu] controls: %s had the old layout; kept as %s, new defaults written\n",
                         path.string().c_str(), old.string().c_str());
        }
    }
    if (!std::filesystem::exists(path, error)) {
        // First start: write the defaults, so there is a file to edit.
        std::ofstream out(path);
        out << kLayoutMark << " (2026-12-19)\n"
               "; MHFU keyboard and mouse controls. Change a line, then restart the game.\n"
               "; Several keys per action: separate them with commas. \"none\" unbinds.\n"
               "; Keys: A-Z 0-9, Space Enter Tab Esc Backspace, Shift LShift RShift Ctrl LCtrl RCtrl\n"
               ";   Alt LAlt RAlt CapsLock, Up Down Left Right, Insert Delete Home End PageUp PageDown,\n"
               ";   F2-F9 F12, Num0-Num9, Comma Period Slash Semicolon Quote LBracket RBracket\n"
               ";   Backslash Minus Equals Grave, Mouse1-Mouse5 (Mouse1 left, Mouse2 right,\n"
               ";   Mouse3 middle), WheelUp WheelDown.\n"
               "; Delete this file to get the defaults back.\n\n";
        for (const ActionInfo &info : kActions) out << info.name << " = " << info.defaults << "    ; " << info.what << "\n";
        out << "face_camera = on    ; on a hunt, an attack with no movement key turns the hunter to the view\n";
        out << "aim_speed = 1    ; how fast the mouse moves a bow or bowgun's aim (right click held)\n";
        if (out) std::fprintf(stderr, "[mhfu] controls: wrote the default keys to %s\n", path.string().c_str());
        return;
    }
    std::ifstream file(path);
    if (!file) return;
    std::string line;
    int line_number = 0;
    while (std::getline(file, line)) {
        ++line_number;
        if (const std::size_t comment = line.find_first_of(";#"); comment != std::string::npos) line.resize(comment);
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string name = lower_trimmed(line.substr(0, equals));
        if (name == "aim_speed") {
            const float value = static_cast<float>(std::atof(lower_trimmed(line.substr(equals + 1)).c_str()));
            if (value > 0.0f) g_aim_speed = value;
            continue;
        }
        if (name == "face_camera") {
            const std::string value = lower_trimmed(line.substr(equals + 1));
            g_face_camera = !(value == "off" || value == "0" || value == "no" || value == "false");
            continue;
        }
        const auto found = std::find_if(kActions.begin(), kActions.end(),
                                        [&](const ActionInfo &info) { return name == info.name; });
        const std::string where = path.filename().string() + " line " + std::to_string(line_number);
        if (found == kActions.end()) {
            std::fprintf(stderr, "[mhfu] controls: unknown action \"%s\" in %s\n", name.c_str(), where.c_str());
            continue;
        }
        g_keys[static_cast<std::size_t>(found - kActions.begin())] = parse_keys(line.substr(equals + 1), where.c_str());
    }
    std::fprintf(stderr, "[mhfu] controls: keys from %s\n", path.string().c_str());
}

// Short PSP presses made from one key press or wheel notch: the item bar
// (L held with circle or square) and the camera tilt (D-pad up or down).
// Each is held long enough for the game, which reads the pad once a frame
// (every 2 vblanks), to see it, and released before the next. Counted in
// vblanks, not milliseconds, so scripted runs (faster than real time) see
// the same presses as play.
struct Tap {
    std::uint32_t buttons;
};
constexpr std::uint64_t kTapHold = 6u;
constexpr std::uint64_t kTapGap = 4u;
constexpr std::size_t kMaxQueuedTaps = 3u;
std::atomic<std::uint64_t> g_vblank{0u};

// Every key's state at the last gameplay poll, for mod menus drawn by the
// host (the Living World travel menu): modern_controls_vk_down.
std::array<std::atomic<bool>, 256> g_vk_down{};
// A host-drawn menu has the keys: the game gets no buttons and a centred
// stick (vcs::mod_input_capture would stop this mapper too, and with it the
// key states such a menu reads).
std::atomic<bool> g_keys_captured{false};
// The camera has the wheel (zoom): notches gathered for it, none to the item bar.
std::atomic<bool> g_wheel_zoom{false};
std::atomic<int> g_wheel_notches{0};

void map_keys(const vcs::GameplayKeys &keys, vcs::HostInputState &input) {
    for (int vk = 1; vk < 255; ++vk) g_vk_down[static_cast<std::size_t>(vk)].store(keys.pressed(vk), std::memory_order_relaxed);
    if (g_keys_captured.load(std::memory_order_relaxed)) {
        input.buttons = 0u;
        input.analog_x = 128u;
        input.analog_y = 128u;
        return;
    }
    static std::vector<Tap> queue;
    static std::uint64_t tap_start = 0u;
    static bool tapping = false;
    // Polls since the tap (or the gap after it) began. A phase also lasts
    // two polls at least, so a press and its gap are each seen even when the
    // pad is read seldom (a scripted run is faster than real time, and the
    // window reuses one reading for 4 ms).
    static int phase_polls = 0;
    static std::array<bool, kActionCount> was_down{};

    std::array<bool, kActionCount> down{};
    for (int a = 0; a < kActionCount; ++a) {
        for (const int key : g_keys[a]) {
            if (key == kWheelUp || key == kWheelDown) continue;
            if (keys.pressed(key)) down[a] = true;
        }
    }
    const auto started = [&](Action a) { return down[a] && !was_down[a]; };
    const auto queue_tap = [&](std::uint32_t buttons) {
        if (queue.size() < kMaxQueuedTaps) queue.push_back({buttons});
    };
    // A wheel notch away from the player counts as WheelUp. Where the camera
    // zooms with the wheel, the notches go to it instead.
    if (g_wheel_zoom.load(std::memory_order_relaxed)) g_wheel_notches.fetch_add(keys.wheel, std::memory_order_relaxed);
    else for (int notch = 0; notch < std::abs(keys.wheel); ++notch) {
        const int wheel_key = keys.wheel > 0 ? kWheelUp : kWheelDown;
        for (const Action a : {ItemNext, ItemPrev})
            if (std::find(g_keys[a].begin(), g_keys[a].end(), wheel_key) != g_keys[a].end())
                queue_tap(a == ItemNext ? (kL | kCircle) : (kL | kSquare));
    }
    // The cursor key, as in Black Desert: the pointer comes free (the camera
    // stops) while the keys keep working.
    if (started(Cursor)) vcs::display_window_toggle_pointer();
    if (started(ItemNext)) queue_tap(kL | kCircle);
    if (started(ItemPrev)) queue_tap(kL | kSquare);
    for (int steps = g_tilt_steps.exchange(0, std::memory_order_relaxed); steps != 0; steps += steps > 0 ? -1 : 1)
        queue_tap(steps > 0 ? kDown : kUp);
    const bool attack_started = started(Attack) || started(Attack2);
    was_down = down;

    // Aiming a bow or bowgun (right click held): the game steers the aim
    // with the stick, so the mouse drives the stick, its speed the aim's.
    const bool aiming = g_on_hunt.load(std::memory_order_relaxed) && g_ranged_drawn.load(std::memory_order_relaxed) &&
                        down[Special];
    g_aiming.store(aiming, std::memory_order_relaxed);

    // Movement: the stick, full or (walking) half way.
    int move_x = (down[MoveRight] ? 1 : 0) - (down[MoveLeft] ? 1 : 0);
    int move_y = (down[MoveBack] ? 1 : 0) - (down[MoveForward] ? 1 : 0);
    const bool hunt = g_on_hunt.load(std::memory_order_relaxed);
    const bool gun = g_bowgun_drawn.load(std::memory_order_relaxed);
    const std::uint64_t now = g_vblank.load(std::memory_order_relaxed);
    // An attack started standing still turns the hunter to the view first:
    // the stick points forward for a moment (the game turns attacks toward
    // the stick).
    static std::uint64_t face_until = 0u;
    if (g_face_camera && hunt && !gun && move_x == 0 && move_y == 0 && attack_started)
        face_until = now + kFaceVblanks;
    const bool facing = move_x == 0 && move_y == 0 && now < face_until;
    if (facing) move_y = -1;
    const int reach = down[Walk] && !facing ? 60 : 127;
    // Diagonals at full length, not 1.4 times it, like a stick.
    const float scale = (move_x != 0 && move_y != 0) ? 0.7071f : 1.0f;
    float stick_x = static_cast<float>(move_x) * scale, stick_y = static_cast<float>(move_y) * scale;
    // The free camera (village, halls) is turned away from the game's own
    // view: turn the stick with it.
    if (const float turn = g_view_turn.load(std::memory_order_relaxed); turn != 0.0f && (move_x != 0 || move_y != 0)) {
        const float c = std::cos(turn), s = std::sin(turn);
        const float x = stick_x, y = stick_y;
        stick_x = c * x + s * y;
        stick_y = -s * x + c * y;
    }
    input.analog_x = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(stick_x * reach)), 0, 255));
    input.analog_y = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(stick_y * reach)), 0, 255));
    if (aiming && move_x == 0 && move_y == 0) {
        const float gain = kAimStickPerRadian * g_aim_speed;
        // Mouse left (yaw +) is stick left; mouse down (pitch +) is stick down.
        const float ax = -g_aim_yaw.load(std::memory_order_relaxed) * gain;
        const float ay = g_aim_pitch.load(std::memory_order_relaxed) * gain;
        input.analog_x = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(ax)), 0, 255));
        input.analog_y = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(ay)), 0, 255));
    }

    std::uint32_t b = 0u;
    // A drawn bowgun fires with circle and reloads with triangle: left click
    // fires and E reloads.
    if (down[Attack]) b |= gun ? kCircle : kTriangle;
    if (down[Special] || down[Sprint]) b |= kR;
    if (down[Attack2]) b |= gun ? kTriangle : kCircle;
    if (down[Roll]) b |= kCross;
    if (down[UseItem]) b |= kSquare;
    // One key draws and puts away: the game draws with triangle and puts the
    // weapon away with square.
    if (down[Sheathe]) b |= g_weapon_drawn.load(std::memory_order_relaxed) ? kSquare : kTriangle;
    // In the village and halls square works doors, the bed and boxes and
    // cross talks to people (runs elder_x, interact_f), so one key does both.
    if (down[Interact]) b |= hunt ? kCircle : (kSquare | kCross);
    if (down[Recenter]) b |= kL;
    if (down[Map]) b |= kSelect;
    if (down[Menu]) b |= kStart;
    if (down[DpadUp]) b |= kUp;
    if (down[DpadDown]) b |= kDown;
    if (down[DpadLeft]) b |= kLeft;
    if (down[DpadRight]) b |= kRight;

    // The front tap: held for kTapHold, then nothing for kTapGap.
    ++phase_polls;
    if (!tapping && !queue.empty() && now - tap_start >= kTapHold + kTapGap && phase_polls > 2) {
        tapping = true;
        tap_start = now;
        phase_polls = 1;
    }
    if (tapping) {
        if (now - tap_start < kTapHold || phase_polls <= 2) {
            b |= queue.front().buttons;
        } else {
            tapping = false;
            queue.erase(queue.begin());
            tap_start = now - kTapHold;  // the gap starts now
            phase_polls = 1;
        }
    }
    input.buttons |= b;
    // PSPRECOMP_MHFU_CONTROLS_LOG=1: what the keys press, on each change.
    static const bool log = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CONTROLS_LOG"); return v && *v == '1'; }();
    static std::uint32_t last_buttons = 0u, last_stick = 0x8080u;
    const std::uint32_t stick = (static_cast<std::uint32_t>(input.analog_x) << 8u) | input.analog_y;
    if (log && (b != last_buttons || stick != last_stick))
        std::fprintf(stderr, "[mhfu] controls: buttons 0x%04X stick %u,%u keys %d,%d view turn %.2f%s\n", b, input.analog_x,
                     input.analog_y, move_x, move_y, g_view_turn.load(std::memory_order_relaxed),
                     g_on_hunt.load(std::memory_order_relaxed) ? " (hunt)" : "");
    last_buttons = b;
    last_stick = stick;
}

// PSPRECOMP_MHFU_KEY_SCRIPT="vblank:Key+Key:vblanks;...": holds PC keys (names
// as in mhfu_keys.ini) from a vblank for a number of vblanks, through the
// window's real key path (display_window_set_test_keys). For testing the
// layout without touching the real keyboard; needs PSPRECOMP_WINDOW=1.
// "vblank:Click@u,v:0" and "vblank:Hover@u,v:0" are a mouse click or pointer
// move at that vblank, u and v 0..1 across the game picture; "Down@u,v",
// "Up@u,v" and "Move@u,v" drive the edit pointer (the village editor's).
// "vblank:Wheel@n:0" turns the wheel n notches (+ away) where the camera has
// it (the zoom), after the window's wheel reading.
struct ScriptedKeys {
    std::uint64_t start, end;
    std::vector<int> keys;
    int pointer{0};  // 1 click, 2 hover, 3 edit down, 4 edit up, 5 edit move, 6 wheel (u notches)
    float u{}, v{};
};
const std::vector<ScriptedKeys> &key_script() {
    static const std::vector<ScriptedKeys> script = [] {
        std::vector<ScriptedKeys> out;
        const char *text = std::getenv("PSPRECOMP_MHFU_KEY_SCRIPT");
        if (text == nullptr) return out;
        std::string all = text;
        std::size_t at = 0;
        while (at < all.size()) {
            std::size_t end = all.find(';', at);
            if (end == std::string::npos) end = all.size();
            const std::string item = all.substr(at, end - at);
            at = end + 1;
            const std::size_t c1 = item.find(':'), c2 = item.find(':', c1 == std::string::npos ? 0 : c1 + 1);
            if (c1 == std::string::npos || c2 == std::string::npos) continue;
            ScriptedKeys entry{};
            entry.start = std::strtoull(item.c_str(), nullptr, 10);
            entry.end = entry.start + std::strtoull(item.c_str() + c2 + 1, nullptr, 10);
            std::string names = item.substr(c1 + 1, c2 - c1 - 1);
            if (names.rfind("Click@", 0) == 0 || names.rfind("Hover@", 0) == 0) {
                entry.pointer = names[0] == 'C' ? 1 : 2;
                if (std::sscanf(names.c_str() + 6, "%f,%f", &entry.u, &entry.v) != 2) continue;
                out.push_back(entry);
                continue;
            }
            if (names.rfind("Wheel@", 0) == 0) {
                entry.pointer = 6;
                entry.u = static_cast<float>(std::atoi(names.c_str() + 6));
                out.push_back(entry);
                continue;
            }
            if (names.rfind("Down@", 0) == 0 || names.rfind("Up@", 0) == 0 || names.rfind("Move@", 0) == 0) {
                entry.pointer = names[0] == 'D' ? 3 : names[0] == 'U' ? 4 : 5;
                if (std::sscanf(names.c_str() + names.find('@') + 1, "%f,%f", &entry.u, &entry.v) != 2) continue;
                out.push_back(entry);
                continue;
            }
            for (char &ch : names) if (ch == '+') ch = ',';
            entry.keys = parse_keys(names, "PSPRECOMP_MHFU_KEY_SCRIPT");
            out.push_back(entry);
        }
        return out;
    }();
    return script;
}

void run_key_script(std::uint64_t vblank) {
    const auto &script = key_script();
    if (script.empty()) return;
    std::vector<int> held;
    for (const ScriptedKeys &entry : script) {
        if (entry.pointer != 0) {
            if (vblank == entry.start) {
                static const char *const kinds[] = {"", "click", "hover", "edit down", "edit up", "edit move", "wheel"};
                std::fprintf(stderr, "[mhfu] key script: %s at %.3f,%.3f, vblank %llu\n", kinds[entry.pointer], entry.u, entry.v,
                             static_cast<unsigned long long>(vblank));
                if (entry.pointer == 6) {
                    if (g_wheel_zoom.load(std::memory_order_relaxed)) g_wheel_notches.fetch_add(static_cast<int>(entry.u), std::memory_order_relaxed);
                } else if (entry.pointer <= 2)
                    vcs::display_window_test_pointer(entry.u, entry.v, entry.pointer == 1);
                else
                    vcs::display_window_test_edit_pointer(entry.u, entry.v, entry.pointer == 3 ? 1 : entry.pointer == 4 ? -1 : 0);
            }
            continue;
        }
        if (vblank >= entry.start && vblank < entry.end) held.insert(held.end(), entry.keys.begin(), entry.keys.end());
    }
    static std::vector<int> last{-1};
    if (held == last) return;
    last = held;
    std::fprintf(stderr, "[mhfu] key script: %zu key(s) held at vblank %llu\n", held.size(),
                 static_cast<unsigned long long>(vblank));
    vcs::display_window_set_test_keys(held);
}

} // namespace

bool modern_controls_enabled() { return g_enabled; }

void modern_controls_set_menu_open(bool open) { g_menu_open.store(open, std::memory_order_relaxed); }

bool modern_controls_menu_open() { return g_enabled && g_menu_open.load(std::memory_order_relaxed); }

void modern_controls_set_view_turn(float radians) { g_view_turn.store(radians, std::memory_order_relaxed); }
float modern_controls_view_turn() { return g_view_turn.load(std::memory_order_relaxed); }
void modern_controls_set_wheel_zoom(bool on) {
    if (!on) g_wheel_notches.store(0, std::memory_order_relaxed);
    g_wheel_zoom.store(on, std::memory_order_relaxed);
}
int modern_controls_take_wheel() { return g_wheel_notches.exchange(0, std::memory_order_relaxed); }

void modern_controls_set_bowgun_drawn(bool drawn) { g_bowgun_drawn.store(drawn, std::memory_order_relaxed); }

void modern_controls_set_ranged_drawn(bool drawn) { g_ranged_drawn.store(drawn, std::memory_order_relaxed); }

void modern_controls_set_weapon_drawn(bool drawn) { g_weapon_drawn.store(drawn, std::memory_order_relaxed); }
void modern_controls_capture_keys(bool captured) { g_keys_captured.store(captured, std::memory_order_relaxed); }
bool modern_controls_vk_down(int vk) {
    return vk > 0 && vk < 255 && g_vk_down[static_cast<std::size_t>(vk)].load(std::memory_order_relaxed);
}

bool modern_controls_aiming() { return g_enabled && g_aiming.load(std::memory_order_relaxed); }

void modern_controls_set_aim_motion(float yaw, float pitch) {
    g_aim_yaw.store(yaw, std::memory_order_relaxed);
    g_aim_pitch.store(pitch, std::memory_order_relaxed);
}

void install_modern_controls() {
    const char *mode = std::getenv("PSPRECOMP_MHFU_CONTROLS");
    if (mode != nullptr && std::strcmp(mode, "psp") == 0) {
        std::fprintf(stderr, "[mhfu] controls: PSP layout (PSPRECOMP_MHFU_CONTROLS=psp)\n");
        return;
    }
    load_keys();
    vcs::display_window_set_gameplay_mapper(&map_keys);
    g_enabled = true;
}

void modern_controls_vblank(bool field, float pitch) {
    if (!g_enabled) return;
    run_key_script(g_vblank.fetch_add(1u, std::memory_order_relaxed) + 1u);
    g_on_hunt.store(std::strstr(resident_overlay(0), "game_task") != nullptr, std::memory_order_relaxed);
    // In the field the window grabs the mouse (it turns the camera) and the
    // modern layout applies; elsewhere (title, Game Menu, loading) and while a
    // menu or dialogue is open over the field, the menu keys and a free
    // pointer.
    vcs::display_window_set_gameplay(field && !g_menu_open.load(std::memory_order_relaxed));
    // MHFU tilts the camera between fixed heights (D-pad up and down), so the
    // mouse's vertical motion is gathered into steps of about 10 degrees.
    static float tilt = 0.0f;
    if (!field) {
        tilt = 0.0f;
        return;
    }
    constexpr float kStep = 0.17f;
    tilt += pitch;
    while (tilt >= kStep) { g_tilt_steps.fetch_add(1, std::memory_order_relaxed); tilt -= kStep; }
    while (tilt <= -kStep) { g_tilt_steps.fetch_sub(1, std::memory_order_relaxed); tilt += kStep; }
}

} // namespace mhfu
