// Letters as the game shows them: Arial (mhfu_font.cpp), each in a cell of the
// same width. Used by the guild's list and the mod manager.

#include "mhfu_letters.hpp"

#include "mod_assets.hpp"
#include "mod_render.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mhfu {
namespace {
constexpr int kFont = 1, kCellW = 40, kCellH = 64, kAcross = 12;
} // namespace

void letters_ready() {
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
void letters(float x, float y, const std::string &s, std::uint32_t rgba, int align, float size, float a) {
    vcs::mod::hud_text(x + 0.9f, y + 0.9f, s, size, vcs::mod::pack_rgba(0.0f, 0.0f, 0.0f, a), align, kFont);
    vcs::mod::hud_text(x, y, s, size, rgba, align, kFont);
}
float letters_width(const std::string &s, float size) { return vcs::mod::hud_text_width(s, size, kFont); }

} // namespace mhfu
