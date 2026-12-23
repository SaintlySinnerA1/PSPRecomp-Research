// The guild's list of its hunters on the Guild Hall's wall (the owner,
// 2026-12-23: "their names on the guild hall quest board? Like people who
// died/current people/retired. And how many they killed, their rank. In the
// same design of quests but you cannot click on it"), and their names when one
// stands near them in the hall.
//
// The board on that wall does nothing in the game when one plays alone, so
// square there is free. The page is drawn by the host over the picture. Its
// paper and signs are the game's own, read out of its memory as it runs:
// nothing of them is in this repository.

#include "mhfu_guild_board.hpp"

#include "mhfu_camera.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_village.hpp"
#include "mod_assets.hpp"
#include "mod_render.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mhfu {
namespace {

using vcs::mod::pack_rgba;

constexpr int kHall = 85;
// Before the board: it hangs from x 4300 to 4950 on the wall at z 4600.
constexpr float kBoardX = 4640.0f, kBoardWide = 330.0f, kBoardNear = 4960.0f;
constexpr std::uint32_t kTalkOpen = 0x09B100C8u;
constexpr std::uint32_t kLeft = 0x80u, kRight = 0x20u, kCross = 0x4000u, kCircle = 0x2000u, kSquare = 0x8000u, kL = 0x100u, kR = 0x200u;

// ---- The game's sheet of signs: 256 x 256, a byte a dot, 256 colours of 32 bit,
// in the console's order of 16 x 8 blocks. There from the title on.
constexpr std::uint32_t kSheet = 0x09156BA0u, kColours = 0x09166BB0u;
constexpr int kSide = 256;
struct Part { float x, y, w, h; };
constexpr Part kPaper{88, 96, 131, 128}, kSquareSign{48, 0, 15, 15}, kCrossSign{16, 0, 15, 15}, kGreen{224, 138, 24, 16};
std::uint32_t g_sheet = 0u;

void take_sheet(const psprecomp::GuestMemory &m) {
    if (g_sheet != 0u) return;
    vcs::mod::Image image;
    image.width = image.height = kSide;
    image.rgba.resize(static_cast<std::size_t>(kSide) * kSide * 4u);
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            const std::uint32_t at = kSheet + static_cast<std::uint32_t>(((y >> 3) * (kSide >> 4) + (x >> 4)) * 128 + (y & 7) * 16 + (x & 15));
            const std::uint32_t c = m.load32(kColours + 4u * m.load8(at));
            for (int k = 0; k < 4; ++k) image.rgba[static_cast<std::size_t>((y * kSide + x) * 4 + k)] = static_cast<std::uint8_t>(c >> (8 * k));
        }
    // Is it that sheet? The paper's middle is there, and nothing left of it.
    const auto alpha = [&](int x, int y) { return image.rgba[static_cast<std::size_t>((y * kSide + x) * 4 + 3)]; };
    if (alpha(150, 160) < 200 || alpha(100, 200) < 200 || alpha(200, 120) < 200 || alpha(86, 130) > 40) {
        static bool said = false;
        if (!said) std::fprintf(stderr, "[guild] the list: the game's paper is not where it was, plain instead\n");
        said = true;
        return;
    }
    g_sheet = vcs::mod::render_create_texture(image);
}
void part(const Part &p, float x, float y, float w, float h, std::uint32_t rgba) {
    if (g_sheet == 0u) return;
    constexpr float s = kSide;
    vcs::mod::hud_image(g_sheet, x, y, w, h, rgba, p.x / s, p.y / s, (p.x + p.w) / s, (p.y + p.h) / s);
}

// ---- Letters as the game shows them: Arial (mhfu_font.cpp), each in a cell of
// the same width.
constexpr int kFont = 1, kCellW = 40, kCellH = 64, kAcross = 12;
void make_font() {
    if (vcs::mod::hud_has_font(kFont)) return;
    const int w = kCellW * kAcross, h = kCellH * 8;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP map = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HFONT font = CreateFontW(-46, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Arial Narrow");
    if (map == nullptr || bits == nullptr || font == nullptr) { DeleteDC(dc); return; }
    const HGDIOBJ old_map = SelectObject(dc, map), old_font = SelectObject(dc, font);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_CENTER | TA_BASELINE);
    vcs::mod::HudFont out;
    out.cell_w = kCellW;
    out.cell_h = kCellH;
    out.space = 32.0f;
    for (int i = 0; i < 95; ++i) {
        const wchar_t c = static_cast<wchar_t>(32 + i);
        const int cx = i % kAcross * kCellW, cy = i / kAcross * kCellH;
        TextOutW(dc, cx + kCellW / 2, cy + 48, &c, 1);
        out.glyphs[static_cast<std::size_t>(i)] = {true, static_cast<float>(cx) / static_cast<float>(w), static_cast<float>(cy) / static_cast<float>(h), static_cast<float>(cx + kCellW) / static_cast<float>(w),
                                                   static_cast<float>(cy + kCellH) / static_cast<float>(h), 32.0f};
    }
    GdiFlush();
    vcs::mod::Image image;
    image.width = w;
    image.height = h;
    image.rgba.resize(static_cast<std::size_t>(w) * h * 4u);
    const auto *from = static_cast<const std::uint8_t *>(bits);
    for (std::size_t k = 0; k < static_cast<std::size_t>(w) * h; ++k) {
        image.rgba[k * 4] = image.rgba[k * 4 + 1] = image.rgba[k * 4 + 2] = 255;
        image.rgba[k * 4 + 3] = from[k * 4];
    }
    SelectObject(dc, old_font);
    SelectObject(dc, old_map);
    DeleteObject(font);
    DeleteObject(map);
    DeleteDC(dc);
    out.texture = vcs::mod::render_create_texture(image);
    if (out.texture != 0u) vcs::mod::hud_set_font(kFont, out);
}
constexpr float kLetters = 8.6f;   // a letter is 6.9 wide then, as on the game's quest pages
void text(float x, float y, const std::string &s, std::uint32_t rgba, int align = 0, float size = kLetters, float a = 1.0f) {
    vcs::mod::hud_text(x + 0.9f, y + 0.9f, s, size, pack_rgba(0.0f, 0.0f, 0.0f, a), align, kFont);
    vcs::mod::hud_text(x, y, s, size, rgba, align, kFont);
}

// ---- The pages -----------------------------------------------------------
struct Page { std::string title, last; std::vector<GuildEntry> rows; };
std::vector<Page> pages(const Guild &g) {
    constexpr std::size_t kRows = 9;
    Page here{"Hunters of Pokke", "Now", {}}, left{"Hung up the Weapon", "Why", {}}, dead{"In Memory", "Fell to", {}};
    for (const GuildEntry &e : guild_list(g)) (e.fate == Fate::None ? here : e.fate == Fate::Died ? dead : left).rows.push_back(e);
    std::vector<Page> out;
    for (const Page &p : {here, left, dead})
        for (std::size_t at = 0; at == 0 || at < p.rows.size(); at += kRows) {
            out.push_back({p.title, p.last, {}});
            for (std::size_t k = at; k < std::min(p.rows.size(), at + kRows); ++k) out.back().rows.push_back(p.rows[k]);
        }
    return out;
}
std::string monster(int target) {   // short enough for its column
    const std::string name = target >= 0 ? guild_targets()[static_cast<std::size_t>(target)].name : "?";
    return name == "Daimyo Hermitaur" ? "Hermitaur" : name;
}
std::string last_word(const GuildEntry &e) {
    if (e.fate == Fate::Died) return monster(e.last);
    if (e.fate == Fate::Invalid) return "Injury";
    if (e.fate == Fate::Moved) return "Moved on";
    return e.now == GuildEntry::Now::Hunting ? "Hunting" : e.now == GuildEntry::Now::LaidUp ? "In bed" : "In Pokke";
}

bool g_open = false;
std::size_t g_page = 0;

void draw_page(const std::vector<Page> &all) {
    const Page &p = all[g_page];
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), yellow = pack_rgba(1.0f, 1.0f, 0.24f, 1.0f), orange = pack_rgba(1.0f, 0.63f, 0.35f, 1.0f), green = pack_rgba(0.1f, 0.62f, 0.14f, 1.0f);
    const float x = 206.0f, y = 34.0f, w = 264.0f, h = 232.0f;
    if (g_sheet != 0u) part(kPaper, x, y, w, h, white);
    else vcs::mod::hud_rect(x, y, w, h, pack_rgba(0.45f, 0.42f, 0.37f, 0.96f));
    // The page's number between its arrows, over the paper.
    vcs::mod::hud_rect(x + 14.0f, 14.0f, 42.0f, 14.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.6f));
    for (int k = 0; k < 7; ++k) {
        const float t = static_cast<float>(k);
        vcs::mod::hud_rect(x + 12.0f - 2.0f * t, 14.0f + t, 2.0f, 14.0f - 2.0f * t, green);
        vcs::mod::hud_rect(x + 56.0f + 2.0f * t, 14.0f + t, 2.0f, 14.0f - 2.0f * t, green);
    }
    char number[16];
    std::snprintf(number, sizeof number, "%02d/%02d", static_cast<int>(g_page) + 1, static_cast<int>(all.size()));
    text(x + 35.0f, 16.5f, number, white, 1);
    text(x + w * 0.5f, y + 14.0f, p.title, yellow, 1);
    const float name = x + 16.0f, rank = x + 82.0f, slain = x + 158.0f, last = x + 172.0f;
    float ry = y + 36.0f;
    text(name, ry, "Name", orange);
    text(rank, ry, "Rank", orange);
    text(slain, ry, "Slain", orange, 2);
    text(last + 8.0f, ry, p.last, orange);
    if (p.rows.empty()) text(x + w * 0.5f, ry + 40.0f, "No one yet", white, 1);
    static const char *const ranks[] = {"Low", "High", "G"};
    for (const GuildEntry &e : p.rows) {
        ry += 17.0f;
        text(name, ry, e.name, white);
        text(rank, ry, ranks[std::clamp(e.rank, 0, 2)], e.rank == 2 ? yellow : white);
        text(slain, ry, std::to_string(e.slain), white, 2);
        text(last + 8.0f, ry, last_word(e), white);
    }
    vcs::mod::hud_rect(x + 10.0f, y + h - 25.0f, w - 20.0f, 15.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.55f));
    text(x + 16.0f, y + h - 22.0f, "The Guild's record", orange);
    part(kCrossSign, x + w - 70.0f, y + h - 24.5f, 13.0f, 13.0f, white);
    text(x + w - 54.0f, y + h - 22.0f, "Close", orange);
}

// As the game's own "Depart on a Quest", top left.
void draw_hint() {
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f);
    for (int k = 0; k < 7; ++k) part(kGreen, 4.0f + 24.0f * static_cast<float>(k), 12.0f, 24.0f, 16.0f, white);
    part(kSquareSign, 14.0f, 13.0f, 13.0f, 13.0f, white);
    text(30.0f, 15.5f, ":Hunters of Pokke", white);
}

void draw_names(const psprecomp::GuestMemory &m, float px, float py, float pz) {
    std::vector<HallName> all = village_hall_names(m);
    const auto off = [&](const HallName &n) { return std::hypot(n.x - px, n.z - pz); };
    std::sort(all.begin(), all.end(), [&](const HallName &a, const HallName &b) { return off(a) < off(b); });
    struct Put { float x, y, half; };
    // The player's own name, which the game draws: beside the middle, over his head.
    std::vector<Put> put;
    if (float sx = 0, sy = 0; camera_to_picture(m, px, py + 205.0f, pz, sx, sy)) put.push_back({sx, sy - 9.0f, 34.0f});
    for (const HallName &n : all) {
        const float d = off(n);
        if (d > 520.0f) break;
        float sx = 0, sy = 0;
        if (!camera_to_picture(m, n.x, n.y + n.tall + 10.0f, n.z, sx, sy)) continue;
        Put at{sx, sy - 9.0f, vcs::mod::hud_text_width(n.name, kLetters, kFont) * 0.5f};
        for (std::size_t k = 0; k < put.size(); ++k)   // over the ones there already
            if (std::fabs(put[k].x - at.x) < put[k].half + at.half + 3.0f && std::fabs(put[k].y - at.y) < 10.0f) {
                at.y = put[k].y - 10.5f;
                k = static_cast<std::size_t>(-1);
            }
        put.push_back(at);
        const float a = std::clamp((520.0f - d) / 120.0f, 0.0f, 1.0f);
        text(at.x, at.y, n.name, pack_rgba(1.0f, 1.0f, 1.0f, a), 1, kLetters, a);
    }
}

}  // namespace

bool guild_board_open() { return g_open; }

void guild_board_vblank(psprecomp::Runtime &rt, int area, const float *hunter) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_GUILD_BOARD"); return v != nullptr && *v == '0'; }();
    const Guild *g = guild_live();
    if (off || g == nullptr) return;
    const psprecomp::GuestMemory &m = rt.memory();
    static std::uint32_t was = 0u;
    static int pressed = 0;     // square: vblanks until the game has shown whether it takes it
    static bool letting_go = false;
    const std::uint32_t now = vcs::mod_input_buttons(), down = now & ~was;
    was = now;
    if (letting_go && now == 0u) {   // the button that closed it is not the game's
        letting_go = false;
        vcs::mod_input_capture(false);
    }
    const bool in_hall = area == kHall && hunter != nullptr;
    if (!in_hall) {
        if (g_open) { g_open = false; letting_go = true; }
        pressed = 0;
        return;
    }
    const bool busy = m.load32(kTalkOpen) != 0u || modern_controls_menu_open();
    const bool before_it = std::fabs(hunter[0] - kBoardX) < kBoardWide && hunter[2] < kBoardNear;
    if (g_open) {
        const std::vector<Page> all = pages(*g);
        const std::size_t before = g_page;
        if ((down & (kRight | kR)) != 0u) g_page = (g_page + 1u) % all.size();
        if ((down & (kLeft | kL)) != 0u) g_page = (g_page + all.size() - 1u) % all.size();
        g_page = std::min(g_page, all.size() - 1u);
        if ((down & (kCross | kCircle | kSquare)) != 0u) {
            g_open = false;
            letting_go = true;
            std::fprintf(stderr, "[guild] the list is closed\n");
            return;
        }
        if (g_page != before) std::fprintf(stderr, "[guild] the list: page %zu of %zu, %s, %zu names\n", g_page + 1u, all.size(), all[g_page].title.c_str(), all[g_page].rows.size());
        draw_page(all);
        return;
    }
    make_font();
    if (busy || letting_go) { pressed = 0; return; }
    draw_names(m, hunter[0], hunter[1], hunter[2]);
    if (!before_it) { pressed = 0; return; }
    take_sheet(m);
    draw_hint();
    // Someone standing there is talked to first: the game shows that within a few vblanks.
    if (pressed == 0 && (down & kSquare) != 0u) pressed = 14;
    else if (pressed > 0 && --pressed == 0) {
        g_open = true;
        g_page = 0;
        vcs::mod_input_capture(true);
        const std::vector<Page> all = pages(*g);
        std::fprintf(stderr, "[guild] the list is open: %zu pages, %zu hunters, %zu gone\n", all.size(), g->hunters.size(), g->gone.size());
        for (const Page &p : all)
            for (const GuildEntry &e : p.rows) std::fprintf(stderr, "[guild]   %s: %s, rank %d, %d slain, %s\n", p.title.c_str(), e.name.c_str(), e.rank, e.slain, last_word(e).c_str());
    }
}

}  // namespace mhfu
