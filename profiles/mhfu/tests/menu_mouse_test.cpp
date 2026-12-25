// The pointer in the menus (mods/modern_controls/mhfu_menu_mouse_rules.cpp).

#include "mhfu_menu_mouse.hpp"

#include <cstdio>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}
using mhfu::RowWalk;
// A list of the game's that wraps, showing a press `late` frames after it.
struct Game {
    int rows, cursor, late;
    int to{-1}, left{0};
    bool confirmed{false};
    int presses{0};
    void frame(RowWalk::Press p) {
        if (left > 0 && --left == 0) cursor = to;
        if (p == RowWalk::Press::Confirm) confirmed = true;
        if (p != RowWalk::Press::Up && p != RowWalk::Press::Down) return;
        ++presses;
        to = (cursor + (p == RowWalk::Press::Down ? 1 : rows - 1)) % rows;
        left = late;
        if (left == 0) cursor = to;
    }
    void run(RowWalk &walk) { for (int k = 0; k < 200 && walk.active(); ++k) frame(walk.next(cursor)); }
};
}  // namespace

int main() {
    mhfu::MenuWindow list;
    list.x = 10, list.y = 20, list.w = 200, list.h = 120;
    list.bar_x = 14, list.bar_y = 40, list.bar_w = 190, list.bar_h = 16, list.step = 18, list.rows = 5, list.cursor = 0;
    for (int row = 0; row < 5; ++row) check(mhfu::menu_row_at(list, 100.0f, 48.0f + 18.0f * static_cast<float>(row)) == row, "the row under the pointer");
    check(mhfu::menu_row_at(list, 100.0f, 57.5f) == 1 && mhfu::menu_row_at(list, 100.0f, 56.5f) == 0, "the gap is shared");
    check(mhfu::menu_row_at(list, 100.0f, 30.0f) == -1 && mhfu::menu_row_at(list, 100.0f, 132.0f) == -1, "above and below: none");
    check(mhfu::menu_row_at(list, 230.0f, 48.0f) == -1 && mhfu::menu_row_at(list, 2.0f, 48.0f) == -1, "beside: none");
    check(list.holds(10.0f, 20.0f) && !list.holds(210.0f, 20.0f), "the window's own place");
    {
        mhfu::MenuWindow shop, bag;
        shop.x = 250, shop.y = 24, shop.w = 220, shop.h = 230, shop.bar_y = 47;
        bag.x = 330, bag.y = 42, bag.w = 142, bag.h = 156, bag.bar_y = 64;
        check(mhfu::menu_arrow_at(shop, 388.0f, 39.0f) == -1 && mhfu::menu_arrow_at(shop, 428.0f, 39.0f) == 1, "the shop's page arrows");
        check(mhfu::menu_arrow_at(shop, 300.0f, 39.0f) == 0 && mhfu::menu_arrow_at(shop, 428.0f, 60.0f) == 0, "no arrow there");
        check(mhfu::menu_arrow_at(bag, 336.0f, 53.0f) == -1 && mhfu::menu_arrow_at(bag, 465.0f, 53.0f) == 1 && mhfu::menu_arrow_at(bag, 400.0f, 53.0f) == 0, "the bag's");
    }
    {
        using Q = mhfu::QuantityPart;
        check(mhfu::quantity_part_at(228.0f, 55.0f) == Q::More && mhfu::quantity_part_at(228.0f, 86.0f) == Q::Fewer, "how many: the arrows");
        check(mhfu::quantity_part_at(228.0f, 70.0f) == Q::Take && mhfu::quantity_part_at(80.0f, 40.0f) == Q::Take, "the number and the words");
        check(mhfu::quantity_part_at(300.0f, 70.0f) == Q::None && mhfu::quantity_part_at(100.0f, 200.0f) == Q::None, "beside it");
    }
    list.step = 0;
    check(mhfu::menu_row_at(list, 100.0f, 48.0f) == -1, "no rows without a step");

    {
        const auto slab = [](int x, int y) { mhfu::MenuWindow s; s.x = x, s.y = y, s.w = 141, s.h = 24; return s; };
        std::vector<mhfu::MenuWindow> slabs{slab(20, 32), slab(312, 32), slab(312, 68), slab(312, 104)};
        mhfu::MenuWindow menu;
        check(mhfu::menu_of_slabs(slabs, 1, 3, menu) && menu.cursor == 1 && menu.step == 36, "three slabs, three rows");
        check(mhfu::menu_row_at(menu, 380.0f, 116.0f) == 2 && mhfu::menu_row_at(menu, 380.0f, 45.0f) == 0, "their rows");
        check(!mhfu::menu_of_slabs(slabs, 0, 2, menu) && !mhfu::menu_of_slabs(slabs, 0, 4, menu), "not fewer, not more");
        check(!mhfu::menu_of_slabs(slabs, 3, 3, menu), "no arrow on them");
        slabs[2].y = 70;
        check(!mhfu::menu_of_slabs(slabs, 0, 3, menu), "not evenly apart");
    }
    {   // a shop's list, a question over it, and the list again
        mhfu::ListSense sense;
        mhfu::MenuWindow shop;
        shop.x = 1, shop.w = 100, shop.h = 100, shop.rows = 8, shop.cursor = 0;
        std::uint64_t frame = 1u;
        sense.drawn(shop, 7u, frame++);
        check(sense.listens(shop, 7u), "just opened: tried");
        shop.cursor = 1;
        sense.drawn(shop, 7u, frame++);
        check(sense.listens(shop, 7u) && !sense.listens(shop, 9u), "moved under one reader: another is a question");
        sense.drawn(shop, 9u, frame++);
        check(!sense.listens(shop, 9u), "the question");
        sense.drawn(shop, 7u, frame++);
        check(sense.listens(shop, 7u), "answered");
        frame += 100u;
        sense.drawn(shop, 11u, frame++);
        check(sense.listens(shop, 11u), "another shop in the same place: tried again");
        sense.refused(shop, 11u);
        check(!sense.listens(shop, 11u), "it did not move");
        shop.cursor = 2;
        sense.drawn(shop, 11u, frame++);
        check(sense.listens(shop, 11u), "it did after all");
        frame += 100u;
        sense.drawn(shop, 13u, frame);
        sense.taken(shop, 13u);
        check(!sense.listens(shop, 15u), "taken at once, without a move: the same");
        sense.taken(shop, 15u);
        check(!sense.listens(shop, 15u), "a yes to the question does not make the question the list's");
        frame += 100u;
        sense.drawn(shop, 17u, frame++);
        sense.refused(shop, 17u);
        frame += 100u;
        sense.drawn(shop, 17u, frame++);
        check(sense.listens(shop, 17u), "opened again: tried again");
        sense.has_rows(shop, 3);
        check(sense.has_row(shop, 2) && !sense.has_row(shop, 3), "a page with three rows");
        sense.page_turned();
        check(sense.has_row(shop, 7), "another page");
        shop.cursor = 0;
        sense.drawn(shop, 17u, frame++);
        shop.cursor = 1;
        sense.drawn(shop, 17u, frame++);
        shop.cursor = 0;
        sense.drawn(shop, 17u, frame++);
        sense.refused(shop, 17u, true);
        check(sense.listens(shop, 17u) && sense.has_row(shop, 0) && !sense.has_row(shop, 1), "a page of one row");
        sense.page_turned();
        check(sense.listens(shop, 17u) && sense.has_row(shop, 7), "and the next page");
        sense.refused(shop, 17u, true);
        shop.cursor = 1;
        sense.drawn(shop, 17u, frame++);
        check(sense.has_row(shop, 7), "it had more rows after all");
        sense.refused(shop, 19u, true);
        check(!sense.listens(shop, 19u), "a question over it is no list of one row");
        frame += 100u;
        shop.cursor = 0;
        sense.drawn(shop, 21u, frame++);
        sense.refused(shop, 21u, true);
        check(sense.listens(shop, 21u) && !sense.has_row(shop, 1), "one row in all");
        sense.drawn(shop, 23u, frame++);
        check(sense.has_row(shop, 1), "it had only not listened yet");
    }
    for (int late = 0; late <= 3; ++late)
        for (int from = 0; from < 7; ++from)
            for (int to = 0; to < 7; ++to) {
                Game game{7, from, late};
                RowWalk walk;
                walk.start(to, true);
                game.run(walk);
                check(game.cursor == to && game.confirmed, "a click gets to its row and takes it");
                check(game.presses == (from < to ? to - from : from - to), "by the shortest way, not round the end");
            }
    {
        Game game{7, 2, 1};
        RowWalk walk;
        walk.start(5, false);
        game.run(walk);
        check(game.cursor == 5 && !game.confirmed, "a hover takes nothing");
    }
    {   // the pointer moves on while a press has not shown yet
        Game game{7, 0, 2};
        RowWalk walk;
        walk.start(4, false);
        game.frame(walk.next(game.cursor));
        walk.start(0, true);
        game.run(walk);
        for (int k = 0; k < 4; ++k) game.frame(RowWalk::Press::None);
        check(game.confirmed && game.cursor == 0, "a click on the row it was leaving");
    }
    {   // a click, and then the hand shakes
        Game game{7, 0, 1};
        RowWalk walk;
        walk.start(3, true);
        walk.start(3, false);
        game.run(walk);
        check(game.cursor == 3 && game.confirmed, "a hover does not take a click back");
    }
    {   // a click, and the hand goes on to another row
        Game game{7, 0, 1};
        RowWalk walk;
        walk.start(3, true);
        game.frame(walk.next(game.cursor));
        walk.start(5, false);
        game.run(walk);
        check(game.cursor == 3 && game.confirmed, "a hover does not lose a click");
        walk.start(5, false);
        game.confirmed = false;
        game.run(walk);
        check(game.cursor == 5 && !game.confirmed, "after it, the pointer again");
    }
    {   // a list that does not listen
        RowWalk walk;
        walk.start(3, true);
        bool confirmed = false;
        for (int k = 0; k < 50; ++k) confirmed = confirmed || walk.next(0) == RowWalk::Press::Confirm;
        check(!walk.active() && !confirmed && walk.refused(), "gives up without taking anything");
        check(walk.refused_first(), "on the first row");
        walk.start(3, false);
        for (int k = 0; k < 50; ++k) (void)walk.next(5);
        check(walk.refused() && !walk.refused_first(), "Up refused: not that");
    }
    {   // fewer rows than drawn: down from the last goes to the first
        Game game{3, 2, 0};
        RowWalk walk;
        walk.start(4, true);
        game.run(walk);
        check(!game.confirmed && !walk.active() && !walk.refused(), "round the end: stops, takes nothing");
        check(walk.rows_found() == 3 && game.cursor == 2, "it has three rows; back to the last");
    }
    if (failures == 0) std::printf("menu mouse: all passed\n");
    return failures == 0 ? 0 : 1;
}
