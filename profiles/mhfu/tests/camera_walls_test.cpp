// The rule of the camera at walls (mhfu_camera_walls.hpp), without the game.
#include "mhfu_camera_walls.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    ++failures;
    std::printf("FAIL: %s\n", what);
}
using Walls = std::vector<mhfu::WallTriangle>;
// An upright wall from (x0, z0) to (x1, z1), 1000 high, its front to the left of that way.
void wall(Walls &w, float x0, float z0, float x1, float z1) {
    const float length = std::hypot(x1 - x0, z1 - z0), nx = (z1 - z0) / length, nz = -(x1 - x0) / length;
    w.push_back({{{x0, 0, z0}, {x1, 0, z1}, {x1, 1000, z1}}, {nx, 0, nz}});
    w.push_back({{{x0, 0, z0}, {x1, 1000, z1}, {x0, 1000, z0}}, {nx, 0, nz}});
}
constexpr float kLength = 490.0f;
struct Run { float game_in = 0.0f, most_in = 0.0f, most_out = 0.0f, least = 1e9f, last = 0.0f; bool past = false; };
// The view turned by `turn` an update from `from`, the hunter going (vx, vz).
Run go(const Walls &w, float from, float turn, int updates, float vx = 0.0f, float vz = 0.0f) {
    mhfu::SoftWalls soft;
    Run r;
    float before = 0.0f, had = 0.0f;
    for (int i = 0; i < updates; ++i) {
        const float h = from + turn * static_cast<float>(i);
        const float at[3] = {vx * static_cast<float>(i), 300.0f, vz * static_cast<float>(i)};
        const float eye[3] = {at[0] + kLength * std::sin(h), 300.0f, at[2] + kLength * std::cos(h)};
        const float free = mhfu::wall_sweep(w, at, eye, 28.0f) * kLength;
        const float out = soft.step(w, at, eye, free);
        if (out > free + 0.01f) r.past = true;
        if (i > 0) r.game_in = std::max(r.game_in, had - free);
        had = free;
        if (i > 0) { r.most_in = std::max(r.most_in, before - out); r.most_out = std::max(r.most_out, out - before); }
        r.least = std::min(r.least, out);
        before = r.last = out;
    }
    return r;
}
} // namespace

int main() {
    // The sweep: straight on, from behind, past the end.
    Walls front;
    wall(front, 200.0f, -500.0f, 200.0f, 500.0f);   // its front to +x
    const float left[3] = {0, 300, 0}, right[3] = {400, 300, 0};
    check(mhfu::wall_sweep(front, left, right, 28.0f) == 1.0f, "a wall is not felt from behind");
    check(std::fabs(mhfu::wall_sweep(front, right, left, 28.0f) * 400.0f - 172.0f) < 0.1f, "straight on: stops the radius before it");
    const float beside0[3] = {400, 300, 540}, beside1[3] = {0, 300, 540}, grazes0[3] = {400, 300, 520}, grazes1[3] = {0, 300, 520};
    check(mhfu::wall_sweep(front, beside0, beside1, 28.0f) == 1.0f, "40 past its end: clear");
    const float grazes = mhfu::wall_sweep(front, grazes0, grazes1, 28.0f) * 400.0f;
    check(grazes > 175.0f && grazes < 200.0f, "20 past its end: the edge is felt");

    // The end of a wall comes in as the view turns: in the game all at once.
    Walls corner;
    wall(corner, 150.0f, 120.0f, 500.0f, 120.0f);   // front to -z, and he stands at 0, 0
    const Run turn = go(corner, 0.0f, 0.04f, 60);
    check(!turn.past, "never further out than the game");
    check(turn.least < 260.0f, "the wall is in the way");
    std::printf("turn past a corner: the game's in at most %.0f, ours %.0f, out at most %.0f, nearest %.0f\n", turn.game_in, turn.most_in, turn.most_out, turn.least);
    check(turn.game_in > 200.0f, "the game's own comes in at once");
    check(turn.most_in < 130.0f, "it comes in over several updates");
    check(turn.most_out < 45.0f, "and goes out over many");

    // Along a wall 50 off, the view along it too: it stays out.
    Walls beside;
    wall(beside, 50.0f, 3000.0f, 50.0f, -3000.0f);
    const Run along = go(beside, 3.14159265f, 0.0f, 60, 0.0f, 16.0f);
    check(along.least > kLength * 0.98f, "a run along a wall does not pull it in");
    const Run small = go(beside, 3.14159265f, -0.002f, 20, 0.0f, 16.0f);
    check(small.least > kLength * 0.9f, "nor much a small move of the mouse there");
    std::printf("along a wall: nearest %.0f, with the mouse just moving %.0f\n", along.least, small.least);

    // In the open nothing changes; after the wall it is all the way out again.
    const Run open = go({}, 0.0f, 0.1f, 60, 5.0f, 5.0f);
    check(open.least == kLength && open.last == kLength, "in the open it stays where the game has it");
    // The zoom out is the player's: not eased a second time. In again at a wall
    // it goes no nearer than the game.
    {
        mhfu::SoftWalls soft;
        const float at[3] = {0, 300, 0};
        bool same = true;
        for (float length = 300.0f; length < 700.0f; length += 25.0f) {
            const float eye[3] = {length, 300, 0};
            same &= std::fabs(soft.step({}, at, eye, length) - length) < 0.1f;
        }
        check(same, "zooming out is not held back");
        const float eye[3] = {300, 300, 0};
        check(std::fabs(soft.step({}, at, eye, 200.0f) - 200.0f) < 0.1f, "nor beyond the game's when zooming in");
    }
    // Pushed out of a monster's body by the game, further than wanted: there at
    // once and back at once, standing, turning and running, with a wall about.
    for (const float turn : {0.0f, 0.02f})
        for (const float speed : {0.0f, 10.0f}) {
            Walls away;
            wall(away, 700.0f, -3000.0f, 700.0f, 3000.0f);
            mhfu::SoftWalls soft;
            for (int i = 0; i < 40; ++i) {
                const float h = 3.0f + turn * static_cast<float>(i), at[3] = {0, 300, speed * static_cast<float>(i)};
                const float eye[3] = {kLength * std::sin(h), 300, at[2] + kLength * std::cos(h)};
                const float has = i >= 10 && i < 30 ? kLength + 120.0f : kLength;
                check(soft.step(away, at, eye, has) == has && !soft.nearer(), "out of a monster's body at once");
            }
        }
    // The same while the eye still comes out from a wall: the last of it is not
    // waited for; far in, it comes out as ever.
    {
        mhfu::SoftWalls soft;
        const float at[3] = {0, 300, 0}, eye[3] = {0, 300, kLength};
        soft.step({}, at, eye, 200.0f);
        const float far = soft.step({}, at, eye, kLength + 90.0f);
        check(far < 260.0f && soft.nearer(), "far in, still gently");
        float out = far;
        for (int i = 0; i < 100 && out < kLength - 60.0f; ++i) out = soft.step({}, at, eye, kLength);
        check(out < kLength, "on the way");
        check(soft.step({}, at, eye, kLength + 90.0f) == kLength + 90.0f, "nearly out, and a body there: out");
    }
    if (failures == 0) std::printf("camera walls: ok\n");
    return failures == 0 ? 0 : 1;
}
