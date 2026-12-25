// The rules of the key caps and of the turning model, without the game
// (profiles/mhfu/tests/key_caps_test.cpp).

#include "mhfu_key_caps.hpp"

#include <algorithm>
#include <cmath>

namespace mhfu {

std::string key_label(int key) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return std::string(1, static_cast<char>(key));
    if (key >= 0x70 && key <= 0x7B) return "F" + std::to_string(key - 0x6F);
    if (key >= 0x60 && key <= 0x69) return "N" + std::to_string(key - 0x60);
    switch (key) {
    case 0x08: return "Back";
    case 0x09: return "Tab";
    case 0x0D: return "Enter";
    case 0x10: case 0xA0: case 0xA1: return "Shift";
    case 0x11: case 0xA2: case 0xA3: return "Ctrl";
    case 0x12: case 0xA4: case 0xA5: return "Alt";
    case 0x14: return "Caps";
    case 0x1B: return "Esc";
    case 0x20: return "Space";
    case 0x21: return "PgUp";
    case 0x22: return "PgDn";
    case 0x23: return "End";
    case 0x24: return "Home";
    case 0x2D: return "Ins";
    case 0x2E: return "Del";
    case 0xBA: return ";";
    case 0xBB: return "=";
    case 0xBC: return ",";
    case 0xBD: return "-";
    case 0xBE: return ".";
    case 0xBF: return "/";
    case 0xC0: return "`";
    case 0xDB: return "[";
    case 0xDC: return "\\";
    case 0xDD: return "]";
    case 0xDE: return "'";
    case kSideButton1: return "M4";
    case kSideButton2: return "M5";
    case kWasdKeys: return "WASD";
    default: return {};
    }
}

namespace {
bool is_mouse(int key) {
    return key == kLeftClick || key == kRightClick || key == kMiddleClick || key == kWheelUp || key == kWheelDown || key == kWheelBoth || key == kDragTurn;
}
bool is_arrows(int key) { return key == kArrowKeys || (key >= kArrowLeft && key <= kArrowDown); }

struct Canvas {
    CapPicture &p;
    void set(int x, int y, CapColour c) {
        if (x >= 0 && y >= 0 && x < p.cells_w && y < p.cells_h) p.cells[static_cast<std::size_t>(y * p.cells_w + x)] = c;
    }
    void box(int x, int y, int w, int h, CapColour c) {
        for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) set(x + i, y + j, c);
    }
    // A triangle of `n` rows with its point first; direction 0 up, 1 down, 2 left, 3 right.
    void arrow(int cx, int cy, int n, int direction, CapColour c) {
        for (int k = 0; k < n; ++k)
            for (int i = -k; i < k + 2; ++i) {
                const int along = direction == 0 || direction == 2 ? k : n - 1 - k;
                if (direction < 2) set(cx - 1 + i, cy + along, c);
                else set(cx + along, cy - 1 + i, c);
            }
    }
    // A dark line round everything that is there.
    void outline() {
        const std::vector<std::uint8_t> was = p.cells;
        const auto there = [&](int x, int y) { return x >= 0 && y >= 0 && x < p.cells_w && y < p.cells_h && was[static_cast<std::size_t>(y * p.cells_w + x)] != kNone; };
        for (int y = 0; y < p.cells_h; ++y)
            for (int x = 0; x < p.cells_w; ++x)
                if (!there(x, y) && (there(x - 1, y) || there(x + 1, y) || there(x, y - 1) || there(x, y + 1))) set(x, y, kLine);
    }
};

void key_shape(Canvas &c, int x, int w) {
    // Two cells of dark line, the top, and the front edge below it.
    c.box(x, 1, w, 30, kLine);
    c.box(x + 2, 3, w - 4, 20, kBody);
    c.box(x + 2, 23, w - 4, 6, kEdge);
    c.box(x + 2, 3, w - 4, 1, kShine);
    c.box(x + 2, 3, 1, 20, kShine);
    for (const int corner : {x, x + w - 1}) {
        c.set(corner, 1, kNone);
        c.set(corner, 30, kNone);
    }
}

void mouse_shape(Canvas &c, int x, bool left, bool right, bool wheel) {
    constexpr int kW = 20, kH = 30, kTop = 1, kSplit = 13;
    const auto inside = [](float px, float py, float inset) {
        const float w = static_cast<float>(kW) - 2.0f * inset, h = static_cast<float>(kH) - 2.0f * inset;
        px -= inset, py -= inset;
        if (px < 0.0f || py < 0.0f || px > w || py > h) return false;
        const float r = 9.0f - inset;
        const float dx = std::max({r - px, px - (w - r), 0.0f}), dy = std::max({r - py, py - (h - r), 0.0f});
        return dx * dx + dy * dy <= r * r;
    };
    for (int j = 0; j < kH; ++j)
        for (int i = 0; i < kW; ++i) {
            const float px = static_cast<float>(i) + 0.5f, py = static_cast<float>(j) + 0.5f;
            if (!inside(px, py, 0.0f)) continue;
            CapColour colour = kLine;
            if (inside(px, py, 2.0f)) {
                const bool l = i < kW / 2;
                colour = j < kSplit ? ((l && left) || (!l && right) ? kLit : kBody) : j > kH - 8 ? kEdge : kBody;
                if (j == kSplit || (j < kSplit && (i == kW / 2 - 1 || i == kW / 2))) colour = kSeam;
            }
            c.set(x + i, kTop + j, colour);
        }
    c.box(x + kW / 2 - 3, kTop + 4, 6, 8, kLine);
    c.box(x + kW / 2 - 2, kTop + 5, 4, 6, wheel ? kLit : kEdge);
}
} // namespace

bool key_has_cap(int key) { return key != 0 && (is_mouse(key) || is_arrows(key) || !key_label(key).empty()); }

CapPicture draw_cap(int key, int wide) {
    CapPicture p;
    p.cells_w = wide * 2;
    p.cells.assign(static_cast<std::size_t>(p.cells_w * p.cells_h), kNone);
    Canvas c{p};
    if (is_mouse(key)) {
        const bool up = key == kWheelUp || key == kWheelBoth, down = key == kWheelDown || key == kWheelBoth, turn = key == kDragTurn;
        // With arrows beside it the two together are in the middle.
        const int x = up || down ? (p.cells_w - 30) / 2 : (p.cells_w - 20) / 2;
        if (up) c.arrow(x + 26, 8, 4, 0, kMark);
        if (down) c.arrow(x + 26, 19, 4, 1, kMark);
        if (turn) {
            c.arrow(x - 5, 16, 4, 2, kMark);
            c.arrow(x + 21, 16, 4, 3, kMark);
        }
        if (up || down || turn) c.outline();
        mouse_shape(c, x, key == kLeftClick || turn, key == kRightClick, key == kMiddleClick || up || down);
        return p;
    }
    const std::string label = key_label(key);
    const bool square = label.size() <= 1;
    const int w = square ? 30 : p.cells_w, x = (p.cells_w - w) / 2;
    key_shape(c, x, w);
    p.text_x = static_cast<float>(x) + static_cast<float>(w) * 0.5f;
    p.text_y = 13.5f;
    p.text_w = static_cast<float>(w - 7);
    if (is_arrows(key)) {
        const int cx = x + w / 2, cy = 13;
        const bool all = key == kArrowKeys;
        const int n = all ? 4 : 6;
        if (all || key == kArrowUp) c.arrow(cx, all ? cy - 8 : cy - 3, n, 0, kLine);
        if (all || key == kArrowDown) c.arrow(cx, all ? cy + 4 : cy - 3, n, 1, kLine);
        if (all || key == kArrowLeft) c.arrow(all ? cx - 10 : cx - 3, cy, n, 2, kLine);
        if (all || key == kArrowRight) c.arrow(all ? cx + 6 : cx - 3, cy, n, 3, kLine);
    }
    return p;
}

void turn_node(std::array<std::array<float, 3>, 4> &rows, const std::array<float, 3> &pivot, const ViewerTurn &turn) {
    const float cy = std::cos(turn.yaw), sy = std::sin(turn.yaw), cp = std::cos(turn.pitch), sp = std::sin(turn.pitch);
    // A point as a row: first round the upright axis, then round the one across the picture.
    const auto turned = [&](std::array<float, 3> v) {
        const float x = v[0] * cy + v[2] * sy, z = -v[0] * sy + v[2] * cy;
        return std::array<float, 3>{x * turn.zoom, (v[1] * cp - z * sp) * turn.zoom, (v[1] * sp + z * cp) * turn.zoom};
    };
    for (int r = 0; r < 3; ++r) rows[static_cast<std::size_t>(r)] = turned(rows[static_cast<std::size_t>(r)]);
    std::array<float, 3> from{};
    for (std::size_t k = 0; k < 3; ++k) from[k] = rows[3][k] - pivot[k];
    from = turned(from);
    for (std::size_t k = 0; k < 3; ++k) rows[3][k] = from[k] + pivot[k];
}

} // namespace mhfu
