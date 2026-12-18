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
//   WASD move (Left Alt walks)    Mouse 1  main attack (triangle; hold to charge)
//   Space roll / confirm (cross)  Mouse 2  guard, charge or aim (R)
//   (a drawn bowgun swaps them: Mouse 1 fires (circle), E reloads (triangle))
//   E second attack (circle)      Mouse 3  camera behind the hunter (L)
//   F interact                    Q, wheel down  next item (L + circle)
//   R use item (square)           wheel up       previous item (L + square)
//   Tab map (SELECT)              Esc menu (START)
//   arrows: the D-pad, for menus that use it
// F presses square in the village and the halls (talk, doors, bed) and circle
// on a hunt (gather, carve, supply box), the game's own action buttons there.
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
    MoveForward, MoveBack, MoveLeft, MoveRight, Walk,
    Attack, Special, Attack2, Roll, Interact, UseItem, ItemNext, ItemPrev,
    Recenter, Map, Menu, DpadUp, DpadDown, DpadLeft, DpadRight,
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
    {"attack", "Mouse1", "main attack, triangle"},
    {"special", "Mouse2", "guard / charge / aim, R"},
    {"attack2", "E, Backspace", "second attack, circle"},
    {"roll", "Space, Enter", "roll / confirm, cross"},
    {"interact", "F", "talk, doors (square) in the village; gather, carve (circle) on a hunt"},
    {"use_item", "R", "use the selected item, square"},
    {"item_next", "Q, WheelDown", "next item on the bar, L + circle"},
    {"item_prev", "WheelUp", "previous item on the bar, L + square"},
    {"recenter", "Mouse3", "camera behind the hunter, L"},
    {"map", "Tab", "map, SELECT"},
    {"menu", "Esc", "menu, START"},
    {"dpad_up", "Up", "D-pad up"},
    {"dpad_down", "Down", "D-pad down"},
    {"dpad_left", "Left", "D-pad left"},
    {"dpad_right", "Right", "D-pad right"},
}};

std::array<std::vector<int>, kActionCount> g_keys;
bool g_enabled = false;
std::atomic<bool> g_on_hunt{false};
std::atomic<bool> g_bowgun_drawn{false};
// Camera tilt steps asked for by the mouse (+ down, - up), taken by the poll.
std::atomic<int> g_tilt_steps{0};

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

void load_keys() {
    for (int a = 0; a < kActionCount; ++a) g_keys[a] = parse_keys(kActions[a].defaults, "the defaults");
    const std::filesystem::path path = keys_file();
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        // First start: write the defaults, so there is a file to edit.
        std::ofstream out(path);
        out << "; MHFU keyboard and mouse controls. Change a line, then restart the game.\n"
               "; Several keys per action: separate them with commas. \"none\" unbinds.\n"
               "; Keys: A-Z 0-9, Space Enter Tab Esc Backspace, Shift LShift RShift Ctrl LCtrl RCtrl\n"
               ";   Alt LAlt RAlt CapsLock, Up Down Left Right, Insert Delete Home End PageUp PageDown,\n"
               ";   F2-F9 F12, Num0-Num9, Comma Period Slash Semicolon Quote LBracket RBracket\n"
               ";   Backslash Minus Equals Grave, Mouse1-Mouse5 (Mouse1 left, Mouse2 right,\n"
               ";   Mouse3 middle), WheelUp WheelDown.\n"
               "; Delete this file to get the defaults back.\n\n";
        for (const ActionInfo &info : kActions) out << info.name << " = " << info.defaults << "    ; " << info.what << "\n";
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

void map_keys(const vcs::GameplayKeys &keys, vcs::HostInputState &input) {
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
    // A wheel notch away from the player counts as WheelUp.
    for (int notch = 0; notch < std::abs(keys.wheel); ++notch) {
        const int wheel_key = keys.wheel > 0 ? kWheelUp : kWheelDown;
        for (const Action a : {ItemNext, ItemPrev})
            if (std::find(g_keys[a].begin(), g_keys[a].end(), wheel_key) != g_keys[a].end())
                queue_tap(a == ItemNext ? (kL | kCircle) : (kL | kSquare));
    }
    if (started(ItemNext)) queue_tap(kL | kCircle);
    if (started(ItemPrev)) queue_tap(kL | kSquare);
    for (int steps = g_tilt_steps.exchange(0, std::memory_order_relaxed); steps != 0; steps += steps > 0 ? -1 : 1)
        queue_tap(steps > 0 ? kDown : kUp);
    was_down = down;

    // Movement: the stick, full or (walking) half way.
    int move_x = (down[MoveRight] ? 1 : 0) - (down[MoveLeft] ? 1 : 0);
    int move_y = (down[MoveBack] ? 1 : 0) - (down[MoveForward] ? 1 : 0);
    const int reach = down[Walk] ? 60 : 127;
    // Diagonals at full length, not 1.4 times it, like a stick.
    const float scale = (move_x != 0 && move_y != 0) ? 0.7071f : 1.0f;
    input.analog_x = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(move_x * reach * scale)), 0, 255));
    input.analog_y = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(std::lround(move_y * reach * scale)), 0, 255));

    std::uint32_t b = 0u;
    // A drawn bowgun fires with circle and reloads with triangle: left click
    // fires and E reloads.
    const bool gun = g_bowgun_drawn.load(std::memory_order_relaxed);
    if (down[Attack]) b |= gun ? kCircle : kTriangle;
    if (down[Special]) b |= kR;
    if (down[Attack2]) b |= gun ? kTriangle : kCircle;
    if (down[Roll]) b |= kCross;
    if (down[UseItem]) b |= kSquare;
    if (down[Interact]) b |= g_on_hunt.load(std::memory_order_relaxed) ? kCircle : kSquare;
    if (down[Recenter]) b |= kL;
    if (down[Map]) b |= kSelect;
    if (down[Menu]) b |= kStart;
    if (down[DpadUp]) b |= kUp;
    if (down[DpadDown]) b |= kDown;
    if (down[DpadLeft]) b |= kLeft;
    if (down[DpadRight]) b |= kRight;

    // The front tap: held for kTapHold, then nothing for kTapGap.
    const std::uint64_t now = g_vblank.load(std::memory_order_relaxed);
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
        std::fprintf(stderr, "[mhfu] controls: buttons 0x%04X stick %u,%u%s\n", b, input.analog_x, input.analog_y,
                     g_on_hunt.load(std::memory_order_relaxed) ? " (hunt)" : "");
    last_buttons = b;
    last_stick = stick;
}

// PSPRECOMP_MHFU_KEY_SCRIPT="vblank:Key+Key:vblanks;...": holds PC keys (names
// as in mhfu_keys.ini) from a vblank for a number of vblanks, through the
// window's real key path (display_window_set_test_keys). For testing the
// layout without touching the real keyboard; needs PSPRECOMP_WINDOW=1.
struct ScriptedKeys {
    std::uint64_t start, end;
    std::vector<int> keys;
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
    for (const ScriptedKeys &entry : script)
        if (vblank >= entry.start && vblank < entry.end) held.insert(held.end(), entry.keys.begin(), entry.keys.end());
    static std::vector<int> last{-1};
    if (held == last) return;
    last = held;
    std::fprintf(stderr, "[mhfu] key script: %zu key(s) held at vblank %llu\n", held.size(),
                 static_cast<unsigned long long>(vblank));
    vcs::display_window_set_test_keys(held);
}

} // namespace

bool modern_controls_enabled() { return g_enabled; }

void modern_controls_set_bowgun_drawn(bool drawn) { g_bowgun_drawn.store(drawn, std::memory_order_relaxed); }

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
    // modern layout applies; elsewhere (title, Game Menu, loading) the menu
    // keys and a free pointer.
    vcs::display_window_set_gameplay(field);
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
