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
// On a hunt the wheel moves along the item bar at once and 1 to 4 use its first
// four items (mhfu_item_bar.cpp).
// The gamepad (pad = modern in the ini; psp is the PSP's own layout):
//   RT main attack (triangle; circle with a bowgun)   LT guard, charge, aim (R)
//   RB run; second attack with the weapon out         LB L
//   A cross, B circle, X square, Y triangle           right stick camera, aim
//   D-pad on a hunt: left and right along the item bar, up and down use the
//   first and second item                             R3 camera behind (L)
// With a menu or dialogue box open the menu_ keys apply instead (the pointer
// is freed and the camera holds still): WASD or arrows move, E, Enter, Space or
// F choose (cross), right click, Esc, Backspace or I go back (circle), R is
// square (Info), C triangle, Z and X the shoulder buttons, O START, Tab SELECT.
// Where a piece of armour or a weapon can be looked at, F shows it instead of
// choosing (mhfu_model_viewer.cpp). The game's pictures of its buttons show
// these keys (mhfu_key_caps.cpp).
// On a hunt every swing goes where the camera looks, whichever way the hunter
// walks, and a held guard turns with the mouse (attacks_to_view in the ini; the
// adapter's turn_to_view). An aim starts there too (face_camera).
//
// Every key can be changed in mods/modern_controls/keys.ini beside the executable (or the
// file PSPRECOMP_MHFU_KEYS names): lines like "attack = Mouse1, Ctrl". The file
// is written with every action the first time.

#include "mhfu_controls.hpp"
#include "mhfu_mods.hpp"

#include "display_window.hpp"
#include "mhfu_item_bar.hpp"
#include "mhfu_key_caps.hpp"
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
#include <functional>
#include <optional>
#include <string>
#include <utility>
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

enum Action : int {
    MoveForward, MoveBack, MoveLeft, MoveRight, Walk, Sprint,
    Attack, Special, Attack2, Roll, Interact, UseItem, Sheathe, ItemNext, ItemPrev,
    Recenter, Map, Menu, DpadUp, DpadDown, DpadLeft, DpadRight, Cursor,
    Quick1, Quick2, Quick3, Quick4, CameraZoom,
    // In menus.
    MenuSelect, MenuBack, MenuInfo, MenuExtra, MenuPrev, MenuNext, MenuStart, MenuMap, MenuView,
    kActionCount
};
// A key may mean one thing in the field and another in a menu.
constexpr bool in_menus(int action) { return action >= MenuSelect; }
constexpr bool moves_in_menus(int action) { return action <= MoveRight || (action >= DpadUp && action <= DpadRight); }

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
    {"item_next", "WheelDown", "next item on the bar"},
    {"item_prev", "WheelUp", "previous item on the bar"},
    {"recenter", "Mouse3", "camera behind the hunter, L"},
    {"map", "Tab", "map, SELECT"},
    {"menu", "Esc, I", "menu, START (in a menu these keys go back)"},
    {"dpad_up", "Up", "D-pad up"},
    {"dpad_down", "Down", "D-pad down"},
    {"dpad_left", "Left", "D-pad left"},
    {"dpad_right", "Right", "D-pad right"},
    {"cursor", "LCtrl", "free the mouse pointer; again (or a click) goes back to the camera"},
    {"quick_1", "1", "on a hunt: use the first item on the bar (puts the weapon away first)"},
    {"quick_2", "2", "the second item on the bar"},
    {"quick_3", "3", "the third item on the bar"},
    {"quick_4", "4", "the fourth item on the bar"},
    {"camera_zoom", "V", "on a hunt: hold it and turn the wheel, the camera goes nearer or further (in town the wheel alone does)"},
    {"menu_select", "E, Enter, Space, F", "in menus: choose, cross (so does a click; the move and dpad keys move)"},
    {"menu_back", "Mouse2, Esc, Backspace, I", "in menus: back, circle"},
    {"menu_info", "R", "in menus: square (Info, and the like)"},
    {"menu_extra", "C", "in menus: triangle"},
    {"menu_prev", "Z, Q", "in menus: L (the page before)"},
    {"menu_next", "X", "in menus: R (the next page)"},
    {"menu_start", "O, P", "in menus: START (P takes a photo where that is on)"},
    {"menu_map", "Tab, M", "in menus: SELECT"},
    {"menu_view", "F", "in the shops: look at the armour or weapon, SELECT (elsewhere F chooses)"},
}};

std::array<std::vector<int>, kActionCount> g_keys;
bool g_enabled = false;
std::atomic<bool> g_on_hunt{false};
std::atomic<bool> g_field{false};   // the game's camera runs
std::atomic<bool> g_bowgun_drawn{false};
std::atomic<bool> g_ranged_ready{false};
std::atomic<bool> g_weapon_drawn{false};
// The mouse as a mouse (the owner, 2026-12-25): the view goes where the hand
// goes, at once and by as much. Monster Hunter: World's PC version was faulted
// at first for a mouse that felt like a stick, and got new mouse options.
float g_mouse_speed = 1.0f;
float g_camera_distance = 1.0f;   // on a hunt: 1 as far as the game's own
bool g_camera_sprint = true;
float g_camera_fov = 58.0f;   // on a hunt, up and down, in degrees; 0: the game's own
bool g_mouse_smooth = false;
enum class Swing { Pad, On, Off } g_swing = Swing::Pad;
// The model viewer (mhfu_model_viewer.cpp): this list has one; it is open; Back
// may close it. And the wheel's notches meant for it.
std::atomic<bool> g_viewer_there{false}, g_viewer_open{false}, g_viewer_closes{false}, g_viewer_takes_wheel{false};
bool g_menu_keys = false;   // the menu_ actions are in use
std::atomic<int> g_viewer_wheel{0};
std::atomic<bool> g_aiming{false};
std::atomic<bool> g_aim_held{false};
std::atomic<bool> g_ranged_drawn{false};
// The mouse's motion not yet given to the aim (radians; the game's thread
// only), and aim_speed in the ini: 1 aims as fast as the camera turns.
float g_aim_yaw = 0.0f, g_aim_pitch = 0.0f;
float g_aim_speed = 1.0f;
// Camera tilt steps asked for by the mouse (+ down, - up), taken by the poll.
std::atomic<int> g_tilt_steps{0};
std::atomic<bool> g_menu_open{false};
std::atomic<float> g_view_turn{0.0f};
// pad in the ini: the modern gamepad layout, or the PSP's.
bool g_pad_modern = true;
// For the item bar (mhfu_item_bar.cpp).
std::atomic<int> g_item_steps{0};
std::atomic<int> g_quick_key{-1};
std::atomic<bool> g_acted{false};
std::atomic<int> g_square_taps{0};
// face_camera in the ini: attacks begin toward the view on a hunt.
bool g_face_camera = true;
// attacks_to_view: every swing goes where the camera looks, the movement keys
// held or not, and a held guard turns with the view.
bool g_attacks_to_view = true;
// A blow or guard has come from the keyboard or the mouse. The test bots press
// the PSP's buttons and aim with the stick: their blows go where that points.
std::atomic<bool> g_keys_fight{false};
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

// The keys a list names. With `kept`: only those it says yes to, and `text` gets their names.
std::vector<int> parse_keys(const std::string &list, const char *where, const std::function<bool(int)> &kept = {}, std::string *text = nullptr) {
    std::vector<int> keys;
    std::size_t start = 0;
    while (start <= list.size()) {
        const std::size_t comma = list.find(',', start);
        const std::string part = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!lower_trimmed(part).empty() && lower_trimmed(part) != "none") {
            if (const int key = parse_key(part)) {
                if (!kept || kept(key)) {
                    keys.push_back(key);
                    if (text != nullptr) *text += (text->empty() ? "" : ", ") + part.substr(part.find_first_not_of(' '));
                }
            } else std::fprintf(stderr, "[mhfu] controls: unknown key \"%s\" in %s\n", lower_trimmed(part).c_str(), where);
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return keys;
}

// In the mod's folder; empty when there is none to look at (a test): the defaults.
std::filesystem::path keys_file() {
    if (const char *path = std::getenv("PSPRECOMP_MHFU_KEYS"); path != nullptr && *path != '\0') return path;
    const std::filesystem::path folder = mod_folder("modern_controls");
    if (folder.empty()) return {};
    // Before 2026-12-24 it was beside the executable. Only the player's own
    // folder takes it: a test's folder took the player's keys away once.
    const std::filesystem::path file = folder / "keys.ini", before = executable_folder() / "mhfu_keys.ini";
    std::error_code error;
    if (folder == executable_folder() / "mods" / "modern_controls" && !std::filesystem::exists(file, error) && std::filesystem::exists(before, error)) {
        std::filesystem::rename(before, file, error);
        if (!error) std::fprintf(stderr, "[mhfu] controls: %s is now %s\n", before.string().c_str(), file.string().c_str());
    }
    return file;
}

// The first line of a key file written by this version. A file without it
// was written with an older default layout: it is kept as .old and replaced.
constexpr const char *kLayoutMark = "; MHFU keys, layout 3";

constexpr const char *kPadLine =
    "pad = modern    ; the gamepad: modern (RT attack, LT guard/aim, RB run or second attack, D-pad items) or psp\n";
constexpr const char *kCameraFovLine = "camera_fov = 58    ; how wide the view is on a hunt, in degrees up and down (game: its own, 50; Pokke has 58; up to 75)\n";
constexpr const char *kCameraDistanceLine = "camera_distance = 1    ; how far the camera stands from the hunter on a hunt (0.5 to 1.4; 1: the game's own); in play: the camera_zoom key and the wheel\n";
constexpr const char *kCameraSprintLine = "camera_sprint = on    ; the camera goes back a little while the hunter sprints on a hunt\n";
constexpr const char *kMouseSpeedLine = "mouse_speed = 1    ; how fast the mouse turns the camera (0.5 half, 2 double)\n";
constexpr const char *kMouseSmoothLine = "mouse_smooth = off    ; on: the camera glides after the mouse instead of moving with it\n";
constexpr const char *kSmoothCameraLine = "smooth_camera = on    ; a picture between each two of the game's 30 a second, with the view where the mouse is by then; off: 30\n";
bool g_smooth_camera = true;
constexpr const char *kFadeLine = "fade_in_way = on    ; what stands between the camera and your hunter is drawn see-through; off: solid\n";
bool g_fade_in_way = true;
constexpr const char *kAttacksLine = "attacks_to_view = on    ; with keyboard and mouse every swing goes where the camera looks and a held guard turns with it; off: where you walk\n";
constexpr const char *kAttacksOffLine = "attacks_to_view = off    ; on: with keyboard and mouse every swing goes where the camera looks and a held guard turns with it\n";
constexpr const char *kSwingLine = "camera_swing = pad    ; the camera swings in behind a running hunter in town: pad (gamepad only), on or off\n";

// A setting's number, with a point or a comma; 0 (and a word in the log) if it is none above 0.
float setting_number(const std::string &name, std::string value) {
    std::replace(value.begin(), value.end(), ',', '.');
    const float number = static_cast<float>(std::atof(value.c_str()));
    if (number > 0.0f && number < 1000.0f) return number;
    std::fprintf(stderr, "[mhfu] controls: %s = %s is not a number above 0; left as it was\n", name.c_str(), value.c_str());
    return 0.0f;
}
// On, off, or neither (with a word in the log).
std::optional<bool> setting_switch(const std::string &name, const std::string &value) {
    if (value == "on" || value == "1" || value == "yes" || value == "true") return true;
    if (value == "off" || value == "0" || value == "no" || value == "false") return false;
    std::fprintf(stderr, "[mhfu] controls: %s = %s is not on or off; left as it was\n", name.c_str(), value.c_str());
    return std::nullopt;
}

void load_keys() {
    for (int a = 0; a < kActionCount; ++a) g_keys[a] = parse_keys(kActions[a].defaults, "the defaults");
    const std::filesystem::path path = keys_file();
    if (path.empty()) {
        std::fprintf(stderr, "[mhfu] controls: the default keys\n");
        return;
    }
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
               "; The menu_ lines are for menus: a key can be used there and in the field.\n"
               "; There the wheel moves the bar and the left button points, whatever these lines say.\n"
               "; Delete this file to get the defaults back.\n\n";
        for (const ActionInfo &info : kActions) out << info.name << " = " << info.defaults << "    ; " << info.what << "\n";
        out << "face_camera = on    ; an aim, and a weapon taken out standing still, start toward the view (swings: attacks_to_view)\n";
        out << "aim_speed = 1    ; how fast the mouse moves a bow or bowgun's aim (right click held)\n";
        out << kAttacksLine << kPadLine << kCameraFovLine << kCameraDistanceLine << kCameraSprintLine << kSmoothCameraLine << kFadeLine << kMouseSpeedLine << kMouseSmoothLine << kSwingLine;
        if (out) std::fprintf(stderr, "[mhfu] controls: wrote the default keys to %s\n", path.string().c_str());
        return;
    }
    std::ifstream file(path);
    if (!file) return;
    std::string line;
    int line_number = 0;
    std::array<bool, kActionCount> named{};
    bool pad_named = false, speed_named = false, smooth_named = false, swing_named = false, attacks_named = false, fov_named = false, between_named = false, fade_named = false, distance_named = false, sprint_named = false;
    while (std::getline(file, line)) {
        ++line_number;
        if (const std::size_t comment = line.find_first_of(";#"); comment != std::string::npos) line.resize(comment);
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string name = lower_trimmed(line.substr(0, equals));
        if (name == "aim_speed") {
            if (const float value = setting_number(name, lower_trimmed(line.substr(equals + 1))); value > 0.0f) g_aim_speed = value;
            continue;
        }
        if (name == "mouse_speed") {
            if (const float value = setting_number(name, lower_trimmed(line.substr(equals + 1))); value > 0.0f) g_mouse_speed = std::min(value, 20.0f);
            speed_named = true;
            continue;
        }
        if (name == "smooth_camera") {
            if (const auto on = setting_switch(name, lower_trimmed(line.substr(equals + 1)))) g_smooth_camera = *on;
            between_named = true;
            continue;
        }
        if (name == "fade_in_way") {
            if (const auto on = setting_switch(name, lower_trimmed(line.substr(equals + 1)))) g_fade_in_way = *on;
            fade_named = true;
            continue;
        }
        if (name == "camera_fov") {
            const std::string value = lower_trimmed(line.substr(equals + 1));
            if (value == "game") g_camera_fov = 0.0f;
            else if (const float degrees = setting_number(name, value); degrees > 0.0f) g_camera_fov = std::clamp(degrees, 50.0f, 75.0f);
            fov_named = true;
            continue;
        }
        if (name == "camera_distance") {
            if (const float value = setting_number(name, lower_trimmed(line.substr(equals + 1))); value > 0.0f) g_camera_distance = std::clamp(value, 0.5f, 1.4f);
            distance_named = true;
            continue;
        }
        if (name == "camera_sprint") {
            if (const auto on = setting_switch(name, lower_trimmed(line.substr(equals + 1)))) g_camera_sprint = *on;
            sprint_named = true;
            continue;
        }
        if (name == "mouse_smooth") {
            if (const auto on = setting_switch(name, lower_trimmed(line.substr(equals + 1)))) g_mouse_smooth = *on;
            smooth_named = true;
            continue;
        }
        if (name == "camera_swing") {
            const std::string value = lower_trimmed(line.substr(equals + 1));
            if (value == "pad") g_swing = Swing::Pad;
            else if (const auto on = setting_switch(name, value)) g_swing = *on ? Swing::On : Swing::Off;
            swing_named = true;
            continue;
        }
        if (name == "pad") {
            g_pad_modern = lower_trimmed(line.substr(equals + 1)) != "psp";
            pad_named = true;
            continue;
        }
        if (name == "attacks_to_view") {
            if (const auto on = setting_switch(name, lower_trimmed(line.substr(equals + 1)))) g_attacks_to_view = *on;
            attacks_named = true;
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
        named[static_cast<std::size_t>(found - kActions.begin())] = true;
        g_keys[static_cast<std::size_t>(found - kActions.begin())] = parse_keys(line.substr(equals + 1), where.c_str());
    }
    file.close();
    // In menus the wheel moves the bar and the left button is the pointer's (it chooses).
    for (int a = MenuSelect; a < kActionCount; ++a)
        if (std::erase_if(g_keys[a], [&](int key) { return key == kWheelUp || key == kWheelDown || (key == kLeftClick && a != MenuSelect); }) != 0u)
            std::fprintf(stderr, "[mhfu] controls: %s cannot be the wheel or the left button; left out\n", kActions[a].name);
    // What the file does not name yet works by its default; add its line, so
    // it can be changed there too. The player's own lines stay as they are.
    std::string added;
    for (int a = 0; a < kActionCount; ++a) {
        if (named[a]) continue;
        // Not a key the player has given to something else. The movement keys move in
        // menus too; and F both chooses and shows a model.
        std::string left;
        g_keys[a] = parse_keys(kActions[a].defaults, "the defaults", [&](int key) {
            for (int b = 0; b < kActionCount; ++b) {
                if (!named[b] || (in_menus(a) != in_menus(b) && !(in_menus(a) && moves_in_menus(b)))) continue;
                if ((a == MenuSelect && b == MenuView) || (a == MenuView && b == MenuSelect)) continue;
                if (std::find(g_keys[b].begin(), g_keys[b].end(), key) != g_keys[b].end()) return false;
            }
            return true;
        }, &left);
        added += std::string(kActions[a].name) + " = " + (left.empty() ? "none" : left) + "    ; " + kActions[a].what + "\n";
    }
    // Who had switched face_camera off did not want attacks to turn him.
    if (!attacks_named) {
        g_attacks_to_view = g_face_camera;
        added += g_attacks_to_view ? kAttacksLine : kAttacksOffLine;
    }
    if (!pad_named) added += kPadLine;
    if (!fov_named) added += kCameraFovLine;
    if (!distance_named) added += kCameraDistanceLine;
    if (!sprint_named) added += kCameraSprintLine;
    if (!between_named) added += kSmoothCameraLine;
    if (!fade_named) added += kFadeLine;
    if (!speed_named) added += kMouseSpeedLine;
    if (!smooth_named) added += kMouseSmoothLine;
    if (!swing_named) added += kSwingLine;
    if (!added.empty()) {
        std::ofstream out(path, std::ios::app);
        out << "\n; Added by a newer version:\n" << added;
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
// Notches from the key script, for the item bar.
std::atomic<int> g_script_wheel{0};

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
    // The gamepad's part. Its buttons that mean the same as a key hold that
    // key's action; the rest are added below as the PSP's own.
    const vcs::GameplayPad &pad = keys.pad;
    using Pad = vcs::GameplayPad;
    const auto held = [&](Pad::Button button) { return pad.connected && (pad.buttons & button) != 0u; };
    const bool pad_lt = pad.connected && pad.left_trigger > 64u, pad_rt = pad.connected && pad.right_trigger > 64u;
    const bool on_hunt = g_on_hunt.load(std::memory_order_relaxed), weapon_out = g_weapon_drawn.load(std::memory_order_relaxed);
    std::uint32_t pad_buttons = 0u;
    if (held(Pad::kA)) pad_buttons |= kCross;
    if (held(Pad::kB)) pad_buttons |= kCircle;
    if (held(Pad::kX)) pad_buttons |= kSquare;
    if (held(Pad::kY)) pad_buttons |= kTriangle;
    if (held(Pad::kStart)) pad_buttons |= kStart;
    if (held(Pad::kBack)) pad_buttons |= kSelect;
    if (held(Pad::kLB) || (pad_lt && !g_pad_modern)) pad_buttons |= kL;
    if (held(Pad::kUp) && !(g_pad_modern && on_hunt)) pad_buttons |= kUp;
    if (held(Pad::kDown) && !(g_pad_modern && on_hunt)) pad_buttons |= kDown;
    if (held(Pad::kLeft) && !(g_pad_modern && on_hunt)) pad_buttons |= kLeft;
    if (held(Pad::kRight) && !(g_pad_modern && on_hunt)) pad_buttons |= kRight;
    if (g_pad_modern) {
        if (pad_rt) down[Attack] = true;
        if (pad_lt) down[Special] = true;
        if (held(Pad::kRB)) down[weapon_out ? Attack2 : Sprint] = true;
        if (held(Pad::kR3)) down[Recenter] = true;
        if (on_hunt) {
            if (held(Pad::kLeft)) down[ItemPrev] = true;
            if (held(Pad::kRight)) down[ItemNext] = true;
            if (held(Pad::kUp)) down[Quick1] = true;
            if (held(Pad::kDown)) down[Quick2] = true;
        }
    } else if (held(Pad::kRB) || pad_rt) {
        // Down as an action, so that a bow aims with the right stick here too.
        down[Special] = true;
    }
    const auto started = [&](Action a) { return down[a] && !was_down[a]; };
    const auto queue_tap = [&](std::uint32_t buttons) {
        if (queue.size() < kMaxQueuedTaps) queue.push_back({buttons});
    };
    // The bar moves by its own slot (mhfu_item_bar.cpp): the game takes L with
    // circle or square only once L has been held for eight of its frames.
    const auto item_step = [&](bool next) {
        if (item_bar_enabled()) g_item_steps.fetch_add(next ? 1 : -1, std::memory_order_relaxed);
        else queue_tap(next ? (kL | kCircle) : (kL | kSquare));
    };
    // A wheel notch away from the player counts as WheelUp. Where the camera
    // zooms with the wheel (in town; on a hunt with its key held), the notches
    // go to it instead.
    const int wheel = keys.wheel + g_script_wheel.exchange(0, std::memory_order_relaxed);
    if (g_wheel_zoom.load(std::memory_order_relaxed) || (on_hunt && down[CameraZoom])) g_wheel_notches.fetch_add(wheel, std::memory_order_relaxed);
    else for (int notch = 0; notch < std::abs(wheel); ++notch) {
        const int wheel_key = wheel > 0 ? kWheelUp : kWheelDown;
        for (const Action a : {ItemNext, ItemPrev})
            if (std::find(g_keys[a].begin(), g_keys[a].end(), wheel_key) != g_keys[a].end())
                item_step(a == ItemNext);
    }
    // The cursor key, as in Black Desert: the pointer comes free (the camera
    // stops) while the keys keep working.
    if (started(Cursor)) vcs::display_window_toggle_pointer();
    if (started(ItemNext)) item_step(true);
    if (started(ItemPrev)) item_step(false);
    for (int k = 0; k < kQuickKeys; ++k)
        if (started(static_cast<Action>(Quick1 + k))) g_quick_key.store(k, std::memory_order_relaxed);
    if (started(Attack) || started(Attack2) || started(Special) || started(Roll) || started(Sheathe))
        g_acted.store(true, std::memory_order_relaxed);
    for (int taps = g_square_taps.exchange(0, std::memory_order_relaxed); taps > 0; --taps) queue_tap(kSquare);
    for (int steps = g_tilt_steps.exchange(0, std::memory_order_relaxed); steps != 0; steps += steps > 0 ? -1 : 1)
        queue_tap(steps > 0 ? kDown : kUp);
    const bool attack_started = started(Attack) || started(Attack2);
    was_down = down;

    // Aiming a bow or bowgun (right click held): the mouse turns the aim
    // itself (the adapter). The game's own way, the D-pad or a push of the
    // stick, has steps and a dead zone, and with a bow the stick walks.
    const bool aiming = g_on_hunt.load(std::memory_order_relaxed) && g_ranged_ready.load(std::memory_order_relaxed) &&
                        down[Special];
    g_aiming.store(aiming, std::memory_order_relaxed);
    g_aim_held.store(down[Special], std::memory_order_relaxed);

    if (down[Attack] || down[Attack2] || down[Special]) g_keys_fight.store(true, std::memory_order_relaxed);
    // Movement: the stick, full or (walking) half way.
    int move_x = (down[MoveRight] ? 1 : 0) - (down[MoveLeft] ? 1 : 0);
    int move_y = (down[MoveBack] ? 1 : 0) - (down[MoveForward] ? 1 : 0);
    const bool hunt = g_on_hunt.load(std::memory_order_relaxed);
    const bool gun = g_bowgun_drawn.load(std::memory_order_relaxed);
    const std::uint64_t now = g_vblank.load(std::memory_order_relaxed);
    // An attack started standing still turns the hunter to the view first:
    // the stick points forward for a moment (the game turns attacks toward
    // the stick).
    // With attacks_to_view the adapter turns him for a swing, and the stick stays
    // as it is (some moves change with it); taking the weapon out still needs this.
    static std::uint64_t face_until = 0u;
    if (g_face_camera && hunt && !gun && !aiming && (!g_weapon_drawn.load(std::memory_order_relaxed) || g_ranged_drawn.load(std::memory_order_relaxed) || !modern_controls_attacks_to_view()) && move_x == 0 && move_y == 0 && attack_started)
        face_until = now + kFaceVblanks;
    const bool facing = move_x == 0 && move_y == 0 && now < face_until;
    if (facing) move_y = -1;
    const int reach = down[Walk] && !facing ? 60 : 127;
    // Diagonals at full length, not 1.4 times it, like a stick.
    const float scale = (move_x != 0 && move_y != 0) ? 0.7071f : 1.0f;
    float stick_x = static_cast<float>(move_x) * scale, stick_y = static_cast<float>(move_y) * scale;
    // The pad's left stick, over the keys (and through the free camera's turn).
    const bool pad_stick = pad.connected && (pad.left_x != 0 || pad.left_y != 0);
    if (pad_stick) {
        stick_x = static_cast<float>(pad.left_x) / static_cast<float>(reach);
        stick_y = static_cast<float>(pad.left_y) / static_cast<float>(reach);
    }
    // The free camera (village, halls) is turned away from the game's own
    // view: turn the stick with it.
    if (const float turn = g_view_turn.load(std::memory_order_relaxed); turn != 0.0f && (move_x != 0 || move_y != 0 || pad_stick)) {
        const float c = std::cos(turn), s = std::sin(turn);
        const float x = stick_x, y = stick_y;
        stick_x = c * x + s * y;
        stick_y = -s * x + c * y;
    }
    input.analog_x = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(stick_x * reach)), 0, 255));
    input.analog_y = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(stick_y * reach)), 0, 255));

    std::uint32_t b = pad_buttons;
    // A drawn bowgun fires with circle and reloads with triangle: left click
    // fires and E reloads.
    if (down[Attack]) b |= gun ? kCircle : kTriangle;
    // Sprinting is R with the weapon away. With it out R is the guard, the charge or
    // the recital, and with a blow it takes the weapon out behind a guard: the
    // sprint key does neither.
    const bool sprint = down[Sprint] && !(hunt && (down[Attack] || down[Sheathe] || g_weapon_drawn.load(std::memory_order_relaxed)));
    if (down[Special] || sprint) b |= kR;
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

// The keys while a menu or a dialogue is open, and before and after play.
vcs::MenuMapperResult map_menu_keys(const vcs::GameplayKeys &keys, vcs::HostInputState &input) {
    std::array<bool, kActionCount> down{};
    // Whether F shows the model or chooses is settled as it goes down: a question
    // answered with F leads back to the list while F is still held.
    static bool view_was_down = false, viewer = false;
    const bool view_down = std::any_of(g_keys[MenuView].begin(), g_keys[MenuView].end(), [&](int key) { return keys.pressed(key); });
    if (!view_down || !view_was_down) viewer = g_viewer_there.load(std::memory_order_relaxed);
    view_was_down = view_down;
    const auto has = [](Action a, int key) { return std::find(g_keys[a].begin(), g_keys[a].end(), key) != g_keys[a].end(); };
    const auto is_menu_key = [&](int key) {
        for (int a = MenuSelect; a < kActionCount; ++a)
            if (has(static_cast<Action>(a), key)) return true;
        return false;
    };
    for (int a = 0; a < kActionCount; ++a) {
        const bool moves = moves_in_menus(a);
        if (!in_menus(a) && !moves) continue;
        for (const int key : g_keys[a]) {
            // The left button is the pointer's. A movement key that also has a
            // meaning of its own in menus has only that one.
            if (key == kWheelUp || key == kWheelDown || key == kLeftClick || !keys.pressed(key)) continue;
            if (moves && is_menu_key(key)) continue;
            if (a != MenuView && has(MenuView, key) && viewer) continue;
            down[a] = true;
        }
    }
    std::uint32_t b = 0u;
    // Back closes an open model first, and only that as long as it is held.
    static bool back_was_down = false, back_closes = false;
    if (down[MenuBack] && !back_was_down)
        back_closes = g_viewer_open.load(std::memory_order_relaxed) && g_viewer_closes.load(std::memory_order_relaxed);
    back_was_down = down[MenuBack];
    if (down[MenuBack]) b |= back_closes ? kSelect : kCircle;
    if (down[MenuView] && viewer) b |= kSelect;
    if (down[MenuSelect]) b |= kCross;
    if (down[MenuInfo]) b |= kSquare;
    if (down[MenuExtra]) b |= kTriangle;
    if (down[MenuPrev]) b |= kL;
    if (down[MenuNext]) b |= kR;
    if (down[MenuStart]) b |= kStart;
    if (down[MenuMap]) b |= kSelect;
    if (down[MoveForward] || down[DpadUp]) b |= kUp;
    if (down[MoveBack] || down[DpadDown]) b |= kDown;
    if (down[MoveLeft] || down[DpadLeft]) b |= kLeft;
    if (down[MoveRight] || down[DpadRight]) b |= kRight;
    input.buttons |= b;
    vcs::MenuMapperResult result;
    result.no_back_click = true;   // the right button is a key above
    result.took_wheel = g_viewer_takes_wheel.load(std::memory_order_relaxed);
    if (result.took_wheel) g_viewer_wheel.fetch_add(keys.wheel, std::memory_order_relaxed);
    static const bool log = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CONTROLS_LOG"); return v && *v == '1'; }();
    static std::uint32_t last = 0u;
    if (log && b != last) std::fprintf(stderr, "[mhfu] controls: menu buttons 0x%04X%s%s\n", b, viewer ? " (a model to look at)" : "", result.took_wheel ? " (open)" : "");
    last = b;
    return result;
}

// PSPRECOMP_MHFU_KEY_SCRIPT="vblank:Key+Key:vblanks;...": holds PC keys (names
// as in keys.ini) from a vblank for a number of vblanks, through the
// window's real key path (display_window_set_test_keys). For testing the
// layout without touching the real keyboard; needs PSPRECOMP_WINDOW=1.
// "vblank:Click@u,v:0" and "vblank:Hover@u,v:0" are a mouse click or pointer
// move at that vblank, u and v 0..1 across the game picture; "Down@u,v",
// "Up@u,v" and "Move@u,v" drive the edit pointer (the village editor's).
// "vblank:Wheel@n:0" turns the wheel n notches (+ away) where the camera has
// it (the zoom), after the window's wheel reading; on a hunt the item bar gets
// them. "MWheel@n" turns it on a menu, and "MDown@u,v", "MMove@u,v" and
// "MUp@u,v" drag there with the left button.
// "vblank:PadRT:vblanks" holds one gamepad button (PadA, PadLB, PadUp,
// PadR3...), "vblank:PadLS@x,y:vblanks" a stick (PadRS the right one).
struct ScriptedKeys {
    std::uint64_t start, end;
    std::vector<int> keys;
    int pointer{0};  // 1 click, 2 hover, 3 edit down, 4 edit up, 5 edit move, 6 wheel (u notches), 7 the wheel on a menu, 8 to 10 as 3 to 5 on a menu
    float u{}, v{};
    std::uint16_t pad_buttons{};
    bool left_trigger{}, right_trigger{};
    int stick{};     // 1 the pad's left stick at u, v (-1..1, down +), 2 the right one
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
            if (names.rfind("MWheel@", 0) == 0) {
                entry.pointer = 7;
                entry.u = static_cast<float>(std::atoi(names.c_str() + 7));
                out.push_back(entry);
                continue;
            }
            if (names.rfind("MDown@", 0) == 0 || names.rfind("MUp@", 0) == 0 || names.rfind("MMove@", 0) == 0) {
                entry.pointer = names[1] == 'D' ? 8 : names[1] == 'U' ? 9 : 10;
                if (std::sscanf(names.c_str() + names.find('@') + 1, "%f,%f", &entry.u, &entry.v) != 2) continue;
                out.push_back(entry);
                continue;
            }
            if (names.rfind("Down@", 0) == 0 || names.rfind("Up@", 0) == 0 || names.rfind("Move@", 0) == 0) {
                entry.pointer = names[0] == 'D' ? 3 : names[0] == 'U' ? 4 : 5;
                if (std::sscanf(names.c_str() + names.find('@') + 1, "%f,%f", &entry.u, &entry.v) != 2) continue;
                out.push_back(entry);
                continue;
            }
            if (names.rfind("PadLS@", 0) == 0 || names.rfind("PadRS@", 0) == 0) {
                entry.stick = names[3] == 'L' ? 1 : 2;
                if (std::sscanf(names.c_str() + 6, "%f,%f", &entry.u, &entry.v) != 2) continue;
                out.push_back(entry);
                continue;
            }
            if (names.rfind("Pad", 0) == 0) {
                using Pad = vcs::GameplayPad;
                static const std::pair<const char *, std::uint16_t> buttons[] = {
                    {"padup", Pad::kUp}, {"paddown", Pad::kDown}, {"padleft", Pad::kLeft}, {"padright", Pad::kRight},
                    {"padstart", Pad::kStart}, {"padback", Pad::kBack}, {"padl3", Pad::kL3}, {"padr3", Pad::kR3},
                    {"padlb", Pad::kLB}, {"padrb", Pad::kRB}, {"pada", Pad::kA}, {"padb", Pad::kB}, {"padx", Pad::kX},
                    {"pady", Pad::kY}};
                const std::string button = lower_trimmed(names);
                for (const auto &[name, bit] : buttons) if (button == name) entry.pad_buttons = bit;
                entry.left_trigger = button == "padlt";
                entry.right_trigger = button == "padrt";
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
    vcs::GameplayPad pad;
    for (const ScriptedKeys &entry : script) {
        const bool on = vblank >= entry.start && vblank < entry.end;
        if (entry.stick != 0 || entry.pad_buttons != 0u || entry.left_trigger || entry.right_trigger) {
            pad.connected = true;
            if (!on) continue;
            pad.buttons = static_cast<std::uint16_t>(pad.buttons | entry.pad_buttons);
            if (entry.left_trigger) pad.left_trigger = 255u;
            if (entry.right_trigger) pad.right_trigger = 255u;
            const int x = static_cast<int>(entry.u * 127.0f), y = static_cast<int>(entry.v * 127.0f);
            if (entry.stick == 1) { pad.left_x = x; pad.left_y = y; }
            if (entry.stick == 2) { pad.right_x = x; pad.right_y = y; }
            continue;
        }
        if (entry.pointer != 0) {
            if (vblank == entry.start) {
                static const char *const kinds[] = {"", "click", "hover", "edit down", "edit up", "edit move", "wheel", "menu wheel", "menu down", "menu up", "menu move"};
                std::fprintf(stderr, "[mhfu] key script: %s at %.3f,%.3f, vblank %llu\n", kinds[entry.pointer], entry.u, entry.v,
                             static_cast<unsigned long long>(vblank));
                if (entry.pointer == 6) {
                    if (g_wheel_zoom.load(std::memory_order_relaxed)) g_wheel_notches.fetch_add(static_cast<int>(entry.u), std::memory_order_relaxed);
                    else g_script_wheel.fetch_add(static_cast<int>(entry.u), std::memory_order_relaxed);
                } else if (entry.pointer == 7)
                    vcs::display_window_test_wheel(static_cast<int>(entry.u));
                else if (entry.pointer >= 8)
                    vcs::display_window_test_menu_drag(entry.u, entry.v, entry.pointer == 8 ? 1 : entry.pointer == 9 ? -1 : 0);
                else if (entry.pointer <= 2)
                    vcs::display_window_test_pointer(entry.u, entry.v, entry.pointer == 1);
                else
                    vcs::display_window_test_edit_pointer(entry.u, entry.v, entry.pointer == 3 ? 1 : entry.pointer == 4 ? -1 : 0);
            }
            continue;
        }
        if (vblank >= entry.start && vblank < entry.end) held.insert(held.end(), entry.keys.begin(), entry.keys.end());
    }
    if (pad.connected) vcs::display_window_set_test_pad(pad);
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
void modern_controls_set_wheel_zoom(bool on) { g_wheel_zoom.store(on, std::memory_order_relaxed); }
int modern_controls_take_item_steps() { return g_item_steps.exchange(0, std::memory_order_relaxed); }
int modern_controls_take_quick_key() { return g_quick_key.exchange(-1, std::memory_order_relaxed); }
bool modern_controls_take_acted() { return g_acted.exchange(false, std::memory_order_relaxed); }
void modern_controls_tap_square() { g_square_taps.fetch_add(1, std::memory_order_relaxed); }
int modern_controls_take_wheel() { return g_wheel_notches.exchange(0, std::memory_order_relaxed); }

void modern_controls_set_bowgun_drawn(bool drawn) { g_bowgun_drawn.store(drawn, std::memory_order_relaxed); }

void modern_controls_set_ranged_ready(bool ready) { g_ranged_ready.store(ready, std::memory_order_relaxed); }

void modern_controls_set_weapon_drawn(bool drawn) { g_weapon_drawn.store(drawn, std::memory_order_relaxed); }
void modern_controls_capture_keys(bool captured) { g_keys_captured.store(captured, std::memory_order_relaxed); }
bool modern_controls_vk_down(int vk) {
    return vk > 0 && vk < 255 && g_vk_down[static_cast<std::size_t>(vk)].load(std::memory_order_relaxed);
}

bool modern_controls_aiming() { return g_enabled && g_aiming.load(std::memory_order_relaxed); }

bool modern_controls_aim_held() { return g_enabled && g_aim_held.load(std::memory_order_relaxed); }

void modern_controls_add_aim(float yaw, float pitch) {
    g_aim_yaw += yaw * g_aim_speed;
    g_aim_pitch += pitch * g_aim_speed;
}
void modern_controls_take_aim(float &yaw, float &pitch) {
    yaw = std::exchange(g_aim_yaw, 0.0f);
    pitch = std::exchange(g_aim_pitch, 0.0f);
}
bool modern_controls_aim_to_view() { return g_face_camera; }
// PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0: as with the ini's line off (a control).
bool modern_controls_attacks_to_view() {
    static const bool off = [] { const char *e = std::getenv("PSPRECOMP_MHFU_ATTACKS_TO_VIEW"); return e != nullptr && *e == '0'; }();
    return g_enabled && !off && g_attacks_to_view && g_keys_fight.load(std::memory_order_relaxed) && !vcs::display_window_pad_in_use();
}
void modern_controls_set_ranged_drawn(bool drawn) { g_ranged_drawn.store(drawn, std::memory_order_relaxed); }
bool modern_controls_ranged_drawn() { return g_ranged_drawn.load(std::memory_order_relaxed); }
float modern_controls_mouse_speed() { return g_mouse_speed; }
// PSPRECOMP_MHFU_CAMERA_FOV=degrees (0: the game's own), over the ini's.
float modern_controls_camera_fov() {
    static const float forced = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_FOV"); return e != nullptr ? std::strtof(e, nullptr) : -1.0f; }();
    if (!g_enabled) return 0.0f;
    return forced >= 0.0f ? (forced < 1.0f ? 0.0f : std::clamp(forced, 50.0f, 75.0f)) : g_camera_fov;
}
// PSPRECOMP_MHFU_CAMERA_DISTANCE=factor and PSPRECOMP_MHFU_CAMERA_SPRINT=0, over the ini's.
float modern_controls_camera_distance() {
    static const float forced = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_DISTANCE"); return e != nullptr ? std::strtof(e, nullptr) : 0.0f; }();
    return forced > 0.0f ? std::clamp(forced, 0.5f, 1.4f) : g_camera_distance;
}
bool modern_controls_camera_sprint() {
    static const bool off = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_SPRINT"); return e != nullptr && *e == '0'; }();
    return !off && g_camera_sprint;
}
// PSPRECOMP_MHFU_MOUSE_SMOOTH=1: the eased view of before 2026-12-25 (a control).
bool modern_controls_smooth_camera() { return g_enabled && g_smooth_camera; }
bool modern_controls_fade_in_way() {
    static const int forced = [] { const char *e = std::getenv("PSPRECOMP_MHFU_FADE"); return e == nullptr || *e == 0 ? -1 : *e == '0' ? 0 : 1; }();
    return g_enabled && (forced >= 0 ? forced != 0 : g_fade_in_way);
}
bool modern_controls_mouse_smooth() {
    static const bool forced = [] { const char *e = std::getenv("PSPRECOMP_MHFU_MOUSE_SMOOTH"); return e != nullptr && *e == '1'; }();
    return forced || g_mouse_smooth;
}
bool modern_controls_camera_swing() {
    return g_swing == Swing::On || (g_swing == Swing::Pad && vcs::display_window_pad_in_use());
}

void modern_controls_set_viewer(bool there, bool open, bool closes, bool wheel) {
    g_viewer_takes_wheel.store(wheel, std::memory_order_relaxed);
    g_viewer_there.store(there, std::memory_order_relaxed);
    g_viewer_closes.store(closes, std::memory_order_relaxed);
    if (g_viewer_open.exchange(open, std::memory_order_relaxed) != open) g_viewer_wheel.store(0, std::memory_order_relaxed);
}
int modern_controls_take_viewer_wheel() { return g_viewer_wheel.exchange(0, std::memory_order_relaxed); }

int modern_controls_key(PspButton button, KeyPlace place) {
    // The one to show: the first, but a mouse's side button only if there is no other.
    const auto first = [](Action a) {
        for (const int key : g_keys[a]) if (key != kSideButton1 && key != kSideButton2) return key;
        return g_keys[a].empty() ? 0 : g_keys[a].front();
    };
    const bool hunt = g_on_hunt.load(std::memory_order_relaxed);
    if (place == KeyPlace::Now) place = g_field.load(std::memory_order_relaxed) && !g_menu_open.load(std::memory_order_relaxed) ? KeyPlace::Field : KeyPlace::Menu;
    if (place == KeyPlace::Field) place = hunt ? KeyPlace::Hunt : KeyPlace::Town;
    const auto four = [&](Action up, Action down, Action left, Action right) {
        if (first(up) == kArrowUp && first(down) == kArrowDown && first(left) == kArrowLeft && first(right) == kArrowRight) return kArrowKeys;
        if (first(up) == 'W' && first(down) == 'S' && first(left) == 'A' && first(right) == 'D') return kWasdKeys;
        return 0;
    };
    if (button == PspButton::Stick) return place == KeyPlace::Menu ? 0 : four(MoveForward, MoveBack, MoveLeft, MoveRight);
    if (button == PspButton::Dpad) return four(DpadUp, DpadDown, DpadLeft, DpadRight);
    if (place == KeyPlace::Menu) {
        if (!g_menu_keys) return 0;
        const bool viewer = g_viewer_there.load(std::memory_order_relaxed);
        // As map_menu_keys has it: not the photo key, and where there is a model to
        // look at its key does only that.
        const auto works = [&](Action a) {
            int side = 0;
            for (const int key : g_keys[a]) {
                if (key == vcs::display_window_reserved_key()) continue;
                if (viewer && a != MenuView && std::find(g_keys[MenuView].begin(), g_keys[MenuView].end(), key) != g_keys[MenuView].end()) continue;
                if (key != kSideButton1 && key != kSideButton2) return key;
                if (side == 0) side = key;
            }
            return side;
        };
        switch (button) {
        case PspButton::Cross: return works(MenuSelect);
        case PspButton::Circle: return works(MenuBack);
        case PspButton::Square: return works(MenuInfo);
        case PspButton::Triangle: return works(MenuExtra);
        case PspButton::L: return works(MenuPrev);
        case PspButton::R: return works(MenuNext);
        case PspButton::Start: return works(MenuStart);
        case PspButton::Select: {
            const int view = viewer ? works(MenuView) : 0;
            return view != 0 ? view : works(MenuMap);
        }
        default: return 0;
        }
    }
    const bool gun = g_bowgun_drawn.load(std::memory_order_relaxed);
    switch (button) {
    case PspButton::Cross: return first(place == KeyPlace::Town ? Interact : Roll);
    case PspButton::Circle: return first(place == KeyPlace::Town ? Attack2 : gun ? Attack : Interact);
    case PspButton::Square: return first(place == KeyPlace::Town ? Interact : UseItem);
    case PspButton::Triangle: return first(place == KeyPlace::Hunt && gun ? Attack2 : Attack);
    case PspButton::L: return first(Recenter);
    case PspButton::R: return first(place == KeyPlace::Town ? Sprint : Special);
    case PspButton::Start: return first(Menu);
    case PspButton::Select: return first(Map);
    case PspButton::NextItem: return first(ItemNext);
    case PspButton::PreviousItem: return first(ItemPrev);
    case PspButton::ItemBar: return first(ItemNext) == kWheelDown && first(ItemPrev) == kWheelUp ? kWheelBoth : first(ItemNext);
    default: return 0;
    }
}

void install_modern_controls() {
    const char *mode = std::getenv("PSPRECOMP_MHFU_CONTROLS");
    if (mode != nullptr && std::strcmp(mode, "psp") == 0) {
        std::fprintf(stderr, "[mhfu] controls: PSP layout (PSPRECOMP_MHFU_CONTROLS=psp)\n");
        return;
    }
    load_keys();
    vcs::display_window_set_gameplay_mapper(&map_keys, true);
    // PSPRECOMP_MHFU_MENU_KEYS=0: the window's own menu keys, as before 2026-12-25 (a control).
    if (const char *e = std::getenv("PSPRECOMP_MHFU_MENU_KEYS"); e == nullptr || *e != '0') {
        vcs::display_window_set_menu_mapper(&map_menu_keys);
        g_menu_keys = true;
    }
    g_enabled = true;
}

void modern_controls_test_keys() { run_key_script(g_vblank.fetch_add(1u, std::memory_order_relaxed) + 1u); }

void modern_controls_vblank(bool field, float pitch) {
    if (!g_enabled) return;
    modern_controls_test_keys();
    g_field.store(field, std::memory_order_relaxed);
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
