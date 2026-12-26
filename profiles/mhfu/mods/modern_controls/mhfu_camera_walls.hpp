#pragma once
// The camera on a hunt comes in before a wall is between it and the hunter:
// looking ahead by the turn and the hunter's way, instead of all at once when
// the wall is there. The rule, without the game (mhfu_camera.cpp reads the
// walls and moves the eye).

#include <array>
#include <vector>

namespace mhfu {

struct WallTriangle {
    float corner[3][3];
    float normal[3];
};

// How far along from..to (0..1) a sphere goes before it touches a wall, as the
// game's own test (0x09C3ABA8) has it: walls are felt from their front only.
float wall_sweep(const std::vector<WallTriangle> &walls, const float from[3], const float to[3], float radius);

class SoftWalls {
public:
    // One update of the camera (every second vblank). at: his shoulders;
    // wanted: the eye's place without walls; free: how far the game has it out
    // now, along that line. Returns how far out it goes, never more than free.
    float step(const std::vector<WallTriangle> &walls, const float at[3], const float wanted[3], float free);
    void restart() { known_ = false; }
    bool nearer() const { return nearer_; }   // than the game has it
    float limit() const { return limit_; }    // the last step's, for the log

private:
    bool known_ = false, nearer_ = false;
    std::array<float, 3> at_{};
    float heading_ = 0.0f, reach_ = 0.0f, limit_ = 0.0f, length_ = 0.0f;
};

} // namespace mhfu
