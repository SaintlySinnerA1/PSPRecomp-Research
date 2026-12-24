// The item bar from the keys (mhfu_item_bar.hpp): reads the pouch and moves
// the selection. The addresses of the selection and of the item table are
// Pokee's (MIT; THIRD_PARTY.md), checked in our RAM dumps (LEARNINGS
// 2026-12-24, "The wheel never moved the item bar").

#include "mhfu_item_bar.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_overlays.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mhfu {
namespace {

constexpr std::uint32_t kGameSysPointer = 0x089CC558u;
constexpr std::uint32_t kLocalHunter = 0x28u;    // GameSys: the player's number, u8
constexpr std::uint32_t kPouch = 0x6AEA6u;       // GameSys: 24 x (u16 id, u16 count)
constexpr std::uint32_t kHunterNumber = 486u;    // the hunter: u16
constexpr std::uint32_t kSelected = 1608u;       // the hunter: the selected pouch slot, u16
constexpr std::uint32_t kPadState = 1556u;       // the hunter: 0x24 set while the hands are free (run bar3)
constexpr std::uint32_t kHandsFree = 0x24u;
constexpr std::uint32_t kItemTable = 0x0899D2B8u, kItemRecord = 24u;   // bit 0 of byte 1: on the bar

QuickKeys g_keys;
QuickUse g_use;
std::uint64_t g_now = 0u;
bool g_hunt = false;

}  // namespace

bool item_bar_enabled() {
    // PSPRECOMP_MHFU_ITEM_BAR=0: the wheel presses L and circle, 1 to 4 do nothing.
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_ITEM_BAR"); return v == nullptr || *v != '0'; }();
    return on;
}

void item_bar_vblank(psprecomp::GuestMemory &m, std::uint32_t hunter, bool drawn, bool menu) {
    ++g_now;
    const int steps = modern_controls_take_item_steps();
    const int key = modern_controls_take_quick_key();
    if (!item_bar_enabled()) return;
    const bool hunt = std::strstr(resident_overlay(0), "game_task") != nullptr;
    if (hunt != g_hunt) {   // another quest, another pouch
        g_hunt = hunt;
        g_keys = {};
        g_use.cancel();
    }
    const std::uint32_t sys = m.aot_load32(kGameSysPointer);
    if (hunter == 0u || sys < 0x08800000u || sys >= 0x0A000000u || !hunt ||
        m.aot_load16(hunter + kHunterNumber) != m.aot_load8(sys + kLocalHunter)) {
        g_use.cancel();
        return;
    }
    ItemBar bar;
    for (std::uint32_t i = 0; i < kBarSlots; ++i) {
        BarSlot &s = bar[i];
        s.item = m.aot_load16(sys + kPouch + i * 4u);
        s.count = m.aot_load16(sys + kPouch + i * 4u + 2u);
        s.on_bar = s.item != 0u && s.item < 4096u && (m.aot_load8(kItemTable + s.item * kItemRecord + 1u) & 1u) != 0u;
    }
    g_keys.fill(bar);
    if (menu) {
        g_use.cancel();
        return;
    }
    const bool free = (m.aot_load32(hunter + kPadState) & kHandsFree) == kHandsFree;
    const int selected = m.aot_load16(hunter + kSelected);
    const auto select = [&](int slot, const char *why) {
        m.aot_store16(hunter + kSelected, static_cast<std::uint16_t>(slot));
        const BarSlot &s = bar[static_cast<std::size_t>(slot)];
        std::fprintf(stderr, "[mhfu] item bar: %s, slot %d item %u x%u\n", why, slot, s.item, s.count);
    };
    int slot = selected;
    for (int n = steps; n != 0 && slot >= 0; n += n > 0 ? -1 : 1) slot = bar_step(bar, slot, n > 0 ? 1 : -1);
    if (steps != 0 && slot >= 0 && slot != selected) {
        g_use.cancel();
        select(slot, "step");
    }
    if (key >= 0) {
        if (const int at = g_keys.slot(bar, key); at >= 0) {
            select(at, "quick key");
            g_use.start(g_now);
        } else {
            std::fprintf(stderr, "[mhfu] item bar: quick key %d, none left\n", key + 1);
        }
    }
    if (modern_controls_take_acted()) g_use.cancel();
    if (g_use.step(g_now, drawn, free)) modern_controls_tap_square();
}

}  // namespace mhfu
