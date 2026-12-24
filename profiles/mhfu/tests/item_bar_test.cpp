// The item bar's rules (mods/modern_controls/mhfu_item_bar.hpp), without the game.

#include "../../../tests/host_check.hpp"
#include "mhfu_item_bar.hpp"

using namespace mhfu;

int main() {
    // Potion, Gunpowder (not on the bar), Mega Potion, nothing, Hot Drink.
    ItemBar bar{};
    bar[0] = {7, 5, true};
    bar[1] = {35, 1, false};
    bar[2] = {8, 3, true};
    bar[4] = {22, 2, true};
    check(bar_step(bar, 0, 1) == 2 && bar_step(bar, 2, 1) == 4, "a step passes what the bar does not show");
    check(bar_step(bar, 4, 1) == 0 && bar_step(bar, 0, -1) == 4, "round both ends");
    check(bar_step(bar, 99, 1) == 0 && bar_step(ItemBar{}, 0, 1) == -1, "from nothing, and with nothing");

    QuickKeys keys;
    keys.fill(bar);
    check(keys.slot(bar, 0) == 0 && keys.slot(bar, 1) == 2 && keys.slot(bar, 2) == 4 && keys.slot(bar, 3) == -1, "the first items, in order");
    bar[0] = {};   // the last Potion is gone
    keys.fill(bar);
    check(keys.slot(bar, 0) == -1 && keys.slot(bar, 1) == 2, "a key keeps its item when it runs out");
    bar[6] = {13, 1, true};
    bar[7] = {7, 1, true};
    keys.fill(bar);
    check(keys.slot(bar, 3) == 6 && keys.slot(bar, 0) == 7, "a found item takes a free key; more of the same goes back to its own");

    // The weapon out: square until it is away, then square once more.
    QuickUse use;
    use.start(100);
    check(use.step(100, true, true), "puts the weapon away");
    check(!use.step(101, true, true) && !use.step(110, false, false) && use.on(), "waits for the hands");
    check(use.step(150, false, true), "then uses it");
    check(!use.step(152, false, true) && !use.step(160, false, false) && !use.on(), "once");
    use.start(200);
    int presses = 0;
    for (std::uint64_t t = 200; t < 600; ++t) presses += use.step(t, false, true) ? 1 : 0;
    check(presses == 4 && !use.on(), "gives up after four tries");
    use.start(700);
    use.cancel();
    check(!use.step(701, false, true), "an attack calls it off");
    return 0;
}
