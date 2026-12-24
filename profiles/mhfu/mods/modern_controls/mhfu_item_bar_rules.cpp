// The item bar's rules, without the game (mhfu_item_bar.hpp).

#include "mhfu_item_bar.hpp"

#include <algorithm>

namespace mhfu {

int bar_step(const ItemBar &bar, int current, int direction) {
    if (current < 0 || current >= kBarSlots) current = direction > 0 ? kBarSlots - 1 : 0;
    for (int n = 1; n <= kBarSlots; ++n) {
        const int slot = ((current + direction * n) % kBarSlots + kBarSlots) % kBarSlots;
        if (bar[static_cast<std::size_t>(slot)].on_bar) return slot;
    }
    return -1;
}

void QuickKeys::fill(const ItemBar &bar) {
    for (std::uint16_t &key : item) {
        if (key != 0u) continue;
        for (const BarSlot &s : bar)
            if (s.on_bar && s.count > 0u && std::find(item.begin(), item.end(), s.item) == item.end()) {
                key = s.item;
                break;
            }
    }
}

int QuickKeys::slot(const ItemBar &bar, int key) const {
    if (key < 0 || key >= kQuickKeys || item[static_cast<std::size_t>(key)] == 0u) return -1;
    for (int i = 0; i < kBarSlots; ++i) {
        const BarSlot &s = bar[static_cast<std::size_t>(i)];
        if (s.on_bar && s.count > 0u && s.item == item[static_cast<std::size_t>(key)]) return i;
    }
    return -1;
}

namespace {
// Vblanks. Putting the weapon away takes about 50 (run bar3).
constexpr std::uint64_t kAgain = 16u, kGiveUp = 240u;
constexpr int kTries = 4;
}  // namespace

void QuickUse::start(std::uint64_t now) {
    on_ = true;
    pressed_ = false;
    tries_ = 0;
    next_ = now;
    deadline_ = now + kGiveUp;
}

bool QuickUse::step(std::uint64_t now, bool drawn, bool free) {
    if (!on_) return false;
    // Busy right after the press for the item: the hunter is using it.
    if ((pressed_ && !drawn && !free) || now >= deadline_) {
        on_ = false;
        return false;
    }
    if (!free || now < next_) return false;
    if (!drawn) {
        if (tries_ == kTries) {
            on_ = false;
            return false;
        }
        ++tries_;
        pressed_ = true;
    }
    next_ = now + kAgain;
    return true;
}

}  // namespace mhfu
