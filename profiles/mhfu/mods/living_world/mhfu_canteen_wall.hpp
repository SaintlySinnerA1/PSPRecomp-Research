#pragma once
// The wall between the Guild Hall and its dining room, and who is behind it.
// No game in here: profiles/mhfu/tests/canteen_test.cpp.
#include <algorithm>

namespace mhfu {

constexpr float kCanteenFrom = 6046.0f, kCanteenTo = 7600.0f;
constexpr float kDoor0 = 4153.0f, kDoor1 = 4511.0f, kLintel = 262.0f, kSill = 104.0f;
// The front's openings: the doorway, and two over a low wall.
struct Opening { float a, b; };
constexpr Opening kWindows[] = {{4990.0f, 5170.0f}, {5210.0f, 5390.0f}};

// Whether the wall hides a person who stands at (x, y, z) from the eye: they
// are on either side of it, and no opening shows any of a box round them
// (weapon and all).
inline bool canteen_wall_hides(const float eye[3], float x, float y, float z) {
    constexpr float kRound = 130.0f, kTall = 330.0f;
    const auto in_hall = [](float px, float pz) { return px > 3400.0f && px < 6700.0f && pz > 3800.0f && pz < kCanteenTo + 100.0f; };
    if (!in_hall(eye[0], eye[2]) || !in_hall(x, z)) return false;
    const bool room = eye[2] > kCanteenFrom;
    if (room ? z + kRound > kCanteenFrom : z - kRound < kCanteenFrom) return false;
    // The box's shadow on the wall, from the eye.
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (const float dz : {-kRound, kRound}) {
        const float t = (kCanteenFrom - eye[2]) / (z + dz - eye[2]);
        for (const float dx : {-kRound, kRound}) {
            const float at = eye[0] + (x + dx - eye[0]) * t;
            x0 = std::min(x0, at);
            x1 = std::max(x1, at);
        }
        for (const float dy : {-20.0f, kTall}) {
            const float at = eye[1] + (y + dy - eye[1]) * t;
            y0 = std::min(y0, at);
            y1 = std::max(y1, at);
        }
    }
    if (y0 > kLintel) return true;
    if (x1 > kDoor0 && x0 < kDoor1) return false;
    for (const Opening &w : kWindows) if (x1 > w.a && x0 < w.b && y1 > kSill) return false;
    return true;
}

}  // namespace mhfu
