#pragma once
// The player's keys where the game shows a PSP button (mhfu_key_caps.cpp).

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp {
class Runtime;
class GuestMemory;
}

namespace mhfu {

// The first ten in the order of the game's codes in its texts (~B00 to ~B09).
enum class PspButton { Circle, Cross, Triangle, Square, L, R, Start, Select, Stick, Dpad, ItemBar, NextItem, PreviousItem };
// Whose keys: as the player's hands are now, a menu's, the field's (a hunt's or
// the town's, whichever it is), the town's, a hunt's.
enum class KeyPlace { Now, Menu, Field, Town, Hunt };

// Beside Windows' virtual-key codes: what is not one key.
constexpr int kWheelUp = 0x1001, kWheelDown = 0x1002;
constexpr int kWheelBoth = 0x1003, kArrowKeys = 0x1004, kWasdKeys = 0x1005, kDragTurn = 0x1006;
// Those of Windows' codes the rules need by name.
constexpr int kLeftClick = 0x01, kRightClick = 0x02, kMiddleClick = 0x04, kSideButton1 = 0x05, kSideButton2 = 0x06;
constexpr int kArrowLeft = 0x25, kArrowUp = 0x26, kArrowRight = 0x27, kArrowDown = 0x28;

// ---- The rules (mhfu_key_caps_rules.cpp), without the game ----

// What is written on a key: "E", "Tab", "Shift"; empty for what is drawn (the
// mouse, arrows) and for codes no key has.
std::string key_label(int key);
// Whether a cap can be drawn for it at all.
bool key_has_cap(int key);

// A cap in the game's own pixels: 16 high, wide 16 or 20, drawn in halves of
// one, 32 rows. Each cell is one of these colours; the letters come on top.
enum CapColour : std::uint8_t { kNone, kLine, kBody, kEdge, kShine, kLit, kLitEdge, kSeam, kMark, kCapColours };
struct CapPicture {
    int cells_w{}, cells_h{32};        // twice its size in the game's pixels
    std::vector<std::uint8_t> cells;   // CapColour, row by row
    // Where the letters go: the middle, and the most they may take (in cells).
    float text_x{}, text_y{}, text_w{};
    std::uint8_t at(int x, int y) const { return cells[static_cast<std::size_t>(y * cells_w + x)]; }
};
CapPicture draw_cap(int key, int wide);   // wide: 16 or 20

// The model in the shops' viewer, turned by hand: a node's matrix (rows of
// three, then its place) turned round `pivot` by yaw, then by pitch as the
// player sees it, and scaled.
struct ViewerTurn { float yaw{}, pitch{}, zoom{1.0f}; };
void turn_node(std::array<std::array<float, 3>, 4> &rows, const std::array<float, 3> &pivot, const ViewerTurn &turn);

// ---- In the game ----
void install_key_caps(psprecomp::Runtime &rt);
// On a page of ours, drawn over the picture: the key that does what the button does.
// False, and nothing drawn, where the PSP's own is to be shown.
bool draw_key_over(PspButton button, KeyPlace place, float x, float y, float size, std::uint32_t rgba);

} // namespace mhfu
