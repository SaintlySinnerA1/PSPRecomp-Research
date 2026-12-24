// What the hunters learn of the monsters' moves (mods/living_world/mhfu_moves.hpp), without the game.

#include "../../../tests/host_check.hpp"
#include "mhfu_moves.hpp"

using namespace mhfu;

namespace {

void learns() {
    MoveBook book;
    check(!book.knows(77) && book.find(77, 1025) == nullptr, "nothing is known at first");
    check(book.struck(77, 1025, 1001, 30, 40, 1.0f) == 1.0f, "the first time sets the pace");
    book.reaches(77, 1025, 0.0f, 250.0f, 40.0f, 40);
    book.reaches(77, 1025, 0.0f, 600.0f, 40.0f, 60);
    const Move *m = book.find(77, 1025);
    check(book.knows(77) && !book.knows(76) && !book.knows(78) && m != nullptr && m->hits == 40 && m->after == 1001 && m->over == 60, "one sighting is enough");
    check(move_comes(*m, 0.0f, 250.0f, 30.0f) == 40 && move_comes(*m, 0.0f, 600.0f, 30.0f) == 60, "near first, far later");
    check(move_comes(*m, 3.1f, 250.0f, 30.0f) == -1 && move_comes(*m, 0.0f, 1300.0f, 30.0f) == -1, "not behind it, nor out of reach");
    check(move_comes(*m, 6.2832f, 250.0f, 30.0f) == 40, "round the circle");
}

void in_a_rage() {
    MoveBook book;
    book.struck(15, 1105, 1051, 30, 68, 1.0f);
    book.reaches(15, 1105, 0.0f, 250.0f, 40.0f, 68);
    const float pace = book.struck(15, 1105, 1051, 30, 52, 1.0f);
    check(pace > 0.74f && pace < 0.79f && book.find(15, 1105)->hits == 68, "quicker: what is written stays, the pace is known");
    // The other way round: the quick one was seen first.
    MoveBook late;
    late.struck(15, 1105, 1051, 30, 52, 1.0f);
    late.reaches(15, 1105, 0.0f, 250.0f, 40.0f, 52);
    check(late.struck(15, 1105, 1051, 30, 68, 1.0f) == 1.0f && late.find(15, 1105)->hits == 68, "the slowest is what is written");
    const int comes = move_comes(*late.find(15, 1105), 0.0f, 250.0f, 30.0f);
    check(comes >= 64 && comes <= 72, "and where it comes is set to that");
}

void wind_ups() {
    MoveBook book;
    book.struck(48, 1043, 1044, 48, 10, 1.0f);
    check(move_told(*book.find(48, 1043), 1044) == 0, "once may be chance");
    book.struck(48, 1043, 1044, 50, 10, 1.0f);
    check(move_told(*book.find(48, 1043), 1044) == 48 && move_told(*book.find(48, 1043), 1051) == 0, "always so long before: its wind-up");
    book.struck(48, 1043, 1044, 234, 10, 1.0f);
    check(move_told(*book.find(48, 1043), 1044) == 0, "now long, now short: only standing about");
}

void keeps() {
    MoveBook book, back;
    book.struck(77, 1025, 1001, 30, 12, 1.0f);
    book.reaches(77, 1025, 0.4f, 250.0f, 40.0f, 12);
    book.struck(26, 1008, 1001, 30, 4, 1.0f);
    book.reaches(26, 1008, 0.0f, 900.0f, 90.0f, 80);
    const std::string text = moves_write(book);
    check(moves_read(text, back) && moves_write(back) == text, "a save reads back the same");
    check(!moves_read("", back) && !moves_read("mhfu-moves 2\n1 2 3 4 5 6 7 8 00\n", back) && moves_write(back) == text, "another version changes nothing");
    check(!moves_read("mhfu-moves 1\n77 1 5 9 1001 1 3 3 zz\n77 2\n", back) && moves_write(back) == text, "nor do broken lines");
}

}  // namespace

int main() {
    learns();
    in_a_rage();
    wind_ups();
    keeps();
    return 0;
}
