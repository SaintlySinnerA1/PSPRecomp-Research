#include "host_check.hpp"
#include "mod/mod_math.hpp"
#include <cmath>
#include <numbers>

using namespace vcs::mod;

static bool close_to(Vec3 a, Vec3 b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < 1e-5f;
}

int main() {
    constexpr float quarter_turn = std::numbers::pi_v<float> / 2;
    const Vec3 forward{0, 0, 1};
    const auto parent = place({10, 20, 30}, quarter_turn, 2);
    check(close_to(transform_point(parent, forward), {12, 20, 30}), "yaw or position incorrect");
    check(close_to(transform_vector(parent, forward), {2, 0, 0}), "translation leaked into direction");
    const auto child = place({0, 0, 3}, 0, 1);
    check(close_to(transform_point(parent * child, forward), {18, 20, 30}),
          "child transform did not precede parent transform");
    const auto pitched = place({}, quarter_turn, 1, quarter_turn);
    check(close_to(transform_vector(pitched, forward), {0, 1, 0}), "positive pitch did not lift local +Z");

    const auto q = normalize({0, 1, 0, 1});
    const auto halfway = nlerp(q, {0, -q.y, 0, -q.w}, 0.5f);
    check(close_to(transform_vector(compose({}, halfway, {1, 2, 3}), forward), {3, 0, 0}),
          "equivalent quaternion keys cancelled or scale applied after rotation");
}
