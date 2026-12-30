#pragma once
// A hunter of ours with a rod: the game's own motions, float and fish, without
// the action it runs for the player's hunter (that one counts bait, gives the
// catch and says so). LEARNINGS.md, 2026-12-30, "Hunters fish".

#include <cstdint>

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {

// Cast, wait (it repeats), a fish on the line, the fish in hand, nothing on it.
constexpr int kCast = 805, kLineOut = 806, kHooked = 807, kLanded = 808, kReelsIn = 809;
constexpr bool with_rod(int motion) { return motion >= 804 && motion <= 809; }
// The type of the places to fish among the stage's spots.
constexpr std::uint32_t kFishingSpot = 23u;

struct Fishing {
    bool on = false;
    int t = 0;                     // vblanks in this motion
    int patience = 0;              // it waits so long for a bite
    int bites = 0;                 // vblanks since the float went down
    float time = 0;                // the motion's, when last looked at
    std::uint32_t float_id = 0;    // the game's number for its float; 0: none out
    bool landed = false;           // the float is on the water
};

// The hunter begins, with the motion kCast.
void fishing_starts(psprecomp::GuestMemory &m, std::uint32_t obj, Fishing &line, int patience);
// Once a vblank: the motion to be in now; 0 when it is done and the line in.
int fishing_goes_on(psprecomp::Runtime &rt, std::uint32_t obj, Fishing &line, int motion, int who, long long vblank);
// At any time: the line is gone at once. Before the hunter's body goes, always:
// the float looks at its hunter for as long as it is out.
void fishing_ends(psprecomp::GuestMemory &m, std::uint32_t obj, Fishing &line);

}  // namespace mhfu
