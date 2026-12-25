// MODS in the Game Menu (mhfu_mods.hpp): a line of its own between OPTIONS and
// DOWNLOAD, and a page like OPTIONS' own, drawn by the game's own functions in
// its own letters, with its bar, frame, icons and sounds.
//
// demo_task runs the Game Menu in 0x09A61568(task). task + 28 is its step; in
// step 2 it reads the buttons and moves the cursor, a word at + 1176 of the
// object load32(0x089CC558). In every step it draws the six lines, 32 apart
// from y 70. What the function does with the buttons and the cursor is also in
// Pokee's game/title_menu.hpp (MIT, see THIRD_PARTY.md); the drawing was read
// from demo_task's and option_task's code. The lines are 40 x 20 letters: the
// seventh fits when all stand a little closer.

#include "mhfu_mods.hpp"

#include "mhfu_menu_mouse.hpp"
#include "mhfu_overlays.hpp"
#include "lua/console_lua.hpp"
#include "mod/mod_hooks.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kMenu = 0x09A61568u;                                   // demo_task: one frame of the Game Menu
constexpr std::uint32_t kStep = 28u, kListening = 2u;
constexpr std::uint32_t kHeld = 0x08A62D94u, kPressed = 0x08A62D8Cu;           // moves (they repeat), and choices
constexpr std::uint32_t kGameObject = 0x089CC558u, kCursor = 1176u;
constexpr std::uint32_t kLineText = 0x0889198Cu, kLineReturn = 0x09A61B60u;    // (printer, x, y, edge, colour, text, 2, 2)
constexpr std::uint32_t kBar = 0x08831F3Cu;                                    // (sprites, x, y, w, h, 0, brightness, 64): the green bar
constexpr std::uint32_t kBarFirst = 0x09A61A5Cu, kBarLast = 0x09A61B2Cu;       // where the menu's own calls return to
constexpr std::uint32_t kPrint = 0x088915B0u;                                  // (printer, x, y, colour, format, ...)
constexpr std::uint32_t kPrintIcons = 0x088920A8u;                             // (printer, x, y, format, ...), with ~B01 for a button
constexpr std::uint32_t kLetterSize = 0x08890DE8u, kPrintLayer = 0x08890E08u;  // (printer, w, h), (printer, layer)
constexpr std::uint32_t kFrame = 0x0882DCA0u;                                  // (sprites, x, y, w, h, 255)
constexpr std::uint32_t kSound = 0x08883988u;
constexpr std::uint32_t kPrinter = 0x08A632C8u, kSprites = 0x089CBD0Cu, kSounds = 0x08A62EACu;
constexpr std::uint32_t kSpriteLayer = 1332u;
// demo_sub: the painted words over the pages, each a list by language of the
// letters' places on its sheet, 24 x 24 each, ended by FF FF. The first is "GAME MENU".
constexpr std::uint32_t kPaintedWords = 0x09C1B688u;
constexpr std::uint8_t kPaintedMods[] = {0, 184, 48, 184, 48, 160, 144, 184, 0xFF, 0xFF};   // M O D S
constexpr std::uint32_t kUp = 0x10u, kRight = 0x20u, kDown = 0x40u, kLeft = 0x80u, kStart = 0x8u, kCircle = 0x2000u, kCross = 0x4000u;
constexpr std::uint32_t kWhite = 0u, kGreen = 3u, kGrey = 9u;

constexpr std::uint32_t kFirstRow = 58u, kRowStep = 29u;
constexpr std::uint32_t kPageRow = 66u, kPageStep = 26u;
std::uint32_t row_y(int row) { return kFirstRow + kRowStep * static_cast<std::uint32_t>(row); }

Runtime *g_runtime = nullptr;
Runtime::RecompiledFunction g_menu = nullptr, g_line_text = nullptr, g_bar = nullptr;
bool g_open = false, g_going = false;
std::uint64_t g_listened = 0u;       // the frame the menu last listened (menu_mouse_frame)
std::uint32_t g_task = 0u;           // and its task
int g_at = 0;                        // among the installed ones
std::uint32_t g_words_before = 0u;   // the painted word's list while ours is there

// ---- Memory of our own the game's functions can read: the words' list, then lines of text.
constexpr std::uint32_t kLines = 24u, kLineRoom = 96u, kLinesAt = 128u, kFormatAt = 64u;
std::uint32_t g_memory = 0u, g_line = 0u;
bool memory_ready(Runtime &rt) {
    if (g_memory != 0u) return true;
    g_memory = vcs::mod::mod_alloc(rt, kLinesAt + kLines * kLineRoom);
    if (g_memory == 0u) return false;
    GuestMemory &m = rt.memory();
    for (std::uint32_t language = 0; language < 8u; ++language) m.store32(g_memory + language * 4u, g_memory + 32u);
    for (std::uint32_t i = 0; i < sizeof kPaintedMods; ++i) m.store8(g_memory + 32u + i, kPaintedMods[i]);
    const char format[] = "%s";
    for (std::uint32_t i = 0; i < sizeof format; ++i) m.store8(g_memory + kFormatAt + i, static_cast<std::uint8_t>(format[i]));
    return true;
}
std::uint32_t in_game(GuestMemory &m, const std::string &text) {
    const std::uint32_t at = g_memory + kLinesAt + kLineRoom * (g_line++ % kLines);
    const std::uint32_t size = std::min<std::uint32_t>(static_cast<std::uint32_t>(text.size()), kLineRoom - 1u);
    for (std::uint32_t i = 0; i < size; ++i) m.store8(at + i, static_cast<std::uint8_t>(text[i]));
    m.store8(at + size, 0u);
    return at;
}

void call(Runtime &rt, std::uint32_t function, std::initializer_list<std::uint32_t> args) {
    vcs::GuestCallNow c;
    c.function = function;
    std::copy(args.begin(), args.end(), c.args);
    c.stack_count = 1u;   // the sounds' last argument, 0
    (void)vcs::call_guest_now(rt, c);
}
void sound(Runtime &rt, std::uint32_t group, std::uint32_t which, std::uint32_t kind = 0u) {
    call(rt, kSound, {rt.memory().load32(kSounds), group, which, 0u, 0u, kind, 0u, 0u});
}
void move_sound(Runtime &rt) { sound(rt, 1u, 114u); }
void choose_sound(Runtime &rt) { sound(rt, 1u, 115u, 1u); }
void back_sound(Runtime &rt) { sound(rt, 0u, 20u); }

void print(Runtime &rt, std::uint32_t x, std::uint32_t y, std::uint32_t colour, const std::string &text) {
    call(rt, kPrint, {rt.memory().load32(kPrinter), x, y, colour, g_memory + kFormatAt, in_game(rt.memory(), text)});
}
void bar(Runtime &rt, std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t brightness) {
    const std::uint32_t sprites = rt.memory().load32(kSprites);
    rt.memory().store8(sprites + kSpriteLayer, 9u);
    call(rt, kBar, {sprites, x, y, w, 24u, 0u, brightness, 64u});
}

std::string capitals(std::string s) {
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::vector<int> installed() {
    std::vector<int> out;
    for (std::size_t k = 0; k < mods_now().state.size(); ++k)
        if (mods_now().state[k].installed) out.push_back(static_cast<int>(k));
    return out;
}

// ---- The page ------------------------------------------------------------
void open_page(Runtime &rt) {
    g_open = true;
    g_going = false;
    g_at = 0;
    g_words_before = rt.memory().load32(kPaintedWords);
    rt.memory().store32(kPaintedWords, g_memory);
    std::fprintf(stderr, "[mods] the page is open\n");
}
void close_page(GuestMemory &m) {
    g_open = false;
    if (g_words_before != 0u) m.store32(kPaintedWords, g_words_before);
    std::fprintf(stderr, "[mods] the page is closed\n");
}

void page_buttons(Runtime &rt, std::uint32_t held, std::uint32_t pressed) {
    if (g_going) return;
    const std::vector<int> list = installed();
    const int count = static_cast<int>(list.size());
    if (count > 0 && (held & (kUp | kDown)) != 0u) {
        g_at = (g_at + ((held & kUp) != 0u ? count - 1 : 1)) % count;
        if (count > 1) move_sound(rt);
    } else if (count > 0 && (pressed & (kCross | kStart | kLeft | kRight)) != 0u) {
        const int k = list[static_cast<std::size_t>(g_at)];
        ModState &s = mods_now().state[static_cast<std::size_t>(k)];
        if (s.fixed) return;
        s.wanted = !s.wanted;
        mod_save(k);
        choose_sound(rt);
        std::fprintf(stderr, "[mods] %s %s from the next start\n", mod_list()[static_cast<std::size_t>(k)].id, s.wanted ? "active" : "inactive");
    } else if ((pressed & kCircle) != 0u) {
        back_sound(rt);
        // Nothing is unsaved here, so what changed counts at once.
        if (mods_changed()) g_going = mods_restart();
        if (!g_going) close_page(rt.memory());
    }
}

void draw_page(Runtime &rt) {
    GuestMemory &m = rt.memory();
    const std::uint32_t printer = m.load32(kPrinter);
    call(rt, kPrintLayer, {printer, 0u});
    call(rt, kLetterSize, {printer, 14u, 14u});
    const std::vector<int> list = installed();
    for (std::size_t i = 0; i < list.size(); ++i) {
        const ModInfo &mod = mod_list()[static_cast<std::size_t>(list[i])];
        const bool active = mod_works(mods_now(), list[i]), here = static_cast<int>(i) == g_at;
        const std::uint32_t y = kPageRow + kPageStep * static_cast<std::uint32_t>(i);
        if (here) bar(rt, 22u, y - 5u, 436u, 229u);
        print(rt, 58u, y, kWhite, capitals(mod.name));
        const std::string state = active ? "ACTIVE" : "INACTIVE";
        print(rt, 380u - static_cast<std::uint32_t>(state.size()) * 7u / 2u, y, here ? kWhite : active ? kGreen : kGrey, state);
    }
    std::string note, what = "There are no mods in the mods folder.";
    if (!list.empty()) {
        const std::size_t k = static_cast<std::size_t>(list[static_cast<std::size_t>(g_at)]);
        what = mod_list()[k].what;
        if (mods_now().state[k].fixed) note = "Set by the launcher.";
    }
    if (mods_changed()) note = "The game restarts when you go back.";
    if (g_going) note = "Starting the game again...";
    if (!note.empty()) print(rt, 22u, 154u, kGreen, note);
    print(rt, 344u, 154u, kWhite, " ");   // the icons' line keeps the colour of the last
    call(rt, kPrintIcons, {printer, 344u, 154u, g_memory + kFormatAt, in_game(m, "~B01Change ~B00Back")});
    call(rt, kFrame, {m.load32(kSprites), 16u, 176u, 448u, 88u, 255u});
    // Broken between words, 61 letters to a line of the frame.
    std::string line;
    std::uint32_t y = 190u;
    for (std::size_t at = 0; at < what.size();) {
        const std::size_t end = std::min(what.find(' ', at), what.size());
        const std::string word = what.substr(at, end - at);
        if (!line.empty() && line.size() + 1u + word.size() > 61u) {
            print(rt, 23u, y, kWhite, line);
            y += 16u;
            line = word;
        } else line += (line.empty() ? "" : " ") + word;
        at = end + 1u;
    }
    print(rt, 23u, y, kWhite, line);
}

// ---- The menu ------------------------------------------------------------
void menu_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t object = m.load32(kGameObject);
    if (memory_ready(rt) && object != 0u && m.load32(ctx.gpr[4] + kStep) == kListening) {
        g_listened = menu_mouse_frame();
        g_task = ctx.gpr[4];
        const std::uint32_t held = m.load32(kHeld), pressed = m.load32(kPressed), cursor = m.load32(object + kCursor);
        bool take = g_open;
        if (g_open) page_buttons(rt, held, pressed);
        else if (cursor == kModsLine && (held & (kUp | kDown)) == 0u && (pressed & (kCross | kStart)) != 0u) {
            choose_sound(rt);
            open_page(rt);
            take = true;
        } else {
            const MenuMove move = menu_move(cursor, held);
            if (move.cursor != cursor) m.store32(object + kCursor, move.cursor);
            if (move.pressed != held) m.store32(kHeld, move.pressed);
        }
        if (take) {   // the page's buttons are not the menu's
            m.store32(kHeld, held & ~(kUp | kDown));
            m.store32(kPressed, pressed & ~(kCross | kStart | kCircle));
        }
    }
    g_menu(rt, ctx);
}

void line_text_hook(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[31] == kLineReturn && g_memory != 0u && std::strstr(resident_overlay(0), "demo_task") != nullptr) {
        const std::uint32_t line = (ctx.gpr[6] - 70u) / 32u;
        if (g_open) {
            if (line == 0u) draw_page(rt);
            ctx.pc = ctx.gpr[31];
            return;
        }
        ctx.gpr[6] = row_y(menu_row(line));
        if (line == 0u) {   // ours, once a frame
            GuestMemory &m = rt.memory();
            const bool here = m.load32(m.load32(kGameObject) + kCursor) == kModsLine;
            const std::uint32_t y = row_y(menu_row(kModsLine));
            if (here) bar(rt, 96u, y - 2u, 288u, 192u);
            call(rt, kLineText, {m.load32(kPrinter), 200u, y, here ? 2u : 1u, here ? 0u : 21u, in_game(m, "MODS"), 2u, 2u});
        }
    }
    g_line_text(rt, ctx);
}

void bar_hook(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[31] >= kBarFirst && ctx.gpr[31] <= kBarLast && g_memory != 0u && std::strstr(resident_overlay(0), "demo_task") != nullptr) {
        if (g_open) {
            ctx.pc = ctx.gpr[31];
            return;
        }
        ctx.gpr[6] = row_y(menu_row((ctx.gpr[6] - 68u) / 32u)) - 2u;
    }
    g_bar(rt, ctx);
}

// The code this was read from: the start, the cursor, its last line, the lines' count.
bool as_expected(const GuestMemory &m) {
    return m.load32(kMenu) == 0x27BDFFD0u && m.load32(0x09A61660u) == 0x8C830498u && m.load32(0x09A616E8u) == 0x28420006u && m.load32(0x09A61B64u) == 0x2A430006u;
}

} // namespace

void install_mods_menu(Runtime &rt) {
    if (!mods_have_folder()) return;
    g_line_text = rt.function_at(kLineText);
    g_bar = rt.function_at(kBar);
    if (g_line_text == nullptr || g_bar == nullptr) return;
    g_runtime = &rt;
    vcs::lua_console_on_reset([] {   // a console reset frees mod memory
        if (g_open && g_runtime != nullptr) close_page(g_runtime->memory());
        g_memory = 0u;
    });
}

bool mods_menu_pointer(GuestMemory &memory, float x, float y, bool click) {
    if (g_runtime == nullptr || g_listened == 0u || menu_mouse_frame() - g_listened > 3u || std::strstr(resident_overlay(0), "demo_task") == nullptr) return false;
    const std::uint32_t object = memory.load32(kGameObject);
    if (object == 0u || g_going) return false;
    // Chosen: the game reads the cursor once more when it has faded out, and a
    // seventh line there would keep it in the dark.
    if (menu_mouse_choosing() || memory.load32(g_task + kStep) != kListening) return true;
    MenuWindow rows;
    rows.bar_h = 24;
    if (g_open) {
        rows.bar_x = 22, rows.bar_w = 436, rows.bar_y = static_cast<int>(kPageRow) - 5, rows.step = static_cast<int>(kPageStep);
        rows.rows = static_cast<int>(installed().size());
    } else {
        rows.bar_x = 96, rows.bar_w = 288, rows.bar_y = static_cast<int>(kFirstRow) - 2, rows.step = static_cast<int>(kRowStep);
        rows.rows = static_cast<int>(kModsLine) + 1;
    }
    const int row = menu_row_at(rows, x, y);
    if (row < 0) return true;   // beside the lines: nothing
    if (g_open) g_at = row;
    else
        for (std::uint32_t cursor = 0; cursor <= kModsLine; ++cursor)
            if (menu_row(cursor) == row) memory.store32(object + kCursor, cursor);
    if (click) menu_mouse_press(kCross);
    return true;
}

void mods_menu_overlay_loaded(GuestMemory &memory, std::uint32_t) {
    if (g_runtime == nullptr || std::strstr(resident_overlay(0), "demo_task") == nullptr) return;
    const Runtime::RecompiledFunction now = g_runtime->function_at(kMenu);
    if (now == nullptr || now == &menu_hook) return;
    if (!as_expected(memory)) {
        std::fprintf(stderr, "[mods] no MODS in the Game Menu: it is not the menu this knows\n");
        return;
    }
    g_menu = now;
    g_open = false;
    g_runtime->register_function(kMenu, &menu_hook, "mhfu_mods_menu");
    g_runtime->set_guest_hook(kMenu, true);
    if (g_runtime->function_at(kLineText) == &line_text_hook) return;
    g_runtime->register_function(kLineText, &line_text_hook, "mhfu_mods_menu_lines");
    g_runtime->set_guest_hook(kLineText, true);
    g_runtime->register_function(kBar, &bar_hook, "mhfu_mods_menu_bar");
    g_runtime->set_guest_hook(kBar, true);
}

} // namespace mhfu
