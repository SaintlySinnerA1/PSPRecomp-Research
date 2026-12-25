// The key pictures' and the turning model's rules, without the game.
#include "mhfu_key_caps.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace mhfu;

namespace {
int g_failed = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++g_failed;
}
int count(const CapPicture &p, CapColour c) {
    int n = 0;
    for (const std::uint8_t cell : p.cells) n += cell == c ? 1 : 0;
    return n;
}
bool near(float a, float b) { return std::abs(a - b) < 1e-3f; }
} // namespace

int main() {
    check(key_label('E') == "E" && key_label(0x09) == "Tab" && key_label(0xA0) == "Shift" && key_label(0x72) == "F3", "names of keys");
    check(key_label(kRightClick).empty() && key_label(kArrowKeys).empty() && key_label(0).empty(), "what is drawn has no name");
    check(!key_has_cap(0) && !key_has_cap(0xF0) && key_has_cap('F') && key_has_cap(kLeftClick) && key_has_cap(kWheelBoth), "what has a picture");
    for (const int key : {int{'E'}, 0x09, kLeftClick, kRightClick, kMiddleClick, kWheelUp, kWheelDown, kWheelBoth, kDragTurn, kArrowKeys, kArrowLeft, kWasdKeys})
        for (const int wide : {16, 20}) {
            const CapPicture p = draw_cap(key, wide);
            check(p.cells_w == wide * 2 && p.cells.size() == static_cast<std::size_t>(p.cells_w * 32), "its size");
            check(count(p, kBody) > 60 && count(p, kLine) > 60, "it is there");
            const bool mouse = key < kArrowLeft && key != 0x09 || key >= kWheelUp && key <= kWheelBoth || key == kDragTurn;
            check((count(p, kLit) > 0) == mouse, "a mouse has a part lit, a key has none");
        }
    // Left and right are lit on their own sides.
    const CapPicture left = draw_cap(kLeftClick, 16), right = draw_cap(kRightClick, 16);
    int left_side = 0, right_side = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            if (left.at(x, y) == kLit) left_side += x < 16 ? 1 : -1000;
            if (right.at(x, y) == kLit) right_side += x >= 16 ? 1 : -1000;
        }
    check(left_side > 20 && right_side > 20, "the lit button's side");
    // A one-letter key keeps its shape where the game had a wide button.
    int first = 40;
    const CapPicture wide = draw_cap('Z', 20);
    for (int x = 0; x < wide.cells_w; ++x) if (wide.at(x, 10) != kNone) { first = x; break; }
    check(first == 5, "a letter's key in the middle of a wide place");

    const std::array<float, 3> pivot{10.0f, 20.0f, 30.0f};
    std::array<std::array<float, 3>, 4> rows{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {10.0f, 20.0f, 40.0f}}};
    auto same = rows;
    turn_node(same, pivot, {});
    check(same == rows, "no turn changes nothing");
    turn_node(rows, pivot, {1.5707963f, 0.0f, 2.0f});
    // What was nearer than the pivot goes right as the hand does; its distance doubles.
    check(near(rows[3][0], 30.0f) && near(rows[3][1], 20.0f) && near(rows[3][2], 30.0f), "a turn to the right");
    check(near(rows[2][0], 2.0f) && near(rows[0][2], -2.0f), "the axes with it");
    std::array<std::array<float, 3>, 4> down{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {10.0f, 20.0f, 40.0f}}};
    turn_node(down, pivot, {0.0f, 0.5f, 1.0f});
    check(down[3][1] < 20.0f && near(down[3][0], 10.0f), "a pull down brings the near side down");
    // The tilt is the player's, whichever way the model has been turned.
    std::array<std::array<float, 3>, 4> both{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.0f, 20.0f, 30.0f}}};
    turn_node(both, pivot, {1.5707963f, 0.5f, 1.0f});
    check(near(both[3][0], 10.0f) && both[3][1] < 20.0f, "first round, then down");
    if (g_failed == 0) std::printf("key caps: ok\n");
    return g_failed == 0 ? 0 : 1;
}
