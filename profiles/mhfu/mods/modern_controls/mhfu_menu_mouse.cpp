// The pointer in the game's own menus (mhfu_menu_mouse.hpp).
//
// The shared navigator (host_run_click_navigator) looks for the highlight in
// the picture and steps the D-pad towards the pointer, a sixth of a second a
// row. Most of MHFU's lists are drawn by one function, though, which is told
// where the window is, how far apart its rows are and which one the bar is on:
//   0x0882F580(sprites, window, title, cursor, ...)   81 callers
//     window: +0 x, +2 y, +4 w, +6 h, +0x10 row step, +0x12 rows, +0x14 the rows'
//     texts (u16, ended by 0xFFFF) or 0, +0x18 the bar's colour (grey: another
//     menu is open over this one), +0x1C bar x, +0x1E y, +0x20 w, +0x22 h
// So the row under the pointer is known without looking, and the presses go in
// where the game has just read its pad: one row a frame, checked against the
// cursor each time. That is the start of the next call in its main loop
// (0x08890BBC, called from 0x0888FD68): the reading itself (0x08868F50) stops
// half way for the system's own call, so a hook on it comes back too early.
// The shops' first menu (Buy, Sell...) is an arrow beside dark slabs. The slabs
// are 0x08830FAC(sprites, x, y, w, h); lobby_task moves the arrows of 19 menus
// by 0x09A7BF60(object, cursor, rows). As many slabs in a column as that has
// rows are the menu.
// The language screen draws no bar at all: demo_task's 0x09A60A28(task) draws
// it, with the choice at task + 44, which is written directly.
// What neither knows is still the navigator's.

#include "mhfu_menu_mouse.hpp"

#include "mhfu_model_viewer.hpp"
#include "mhfu_mods.hpp"
#include "mhfu_overlays.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kAfterPad = 0x08890BBCu, kAfterPadReturn = 0x0888FD70u;
constexpr std::uint32_t kDown = 0x08A62D88u, kPressed = 0x08A62D8Cu, kMoves = 0x08A62D94u;   // held; new; new and repeating
constexpr std::uint32_t kWindow = 0x0882F580u;
constexpr std::uint32_t kAskPad = 0x0884FB6Cu;   // (GameSys): what the menus call for the buttons
constexpr std::uint32_t kQuantityAsks = 0x09A7F628u;   // lobby_task's "How many" (0x09A7F600), where it asks
constexpr std::uint32_t kSlab = 0x08830FACu, kArrow = 0x09A7BF60u;
constexpr std::uint32_t kLanguages = 0x09A60A28u, kLanguagesListening = 0x09A60824u, kLanguageChoice = 0x2Cu, kLanguageStep = 0x1Cu;
constexpr std::uint32_t kPadUp = 0x10u, kPadDown = 0x40u, kPadLeft = 0x80u, kPadRight = 0x20u, kCross = 0x4000u, kPageTurns = 0x3A0u;   // left, right, L, R
constexpr std::uint32_t kGreyBar = 0x80808080u;
constexpr std::uint64_t kFresh = 3u;   // frames a drawn window counts as there

Runtime *g_runtime = nullptr;
Runtime::RecompiledFunction g_after_pad = nullptr, g_ask_pad = nullptr, g_window = nullptr, g_slab = nullptr, g_arrow = nullptr, g_languages = nullptr;
std::uint64_t g_frame = 0u;
std::vector<MenuWindow> g_drawing, g_drawn;   // this frame's windows so far, and the last frame's that had any
std::uint64_t g_drawn_at = 0u;
std::vector<MenuWindow> g_slabs;   // this frame's
int g_arrow_row = -1, g_arrow_rows = 0;
std::uint32_t g_asking = 0u, g_reader = 0u;   // who asked for the buttons: this frame so far, and in the last
ListSense g_sense;
RowWalk g_walk;
MenuWindow g_walked;
std::uint32_t g_press = 0u, g_language_task = 0u, g_language_step = 0u;
std::uint64_t g_language_at = 0u, g_pressed_at = 0u, g_quantity_at = 0u;

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }
bool log_on() {
    static const bool on = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
    return on;
}

const MenuWindow *walked_list() {
    if (g_frame - g_drawn_at > kFresh) return nullptr;
    for (auto w = g_drawn.rbegin(); w != g_drawn.rend(); ++w)
        if (w->cursor >= 0 && w->same_place(g_walked)) return &*w;
    return nullptr;
}

void pad_was_read(GuestMemory &m) {
    ++g_frame;
    model_viewer_frame(m);
    if (g_arrow_rows > 0) {   // it listened: over whatever else is drawn
        if (MenuWindow menu; menu_of_slabs(g_slabs, g_arrow_row, g_arrow_rows, menu)) g_drawing.push_back(menu);
        g_arrow_rows = 0;
    }
    g_slabs.clear();
    if (!g_drawing.empty()) {
        g_drawn.swap(g_drawing);
        g_drawing.clear();
        g_drawn_at = g_frame;
        for (const MenuWindow &w : g_drawn) if (w.cursor >= 0) g_sense.drawn(w, g_asking, g_frame);
    }
    g_reader = g_asking;
    g_asking = 0u;
    if (((m.load32(kMoves) | g_press) & kPageTurns) != 0u) g_sense.page_turned();   // by the keys, or a click on an arrow
    // A choice by the keys tells whose the list is, as a click does.
    if ((m.load32(kPressed) & kCross) != 0u && g_frame - g_drawn_at <= kFresh)
        for (auto w = g_drawn.rbegin(); w != g_drawn.rend(); ++w)
            if (w->cursor >= 0) {
                g_sense.taken(*w, g_reader);
                break;
            }
    if (g_language_task != 0u && g_frame - g_language_at > kFresh) {   // it no longer listens
        std::fprintf(stderr, "[menu-mouse] the language screen went with choice %u\n", m.load32(g_language_task + kLanguageChoice));
        g_language_task = 0u;
    }
    std::uint32_t press = g_press;
    g_press = 0u;
    if (g_walk.active()) {
        if (const MenuWindow *list = walked_list(); list == nullptr) g_walk.stop();
        else {
            const RowWalk::Press next = g_walk.next(list->cursor);
            if (next == RowWalk::Press::Confirm) g_sense.taken(*list, g_reader);
            if (!g_walk.active() && g_walk.refused()) g_sense.refused(*list, g_reader, g_walk.refused_first());
            if (!g_walk.active() && g_walk.rows_found() > 0) g_sense.has_rows(*list, g_walk.rows_found());
            switch (next) {
            case RowWalk::Press::Up: press |= kPadUp; break;
            case RowWalk::Press::Down: press |= kPadDown; break;
            case RowWalk::Press::Confirm: press |= kCross; break;
            case RowWalk::Press::None: break;
            }
        }
        if (log_on() && !g_walk.active()) {
            const MenuWindow *list = walked_list();
            std::fprintf(stderr, "[menu-mouse] frame %llu: stops at row %d%s\n", static_cast<unsigned long long>(g_frame), list != nullptr ? list->cursor : -1,
                         (press & kCross) != 0u ? ", taken" : "");
        }
    }
    if (press == 0u) return;
    g_pressed_at = g_frame;
    m.store32(kPressed, m.load32(kPressed) | press);
    m.store32(kMoves, m.load32(kMoves) | press);
    if ((press & kCross) != 0u) m.store32(kDown, m.load32(kDown) | kCross);   // let go again by the next reading
}
void after_pad_hook(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[31] == kAfterPadReturn) pad_was_read(rt.memory());
    g_after_pad(rt, ctx);
}

void window_hook(Runtime &rt, AllegrexContext &ctx) {
    const std::uint32_t at = ctx.gpr[5];
    if (in_ram(at) && g_drawing.size() < 64u) {
        const GuestMemory &m = rt.memory();
        const auto number = [&](std::uint32_t offset) { return static_cast<int>(static_cast<std::int16_t>(m.load16(at + offset))); };
        MenuWindow w;
        w.x = number(0u), w.y = number(2u), w.w = number(4u), w.h = number(6u);
        w.step = number(0x10u), w.rows = number(0x12u);
        w.bar_x = number(0x1Cu), w.bar_y = number(0x1Eu), w.bar_w = number(0x20u), w.bar_h = number(0x22u);
        if (const std::uint32_t texts = m.load32(at + 0x14u); in_ram(texts)) {
            int rows = 0;
            while (rows < w.rows && rows < 64 && m.load16(texts + static_cast<std::uint32_t>(rows) * 2u) != 0xFFFFu) ++rows;
            w.rows = rows;
        }
        const auto cursor = static_cast<std::int32_t>(ctx.gpr[7]);
        const std::uint32_t colour = m.load32(at + 0x18u);
        w.grey = colour == kGreyBar;
        if (!w.grey && cursor >= 0 && cursor < w.rows && w.step > 0 && w.bar_w > 0) w.cursor = cursor;
        if (static std::vector<std::uint32_t> seen; log_on() && std::find(seen.begin(), seen.end(), colour) == seen.end()) {
            seen.push_back(colour);
            std::fprintf(stderr, "[menu-mouse] a bar of colour 0x%08X\n", colour);
        }
        g_drawing.push_back(w);
    }
    g_window(rt, ctx);
}

void ask_pad_hook(Runtime &rt, AllegrexContext &ctx) {
    g_asking += ctx.gpr[31] * 0x9E3779B1u;
    if (ctx.gpr[31] == kQuantityAsks && std::strstr(resident_overlay(0), "lobby_task") != nullptr) g_quantity_at = g_frame;
    g_ask_pad(rt, ctx);
}

void slab_hook(Runtime &rt, AllegrexContext &ctx) {
    if (g_slabs.size() < 64u) {
        MenuWindow s;
        s.x = static_cast<std::int16_t>(ctx.gpr[5]), s.y = static_cast<std::int16_t>(ctx.gpr[6]);
        s.w = static_cast<std::int16_t>(ctx.gpr[7]), s.h = static_cast<std::int16_t>(ctx.gpr[8]);
        g_slabs.push_back(s);
    }
    g_slab(rt, ctx);
}

void arrow_hook(Runtime &rt, AllegrexContext &ctx) {
    g_arrow_row = static_cast<std::int32_t>(ctx.gpr[5]);
    g_arrow_rows = static_cast<std::int32_t>(ctx.gpr[6]);
    g_arrow(rt, ctx);
}

void languages_hook(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[31] == kLanguagesListening) {
        g_language_task = ctx.gpr[4];
        g_language_step = rt.memory().load32(g_language_task + kLanguageStep);
        g_language_at = g_frame;
    }
    g_languages(rt, ctx);
}

// ENGLISH to ITALIANO: five words 40 apart, the first one's middle at y 54.
bool language_pointer(GuestMemory &m, float x, float y, bool click) {
    if (g_language_task == 0u || g_frame - g_language_at > kFresh || std::strstr(resident_overlay(0), "demo_task") == nullptr) return false;
    // Taken: it reads the choice again when it has faded out.
    if (menu_mouse_choosing() || m.load32(g_language_task + kLanguageStep) != g_language_step) return true;
    MenuWindow words;
    words.bar_x = 180, words.bar_y = 44, words.bar_w = 125, words.bar_h = 20, words.step = 40, words.rows = 5;
    if (const int row = menu_row_at(words, x, y); row >= 0) {
        m.store32(g_language_task + kLanguageChoice, static_cast<std::uint32_t>(row));
        if (click) menu_mouse_press(kCross);
        if (click || log_on()) std::fprintf(stderr, "[menu-mouse] language %d%s\n", row, click ? ", taken" : "");
    }
    return true;
}

// The shops' "How many": its arrows, and its window to take the number.
bool quantity_pointer(float x, float y, bool click) {
    if (g_quantity_at == 0u || g_frame - g_quantity_at > 1u) return false;
    if (!click || menu_mouse_choosing()) return true;
    const QuantityPart part = quantity_part_at(x, y);
    if (part != QuantityPart::None) menu_mouse_press(part == QuantityPart::More ? kPadUp : part == QuantityPart::Fewer ? kPadDown : kCross);
    if (log_on()) std::fprintf(stderr, "[menu-mouse] frame %llu: how many: %s\n", static_cast<unsigned long long>(g_frame),
                               part == QuantityPart::More ? "more" : part == QuantityPart::Fewer ? "fewer" : part == QuantityPart::Take ? "taken" : "nothing there");
    return true;
}

bool list_pointer(float x, float y, bool click) {
    if (g_frame - g_drawn_at > kFresh) return false;
    bool inside = false, live = false;   // in some window; a list listens
    int arrow = 0;
    for (auto w = g_drawn.rbegin(); w != g_drawn.rend(); ++w) {
        const int row = w->cursor >= 0 ? menu_row_at(*w, x, y) : -1;
        if (row < 0) {
            if (w->cursor >= 0 && g_sense.listens(*w, g_reader)) {
                live = true;
                if (!inside && arrow == 0) arrow = menu_arrow_at(*w, x, y);
            }
            if (!inside && w->holds(x, y) && !w->grey) inside = true;   // it covers what is under it
            continue;
        }
        if (inside) {
            live = live || g_sense.listens(*w, g_reader);
            break;
        }
        const bool waits = !g_sense.listens(*w, g_reader);
        if (log_on()) std::fprintf(stderr, "[menu-mouse] frame %llu: %s row %d of %d, at %d%s\n", static_cast<unsigned long long>(g_frame), click ? "click" : "hover", row, w->rows, w->cursor, waits ? " (it waits)" : "");
        // Behind a question, or a blank row: nothing. A click there would answer the question.
        if (waits || !g_sense.has_row(*w, row) || (g_walk.confirming() && !click)) return true;
        if (g_walk.active() && !g_walked.same_place(*w)) g_walk.stop();
        g_walked = *w;
        // With a model open a click on another row goes there; the next takes it.
        g_walk.start(row, click && !(model_viewer_stays() && row != w->cursor));
        return true;
    }
    for (const MenuWindow &w : g_drawn)
        if (w.grey && !inside && w.holds(x, y)) return true;   // not for the menu that is open over it
    // Beside the rows of a list that listens only the page arrows mean
    // something. The navigator would step the bar towards a pointer there, turn
    // pages, and take a row for a click.
    if (click && live && arrow != 0) {
        menu_mouse_press(arrow < 0 ? kPadLeft : kPadRight);
        if (log_on()) std::fprintf(stderr, "[menu-mouse] frame %llu: page arrow %d\n", static_cast<unsigned long long>(g_frame), arrow);
    }
    return live;
}

// What a shop or the smithy says about a piece (their list is at 0x40 of the shop
// that mhfu_model_viewer.cpp tells of; its byte 0x22: 0 the list, 1 the piece beside
// the one worn, 2 the skills). Left and right turn both halves' pages. The byte
// before it is 8 while "OK?" is asked over the page: that is still the navigator's.
// The smithy's own grid, ten by ten, to improve a piece or put decorations on and off:
// the page at 0x7A of the shop, the square at 0x7C, both as one number at 0x80.
bool shop_info_pointer(GuestMemory &m, float x, float y, bool click) {
    if (std::strstr(resident_overlay(0), "lobby_task") == nullptr) return false;
    const std::uint32_t shop = m.load32(0x09B22E70u);
    if (!in_ram(shop) || (m.load32(shop) != 0xAu && m.load32(shop) != 0xBu)) return false;
    const std::uint8_t shows = m.load8(shop + 0x62u), tab = m.load8(shop + 0x61u);
    const bool smithy = m.load32(shop) == 0xBu, grid = smithy && m.load8(shop + 0x69u) == 4u, jewels = m.load8(shop + 0x63u) == 3u;
    if (grid && tab == 6u && shows == 0u) {
        if (!click && menu_mouse_choosing()) return true;   // the piece just clicked, not the one the pointer slides onto
        const int column = static_cast<int>(std::floor((x - 242.0f) / 22.1f)), row = static_cast<int>(std::floor((y - 31.0f) / 20.0f));
        if (y >= 2.0f && y < 22.0f) {
            if (click && x >= 268.0f && x < 310.0f) menu_mouse_press(0x100u);
            if (click && x >= 346.0f && x < 388.0f) menu_mouse_press(0x200u);
        } else if (column >= 0 && column <= 9 && row >= 0 && row <= 9) {
            const std::uint32_t at = static_cast<std::uint32_t>(row * 10 + column), page = m.load16(shop + 0x7Au);
            if (page > 9u) return false;
            m.store32(shop + 0x7Cu, at);
            m.store32(shop + 0x80u, page * 100u + at);
            if (click) menu_mouse_press(kCross);
            if (log_on() && click) std::fprintf(stderr, "[menu-mouse] frame %llu: piece %u\n", static_cast<unsigned long long>(g_frame), page * 100u + at);
        }
        return true;
    }
    if (shows != 1u && shows != 2u) return false;
    // 6 a list or a grid, 4 and 7 the smithy's other lists, 10 and 14 which decoration to put on or take off.
    const bool lists = tab == 6u || (smithy && (tab == 4u || (tab == 7u && m.load32(shop + 0x88u) != 0u) || (jewels && (tab == 10u || tab == 14u))));
    if (!lists) return false;
    // One piece from a grid stands lower than the two of a list; the skills' arrows are at the top corners.
    const bool on_line = shows == 2u ? y >= 26.0f && y < 48.0f : grid ? y >= 195.0f && y < 217.0f : (y >= 119.0f && y < 141.0f) || (y >= 239.0f && y < 261.0f);
    const bool back = shows == 2u ? x >= 222.0f && x < 250.0f : x >= 388.0f && x < 420.0f, on = shows == 2u ? x >= 455.0f : x >= 440.0f && x < 470.0f;
    const std::uint32_t turn = !on_line ? 0u : back ? kPadLeft : on ? kPadRight : 0u;
    if (click && turn != 0u) {
        menu_mouse_press(turn);
        if (log_on()) std::fprintf(stderr, "[menu-mouse] frame %llu: info page %s\n", static_cast<unsigned long long>(g_frame), turn == kPadLeft ? "back" : "on");
    }
    return true;
}

}  // namespace

std::uint64_t menu_mouse_frame() { return g_frame; }
void menu_mouse_press(std::uint32_t buttons) { g_press |= buttons; }
bool menu_mouse_list_waits() {
    if (g_runtime == nullptr || g_frame - g_drawn_at > kFresh) return false;
    bool waits = false;
    for (const MenuWindow &w : g_drawn) {
        if (w.cursor < 0) continue;
        if (g_sense.listens(w, g_reader)) return false;
        waits = true;
    }
    return waits;
}
bool menu_mouse_choosing() { return g_press != 0u || (g_pressed_at != 0u && g_frame - g_pressed_at < 2u); }

bool menu_mouse_pointer(GuestMemory &memory, float x, float y, bool click) {
    if (g_runtime == nullptr) return false;
    if (model_viewer_pointer(x, y, click)) return true;
    return language_pointer(memory, x, y, click) || mods_menu_pointer(memory, x, y, click) || quantity_pointer(x, y, click) || list_pointer(x, y, click) || shop_info_pointer(memory, x, y, click);
}

void install_menu_mouse(Runtime &rt) {
    // PSPRECOMP_MHFU_MENU_MOUSE=0: the navigator does all of it, as before 2026-12-25 (a control).
    if (const char *e = std::getenv("PSPRECOMP_MHFU_MENU_MOUSE"); e != nullptr && *e == '0') return;
    g_after_pad = rt.function_at(kAfterPad);
    g_window = rt.function_at(kWindow);
    if (g_after_pad == nullptr || g_window == nullptr) {
        std::fprintf(stderr, "[mhfu] menu mouse: the game's functions were not found\n");
        return;
    }
    g_runtime = &rt;
    rt.register_function(kAfterPad, &after_pad_hook, "mhfu_after_pad_hook");
    rt.set_guest_hook(kAfterPad, true);
    rt.register_function(kWindow, &window_hook, "mhfu_window_hook");
    rt.set_guest_hook(kWindow, true);
    g_ask_pad = rt.function_at(kAskPad);
    if (g_ask_pad != nullptr) {
        rt.register_function(kAskPad, &ask_pad_hook, "mhfu_ask_pad_hook");
        rt.set_guest_hook(kAskPad, true);
    }
    g_slab = rt.function_at(kSlab);
    if (g_slab == nullptr) return;
    rt.register_function(kSlab, &slab_hook, "mhfu_slab_hook");
    rt.set_guest_hook(kSlab, true);
}

void menu_mouse_overlay_loaded(GuestMemory &memory) {
    if (g_runtime == nullptr) return;
    if (std::strstr(resident_overlay(0), "lobby_task") != nullptr) {
        const Runtime::RecompiledFunction now = g_runtime->function_at(kArrow);
        // Its start, and the look at Up (0x09A7BF90).
        if (now == nullptr || now == &arrow_hook || memory.load32(kArrow) != 0x27BDFFF0u || memory.load32(0x09A7BF90u) != 0x30620010u) return;
        g_arrow = now;
        g_runtime->register_function(kArrow, &arrow_hook, "mhfu_arrow_hook");
        g_runtime->set_guest_hook(kArrow, true);
        return;
    }
    if (std::strstr(resident_overlay(0), "demo_task") == nullptr) return;
    const Runtime::RecompiledFunction now = g_runtime->function_at(kLanguages);
    // Its start, and the choice's wrap at five (0x09A608BC).
    if (now == nullptr || now == &languages_hook || memory.load32(kLanguages) != 0x27BDFF10u || memory.load32(0x09A608BCu) != 0x28610005u) return;
    g_languages = now;
    g_language_task = 0u;
    g_runtime->register_function(kLanguages, &languages_hook, "mhfu_languages_hook");
    g_runtime->set_guest_hook(kLanguages, true);
}

}  // namespace mhfu
