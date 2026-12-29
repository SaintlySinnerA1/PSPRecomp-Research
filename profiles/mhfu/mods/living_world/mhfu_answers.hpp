// What a blow does to the hunter it hits, as the game does it to the player: its
// table at 0x09C0C270 goes by the kind of the attack (+0x1F); each was played by
// the player's hunter and timed (PSPRECOMP_MHFU_PLAYER_ACT, LEARNINGS 2026-12-29).
// A roar, wind and a tremor of the ground wound nobody. No game types here:
// tests/moves_test.cpp runs it alone.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace mhfu {

struct Phase { int motion, length; float from, to; };   // how fast it goes the blow's way, at first and at last
struct Answer {
    const char *what = "";
    bool wounds = true;
    int safe = 0;            // nothing hits it for so long
    float high = 0;          // how high it is flung, over the first two phases
    std::array<Phase, 4> phases{};
    int length() const { int n = 0; for (const Phase &p : phases) n += p.length; return n; }
};
constexpr std::array<int, 4> kRoarFor = {94, 138, 182, 226};
inline Answer answer_to(int does, int weight, bool front) {
    if (does >= 0x16 && does <= 0x1E) return {"covers its ears", false, 0, 0.0f, {{{211, kRoarFor[static_cast<std::size_t>(does < 0x1A ? does - 0x16 : std::min(does - 0x1A, 3))], 0, 0}, {212, 120, 0, 0}}}};
    switch (does) {
        case 0x05: return {"is held by the wind", false, 0, 0.0f, {{{218, 66, 8, 0}, {226, 78, 0, 0}}}};
        case 0x06: return {"is held by the wind", false, 0, 0.0f, {{{218, 32, 8, 6.5f}, {226, 62, 0, 0}}}};
        case 0x07: return {"is blown over", false, 170, 0.0f, {{{227, 170, 5.4f, 0}}}};
        case 0x13: return {"loses its footing", false, 0, 0.0f, {{{26, 160, 0, 0}}}};
        case 0x14: return {"loses its footing", false, 0, 0.0f, {{{26, 80, 0, 0}}}};
        case 0x02: case 0x1F:
            if (front) return {"thrown", true, 266, 0.0f, {{{205, 34, 10, 10}, {206, 124, 10, 0}, {207, 96, 0, 0}}}};
            return {"thrown", true, 254, 0.0f, {{{208, 34, 9, 9}, {209, 130, 3, 0}, {216, 78, 0, 0}}}};
        case 0x03: case 0x04: return {"flung up", true, 332, 265.0f, {{{front ? 213 : 219, 66, 7, 7}, {front ? 214 : 220, 42, 7, 7}, {215, 134, 0, 0}, {216, 78, 0, 0}}}};
        default: break;
    }
    if (weight < 11) return {"staggers", true, 60, 0.0f, {{{201, 28, 1, 1}}}};
    if (front) return {"knocked down", true, 104, 0.0f, {{{202, 42, 5.7f, 5.7f}, {216, 50, 0, 0}}}};
    return {"knocked down", true, 112, 0.0f, {{{204, 58, 7, 0}, {207, 42, 0, 0}}}};
}
// These only leave something on it (fire, poison): it goes on with what it does.
inline bool no_answer(int does) { return does == 0x0B || does == 0x0E || does == 0x0F || does == 0x10 || does == 0x15; }

}  // namespace mhfu
