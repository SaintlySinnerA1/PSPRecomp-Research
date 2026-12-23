// What the hunters know of the monsters' moves, learnt by watching.
//
// Any attack of a monster hits from the same moment of the same move, so whoever
// has seen it knows when and where it comes. Nobody writes that down by hand:
// the game's own list of live attacks says when a move is dangerous, and the
// monster's body where. No game types here: tests/moves_test.cpp runs it alone.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace mhfu {

constexpr int kMoveWays = 12;    // round the monster, 0 straight ahead
constexpr std::array<float, 7> kMoveBands = {0.0f, 180.0f, 320.0f, 480.0f, 700.0f, 1000.0f, 1500.0f};
constexpr int kMoveCells = kMoveWays * (static_cast<int>(kMoveBands.size()) - 1);

// One move, from where the monster stood and looked as it began.
struct Move {
    int hits = 0;       // vblanks into it, at the monster's slowest (some quicken in a rage)
    int over = 0;       // and no more after this
    int after = -1;     // the move it came out of
    int seen = 0;       // times
    int least = 0, most = 0;   // how long that other move went on before it
    std::array<std::uint8_t, kMoveCells> when{};   // the first vblank it reaches there, halved, plus 1; 0: never
};

struct MoveBook {
    std::map<std::pair<int, int>, Move> moves;     // by monster kind and motion
    bool changed = false;

    const Move *find(int kind, int motion) const;
    bool knows(int kind) const;                    // any move of it
    // Its first blow came `into` vblanks after the move began. Returns how fast
    // the monster is now: 1 its slowest, less when it is quicker.
    // `lead`: how long the move it came out of had lasted.
    float struck(int kind, int motion, int after, int lead, int into, float pace);
    // Part of it (radius r) was there at that vblank of its slowest pace.
    void reaches(int kind, int motion, float angle, float away, float r, int vblank);
};

// How long before the move began it could be told: when the one it comes out of
// always lasts as long, that is its wind-up. 0: it comes out of nothing.
int move_told(const Move &move, int before);
// When the move comes there, in vblanks of its slowest pace; -1 never.
int move_comes(const Move &move, float angle, float away, float margin);

std::string moves_write(const MoveBook &book);
// Adds what the text holds to the book, over what it had. False: nothing in it.
bool moves_read(const std::string &text, MoveBook &book);

}  // namespace mhfu
