#pragma once
// The item bar from the keys: the wheel steps along it at once, and 1 to 4 use
// its first four items, putting the weapon away first. The game itself moves
// the bar only after L has been held alone for eight of its frames, so L and
// circle pressed together do nothing.
// PSPRECOMP_MHFU_ITEM_BAR=0 leaves the bar to those button presses.

#include <array>
#include <cstdint>

namespace psprecomp { class GuestMemory; }

namespace mhfu {

constexpr int kBarSlots = 24;
constexpr int kQuickKeys = 4;

struct BarSlot {
    std::uint16_t item{};
    std::uint16_t count{};
    bool on_bar{};   // the game's bar stops at it
};
using ItemBar = std::array<BarSlot, kBarSlots>;

// The next slot (direction 1) or the one before (-1) with an item the bar
// shows, round the ends, as the game steps; -1 when there is none.
int bar_step(const ItemBar &bar, int current, int direction);

// Which item each key uses. A key keeps its item for the whole quest, also
// when the last one is used up; a key without one takes the first item of the
// bar no other key has.
struct QuickKeys {
    std::array<std::uint16_t, kQuickKeys> item{};
    void fill(const ItemBar &bar);
    int slot(const ItemBar &bar, int key) const;   // -1: none left
};

// One use of an item, from the key press until the hunter starts it: square
// puts a drawn weapon away, and square uses the item once the hands are free.
class QuickUse {
public:
    void start(std::uint64_t now);
    void cancel() { on_ = false; }
    [[nodiscard]] bool on() const { return on_; }
    // Once a vblank; free: the hunter can act. True: press square now.
    bool step(std::uint64_t now, bool drawn, bool free);

private:
    bool on_{false};
    bool pressed_{false};
    int tries_{0};
    std::uint64_t next_{0}, deadline_{0};
};

// Once a vblank; hunter: the player's, or 0.
void item_bar_vblank(psprecomp::GuestMemory &m, std::uint32_t hunter, bool drawn, bool menu);
bool item_bar_enabled();

}  // namespace mhfu
