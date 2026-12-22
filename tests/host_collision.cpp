#include "host_check.hpp"
#include "mod/mod_collision.hpp"
#include <cmath>

using namespace vcs::mod;

static bool near_equal(float a, float b) {
    return std::abs(a - b) < 1e-5f;
}

int main() {
    CollisionWorld world;
    CollisionHit hit;
    std::vector<CollisionHit> hits;
    const Vec3 high{1, 10, 1}, low{1, -10, 1};
    check(!world.segment(high, low, hit), "empty world produced a contact");

    // The farther triangle comes first in the input. Both span many grid cells.
    world.set({{0, -5, 0}, {0, -5, 80}, {80, -5, 0},
               {0, 5, 0}, {0, 5, 80}, {80, 5, 0}});
    world.segment_all(high, low, hits, 8);
    check(hits.size() == 2 && hits[0].triangle == 1 && hits[1].triangle == 0 &&
              near_equal(hits[0].t, 0.25f) && near_equal(hits[1].t, 0.75f), "segment contacts out of order");
    check(world.segment(low, high, hit) && near_equal(hit.point.y, -5) && near_equal(hit.normal.y, -1),
          "back-face contact did not face the ray origin");
    check(world.segment(high, {1, 5, 1}, hit) && near_equal(hit.t, 1) && near_equal(hit.normal.y, 1),
          "segment missed its endpoint");
    check(!world.segment(high, {1, 6, 1}, hit), "segment extended beyond its endpoint");
    world.segment_all(high, low, hits, 0);
    check(hits.empty(), "zero contact limit ignored");

    world.sphere({1, 2, 1}, 7, hits, 1);
    check(hits.size() == 1 && hits[0].triangle == 1 && near_equal(hits[0].normal.y, -1) &&
              near_equal(hits[0].t, 3), "sphere limit did not select the nearest surface");
    world.sphere({-3, 5, 4}, 3, hits, 4);
    check(hits.size() == 1 && near_equal(hits[0].point.x, 0) && near_equal(hits[0].point.z, 4),
          "sphere missed a tangent edge");
    world.sphere({-3, 5, 4}, 2.9f, hits, 4);
    check(hits.empty(), "separated sphere retained a contact");

    // A long segment visits both halves of the same square repeatedly.
    // It hits their common diagonal at the same t, once per triangle.
    world.set({{0, 0, 0}, {0, 0, 128}, {128, 0, 128},
               {0, 0, 0}, {128, 0, 128}, {128, 0, 0}});
    world.segment_all({0, 1, 64}, {128, -1, 64}, hits, 100);
    check(hits.size() == 2 && hits[0].triangle != hits[1].triangle &&
              near_equal(hits[0].t, 0.5f) && near_equal(hits[1].t, 0.5f), "equal-distance hits repeated across grid steps");
    world.sphere({64, 1, 64}, 40, hits, 100);
    check(hits.size() == 2 && hits[0].triangle != hits[1].triangle,
          "sphere returned a triangle more than once");
    world.clear();
    world.segment_all(high, low, hits, 4);
    check(world.empty() && hits.empty(), "old collision survived clear");
}
