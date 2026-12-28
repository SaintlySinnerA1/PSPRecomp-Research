// The player's own keys where the game shows a PSP button.
//
// The game draws its buttons in two ways, both from one sheet of small
// pictures that also holds other things (so the sheet stays as it is):
//   in a text: "~B01" and the like. 0x088921FC puts each into a list by
//     0x08895220(printer, x, y, size, colour, icon), and 0x08892A88(printer,
//     list, count, layer) draws a layer's, after its letters
//   on its own: 0x0882A9DC(sprites, x, y, picture), pictures 0x32 to 0x3B, and
//     0x0882BBE8(sprites, x, y, colours, picture) for two in lobby_task
// Here a key goes there instead: the one that does what the button did (from
// keys.ini), of the same size, at the same place. While the gamepad is in the
// player's hands, and for a button no key stands for, the game draws its own.
//
// The keys are drawn by us (draw_cap, and Windows' own letters), once each,
// into memory of ours the game's graphics commands can use as a texture.
// PSPRECOMP_MHFU_KEY_CAPS=0: the PSP's buttons, always (a control).

#include "mhfu_key_caps.hpp"

#include "display_window.hpp"
#include "lua/console_lua.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_menu_mouse.hpp"
#include "mhfu_model_viewer.hpp"
#include "mhfu_overlays.hpp"
#include "mod/mod_assets.hpp"
#include "mod/mod_hooks.hpp"
#include "mod/mod_render.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kQueueIcon = 0x08895220u, kDrawIcons = 0x08892A88u;
constexpr std::uint32_t kIconLists = 0x22B18u, kIconListSize = 0x50u, kIconCounts = 0x13Au, kTextLayer = 0x12Fu, kTextZ = 0x12Au, kTextColours = 0x168u;
constexpr std::uint32_t kTextFrameReturn = 0x2Cu, kTalkBoxReturn = 0x08830E58u;   // in the frame of 0x088921FC: who asked for the text
constexpr std::uint32_t kSprite = 0x0882A9DCu, kColouredSprite = 0x0882BBE8u, kFilter = 0x08832B98u, kBlend = 0x08832A9Cu;
constexpr std::uint32_t kSpriteRecords = 0x089392C8u, kSpriteLayer = 0x534u, kFirstButton = 0x32u, kLastButton = 0x3Bu;
constexpr std::uint32_t kCentred = 0x08827918u, kPrintF = 0x08891474u;
constexpr std::uint32_t kLists = 0x08A62D60u;   // the drawing commands (mhfu_draw_room.cpp)
constexpr std::uint32_t kLayers = 20u;

Runtime::RecompiledFunction g_queue_icon = nullptr, g_draw_icons = nullptr, g_sprite = nullptr, g_coloured_sprite = nullptr, g_filter = nullptr, g_blend = nullptr;
Runtime::RecompiledFunction g_centred = nullptr, g_print = nullptr;

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

// ---- The pictures of the keys ----
// 128 x 64 each, four dots to a pixel of the game's, a byte a dot.
constexpr std::uint32_t kTexW = 128u, kTexH = 64u, kTexSize = kTexW * kTexH, kCaps = 48u, kPalette = 1024u;
constexpr int kDots = 2;   // to a cell of draw_cap
constexpr std::uint8_t kInk = 32u, kInkSteps = 64u;   // the colours from the key's top to its letters
std::uint32_t g_sheet = 0u;
bool g_no_room = false;
std::map<std::pair<int, int>, std::uint32_t> g_caps;   // key and width: its place on the sheet

// The renderer knows its targets by the low 21 bits of an address only, and
// those are in the first MB: the sheet must not lie on one's.
bool clear_of_targets(std::uint32_t at) { return (at & 0x1FFFFFu) >= 0x110000u && (at & 0x1FFFFFu) + kPalette + kCaps * kTexSize <= 0x200000u; }

void palette(GuestMemory &m) {
    constexpr std::uint8_t colours[kCapColours][4] = {
        {0, 0, 0, 0},         {20, 17, 13, 255},   {212, 207, 192, 255}, {134, 128, 112, 255}, {240, 237, 226, 255},
        {24, 205, 88, 255},   {14, 140, 60, 255},  {60, 56, 47, 255},    {244, 241, 232, 255}};
    for (std::uint32_t i = 0; i < 256u; ++i) {
        std::uint32_t c = 0u;
        if (i < kCapColours) c = colours[i][0] | colours[i][1] << 8u | colours[i][2] << 16u | static_cast<std::uint32_t>(colours[i][3]) << 24u;
        else if (i >= kInk && i < kInk + kInkSteps) {
            c = 0xFF000000u;
            for (std::uint32_t k = 0; k < 3u; ++k) {
                const std::uint32_t from = colours[kBody][k], to = colours[kLine][k], step = i - kInk;
                c |= (from + (to - from) * step / (kInkSteps - 1u) & 0xFFu) << (8u * k);
            }
        }
        m.store32(g_sheet + i * 4u, c);
    }
}

bool sheet_ready(Runtime &rt) {
    if (g_sheet != 0u) return true;
    if (g_no_room) return false;
    std::vector<std::uint32_t> not_these;
    for (int tries = 0; tries < 8 && g_sheet == 0u; ++tries) {
        const std::uint32_t at = vcs::mod::mod_alloc(rt, kPalette + kCaps * kTexSize);
        if (at == 0u) break;
        if (clear_of_targets(at)) g_sheet = at;
        else not_these.push_back(at);
    }
    for (const std::uint32_t at : not_these) vcs::mod::mod_free(at);
    if (g_sheet == 0u) {
        g_no_room = true;
        std::fprintf(stderr, "[mhfu] key pictures: no memory for them; the PSP's buttons stay\n");
        return false;
    }
    palette(rt.memory());
    return true;
}

// The letters of a label as a mask, 0 to 255, in a cap's dots.
std::vector<std::uint8_t> letters(const std::string &text, int w, int h, float middle_x, float middle_y, float room) {
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h));
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP map = dc != nullptr ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (map == nullptr || bits == nullptr) {
        if (dc != nullptr) DeleteDC(dc);
        return mask;
    }
    const HGDIOBJ old_map = SelectObject(dc, map);
    const int height = text.size() == 1u ? 46 : text.size() <= 3u ? 40 : 34;
    const auto font_of = [&](int width) {
        return CreateFontA(-height, width, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    };
    HFONT font = font_of(0);
    const HGDIOBJ old_font = SelectObject(dc, font);
    SIZE size{};
    TEXTMETRICA metrics{};
    GetTextExtentPoint32A(dc, text.c_str(), static_cast<int>(text.size()), &size);
    GetTextMetricsA(dc, &metrics);
    if (static_cast<float>(size.cx) > room && size.cx > 0) {   // narrower letters, not smaller ones
        const HFONT narrow = font_of(std::max(1, static_cast<int>(static_cast<float>(metrics.tmAveCharWidth) * room / static_cast<float>(size.cx))));
        SelectObject(dc, narrow);
        DeleteObject(font);
        font = narrow;
        GetTextMetricsA(dc, &metrics);
    }
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_CENTER | TA_BASELINE);
    // Capitals are 0.72 of the letters' height.
    TextOutA(dc, static_cast<int>(middle_x), static_cast<int>(middle_y + static_cast<float>(height) * 0.36f), text.c_str(), static_cast<int>(text.size()));
    GdiFlush();
    const auto *from = static_cast<const std::uint8_t *>(bits);
    for (std::size_t k = 0; k < mask.size(); ++k) mask[k] = from[k * 4u];
    SelectObject(dc, old_font);
    SelectObject(dc, old_map);
    DeleteObject(font);
    DeleteObject(map);
    DeleteDC(dc);
    return mask;
}

// The key's picture on the sheet, drawn the first time; 0 when there is none.
std::uint32_t cap_texture(Runtime &rt, int key, int wide) {
    if (!key_has_cap(key) || !sheet_ready(rt)) return 0u;
    const std::pair<int, int> which{key, wide};
    if (const auto found = g_caps.find(which); found != g_caps.end()) return found->second;
    if (g_caps.size() >= kCaps) return 0u;
    const std::uint32_t at = g_sheet + kPalette + static_cast<std::uint32_t>(g_caps.size()) * kTexSize;
    const CapPicture cap = draw_cap(key, wide);
    const int w = cap.cells_w * kDots, h = cap.cells_h * kDots;
    std::vector<std::uint8_t> ink;
    if (const std::string label = key_label(key); !label.empty())
        ink = letters(label, w, h, cap.text_x * kDots, cap.text_y * kDots, cap.text_w * kDots);
    GuestMemory &m = rt.memory();
    for (int y = 0; y < static_cast<int>(kTexH); ++y)
        for (int x = 0; x < static_cast<int>(kTexW); ++x) {
            std::uint8_t c = kNone;
            if (x < w && y < h) {
                c = cap.at(x / kDots, y / kDots);
                const std::uint8_t dark = ink.empty() ? 0u : ink[static_cast<std::size_t>(y * w + x)];
                if (dark != 0u && (c == kBody || c == kShine)) c = static_cast<std::uint8_t>(kInk + dark * (kInkSteps - 1u) / 255u);
            }
            m.store8(at + static_cast<std::uint32_t>(y) * kTexW + static_cast<std::uint32_t>(x), c);
        }
    g_caps.emplace(which, at);
    return at;
}

// ---- Into the game's drawing commands ----
struct Look {
    std::uint32_t colour{0xFFFFFFFFu};
    std::uint32_t z{};
    bool whole{};                       // all the state a text's icons set, not only the texture
    std::uint32_t filter{}, blend{};    // the commands to put back after; 0: leave both as they are
};
bool draw_cap_at(Runtime &rt, std::uint32_t layer, int key, int wide, int x, int y, int w, int h, const Look &look) {
    const std::uint32_t texture = cap_texture(rt, key, wide);
    if (texture == 0u || layer >= kLayers) return false;
    GuestMemory &m = rt.memory();
    const std::uint32_t manager = m.load32(kLists), side = manager + (m.load32(manager + 4u) & 1u) * 0x40000u + 0x198u, begin = m.load32(manager + 0x80198u);
    std::uint32_t words[48], n = 0u;
    const auto put = [&](std::uint32_t word) { words[n++] = word; };
    const auto corner = [&](std::uint32_t u, std::uint32_t v, int px, int py) {
        put(v << 16u | u);
        put(look.colour);
        put(static_cast<std::uint32_t>(py) << 16u | (static_cast<std::uint32_t>(px) & 0xFFFFu));
        put(look.z);
    };
    corner(0u, 0u, x, y);
    corner(static_cast<std::uint32_t>(wide) * 4u, kTexH, x + w, y + h);
    const std::uint32_t vertices = n;
    if (look.whole) for (const std::uint32_t word : {0x23000000u, 0xDE000000u, 0x21000001u, 0x22000001u, 0xDBFF0003u, 0xC0000000u, 0xC7000101u}) put(word);
    if (look.whole || look.filter != 0u) put(0xC6000101u);
    if (look.whole || look.blend != 0u) put(0xDF000032u);
    put(0xC9000100u);
    put(0xC2000000u);
    put(0xC3000005u);
    put(0xA0000000u | (texture & 0xFFFFFFu));
    put(0xA8000000u | (texture >> 8u & 0xFF0000u) | kTexW);
    put(0xB8000607u);
    put(0xC500FF03u);
    put(0xB0000000u | (g_sheet & 0xFFFFFFu));
    put(0xB1000000u | (g_sheet >> 8u & 0xFF0000u));
    put(0xC4000020u);
    put(0xCB000000u);
    put(0x10000000u | (begin >> 8u & 0xFF0000u));
    put(0x01000000u | (begin & 0xFFFFFFu));
    put(0x1E000001u);
    put(0x50000001u);
    put(0x1280011Eu);
    put(0x04060002u);
    if (look.filter != 0u) put(look.filter);
    if (look.blend != 0u) put(look.blend);
    n += 2u;   // the way on, below
    if (begin < side || begin - side + n * 4u >= 0x40000u) return true;   // no room: nothing, as the game does
    // Into its layer, as 0x088596C8 does: the layer's end jumps here, and what
    // was there comes after us.
    const std::uint32_t end = begin + (n - 2u) * 4u, start = begin + vertices * 4u, tail = m.load32(manager + 0x148u + layer * 4u);
    if (!in_ram(tail) && tail < 0x0A000000u) return false;
    words[n - 2u] = m.load32(tail);
    words[n - 1u] = m.load32(tail + 4u);
    for (std::uint32_t i = 0; i < n; ++i) m.store32(begin + i * 4u, words[i]);
    m.store32(tail, 0x10000000u | (start >> 8u & 0xFF0000u));
    m.store32(tail + 4u, 0x08000000u | (start & 0xFFFFFFu));
    m.store32(manager + 0x148u + layer * 4u, end);
    m.store32(manager + 0x80198u, begin + n * 4u);
    return true;
}

bool shown() { return !vcs::display_window_pad_in_use(); }

Runtime *g_runtime = nullptr;                    // set where the caps are on
std::map<int, std::uint32_t> g_caps_over;        // key: its picture for pages of ours
void said(const char *where, std::uint32_t from, int button, int key) {
    static const bool log = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
    if (!log) return;
    static std::map<std::uint64_t, int> seen;
    int &last = seen[static_cast<std::uint64_t>(from) << 8u | static_cast<std::uint64_t>(button)];
    if (last == key + 1) return;
    last = key + 1;
    std::fprintf(stderr, "[key-caps] %s 0x%08X button %d: key 0x%X %s\n", where, from, button, key, key_label(key).c_str());
}

// ---- In texts ----
constexpr std::uint32_t kTextLayers = 6u, kIconsOfLayer = 10u;
int g_text_keys[kTextLayers][kIconsOfLayer]{};

void queue_icon_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t printer = ctx.gpr[4], layer = m.load8(printer + kTextLayer), icon = ctx.gpr[9];
    if (layer < kTextLayers) {
        const std::uint32_t n = m.load8(printer + kIconCounts + layer);
        if (n < kIconsOfLayer) {
            int &key = g_text_keys[layer][n];
            key = 0;
            if (icon <= static_cast<std::uint32_t>(PspButton::Dpad) && shown()) {
                // What people say of the buttons is about the field, although
                // the player is in a talk while they say it.
                const std::uint32_t from = m.load32(ctx.gpr[29] + kTextFrameReturn);
                key = modern_controls_key(static_cast<PspButton>(icon), from == kTalkBoxReturn ? KeyPlace::Field : KeyPlace::Now);
                said("text", from, static_cast<int>(icon), key);
            }
        }
    }
    g_queue_icon(rt, ctx);
}

void draw_icons_hook(Runtime &rt, AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t printer = ctx.gpr[4], records = ctx.gpr[5], count = ctx.gpr[6] & 0xFFu, layer = (records - printer - kIconLists) / kIconListSize;
    if (records >= printer + kIconLists && layer < kTextLayers && count <= kIconsOfLayer) {
        std::uint32_t left = 0u;   // the game's own, moved together
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t at = records + i * 8u, place = m.load32(at), rest = m.load32(at + 4u);
            const int key = std::exchange(g_text_keys[layer][i], 0);
            if (key != 0) {
                const int size = static_cast<std::int16_t>(rest & 0xFFFFu), x = static_cast<std::int16_t>(place & 0xFFFFu), y = static_cast<std::int16_t>(place >> 16u);
                Look look;
                look.whole = true;
                look.z = m.load16(printer + kTextZ);
                // Grey words have a grey key.
                const auto colour = static_cast<std::int8_t>(rest >> 24u);
                const std::uint32_t ink = colour < 0 || colour >= 0x30 ? 0xFFFFFFu : m.load32(printer + kTextColours + static_cast<std::uint32_t>(colour) * 4u);
                const std::uint32_t light = std::max({ink & 0xFFu, ink >> 8u & 0xFFu, ink >> 16u & 0xFFu});
                if (light < 0xB0u) look.colour = 0xFF909090u;
                if (draw_cap_at(rt, ctx.gpr[7], key, 16, x, y, size, size, look)) continue;
            }
            m.store32(records + left * 8u, place);
            m.store32(records + left * 8u + 4u, rest);
            ++left;
        }
        ctx.gpr[6] = left;
        if (left == 0u) {
            ctx.pc = ctx.gpr[31];
            return;
        }
    }
    g_draw_icons(rt, ctx);
}

// ---- On their own ----
// The filter and the blending set in each layer this frame, to put back.
struct LayerState { std::uint32_t filter{}, blend{}; std::uint64_t at{}; };
LayerState g_layer_state[kLayers];
LayerState &layer_state(std::uint32_t layer) {
    LayerState &s = g_layer_state[layer];
    if (s.at != menu_mouse_frame()) s = {0u, 0u, menu_mouse_frame()};
    return s;
}
void filter_hook(Runtime &rt, AllegrexContext &ctx) {
    if (const std::uint32_t layer = rt.memory().load8(ctx.gpr[4] + kSpriteLayer); layer < kLayers) layer_state(layer).filter = ctx.gpr[5] != 0u ? 0xC6000101u : 0xC6000000u;
    g_filter(rt, ctx);
}
void blend_hook(Runtime &rt, AllegrexContext &ctx) {
    if (const std::uint32_t layer = rt.memory().load8(ctx.gpr[4] + kSpriteLayer); layer < kLayers) layer_state(layer).blend = ctx.gpr[5] != 0u ? 0xDF0000A2u : 0xDF000032u;
    g_blend(rt, ctx);
}

// The button's key where it is drawn on its own, by who draws it.
int sprite_key(std::uint32_t from, PspButton button) {
    // The hunt's own display: the item bar, closed (L opens it, square uses the
    // item) and open (square and circle move along it), and a bowgun's shots.
    if (from >= 0x08845C68u && from < 0x08847100u) {
        if (from == 0x08846898u) button = PspButton::PreviousItem;
        else if (from == 0x088468D0u) button = PspButton::NextItem;
        else if (button == PspButton::L) button = PspButton::ItemBar;
        return modern_controls_key(button, KeyPlace::Hunt);
    }
    // What a place in town offers: 0x08838E0C (which makes it blink), for 0x08835F7C.
    if ((from >= 0x08838E0Cu && from < 0x08838E60u) || (from >= 0x08835F7Cu && from < 0x08837700u)) return modern_controls_key(button, KeyPlace::Field);
    if (const int key = model_viewer_key(from, button); key != 0) return key;
    return modern_controls_key(button, KeyPlace::Now);
}

bool sprite_cap(Runtime &rt, AllegrexContext &ctx, std::uint32_t picture, std::uint32_t colour) {
    if (picture < kFirstButton || picture > kLastButton || !shown()) return false;
    constexpr PspButton buttons[] = {PspButton::Circle, PspButton::Cross, PspButton::Triangle, PspButton::Square, PspButton::L,
                                     PspButton::R, PspButton::Stick, PspButton::Start, PspButton::Select, PspButton::Dpad};
    const PspButton button = buttons[picture - kFirstButton];
    const std::uint32_t from = ctx.gpr[31];
    const int key = sprite_key(from, button);
    said("sprite", from, static_cast<int>(button), key);
    if (key == 0) return false;
    GuestMemory &m = rt.memory();
    const std::uint32_t record = kSpriteRecords + picture * 12u, layer = m.load8(ctx.gpr[4] + kSpriteLayer);
    if (layer >= kLayers) return false;
    const int w = m.load16(record + 4u), h = m.load16(record + 6u);
    const LayerState &state = layer_state(layer);
    Look look;
    look.colour = colour;
    look.filter = state.filter;
    look.blend = state.blend;
    return draw_cap_at(rt, layer, key, w >= 20 ? 20 : 16, static_cast<std::int16_t>(ctx.gpr[5]), static_cast<std::int16_t>(ctx.gpr[6]), w, h, look);
}
void sprite_hook(Runtime &rt, AllegrexContext &ctx) {
    if (sprite_cap(rt, ctx, ctx.gpr[7], 0xFFFFFFFFu)) {
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_sprite(rt, ctx);
}
void coloured_sprite_hook(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[8] >= kFirstButton && ctx.gpr[8] <= kLastButton) {
        const GuestMemory &m = rt.memory();
        std::uint32_t colour = 0u;
        for (std::uint32_t k = 0; k < 4u; ++k) colour |= static_cast<std::uint32_t>(m.load8(ctx.gpr[7] + k)) << (8u * k);
        if (sprite_cap(rt, ctx, ctx.gpr[8], colour)) {
            ctx.pc = ctx.gpr[31];
            return;
        }
    }
    g_coloured_sprite(rt, ctx);
}

// ---- Words that name a button ----
std::uint32_t g_words = 0u;
constexpr std::uint32_t kWordRoom = 256u, kWordLines = 4u;
std::uint32_t words_of_ours(Runtime &rt, const std::string &text, std::uint32_t line) {
    if (g_words == 0u) g_words = vcs::mod::mod_alloc(rt, kWordRoom * kWordLines);
    if (g_words == 0u || text.size() >= kWordRoom) return 0u;
    const std::uint32_t at = g_words + line * kWordRoom;
    for (std::uint32_t i = 0; i <= text.size(); ++i) rt.memory().store8(at + i, i < text.size() ? static_cast<std::uint8_t>(text[i]) : 0u);
    return at;
}
std::string text_at(const GuestMemory &m, std::uint32_t at) {
    std::string out;
    if (in_ram(at)) while (out.size() < kWordRoom && m.load8(at + static_cast<std::uint32_t>(out.size())) != 0u) out += static_cast<char>(m.load8(at + static_cast<std::uint32_t>(out.size())));
    return out;
}
// "Press the SELECT button to view equipment.": the key's picture in place of
// the words. The other languages say SELECT too.
void centred_hook(Runtime &rt, AllegrexContext &ctx) {
    if (shown() && std::strstr(resident_overlay(0), "lobby_task") != nullptr) {
        std::string text = text_at(rt.memory(), ctx.gpr[7]);
        if (const std::size_t at = text.find("SELECT"); at != std::string::npos && text.size() < kWordRoom && modern_controls_key(PspButton::Select, KeyPlace::Now) != 0) {
            std::size_t from = at, to = at + 6u;
            if (from >= 4u && text.compare(from - 4u, 4u, "the ") == 0) from -= 4u;
            if (text.compare(to, 7u, " button") == 0) to += 7u;
            text.replace(from, to - from, "~B07");
            if (const std::uint32_t ours = words_of_ours(rt, text, 0u); ours != 0u) ctx.gpr[7] = ours;
        }
    }
    g_centred(rt, ctx);
}
void print_hook(Runtime &rt, AllegrexContext &ctx) {
    if (model_viewer_open() && shown())
        if (const char *word = model_viewer_word(ctx.gpr[31], text_at(rt.memory(), ctx.gpr[8])); word != nullptr)
            if (const std::uint32_t ours = words_of_ours(rt, word, 1u + (ctx.gpr[31] >> 3u & 1u)); ours != 0u) ctx.gpr[8] = ours;
    g_print(rt, ctx);
}

} // namespace

bool draw_key_over(PspButton button, KeyPlace place, float x, float y, float size, std::uint32_t rgba) {
    if (g_runtime == nullptr || !shown()) return false;
    constexpr int kWide = 16;
    const int key = modern_controls_key(button, place);
    if (key == 0) return false;
    std::uint32_t &picture = g_caps_over[key];
    if (picture == 0u) {
        const std::uint32_t at = cap_texture(*g_runtime, key, kWide);
        if (at == 0u) return false;
        const GuestMemory &m = g_runtime->memory();
        vcs::mod::Image image;
        image.width = static_cast<int>(kWide * 4);
        image.height = static_cast<int>(kTexH);
        for (std::uint32_t row = 0; row < kTexH; ++row)
            for (std::uint32_t column = 0; column < kWide * 4u; ++column) {
                const std::uint32_t c = m.load32(g_sheet + 4u * m.load8(at + row * kTexW + column));
                for (int k = 0; k < 4; ++k) image.rgba.push_back(static_cast<std::uint8_t>(c >> (8 * k)));
            }
        picture = vcs::mod::render_create_texture(image);
    }
    vcs::mod::hud_image(picture, x, y, size, size, rgba, 0.0f, 0.0f, 1.0f, 1.0f);
    return true;
}

void install_key_caps(Runtime &rt) {
    if (!modern_controls_enabled()) return;
    if (const char *e = std::getenv("PSPRECOMP_MHFU_KEY_CAPS"); e != nullptr && *e == '0') return;
    struct Hook { std::uint32_t at; Runtime::RecompiledFunction ours; Runtime::RecompiledFunction *theirs; const char *name; };
    const Hook hooks[] = {
        {kQueueIcon, &queue_icon_hook, &g_queue_icon, "mhfu_caps_queue_icon"}, {kDrawIcons, &draw_icons_hook, &g_draw_icons, "mhfu_caps_draw_icons"},
        {kSprite, &sprite_hook, &g_sprite, "mhfu_caps_sprite"}, {kColouredSprite, &coloured_sprite_hook, &g_coloured_sprite, "mhfu_caps_coloured_sprite"},
        {kFilter, &filter_hook, &g_filter, "mhfu_caps_filter"}, {kBlend, &blend_hook, &g_blend, "mhfu_caps_blend"},
        {kCentred, &centred_hook, &g_centred, "mhfu_caps_centred"}, {kPrintF, &print_hook, &g_print, "mhfu_caps_print"}};
    for (const Hook &h : hooks)
        if ((*h.theirs = rt.function_at(h.at)) == nullptr) {
            std::fprintf(stderr, "[mhfu] key pictures: the game's functions were not found\n");
            return;
        }
    for (const Hook &h : hooks) {
        rt.register_function(h.at, h.ours, h.name);
        rt.set_guest_hook(h.at, true);
    }
    g_runtime = &rt;
    vcs::lua_console_on_reset([] {   // a console reset frees mod memory
        g_sheet = 0u;
        g_words = 0u;
        g_no_room = false;
        g_caps.clear();
    });
}

} // namespace mhfu
