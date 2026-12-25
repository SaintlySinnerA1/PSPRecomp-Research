#include "mhfu_village_ground.hpp"

#include "mhfu_map_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace mhfu {
namespace {
constexpr float kX0 = 5400.0f, kZ0 = 4800.0f, kCell = 200.0f;
constexpr int kAcross = 46, kDown = 50;
using Key = std::array<int, 3>;
Key key_of(const float *p) { return {static_cast<int>(std::lround(p[0] / 3.0f)), static_cast<int>(std::lround(p[1] / 3.0f)), static_cast<int>(std::lround(p[2] / 3.0f))}; }
} // namespace

template <class F> void VillageGround::at(float x, float z, F &&f) const {
    const int i = static_cast<int>(std::floor((x - kX0) / kCell)), j = static_cast<int>(std::floor((z - kZ0) / kCell));
    if (i < 0 || j < 0 || i >= kAcross || j >= kDown) return;
    for (const std::uint32_t k : cells_[static_cast<std::size_t>(j * kAcross + i)]) {
        const float *a = triangles_[k].p, *b = a + 3, *c = a + 6;
        const float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d, v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f) f(u * a[1] + v * b[1] + (1.0f - u - v) * c[1]);
    }
}

float VillageGround::under(float x, float z, float limit) const {
    float y = -1e9f;
    at(x, z, [&](float h) { if (h <= limit) y = std::max(y, h); });
    return y;
}
float VillageGround::lowest(float x, float z) const {
    float y = 1e9f;
    at(x, z, [&](float h) { y = std::min(y, h); });
    return y;
}

std::pair<float, float> VillageGround::edge_near(float x, float z) const {
    float sum = 0.0f, weights = 0.0f, near = 1e18f;
    for (const auto &line : edges_)
        for (const Point &p : line) {
            const float d = (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z), w = 1.0f / ((d + 6400.0f) * (d + 6400.0f));
            near = std::min(near, d);
            sum += w * p.y;
            weights += w;
        }
    return {covers(x, z) ? 0.0f : std::sqrt(near), weights > 0.0f ? sum / weights : 0.0f};
}

VillageGround::VillageGround(const std::vector<std::uint8_t> &pmo) : cells_(static_cast<std::size_t>(kAcross * kDown)) {
    struct Edge { std::array<float, 3> a, b, c; int used = 0; int mesh = 0; };
    std::map<std::pair<Key, Key>, Edge> all;
    for (const int mesh : {1, 9})   // the snow; the rock, the grass and the paths
        for (const ModelTriangle &t : model_triangles(pmo, mesh)) {
            Triangle q{};
            for (std::size_t k = 0; k < 3u; ++k) { q.p[k * 3u] = t.corner[k].x; q.p[k * 3u + 1u] = t.corner[k].y; q.p[k * 3u + 2u] = t.corner[k].z; }
            for (std::size_t k = 0; k < 3u; ++k) {
                const float *a = q.p + 3u * k, *b = q.p + 3u * ((k + 1u) % 3u), *c = q.p + 3u * ((k + 2u) % 3u);
                Key ka = key_of(a), kb = key_of(b);
                if (ka == kb) continue;
                if (kb < ka) { std::swap(ka, kb); std::swap(a, b); }
                Edge &e = all[{ka, kb}];
                if (e.used++ == 0) e = {{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}, 1, mesh};
            }
            const float area = (q.p[3] - q.p[0]) * (q.p[8] - q.p[2]) - (q.p[6] - q.p[0]) * (q.p[5] - q.p[2]);
            if (std::fabs(area) < 1.0f) continue;
            const auto number = static_cast<std::uint32_t>(triangles_.size());
            triangles_.push_back(q);
            const auto cell = [](float v, float from, int n) { return std::clamp(static_cast<int>(std::floor((v - from) / kCell)), 0, n - 1); };
            for (int j = cell(std::min({q.p[2], q.p[5], q.p[8]}), kZ0, kDown); j <= cell(std::max({q.p[2], q.p[5], q.p[8]}), kZ0, kDown); ++j)
                for (int i = cell(std::min({q.p[0], q.p[3], q.p[6]}), kX0, kAcross); i <= cell(std::max({q.p[0], q.p[3], q.p[6]}), kX0, kAcross); ++i)
                    cells_[static_cast<std::size_t>(j * kAcross + i)].push_back(number);
        }
    // Those with a drop beside them.
    struct Open { std::array<float, 3> a, b; float ox, oz; bool done = false; };
    std::vector<Open> open;
    std::multimap<Key, std::size_t> ends;
    for (const auto &[k, e] : all) {
        if (e.used != 1) continue;
        const float dx = e.b[0] - e.a[0], dz = e.b[2] - e.a[2], l = std::hypot(dx, dz);
        if (l < 4.0f) continue;
        const float mx = (e.a[0] + e.b[0]) * 0.5f, my = (e.a[1] + e.b[1]) * 0.5f, mz = (e.a[2] + e.b[2]) * 0.5f;
        float ox = dz / l, oz = -dx / l;
        if (ox * (e.c[0] - mx) + oz * (e.c[2] - mz) > 0.0f) { ox = -ox; oz = -oz; }
        // The snow lying on the lift's timbers is no ground.
        if (e.mesh == 1 && mx > 11580.0f && mx < 12960.0f && mz > 11200.0f && mz < 12220.0f) continue;
        bool drop = true;
        for (const float r : {10.0f, 28.0f}) drop = drop && under(mx + ox * r, mz + oz * r, my + 60.0f) <= my - 130.0f;
        if (!drop) continue;
        ends.emplace(k.first, open.size());
        ends.emplace(k.second, open.size());
        open.push_back({e.a, e.b, ox, oz});
    }
    for (std::size_t first = 0; first < open.size(); ++first) {
        if (open[first].done) continue;
        // On from one end as far as it goes, and then from the other.
        std::vector<std::pair<std::array<float, 3>, std::size_t>> line;   // a corner, and the edge that led to it
        open[first].done = true;
        const auto follow = [&](std::array<float, 3> from) {
            for (;;) {
                const auto [lo, hi] = ends.equal_range(key_of(from.data()));
                const auto next = std::find_if(lo, hi, [&](const auto &q) { return !open[q.second].done; });
                if (next == hi) return;
                Open &e = open[next->second];
                e.done = true;
                from = key_of(e.a.data()) == key_of(from.data()) ? e.b : e.a;
                line.emplace_back(from, next->second);
            }
        };
        line.emplace_back(open[first].a, first);
        follow(open[first].a);
        std::reverse(line.begin(), line.end());
        line.emplace_back(open[first].b, first);
        follow(open[first].b);
        std::vector<Point> points;
        for (const auto &[p, e] : line) points.push_back({p[0], p[1], p[2], open[e].ox, open[e].oz});
        // No step longer than 300, and each corner's way out between its neighbours'.
        std::vector<Point> fine;
        for (std::size_t k = 0; k < points.size(); ++k) {
            if (k > 0u) {
                const Point a = points[k - 1u], b = points[k];
                const int n = static_cast<int>(std::hypot(b.x - a.x, b.z - a.z) / 300.0f);
                for (int j = 1; j <= n; ++j) {
                    const float t = static_cast<float>(j) / static_cast<float>(n + 1);
                    fine.push_back({std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.z, b.z, t), std::lerp(a.out_x, b.out_x, t), std::lerp(a.out_z, b.out_z, t)});
                }
            }
            fine.push_back(points[k]);
        }
        std::vector<Point> smooth = fine;
        for (std::size_t k = 0; k < fine.size(); ++k) {
            const Point &a = fine[k > 0u ? k - 1u : 0u], &b = fine[std::min(k + 1u, fine.size() - 1u)];
            const float x = a.out_x + 2.0f * fine[k].out_x + b.out_x, z = a.out_z + 2.0f * fine[k].out_z + b.out_z, l = std::hypot(x, z);
            if (l > 0.5f) { smooth[k].out_x = x / l; smooth[k].out_z = z / l; }
        }
        edges_.push_back(std::move(smooth));
    }
}

} // namespace mhfu
