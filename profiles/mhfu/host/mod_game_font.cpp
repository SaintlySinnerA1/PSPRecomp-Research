// The game's own font for mod HUD text (hud.text(..., "game")).
//
// Nothing is shipped: once the game has loaded its font (FONT.BPX and
// FONTINFO.BIN out of the user's disc image) the glyphs are read straight out
// of guest memory, ASCII only, into one atlas.
//
// Layout (re/proposals/w2_088F.txt, FONT SYSTEM OVERVIEW):
//   g_font_master_task = *(u32 *)0x09BE3180; +0x78 u8 loaded, +0x70 Font *.
//   Font: +0x42 u8 ready, +0x50[page] TexSet *, +0x9C FontFace * (0x2C each).
//   TexSet: +8 -> texture entry: +0 pixels, +4 CLUT, +8/+0xA u16 w/h,
//     +0xC u16 buffer width, +0xE u8 PSM (4 = 4-bit CLUT), +0x10 u8 0 = swizzled.
//   FontFace: +0x20/+0x22 u16 cell w/h, +0x24 s8 space width, +0x25 s8 block
//     count, +0x28 blocks (0x18 each).
//   Block: +0 u16 page, +6/+8 s16 origin x/y, +0xA s8 bucket size n,
//     +0xC hash table, +0x11 s8 widths stride, +0x14 u8 *widths.
//   Font_FindGlyph: h = (u8)(c0 * c0 + c1) (signed bytes); the bucket at
//     table + h * n * 4 holds n u16 codes and then n two-byte SJIS keys (a
//     zero key ends it); code >> 4 = col | row << 6. The glyph is the whole
//     cell at origin + (col, row) * cell; it advances widths[col + row * stride].
//   Font_AsciiToSjis: A-Z 82 60.., a-z 82 81.., 0-9 82 4F.., punctuation the
//     standard full-width forms.

#include "mod_render.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>

namespace vcs::mod {
namespace {

constexpr std::uint32_t kFontMasterTask = 0x09BE3180u;
// HUD font slots: 1 = face 0 (menus, 16 px), 2 = face 2 (big), 3 = face 1 (8 px).
constexpr int kFaces[3] = {0, 2, 1};
constexpr int kUpscale = 3;     // nearest-neighbour, so the pixels stay sharp
constexpr int kAtlas = 1024;

bool guest_address(std::uint32_t a) { return a >= 0x08000000u && a < 0x0C000000u; }

// Two SJIS bytes for an ASCII character (Font_AsciiToSjis).
bool ascii_to_sjis(char c, std::uint8_t &c0, std::uint8_t &c1) {
    if (c >= 'A' && c <= 'Z') { c0 = 0x82; c1 = static_cast<std::uint8_t>(0x60 + (c - 'A')); return true; }
    if (c >= 'a' && c <= 'z') { c0 = 0x82; c1 = static_cast<std::uint8_t>(0x81 + (c - 'a')); return true; }
    if (c >= '0' && c <= '9') { c0 = 0x82; c1 = static_cast<std::uint8_t>(0x4F + (c - '0')); return true; }
    static const struct { char c; std::uint16_t sjis; } kPunct[] = {
        {' ', 0x8140}, {'!', 0x8149}, {'"', 0x8168}, {'#', 0x8194}, {'$', 0x8190}, {'%', 0x8193}, {'&', 0x8195},
        {'\'', 0x8166}, {'(', 0x8169}, {')', 0x816A}, {'*', 0x8196}, {'+', 0x817B}, {',', 0x8143}, {'-', 0x817C},
        {'.', 0x8144}, {'/', 0x815E}, {':', 0x8146}, {';', 0x8147}, {'<', 0x8183}, {'=', 0x8181}, {'>', 0x8184},
        {'?', 0x8148}, {'@', 0x8197}, {'[', 0x816D}, {'\\', 0x818F}, {']', 0x816E}, {'^', 0x814F}, {'_', 0x8151},
        {'`', 0x814D}, {'{', 0x816F}, {'|', 0x8162}, {'}', 0x8170}, {'~', 0x8160},
    };
    for (const auto &p : kPunct)
        if (p.c == c) { c0 = static_cast<std::uint8_t>(p.sjis >> 8); c1 = static_cast<std::uint8_t>(p.sjis); return true; }
    return false;
}

struct Located {
    std::uint32_t block{0u};
    int col{0}, row{0};
};

bool find_glyph(const psprecomp::GuestMemory &m, std::uint32_t face, std::uint8_t c0, std::uint8_t c1, Located &out) {
    const int blocks = static_cast<std::int8_t>(m.load8(face + 0x25u));
    const std::uint32_t list = m.load32(face + 0x28u);
    if (!guest_address(list)) return false;
    const std::uint8_t h = static_cast<std::uint8_t>(static_cast<std::int8_t>(c0) * static_cast<std::int8_t>(c0) +
                                                     static_cast<std::int8_t>(c1));
    for (int b = 0; b < blocks; ++b) {
        const std::uint32_t block = list + static_cast<std::uint32_t>(b) * 0x18u;
        const int n = static_cast<std::int8_t>(m.load8(block + 0xAu));
        const std::uint32_t table = m.load32(block + 0xCu);
        if (n <= 0 || !guest_address(table)) continue;
        const std::uint32_t bucket = table + static_cast<std::uint32_t>(h) * static_cast<std::uint32_t>(n) * 4u;
        for (int k = 0; k < n; ++k) {
            const std::uint32_t key = bucket + static_cast<std::uint32_t>(n) * 2u + static_cast<std::uint32_t>(k) * 2u;
            const std::uint8_t k0 = m.load8(key), k1 = m.load8(key + 1u);
            if (k0 == 0u && k1 == 0u) break;
            if (k0 != c0 || k1 != c1) continue;
            const unsigned v = m.load16(bucket + static_cast<std::uint32_t>(k) * 2u) >> 4u;
            out.block = block;
            out.col = static_cast<int>(v & 63u);
            out.row = static_cast<int>((v >> 6u) & 63u);
            return true;
        }
    }
    return false;
}

// One texel of a font page as 0xAABBGGRR.
struct Page {
    std::uint32_t pixels{0u}, clut{0u};
    int width{0}, height{0}, buffer_width{0};
    bool swizzled{false};
};

bool read_page(const psprecomp::GuestMemory &m, std::uint32_t font, int index, Page &page) {
    const std::uint32_t set = m.load32(font + 0x50u + static_cast<std::uint32_t>(index) * 4u);
    if (!guest_address(set)) return false;
    const std::uint32_t entry = m.load32(set + 8u);
    if (!guest_address(entry)) return false;
    if (m.load8(entry + 0xEu) != 4u) return false;  // 4-bit CLUT is all the font uses
    page.pixels = m.load32(entry);
    page.clut = m.load32(entry + 4u);
    page.width = m.load16(entry + 8u);
    page.height = m.load16(entry + 0xAu);
    page.buffer_width = m.load16(entry + 0xCu);
    page.swizzled = m.load8(entry + 0x10u) == 0u;
    return guest_address(page.pixels) && guest_address(page.clut) && page.buffer_width >= 32 && page.width > 0 &&
           page.height > 0;
}

std::uint32_t texel(const psprecomp::GuestMemory &m, const Page &page, int x, int y) {
    if (x < 0 || y < 0 || x >= page.width || y >= page.height) return 0u;
    const std::uint32_t row_bytes = static_cast<std::uint32_t>(page.buffer_width) / 2u;
    const std::uint32_t byte_x = static_cast<std::uint32_t>(x) >> 1u;
    const std::uint32_t yy = static_cast<std::uint32_t>(y);
    const std::uint32_t offset = page.swizzled
        ? ((yy / 8u) * (row_bytes / 16u) + byte_x / 16u) * 128u + (yy % 8u) * 16u + byte_x % 16u
        : yy * row_bytes + byte_x;
    const std::uint8_t pair = m.load8(page.pixels + offset);
    const unsigned index = (x & 1) ? (pair >> 4u) : (pair & 15u);
    return m.load32(page.clut + index * 4u);
}

bool g_built = false;
int g_attempts = 0;

bool build(const psprecomp::GuestMemory &m) {
    const std::uint32_t task = m.load32(kFontMasterTask);
    if (!guest_address(task) || m.load8(task + 0x78u) == 0u) return false;
    const std::uint32_t font = m.load32(task + 0x70u);
    if (!guest_address(font) || m.load8(font + 0x42u) == 0u) return false;
    const std::uint32_t faces = m.load32(font + 0x9Cu);
    if (!guest_address(faces)) return false;

    Image atlas;
    atlas.width = atlas.height = kAtlas;
    atlas.rgba.assign(static_cast<std::size_t>(kAtlas) * kAtlas * 4u, 0u);
    std::array<HudFont, 3> fonts{};
    int slot_x = 0, slot_y = 0, row_h = 0, found = 0;
    for (int f = 0; f < 3; ++f) {
        const std::uint32_t face = faces + static_cast<std::uint32_t>(kFaces[f]) * 0x2Cu;
        const int cell_w = m.load16(face + 0x20u), cell_h = m.load16(face + 0x22u);
        if (cell_w <= 0 || cell_h <= 0 || cell_w > 64 || cell_h > 64) continue;
        HudFont &out = fonts[static_cast<std::size_t>(f)];
        out.cell_w = static_cast<float>(cell_w);
        out.cell_h = static_cast<float>(cell_h);
        out.space = static_cast<float>(static_cast<std::int8_t>(m.load8(face + 0x24u)));
        const int slot_w = (cell_w + 2) * kUpscale, slot_h = (cell_h + 2) * kUpscale;
        for (int i = 1; i < 95; ++i) {  // '!'..'~'; space is just an advance
            std::uint8_t c0 = 0u, c1 = 0u;
            Located at;
            if (!ascii_to_sjis(static_cast<char>(32 + i), c0, c1) || !find_glyph(m, face, c0, c1, at)) continue;
            Page page;
            if (!read_page(m, font, m.load16(at.block), page)) continue;
            if (slot_x + slot_w > kAtlas) { slot_x = 0; slot_y += row_h; row_h = 0; }
            if (slot_y + slot_h > kAtlas) break;
            const int gx = static_cast<std::int16_t>(m.load16(at.block + 6u)) + at.col * cell_w;
            const int gy = static_cast<std::int16_t>(m.load16(at.block + 8u)) + at.row * cell_h;
            for (int y = 0; y < cell_h; ++y)
                for (int x = 0; x < cell_w; ++x) {
                    const std::uint32_t c = texel(m, page, gx + x, gy + y);
                    for (int sy = 0; sy < kUpscale; ++sy)
                        for (int sx = 0; sx < kUpscale; ++sx) {
                            const std::size_t p = (static_cast<std::size_t>(slot_y + (y + 1) * kUpscale + sy) * kAtlas +
                                                   static_cast<std::size_t>(slot_x + (x + 1) * kUpscale + sx)) * 4u;
                            atlas.rgba[p] = static_cast<std::uint8_t>(c);
                            atlas.rgba[p + 1u] = static_cast<std::uint8_t>(c >> 8u);
                            atlas.rgba[p + 2u] = static_cast<std::uint8_t>(c >> 16u);
                            atlas.rgba[p + 3u] = static_cast<std::uint8_t>(c >> 24u);
                        }
                }
            const std::int8_t stride = static_cast<std::int8_t>(m.load8(at.block + 0x11u));
            const std::uint32_t widths = m.load32(at.block + 0x14u);
            int advance = cell_w;
            if (guest_address(widths))
                advance = static_cast<std::int8_t>(m.load8(widths + static_cast<std::uint32_t>(at.col + at.row * stride)));
            HudFontGlyph &g = out.glyphs[static_cast<std::size_t>(i)];
            g.present = true;
            g.advance = static_cast<float>(std::clamp(advance, 1, cell_w));
            const float inv = 1.0f / static_cast<float>(kAtlas);
            g.u0 = static_cast<float>(slot_x + kUpscale) * inv;
            g.v0 = static_cast<float>(slot_y + kUpscale) * inv;
            g.u1 = static_cast<float>(slot_x + kUpscale + cell_w * kUpscale) * inv;
            g.v1 = static_cast<float>(slot_y + kUpscale + cell_h * kUpscale) * inv;
            slot_x += slot_w;
            row_h = std::max(row_h, slot_h);
            ++found;
        }
    }
    if (found < 50) return false;
    const std::uint32_t texture = render_create_texture(atlas);
    if (texture == 0u) return false;
    for (int f = 0; f < 3; ++f) {
        fonts[static_cast<std::size_t>(f)].texture = texture;
        hud_set_font(f + 1, fonts[static_cast<std::size_t>(f)]);
    }
    return true;
}

} // namespace

bool game_font_ready(const psprecomp::GuestMemory &memory) {
    if (g_built) return true;
    // The font loads with the first menu; until then (and if anything about
    // it does not add up) the default font stands in. Retried now and then.
    if (g_attempts++ % 30 != 0) return false;
    try {
        g_built = build(memory);
    } catch (const std::exception &) {
        g_built = false;
    }
    return g_built;
}

void game_font_forget() { g_built = false; g_attempts = 0; }

} // namespace vcs::mod
