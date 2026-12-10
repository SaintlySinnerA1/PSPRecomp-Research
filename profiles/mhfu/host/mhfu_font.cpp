// sceLibFont for MHFU, drawn from a host font instead of the PSP's firmware
// PGF fonts (which we do not ship). MHFU opens one system font at boot
// (sub_08892E7C) and later draws glyphs with sceFontGetCharInfo /
// sceFontGetCharGlyphImage (sub_08893444). Glyphs come from Windows GDI
// (GetGlyphOutlineW, 65 grey levels) and are written in the requested PSP
// pixel format, additively, as the PSP does.
//
// Structure layouts (PGFFontInfo 264 bytes, PGFCharInfo 60 bytes, GlyphImage
// 24 bytes) and pixel rules follow the documented PSP behaviour.
#include "mhfu_hle.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <iterator>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::Runtime;

// Handles live in host-only memory, so a game that peeks at one reads zeros.
constexpr std::uint32_t kLibHandle = 0x0BFFF100u;
constexpr std::uint32_t kFontHandle = 0x0BFFF200u;
// The PSP system font: 10 pt at 128 dpi, about 18 px per em.
constexpr int kPixelHeight = 18;

struct HostGlyph {
    int width = 0, height = 0;  // bitmap size
    int left = 0, top = 0;      // bitmap origin relative to the pen (top: above baseline)
    int advance = 0;            // horizontal advance in pixels
    std::vector<std::uint8_t> pixels;  // 0..15, row-major
};

struct HostFont {
    bool ready = false;
    int ascent = 15, descent = 4, max_width = 18, max_advance = 18;
    std::unordered_map<std::uint32_t, HostGlyph> glyphs;
#ifdef _WIN32
    HDC dc = nullptr;
    HFONT font = nullptr;
#endif
};
HostFont g_font;

void ensure_font() {
    if (g_font.ready) return;
    g_font.ready = true;
#ifdef _WIN32
    g_font.dc = CreateCompatibleDC(nullptr);
    g_font.font = CreateFontW(-kPixelHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              VARIABLE_PITCH | FF_SWISS, L"Arial");
    if (g_font.dc != nullptr && g_font.font != nullptr) {
        SelectObject(g_font.dc, g_font.font);
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(g_font.dc, &metrics)) {
            g_font.ascent = metrics.tmAscent;
            g_font.descent = metrics.tmDescent;
            // tmMaxCharWidth spans all of Arial's Unicode glyphs (far wider
            // than any Latin letter) and MHFU lays menus out in cells of the
            // max glyph width, so measure printable ASCII like a PGF font.
            int widest = 0;
            for (wchar_t c = 0x21; c < 0x7F; ++c) {
                SIZE size{};
                if (GetTextExtentPoint32W(g_font.dc, &c, 1, &size)) widest = std::max(widest, static_cast<int>(size.cx));
            }
            g_font.max_width = widest > 0 ? widest : metrics.tmAveCharWidth * 2;
            g_font.max_advance = g_font.max_width;
        }
    }
#endif
}

const HostGlyph &glyph_for(std::uint32_t code) {
    ensure_font();
    if (const auto found = g_font.glyphs.find(code); found != g_font.glyphs.end()) return found->second;
    HostGlyph glyph;
    glyph.advance = kPixelHeight / 3;
#ifdef _WIN32
    if (g_font.dc != nullptr && code <= 0xFFFFu) {
        // Arial has no symbols such as ★ (the Elder's quest levels): GDI
        // would draw its missing-glyph box. Take those from a fallback font.
        const wchar_t wide = static_cast<wchar_t>(code);
        WORD index = 0;
        HGDIOBJ previous = nullptr;
        if (code >= 0x20u && GetGlyphIndicesW(g_font.dc, &wide, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR &&
            index == 0xFFFFu) {
            // Symbols first (★), then CJK fonts that ship with Windows for
            // the brackets 《》 around dialog titles ("《Abandon Quest》").
            static const wchar_t *const kFallbacks[] = {L"Segoe UI Symbol", L"Yu Gothic UI", L"MS Gothic",
                                                        L"Microsoft YaHei"};
            static HFONT fonts[std::size(kFallbacks)] = {};
            const wchar_t *used = nullptr;
            for (std::size_t i = 0; i < std::size(kFallbacks) && used == nullptr; ++i) {
                if (fonts[i] == nullptr)
                    fonts[i] = CreateFontW(-kPixelHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                           VARIABLE_PITCH | FF_SWISS, kFallbacks[i]);
                if (fonts[i] == nullptr) continue;
                const HGDIOBJ before = SelectObject(g_font.dc, fonts[i]);
                WORD fallback_index = 0;
                if (GetGlyphIndicesW(g_font.dc, &wide, 1, &fallback_index, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR &&
                    fallback_index != 0xFFFFu) {
                    previous = before;
                    used = kFallbacks[i];
                } else {
                    SelectObject(g_font.dc, before);
                }
            }
            if (std::getenv("PSPRECOMP_FONT_DIAG") != nullptr)
                std::fprintf(stderr, "[font] U+%04X not in Arial, using %ls\n", static_cast<unsigned>(code),
                             used != nullptr ? used : L"nothing (missing-glyph box)");
        }
        GLYPHMETRICS metrics{};
        const MAT2 identity{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        const DWORD size = GetGlyphOutlineW(g_font.dc, code, GGO_GRAY8_BITMAP, &metrics, 0, nullptr, &identity);
        glyph.advance = metrics.gmCellIncX;
        if (size != GDI_ERROR && size != 0u) {
            std::vector<std::uint8_t> raw(size);
            GetGlyphOutlineW(g_font.dc, code, GGO_GRAY8_BITMAP, &metrics, size, raw.data(), &identity);
            glyph.width = static_cast<int>(metrics.gmBlackBoxX);
            glyph.height = static_cast<int>(metrics.gmBlackBoxY);
            glyph.left = metrics.gmptGlyphOrigin.x;
            glyph.top = metrics.gmptGlyphOrigin.y;
            const int pitch = (glyph.width + 3) & ~3;  // rows are DWORD-aligned
            glyph.pixels.resize(static_cast<std::size_t>(glyph.width) * glyph.height);
            for (int y = 0; y < glyph.height; ++y)
                for (int x = 0; x < glyph.width; ++x)
                    glyph.pixels[static_cast<std::size_t>(y) * glyph.width + x] =
                        static_cast<std::uint8_t>((raw[static_cast<std::size_t>(y) * pitch + x] * 15 + 32) / 64);
        }
        if (previous != nullptr) SelectObject(g_font.dc, previous);
    }
#else
    (void)code;
#endif
    return g_font.glyphs.emplace(code, std::move(glyph)).first->second;
}

void store_float(Runtime &rt, std::uint32_t address, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, 4);
    rt.memory().store32(address, bits);
}

void write_error(Runtime &rt, std::uint32_t address) {
    if (address != 0u && rt.memory().contains(address, 4u)) rt.memory().store32(address, 0u);
}

// PGFFontInfo (264 bytes).
void write_font_info(Runtime &rt, std::uint32_t info) {
    ensure_font();
    auto &memory = rt.memory();
    memory.zero(info, 264u);
    const int height = g_font.ascent + g_font.descent;
    const std::int32_t fixed[10] = {g_font.max_width * 64, height * 64, g_font.ascent * 64, -g_font.descent * 64,
                                    0, g_font.ascent * 64, 0, g_font.ascent * 64, g_font.max_advance * 64,
                                    height * 64};
    for (int i = 0; i < 10; ++i) {
        memory.store32(info + i * 4u, static_cast<std::uint32_t>(fixed[i]));
        store_float(rt, info + 40u + i * 4u, static_cast<float>(fixed[i]) / 64.0f);
    }
    memory.store16(info + 80u, static_cast<std::uint16_t>(g_font.max_width));
    memory.store16(info + 82u, static_cast<std::uint16_t>(height));
    memory.store32(info + 84u, 0xFFFFu);  // numGlyphs
    memory.store32(info + 88u, 0u);       // shadowMapLength
    // PGFFontStyle at 92.
    store_float(rt, info + 92u, 10.0f);    // fontH
    store_float(rt, info + 96u, 10.0f);    // fontV
    store_float(rt, info + 100u, 128.0f);  // fontHRes
    store_float(rt, info + 104u, 128.0f);  // fontVRes
    memory.store16(info + 112u, 1u);       // fontFamily: sans-serif
    memory.store16(info + 114u, 1u);       // fontStyle: regular
    memory.store16(info + 118u, 2u);       // fontLanguage: Latin
    static constexpr char kName[] = "Host Sans (Arial)";
    memory.copy_in(info + 124u, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(kName), sizeof(kName)));
    memory.store8(info + 260u, 4u);  // BPP
}

// PGFCharInfo (60 bytes).
void write_char_info(Runtime &rt, std::uint32_t info, const HostGlyph &glyph) {
    auto &memory = rt.memory();
    memory.zero(info, 60u);
    const std::int32_t values[14] = {
        glyph.width, glyph.height, glyph.left, glyph.top,
        glyph.width * 64, glyph.height * 64, g_font.ascent * 64, -g_font.descent * 64,
        glyph.left * 64, glyph.top * 64, 0, 0,
        glyph.advance * 64, (g_font.ascent + g_font.descent) * 64};
    for (int i = 0; i < 14; ++i) memory.store32(info + i * 4u, static_cast<std::uint32_t>(values[i]));
}

// GlyphImage: pixelFormat, xPos64, yPos64, bufWidth u16, bufHeight u16,
// bytesPerLine u16, pad, bufferPtr. The bitmap's top-left lands at
// (xPos64 >> 6, yPos64 >> 6); values add onto what is there.
void draw_glyph(Runtime &rt, std::uint32_t image, const HostGlyph &glyph) {
    auto &memory = rt.memory();
    if (!memory.contains(image, 24u)) return;
    const std::uint32_t format = memory.load32(image);
    const int x0 = static_cast<std::int32_t>(memory.load32(image + 4u)) >> 6;
    const int y0 = static_cast<std::int32_t>(memory.load32(image + 8u)) >> 6;
    const int buf_width = memory.load16(image + 12u);
    const int buf_height = memory.load16(image + 14u);
    const int pitch = memory.load16(image + 16u);
    const std::uint32_t buffer = memory.load32(image + 20u);
    if (format > 4u) return;
    static constexpr int kBytes[5] = {0, 0, 1, 3, 4};
    for (int y = 0; y < glyph.height; ++y) {
        for (int x = 0; x < glyph.width; ++x) {
            const int value = glyph.pixels[static_cast<std::size_t>(y) * glyph.width + x];
            const int px = x0 + x, py = y0 + y;
            if (value == 0 || px < 0 || py < 0 || px >= buf_width || py >= buf_height) continue;
            const std::uint32_t address = buffer + static_cast<std::uint32_t>(py * pitch) +
                                          static_cast<std::uint32_t>(kBytes[format] == 0 ? px / 2 : px * kBytes[format]);
            if (!memory.contains(address, kBytes[format] == 0 ? 1u : static_cast<std::uint32_t>(kBytes[format]))) continue;
            if (format <= 1u) {
                const int shift = ((px & 1) != static_cast<int>(format)) ? 4 : 0;
                const std::uint8_t old = memory.load8(address);
                const int sum = std::min(((old >> shift) & 0xF) + value, 15);
                memory.store8(address, static_cast<std::uint8_t>((old & ~(0xF << shift)) | (sum << shift)));
            } else {
                const int add = value * 17;
                for (int c = 0; c < kBytes[format]; ++c) {
                    const int sum = std::min(memory.load8(address + c) + add, 255);
                    memory.store8(address + c, static_cast<std::uint8_t>(sum));
                }
            }
        }
    }
}

} // namespace

void install_font_hle(Runtime &runtime) {
    runtime.register_hle("sceLibFont", 0x67F17ED7u, [](Runtime &rt, AllegrexContext &ctx) {  // NewLib(params, *err)
        write_error(rt, ctx.gpr[5]);
        ctx.set_gpr(2, kLibHandle);
    });
    runtime.register_hle("sceLibFont", 0x574B6FBCu, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });  // DoneLib
    runtime.register_hle("sceLibFont", 0x27F6E642u, [](Runtime &rt, AllegrexContext &ctx) {  // GetNumFontList(lib, *err)
        write_error(rt, ctx.gpr[5]);
        ctx.set_gpr(2, 1u);
    });
    runtime.register_hle("sceLibFont", 0x099EF33Cu, [](Runtime &rt, AllegrexContext &ctx) {  // FindOptimumFont(lib, style, *err)
        write_error(rt, ctx.gpr[6]);
        ctx.set_gpr(2, 0u);
    });
    runtime.register_hle("sceLibFont", 0xA834319Du, [](Runtime &rt, AllegrexContext &ctx) {  // Open(lib, index, mode, *err)
        write_error(rt, ctx.gpr[7]);
        ctx.set_gpr(2, kFontHandle);
    });
    runtime.register_hle("sceLibFont", 0x3AEA8CB6u, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });  // Close
    runtime.register_hle("sceLibFont", 0x0DA7535Eu, [](Runtime &rt, AllegrexContext &ctx) {  // GetFontInfo(font, *info)
        if (!rt.memory().contains(ctx.gpr[5], 264u)) { ctx.set_gpr(2, 0x80460003u); return; }
        write_font_info(rt, ctx.gpr[5]);
        ctx.set_gpr(2, 0u);
    });
    runtime.register_hle("sceLibFont", 0xDCC80C2Fu, [](Runtime &rt, AllegrexContext &ctx) {  // GetCharInfo(font, code, *info)
        if (!rt.memory().contains(ctx.gpr[6], 60u)) { ctx.set_gpr(2, 0x80460003u); return; }
        write_char_info(rt, ctx.gpr[6], glyph_for(ctx.gpr[5]));
        ctx.set_gpr(2, 0u);
    });
    runtime.register_hle("sceLibFont", 0x980F4895u, [](Runtime &rt, AllegrexContext &ctx) {  // GetCharGlyphImage(font, code, *image)
        draw_glyph(rt, ctx.gpr[6], glyph_for(ctx.gpr[5]));
        if (ctx.gpr[5] >= 0x80u && std::getenv("PSPRECOMP_FONT_DIAG") != nullptr && rt.memory().contains(ctx.gpr[6], 24u)) {
            auto &m = rt.memory();
            std::fprintf(stderr, "[font] glyph U+%04X format %u at (%d,%d) into 0x%08X pitch %u (%ux%u)\n",
                         static_cast<unsigned>(ctx.gpr[5]), m.load32(ctx.gpr[6]),
                         static_cast<std::int32_t>(m.load32(ctx.gpr[6] + 4u)) >> 6,
                         static_cast<std::int32_t>(m.load32(ctx.gpr[6] + 8u)) >> 6, m.load32(ctx.gpr[6] + 20u),
                         m.load16(ctx.gpr[6] + 16u), m.load16(ctx.gpr[6] + 12u), m.load16(ctx.gpr[6] + 14u));
        }
        ctx.set_gpr(2, 0u);
    });
}

} // namespace mhfu
