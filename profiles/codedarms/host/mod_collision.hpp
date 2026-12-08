#pragma once
// Extra level collision for mods: a triangle soup in game space (an
// imported level) with sphere and segment queries. mod_collision_hooks.cpp
// feeds it to the game's own level-collision queries, so the player,
// creatures, bullets and AI all collide with it. Emulation thread only.

#include "mod_math.hpp"
#include "psprecomp/runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vcs::mod {

struct CollisionHit {
    Vec3 point;        // contact point on the triangle
    Vec3 normal;       // triangle normal (unit, facing the query)
    float t{0.0f};     // segment: 0..1 along it; sphere: distance to the point
    std::uint32_t triangle{0};
};

class CollisionWorld {
public:
    // Triangles (3 points each) in game space.
    void set(std::vector<Vec3> triangles);
    void clear();
    bool empty() const { return triangles_.empty(); }
    // The three corners of triangle i (as given to set()).
    const Vec3 *triangle(std::uint32_t i) const { return &triangles_[static_cast<std::size_t>(i) * 3u]; }
    std::size_t triangle_count() const { return triangles_.size() / 3u; }

    // Nearest hit along a -> b.
    bool segment(const Vec3 &a, const Vec3 &b, CollisionHit &hit) const;
    // Every hit along a -> b, nearest first (at most `max`).
    void segment_all(const Vec3 &a, const Vec3 &b, std::vector<CollisionHit> &out, std::size_t max) const;
    // Triangles within `radius` of `centre` (closest point each), nearest first.
    void sphere(const Vec3 &centre, float radius, std::vector<CollisionHit> &out, std::size_t max) const;

private:
    template <typename Visit> void visit_box(const Vec3 &lo, const Vec3 &hi, Visit &&visit) const;

    std::vector<Vec3> triangles_;
    std::vector<Vec3> normals_;
    // Uniform grid over X/Z.
    float cell_{16.0f};
    float min_x_{0.0f}, min_z_{0.0f};
    int cols_{0}, rows_{0};
    std::vector<std::uint32_t> cell_start_;  // cols*rows+1
    std::vector<std::uint32_t> cell_items_;
    mutable std::vector<std::uint32_t> stamp_;
    mutable std::uint32_t stamp_value_{0};
};

// The one extra collision world the game's queries see.
CollisionWorld &collision_world();
// When true the game's own level geometry is ignored by its queries (only
// the extra world answers); when false both answer.
void collision_replace_level(bool replace);
bool collision_replaces_level();

// Installs or removes the native hooks on the game's level-collision
// queries (mod_collision_hooks.cpp) to match whether the world is empty.
void collision_hooks_sync(psprecomp::Runtime &runtime);

} // namespace vcs::mod
