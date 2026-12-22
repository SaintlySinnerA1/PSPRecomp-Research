#include "mod_collision.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vcs::mod {
namespace {

Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(const Vec3 &a, const Vec3 &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 mul(const Vec3 &a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection).
Vec3 closest_on_triangle(const Vec3 &p, const Vec3 &a, const Vec3 &b, const Vec3 &c) {
    const Vec3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    const Vec3 bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return add(a, mul(ab, d1 / (d1 - d3)));
    const Vec3 cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return add(a, mul(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        return add(b, mul(sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float denom = 1.0f / (va + vb + vc);
    return add(a, add(mul(ab, vb * denom), mul(ac, vc * denom)));
}

// Moller-Trumbore, both sides. t in [0, 1].
bool segment_triangle(const Vec3 &o, const Vec3 &d, const Vec3 &a, const Vec3 &b, const Vec3 &c, float &t) {
    const Vec3 e1 = sub(b, a), e2 = sub(c, a);
    const Vec3 p = cross(d, e2);
    const float det = dot(e1, p);
    if (std::abs(det) < 1e-12f) return false;
    const float inv = 1.0f / det;
    const Vec3 s = sub(o, a);
    const float u = dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    const Vec3 q = cross(s, e1);
    const float v = dot(d, q) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    t = dot(e2, q) * inv;
    return t >= 0.0f && t <= 1.0f;
}

bool g_replace_level = true;

} // namespace

void CollisionWorld::clear() {
    triangles_.clear();
    normals_.clear();
    cell_start_.clear();
    cell_items_.clear();
    cols_ = rows_ = 0;
}

void CollisionWorld::set(std::vector<Vec3> triangles) {
    clear();
    triangles.resize(triangles.size() / 3u * 3u);
    if (triangles.empty()) return;
    triangles_ = std::move(triangles);
    const std::size_t count = triangles_.size() / 3u;
    normals_.resize(count);
    float lo_x = std::numeric_limits<float>::max(), lo_z = lo_x, hi_x = -lo_x, hi_z = -lo_x;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 &a = triangles_[i * 3u], &b = triangles_[i * 3u + 1u], &c = triangles_[i * 3u + 2u];
        Vec3 n = cross(sub(b, a), sub(c, a));
        const float length = std::sqrt(dot(n, n));
        normals_[i] = length > 0.0f ? mul(n, 1.0f / length) : Vec3{0.0f, 1.0f, 0.0f};
        for (const Vec3 *p : {&a, &b, &c}) {
            lo_x = std::min(lo_x, p->x);
            hi_x = std::max(hi_x, p->x);
            lo_z = std::min(lo_z, p->z);
            hi_z = std::max(hi_z, p->z);
        }
    }
    // About 256 x 256 cells at most.
    cell_ = std::max(4.0f, std::max(hi_x - lo_x, hi_z - lo_z) / 256.0f);
    min_x_ = lo_x;
    min_z_ = lo_z;
    cols_ = static_cast<int>((hi_x - lo_x) / cell_) + 1;
    rows_ = static_cast<int>((hi_z - lo_z) / cell_) + 1;
    std::vector<std::uint32_t> counts(static_cast<std::size_t>(cols_) * rows_ + 1u, 0u);
    const auto range = [&](std::size_t i, int &x0, int &x1, int &z0, int &z1) {
        const Vec3 &a = triangles_[i * 3u], &b = triangles_[i * 3u + 1u], &c = triangles_[i * 3u + 2u];
        x0 = std::clamp(static_cast<int>((std::min({a.x, b.x, c.x}) - min_x_) / cell_), 0, cols_ - 1);
        x1 = std::clamp(static_cast<int>((std::max({a.x, b.x, c.x}) - min_x_) / cell_), 0, cols_ - 1);
        z0 = std::clamp(static_cast<int>((std::min({a.z, b.z, c.z}) - min_z_) / cell_), 0, rows_ - 1);
        z1 = std::clamp(static_cast<int>((std::max({a.z, b.z, c.z}) - min_z_) / cell_), 0, rows_ - 1);
    };
    for (std::size_t i = 0; i < count; ++i) {
        int x0, x1, z0, z1;
        range(i, x0, x1, z0, z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) ++counts[static_cast<std::size_t>(z) * cols_ + x];
    }
    cell_start_.assign(counts.size(), 0u);
    std::uint32_t total = 0;
    for (std::size_t c = 0; c + 1 < counts.size(); ++c) {
        cell_start_[c] = total;
        total += counts[c];
    }
    cell_start_.back() = total;
    cell_items_.assign(total, 0u);
    std::vector<std::uint32_t> fill(cell_start_.begin(), cell_start_.end() - 1);
    for (std::size_t i = 0; i < count; ++i) {
        int x0, x1, z0, z1;
        range(i, x0, x1, z0, z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) cell_items_[fill[static_cast<std::size_t>(z) * cols_ + x]++] = static_cast<std::uint32_t>(i);
    }
    stamp_.assign(count, 0u);
    stamp_value_ = 0;
}

template <typename Visit> void CollisionWorld::visit_box(const Vec3 &lo, const Vec3 &hi, Visit &&visit) const {
    if (triangles_.empty()) return;
    if (hi.x < min_x_ || hi.z < min_z_) return;
    const int x0 = std::clamp(static_cast<int>((lo.x - min_x_) / cell_), 0, cols_ - 1);
    const int x1 = std::clamp(static_cast<int>((hi.x - min_x_) / cell_), 0, cols_ - 1);
    const int z0 = std::clamp(static_cast<int>((lo.z - min_z_) / cell_), 0, rows_ - 1);
    const int z1 = std::clamp(static_cast<int>((hi.z - min_z_) / cell_), 0, rows_ - 1);
    if (lo.x > min_x_ + cols_ * cell_ || lo.z > min_z_ + rows_ * cell_) return;
    if (++stamp_value_ == 0u) {
        std::fill(stamp_.begin(), stamp_.end(), 0u);
        stamp_value_ = 1u;
    }
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            const std::size_t c = static_cast<std::size_t>(z) * cols_ + x;
            for (std::uint32_t k = cell_start_[c]; k < cell_start_[c + 1u]; ++k) {
                const std::uint32_t i = cell_items_[k];
                if (stamp_[i] == stamp_value_) continue;
                stamp_[i] = stamp_value_;
                visit(i);
            }
        }
}

void CollisionWorld::segment_all(const Vec3 &a, const Vec3 &b, std::vector<CollisionHit> &out, std::size_t max) const {
    out.clear();
    const Vec3 d = sub(b, a);
    const Vec3 lo{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
    const Vec3 hi{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
    // Long rays: walk the grid in steps so the box test stays cheap.
    const float length = std::sqrt(d.x * d.x + d.z * d.z);
    const int steps = std::max(1, static_cast<int>(length / (cell_ * 8.0f)) + 1);
    std::vector<CollisionHit> hits;
    for (int s = 0; s < steps; ++s) {
        const Vec3 p0 = add(a, mul(d, static_cast<float>(s) / steps));
        const Vec3 p1 = add(a, mul(d, static_cast<float>(s + 1) / steps));
        const Vec3 l{std::min(p0.x, p1.x), lo.y, std::min(p0.z, p1.z)};
        const Vec3 h{std::max(p0.x, p1.x), hi.y, std::max(p0.z, p1.z)};
        visit_box(l, h, [&](std::uint32_t i) {
            float t;
            if (!segment_triangle(a, d, triangles_[i * 3u], triangles_[i * 3u + 1u], triangles_[i * 3u + 2u], t)) return;
            CollisionHit hit;
            hit.t = t;
            hit.point = add(a, mul(d, t));
            hit.normal = dot(normals_[i], d) > 0.0f ? mul(normals_[i], -1.0f) : normals_[i];
            hit.triangle = i;
            hits.push_back(hit);
        });
    }
    // Different triangles can share a hit on an edge. Group repeated visits
    // to the same triangle before unique, even when their distances tie.
    std::sort(hits.begin(), hits.end(), [](const CollisionHit &x, const CollisionHit &y) {
        return x.t == y.t ? x.triangle < y.triangle : x.t < y.t;
    });
    hits.erase(std::unique(hits.begin(), hits.end(), [](const CollisionHit &x, const CollisionHit &y) { return x.triangle == y.triangle; }),
               hits.end());
    if (hits.size() > max) hits.resize(max);
    out = std::move(hits);
}

bool CollisionWorld::segment(const Vec3 &a, const Vec3 &b, CollisionHit &hit) const {
    std::vector<CollisionHit> hits;
    segment_all(a, b, hits, 1u);
    if (hits.empty()) return false;
    hit = hits.front();
    return true;
}

void CollisionWorld::sphere(const Vec3 &centre, float radius, std::vector<CollisionHit> &out, std::size_t max) const {
    out.clear();
    const Vec3 lo{centre.x - radius, centre.y - radius, centre.z - radius};
    const Vec3 hi{centre.x + radius, centre.y + radius, centre.z + radius};
    visit_box(lo, hi, [&](std::uint32_t i) {
        const Vec3 &a = triangles_[i * 3u], &b = triangles_[i * 3u + 1u], &c = triangles_[i * 3u + 2u];
        if (std::max({a.y, b.y, c.y}) < lo.y || std::min({a.y, b.y, c.y}) > hi.y) return;
        const Vec3 p = closest_on_triangle(centre, a, b, c);
        const Vec3 delta = sub(centre, p);
        const float distance = std::sqrt(dot(delta, delta));
        if (distance > radius) return;
        CollisionHit hit;
        hit.point = p;
        hit.t = distance;
        hit.normal = dot(normals_[i], delta) < 0.0f ? mul(normals_[i], -1.0f) : normals_[i];
        hit.triangle = i;
        out.push_back(hit);
    });
    std::sort(out.begin(), out.end(), [](const CollisionHit &x, const CollisionHit &y) { return x.t < y.t; });
    if (out.size() > max) out.resize(max);
}

CollisionWorld &collision_world() {
    static CollisionWorld world;
    return world;
}

void collision_replace_level(bool replace) { g_replace_level = replace; }
bool collision_replaces_level() { return g_replace_level; }

} // namespace vcs::mod
