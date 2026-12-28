#include "mhfu_paper.hpp"

#include "mhfu_key_caps.hpp"
#include "mod_assets.hpp"
#include "mod_render.hpp"

#include "psprecomp/guest_memory.hpp"

#include <cstdio>

namespace mhfu {
namespace {

// ---- The game's sheet of signs: 256 x 256, a byte a dot, 256 colours of 32 bit,
// in the console's order of 16 x 8 blocks. There from the title on.
constexpr std::uint32_t kSheet = 0x09156BA0u, kColours = 0x09166BB0u;
constexpr int kSide = 256;
struct Part { float x, y, w, h; };
constexpr Part kPaper{88, 96, 131, 128};
constexpr Part kSigns[] = {{224, 138, 24, 16}, {48, 0, 15, 15}, {16, 0, 15, 15}, {0, 0, 15, 15}};   // by PaperSign
std::uint32_t g_sheet = 0u;

}  // namespace

void paper_ready(const psprecomp::GuestMemory &m) {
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
        if (!said) std::fprintf(stderr, "[mhfu] a page: the game's paper is not where it was, plain instead\n");
        said = true;
        return;
    }
    g_sheet = vcs::mod::render_create_texture(image);
}

namespace {
void part(const Part &p, float x, float y, float w, float h, std::uint32_t rgba) {
    if (g_sheet == 0u) return;
    constexpr float s = kSide;
    vcs::mod::hud_image(g_sheet, x, y, w, h, rgba, p.x / s, p.y / s, (p.x + p.w) / s, (p.y + p.h) / s);
}
}  // namespace

void paper(float x, float y, float w, float h) {
    if (g_sheet != 0u) part(kPaper, x, y, w, h, vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 1.0f));
    else vcs::mod::hud_rect(x, y, w, h, vcs::mod::pack_rgba(0.45f, 0.42f, 0.37f, 0.96f));
}
void paper_sign(PaperSign sign, float x, float y, float w, float h, std::uint32_t rgba) {
    constexpr PspButton buttons[] = {PspButton{}, PspButton::Square, PspButton::Cross, PspButton::Circle};
    if (sign != PaperSign::Green && draw_key_over(buttons[static_cast<int>(sign)], KeyPlace::Now, x, y, h, rgba)) return;
    part(kSigns[static_cast<int>(sign)], x, y, w, h, rgba);
}

}  // namespace mhfu
