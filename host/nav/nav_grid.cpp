#include "nav/nav_grid.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <queue>
#include <sstream>

namespace host::nav {
namespace {

constexpr int kMaxLayers = 6;

// Visit the cells whose centres a triangle covers (x/z projection), with the
// triangle's height there. Thin (wall) triangles cover no centres, so they
// are sampled along their edges and inside instead (see build()).
template <typename Fn>
void raster_floor(const CollisionTriangle &t, float min_x, float min_z, float cell, int width, int depth, Fn &&fn) {
    const float x0 = t.v[0].x, z0 = t.v[0].z, x1 = t.v[1].x, z1 = t.v[1].z, x2 = t.v[2].x, z2 = t.v[2].z;
    const float area = (x1 - x0) * (z2 - z0) - (x2 - x0) * (z1 - z0);
    if (std::abs(area) < 1e-3f) return;
    const int cx0 = std::max(0, static_cast<int>(std::floor((std::min({x0, x1, x2}) - min_x) / cell)));
    const int cx1 = std::min(width - 1, static_cast<int>(std::floor((std::max({x0, x1, x2}) - min_x) / cell)));
    const int cz0 = std::max(0, static_cast<int>(std::floor((std::min({z0, z1, z2}) - min_z) / cell)));
    const int cz1 = std::min(depth - 1, static_cast<int>(std::floor((std::max({z0, z1, z2}) - min_z) / cell)));
    for (int cz = cz0; cz <= cz1; ++cz)
        for (int cx = cx0; cx <= cx1; ++cx) {
            const float px = min_x + (cx + 0.5f) * cell, pz = min_z + (cz + 0.5f) * cell;
            const float w0 = ((x1 - px) * (z2 - pz) - (x2 - px) * (z1 - pz)) / area;
            const float w1 = ((x2 - px) * (z0 - pz) - (x0 - px) * (z2 - pz)) / area;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
            fn(cx, cz, w0 * t.v[0].y + w1 * t.v[1].y + w2 * t.v[2].y);
        }
}

} // namespace

bool NavGrid::cell_of(float x, float z, int &cx, int &cz) const {
    cx = static_cast<int>(std::floor((x - min_x_) / settings_.cell));
    cz = static_cast<int>(std::floor((z - min_z_) / settings_.cell));
    return cx >= 0 && cz >= 0 && cx < width_ && cz < depth_;
}

int NavGrid::layer_near(int cx, int cz, float y, float tolerance) const {
    const Cell &c = cells_[index(cx, cz)];
    int best = -1;
    float best_d = tolerance;
    for (int i = 0; i < c.count; ++i) {
        const float d = std::abs(layers_[c.first + i].height - y);
        if (d <= best_d) { best_d = d; best = static_cast<int>(c.first) + i; }
    }
    return best;
}

bool NavGrid::build(const std::vector<CollisionTriangle> &triangles, const Settings &settings) {
    settings_ = settings;
    width_ = depth_ = 0;
    cells_.clear();
    layers_.clear();
    links_.clear();
    main_.clear();
    float min_x = std::numeric_limits<float>::max(), min_z = min_x, max_x = -min_x, max_z = -min_x;
    for (const auto &t : triangles) {
        if (t.kind != CollisionTriangle::Kind::Solid || t.normal.y < settings_.floor_min_normal_y) continue;
        for (const auto &v : t.v) {
            min_x = std::min(min_x, v.x); max_x = std::max(max_x, v.x);
            min_z = std::min(min_z, v.z); max_z = std::max(max_z, v.z);
        }
    }
    if (min_x > max_x) return false;
    const float cell = settings_.cell;
    min_x_ = min_x - cell;
    min_z_ = min_z - cell;
    width_ = static_cast<int>(std::ceil((max_x - min_x_) / cell)) + 2;
    depth_ = static_cast<int>(std::ceil((max_z - min_z_) / cell)) + 2;
    if (static_cast<long long>(width_) * depth_ > 4'000'000ll) {  // a mesh this large is not one area
        width_ = depth_ = 0;
        return false;
    }

    // 1. Floor layers per cell (heights merged within one step).
    std::vector<std::vector<float>> heights(static_cast<std::size_t>(width_) * depth_);
    for (const auto &t : triangles) {
        if (t.kind != CollisionTriangle::Kind::Solid || t.normal.y < settings_.floor_min_normal_y) continue;
        raster_floor(t, min_x_, min_z_, cell, width_, depth_, [&](int cx, int cz, float y) {
            auto &list = heights[static_cast<std::size_t>(index(cx, cz))];
            for (float &h : list)
                if (std::abs(h - y) < settings_.step) { h = std::max(h, y); return; }
            if (list.size() < kMaxLayers) list.push_back(y);
        });
    }
    cells_.resize(heights.size());
    for (std::size_t i = 0; i < heights.size(); ++i) {
        auto &list = heights[i];
        std::sort(list.begin(), list.end());
        cells_[i].first = static_cast<std::uint32_t>(layers_.size());
        cells_[i].count = static_cast<std::uint8_t>(list.size());
        for (float h : list) layers_.push_back({h, true});
    }

    // 2. Walls: sample each steep triangle densely; a sample blocks the
    // layers whose body span it is inside.
    std::vector<std::uint8_t> blocked(layers_.size(), 0u);
    // Obstacles: group touching triangles; only compact groups block.
    std::vector<std::uint8_t> obstacle_ok(triangles.size(), 0u);
    {
        std::vector<std::size_t> obs;
        for (std::size_t i = 0; i < triangles.size(); ++i)
            if (triangles[i].kind == CollisionTriangle::Kind::Obstacle) obs.push_back(i);
        std::vector<int> group(obs.size(), -1);
        const auto touch = [&](const CollisionTriangle &a, const CollisionTriangle &b) {
            for (const Vec3 &p : a.v)
                for (const Vec3 &q : b.v)
                    if (std::abs(p.x - q.x) < 1.0f && std::abs(p.y - q.y) < 1.0f && std::abs(p.z - q.z) < 1.0f) return true;
            return false;
        };
        for (std::size_t i = 0; i < obs.size(); ++i) {
            if (group[i] >= 0) continue;
            std::vector<std::size_t> members{i}, todo{i};
            group[i] = static_cast<int>(i);
            while (!todo.empty()) {
                const std::size_t j = todo.back();
                todo.pop_back();
                for (std::size_t k = 0; k < obs.size(); ++k)
                    if (group[k] < 0 && touch(triangles[obs[j]], triangles[obs[k]])) {
                        group[k] = static_cast<int>(i);
                        todo.push_back(k);
                        members.push_back(k);
                    }
            }
            float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
            for (const std::size_t m : members)
                for (const Vec3 &p : triangles[obs[m]].v) {
                    x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
                    z0 = std::min(z0, p.z); z1 = std::max(z1, p.z);
                }
            if (std::max(x1 - x0, z1 - z0) <= settings_.obstacle_max_extent)
                for (const std::size_t m : members) obstacle_ok[obs[m]] = 1u;
        }
    }
    for (std::size_t ti = 0; ti < triangles.size(); ++ti) {
        const auto &t = triangles[ti];
        if (t.kind == CollisionTriangle::Kind::Water || t.kind == CollisionTriangle::Kind::Climbable ||
            (t.kind == CollisionTriangle::Kind::Obstacle && !obstacle_ok[ti]) || t.normal.y >= settings_.floor_min_normal_y)
            continue;
        const float span = std::max({std::hypot(t.v[1].x - t.v[0].x, t.v[1].z - t.v[0].z, t.v[1].y - t.v[0].y),
                                     std::hypot(t.v[2].x - t.v[0].x, t.v[2].z - t.v[0].z, t.v[2].y - t.v[0].y),
                                     std::hypot(t.v[2].x - t.v[1].x, t.v[2].z - t.v[1].z, t.v[2].y - t.v[1].y)});
        const int steps = std::clamp(static_cast<int>(span / (cell * 0.5f)) + 1, 1, 400);
        for (int i = 0; i <= steps; ++i)
            for (int j = 0; j <= steps - i; ++j) {
                const float u = static_cast<float>(i) / steps, w = static_cast<float>(j) / steps;
                const float x = t.v[0].x + (t.v[1].x - t.v[0].x) * u + (t.v[2].x - t.v[0].x) * w;
                const float y = t.v[0].y + (t.v[1].y - t.v[0].y) * u + (t.v[2].y - t.v[0].y) * w;
                const float z = t.v[0].z + (t.v[1].z - t.v[0].z) * u + (t.v[2].z - t.v[0].z) * w;
                int cx, cz;
                if (!cell_of(x, z, cx, cz)) continue;
                const Cell &c = cells_[index(cx, cz)];
                for (int k = 0; k < c.count; ++k) {
                    const float h = layers_[c.first + k].height;
                    if (y > h + settings_.step && y < h + settings_.agent_height) blocked[c.first + k] = 1u;
                }
            }
    }

    // 2b. Water: ground that dips under a water surface (deeper than
    // water_clearance) is blocked, like a wall.
    for (const auto &t : triangles) {
        if (t.kind != CollisionTriangle::Kind::Water) continue;
        raster_floor(t, min_x_, min_z_, cell, width_, depth_, [&](int cx, int cz, float water) {
            const Cell &c = cells_[index(cx, cz)];
            for (int k = 0; k < c.count; ++k)
                if (layers_[c.first + k].height < water + settings_.water_clearance) blocked[c.first + k] = 1u;
        });
    }

    // 3. Edges: a layer with a neighbour (4-way) that has no layer within a
    // step is at a drop or the mesh border.
    std::vector<std::uint8_t> edge(layers_.size(), 0u);
    const int dx4[4] = {1, -1, 0, 0}, dz4[4] = {0, 0, 1, -1};
    for (int cz = 0; cz < depth_; ++cz)
        for (int cx = 0; cx < width_; ++cx) {
            const Cell &c = cells_[index(cx, cz)];
            for (int k = 0; k < c.count; ++k) {
                const float h = layers_[c.first + k].height;
                for (int d = 0; d < 4; ++d) {
                    const int nx = cx + dx4[d], nz = cz + dz4[d];
                    if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_ || layer_near(nx, nz, h, settings_.step) < 0) {
                        edge[c.first + k] = 1u;
                        break;
                    }
                }
            }
        }

    // 4. Agent radius: a layer is unwalkable if a blocked or edge layer at a
    // similar height is within the radius.
    const int r = std::max(0, static_cast<int>(std::ceil(settings_.agent_radius / cell)));
    for (int cz = 0; cz < depth_; ++cz)
        for (int cx = 0; cx < width_; ++cx) {
            const Cell &c = cells_[index(cx, cz)];
            for (int k = 0; k < c.count; ++k) {
                Layer &layer = layers_[c.first + k];
                if (blocked[c.first + k] || edge[c.first + k]) { layer.walkable = false; continue; }
                for (int oz = -r; oz <= r && layer.walkable; ++oz)
                    for (int ox = -r; ox <= r && layer.walkable; ++ox) {
                        if (ox * ox + oz * oz > r * r) continue;
                        const int nx = cx + ox, nz = cz + oz;
                        if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_) { layer.walkable = false; break; }
                        const int n = layer_near(nx, nz, layer.height, settings_.agent_height);
                        if (n >= 0 && (blocked[static_cast<std::size_t>(n)] ||
                                       (edge[static_cast<std::size_t>(n)] && std::abs(layers_[static_cast<std::size_t>(n)].height - layer.height) < settings_.step * 2.0f)))
                            layer.walkable = false;
                    }
            }
        }

    // 5. Ledge links, from rim layers (walkable, with a 4-neighbour that is
    // not walkable at that height) to walkable ground within reach that is a
    // climb above or a drop below. Nothing in between may stand taller than
    // the higher end (that would be a wall, not a ledge).
    links_.assign(layers_.size(), {});
    // The highest wall in each cell, from every wall triangle, including the
    // ones that do not block walking (cliff lines kept out of step 2): a
    // "ledge" with a wall between that rises far above its top is a cliff
    // face (MHFU Forest and Hills 35: rises of 170-300 under faces to y 2000
    // were tried as climbs and failed every time, 2026-12-12).
    std::vector<float> wall_top;
    if (settings_.climb > settings_.step) {
        wall_top.assign(static_cast<std::size_t>(width_) * depth_, -1e30f);
        for (const auto &tri : triangles) {
            if (tri.kind == CollisionTriangle::Kind::Water || tri.kind == CollisionTriangle::Kind::Climbable ||
                tri.kind == CollisionTriangle::Kind::Bounds || tri.normal.y >= settings_.floor_min_normal_y)
                continue;
            const float span = std::max({std::hypot(tri.v[1].x - tri.v[0].x, tri.v[1].z - tri.v[0].z),
                                         std::hypot(tri.v[2].x - tri.v[0].x, tri.v[2].z - tri.v[0].z),
                                         std::hypot(tri.v[2].x - tri.v[1].x, tri.v[2].z - tri.v[1].z)});
            const int steps = std::clamp(static_cast<int>(span / (cell * 0.5f)) + 1, 1, 400);
            const float hi = std::max({tri.v[0].y, tri.v[1].y, tri.v[2].y});
            for (int i = 0; i <= steps; ++i)
                for (int j = 0; j <= steps - i; ++j) {
                    const float u = static_cast<float>(i) / steps, w = static_cast<float>(j) / steps;
                    int wx, wz;
                    if (!cell_of(tri.v[0].x + (tri.v[1].x - tri.v[0].x) * u + (tri.v[2].x - tri.v[0].x) * w,
                                 tri.v[0].z + (tri.v[1].z - tri.v[0].z) * u + (tri.v[2].z - tri.v[0].z) * w, wx, wz))
                        continue;
                    float &top = wall_top[index(wx, wz)];
                    top = std::max(top, hi);
                }
        }
    }
    if (settings_.climb > settings_.step || settings_.drop > settings_.step) {
        const int reach = std::max(1, static_cast<int>(std::ceil(settings_.ledge_reach / cell)));
        for (int cz = 0; cz < depth_; ++cz)
            for (int cx = 0; cx < width_; ++cx) {
                const Cell &c = cells_[index(cx, cz)];
                for (int k = 0; k < c.count; ++k) {
                    const std::uint32_t a = c.first + k;
                    if (!layers_[a].walkable) continue;
                    const float h = layers_[a].height;
                    bool rim = false;
                    for (int d = 0; d < 4 && !rim; ++d) {
                        const int nx = cx + dx4[d], nz = cz + dz4[d];
                        if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_) continue;
                        const int n = layer_near(nx, nz, h, settings_.step);
                        rim = n < 0 || !layers_[static_cast<std::size_t>(n)].walkable;
                    }
                    if (!rim) continue;
                    // The nearest target per direction (16 sectors) is enough.
                    std::uint32_t best[16];
                    float best_d[16];
                    for (int s = 0; s < 16; ++s) { best[s] = ~0u; best_d[s] = 1e30f; }
                    for (int oz = -reach; oz <= reach; ++oz)
                        for (int ox = -reach; ox <= reach; ++ox) {
                            const int d2 = ox * ox + oz * oz;
                            if (d2 == 0 || d2 > reach * reach) continue;
                            const int nx = cx + ox, nz = cz + oz;
                            if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_) continue;
                            const Cell &n = cells_[index(nx, nz)];
                            for (int m = 0; m < n.count; ++m) {
                                const Layer &b = layers_[n.first + m];
                                const float dh = b.height - h;
                                if (!b.walkable || std::abs(dh) <= settings_.step) continue;
                                if (dh > 0.0f ? dh > settings_.climb : -dh > settings_.drop) continue;
                                // Nothing taller than the higher end in between.
                                const float top = std::max(h, b.height) + settings_.step;
                                const int steps = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(d2))));
                                bool clear = true;
                                for (int i = 1; i < steps && clear; ++i) {
                                    const int ix = cx + static_cast<int>(std::lround(static_cast<double>(ox) * i / steps));
                                    const int iz = cz + static_cast<int>(std::lround(static_cast<double>(oz) * i / steps));
                                    const Cell &ic = cells_[index(ix, iz)];
                                    bool low = ic.count == 0;
                                    for (int q = 0; q < ic.count; ++q) low = low || layers_[ic.first + q].height <= top;
                                    clear = low;
                                }
                                // A climb under a much taller wall is a cliff face.
                                if (clear && dh > 0.0f && !wall_top.empty()) {
                                    const float limit = b.height + settings_.ledge_wall_margin;
                                    for (int i = 0; i <= steps && clear; ++i) {
                                        const int ix = cx + static_cast<int>(std::lround(static_cast<double>(ox) * i / steps));
                                        const int iz = cz + static_cast<int>(std::lround(static_cast<double>(oz) * i / steps));
                                        // the far end's own walls can be the next terrace up
                                        if (i == steps) break;
                                        clear = wall_top[index(ix, iz)] <= limit;
                                    }
                                }
                                if (!clear) continue;
                                const float dist = std::sqrt(static_cast<float>(d2));
                                const int sector = static_cast<int>((std::atan2(static_cast<float>(oz), static_cast<float>(ox)) + 3.14159265f) / 6.2831853f * 16.0f) & 15;
                                if (dist < best_d[sector]) { best_d[sector] = dist; best[sector] = n.first + m; }
                            }
                        }
                    for (int s = 0; s < 16; ++s)
                        if (best[s] != ~0u) links_[a].push_back(best[s]);
                }
            }
    }

    // 6. Climbable walls (ivy): triangles that touch (within a cell) form a
    // strip; the walkable layer in front of its foot links to the walkable
    // layer behind its top. One-way: the way down is a drop link.
    {
        std::vector<std::size_t> climbable;
        for (std::size_t i = 0; i < triangles.size(); ++i)
            if (triangles[i].kind == CollisionTriangle::Kind::Climbable) climbable.push_back(i);
        std::vector<int> strip(climbable.size(), -1);
        int strips = 0;
        const auto touch = [&](const CollisionTriangle &a, const CollisionTriangle &b) {
            for (const Vec3 &p : a.v)
                for (const Vec3 &q : b.v)
                    if (std::abs(p.x - q.x) < cell && std::abs(p.y - q.y) < cell && std::abs(p.z - q.z) < cell) return true;
            return false;
        };
        for (std::size_t i = 0; i < climbable.size(); ++i) {
            if (strip[i] >= 0) continue;
            strip[i] = strips;
            std::vector<std::size_t> todo{i};
            while (!todo.empty()) {
                const std::size_t j = todo.back();
                todo.pop_back();
                for (std::size_t k = 0; k < climbable.size(); ++k)
                    if (strip[k] < 0 && touch(triangles[climbable[j]], triangles[climbable[k]])) {
                        strip[k] = strips;
                        todo.push_back(k);
                    }
            }
            ++strips;
        }
        for (int s = 0; s < strips; ++s) {
            float lo = 1e30f, hi = -1e30f, sx = 0.0f, sz = 0.0f, nx = 0.0f, nz = 0.0f;
            int n = 0;
            for (std::size_t i = 0; i < climbable.size(); ++i) {
                if (strip[i] != s) continue;
                const CollisionTriangle &t = triangles[climbable[i]];
                for (const Vec3 &p : t.v) { lo = std::min(lo, p.y); hi = std::max(hi, p.y); sx += p.x; sz += p.z; ++n; }
                nx += t.normal.x;
                nz += t.normal.z;
            }
            const float nl = std::hypot(nx, nz);
            if (n == 0 || nl < 1e-3f || hi - lo < settings_.step * 2.0f) continue;
            nx /= nl;
            nz /= nl;
            const float cx = sx / static_cast<float>(n), cz = sz / static_cast<float>(n);
            // The walkable layer nearest a point (search a few cells around).
            const auto nearest = [&](float x, float y, float z, float dy) -> std::int64_t {
                int gx = 0, gz = 0;
                if (!cell_of(x, z, gx, gz)) return -1;
                std::int64_t best_layer = -1;
                float best_d = 1e30f;
                const int r = std::max(1, static_cast<int>(std::ceil(settings_.ledge_reach / cell)));
                for (int oz = -r; oz <= r; ++oz)
                    for (int ox = -r; ox <= r; ++ox) {
                        const int px = gx + ox, pz = gz + oz;
                        if (px < 0 || pz < 0 || px >= width_ || pz >= depth_) continue;
                        const Cell &c = cells_[index(px, pz)];
                        for (int m = 0; m < c.count; ++m) {
                            const Layer &l = layers_[c.first + m];
                            if (!l.walkable || std::abs(l.height - y) > dy) continue;
                            const float d = std::hypot(static_cast<float>(ox), static_cast<float>(oz)) + std::abs(l.height - y) / cell;
                            if (d < best_d) { best_d = d; best_layer = c.first + m; }
                        }
                    }
                return best_layer;
            };
            const float out = settings_.agent_radius * 2.0f;
            const std::int64_t foot = nearest(cx + nx * out, lo, cz + nz * out, 150.0f);
            const std::int64_t top = nearest(cx - nx * out, hi, cz - nz * out, 150.0f);
            if (foot >= 0 && top >= 0 && foot != top) links_[static_cast<std::size_t>(foot)].push_back(static_cast<std::uint32_t>(top));
        }
    }
    return true;
}

std::size_t NavGrid::link_count() const {
    std::size_t n = 0u;
    for (const auto &l : links_) n += l.size();
    return n;
}

bool NavGrid::snap(const Vec3 &point, float search, Vec3 &snapped) const { return snap_to(point, search, snapped, false); }

bool NavGrid::snap_main(const Vec3 &point, float search, float further, Vec3 &snapped) const {
    if (!snap(point, search, snapped)) return false;
    if (main_.empty()) find_regions();
    int cx, cz;
    if (!cell_of(snapped.x, snapped.z, cx, cz)) return true;
    const int l = layer_near(cx, cz, snapped.y, 1.0f);
    if (Vec3 better; l >= 0 && main_[static_cast<std::size_t>(l)] == 0u && snap_to(point, search + further, better, true)) snapped = better;
    return true;
}

// Which layers hang together, whichever way a ledge between them goes.
void NavGrid::find_regions() const {
    std::vector<std::uint32_t> of(layers_.size());
    for (std::size_t i = 0; i < of.size(); ++i) of[i] = static_cast<std::uint32_t>(i);
    const auto root = [&](std::uint32_t l) {
        while (of[l] != l) l = of[l] = of[of[l]];
        return l;
    };
    for (int cz = 0; cz < depth_; ++cz)
        for (int cx = 0; cx < width_; ++cx) {
            const Cell &c = cells_[index(cx, cz)];
            for (std::uint32_t l = c.first; l < c.first + c.count; ++l) {
                if (!layers_[l].walkable) continue;
                for (const auto &[nx, nz] : {std::pair{cx + 1, cz}, std::pair{cx, cz + 1}}) {
                    if (nx >= width_ || nz >= depth_) continue;
                    const int n = layer_near(nx, nz, layers_[l].height, settings_.step);
                    if (n >= 0 && layers_[static_cast<std::size_t>(n)].walkable) of[root(l)] = root(static_cast<std::uint32_t>(n));
                }
                for (const std::uint32_t n : links_[l]) of[root(l)] = root(n);
            }
        }
    std::vector<std::uint32_t> size(layers_.size(), 0u);
    std::uint32_t most = 0u;
    for (std::uint32_t l = 0; l < layers_.size(); ++l)
        if (layers_[l].walkable) most = std::max(most, ++size[root(l)]);
    main_.assign(layers_.size(), 0u);
    for (std::uint32_t l = 0; l < layers_.size(); ++l) main_[l] = layers_[l].walkable && size[root(l)] * 4u >= most ? 1u : 0u;
}

bool NavGrid::snap_to(const Vec3 &point, float search, Vec3 &snapped, bool main) const {
    if (empty()) return false;
    int cx, cz;
    cell_of(point.x, point.z, cx, cz);
    const int r = static_cast<int>(std::ceil(search / settings_.cell));
    float best = std::numeric_limits<float>::max();
    bool found = false;
    for (int oz = -r; oz <= r; ++oz)
        for (int ox = -r; ox <= r; ++ox) {
            const int nx = cx + ox, nz = cz + oz;
            if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_) continue;
            const Cell &c = cells_[index(nx, nz)];
            for (int k = 0; k < c.count; ++k) {
                const Layer &l = layers_[c.first + k];
                if (!l.walkable || (main && main_[c.first + k] == 0u)) continue;
                const float x = min_x_ + (nx + 0.5f) * settings_.cell, z = min_z_ + (nz + 0.5f) * settings_.cell;
                const float d = std::hypot(x - point.x, z - point.z) + std::abs(l.height - point.y) * 0.5f;
                if (d < best) { best = d; snapped = {x, l.height, z}; found = true; }
            }
        }
    return found;
}

bool NavGrid::avoided(int cx, int cz, const std::vector<Circle> &avoid) const {
    const float x = min_x_ + (cx + 0.5f) * settings_.cell, z = min_z_ + (cz + 0.5f) * settings_.cell;
    for (const Circle &c : avoid)
        if (std::hypot(x - c.centre.x, z - c.centre.z) < c.radius) return true;
    return false;
}

bool NavGrid::line_clear(int ax, int az, int alayer, int bx, int bz, int blayer, const std::vector<Circle> &avoid) const {
    // Walk the cells between two layers; every step must stay on a walkable
    // layer within one step of the last.
    const int steps = std::max(std::abs(bx - ax), std::abs(bz - az));
    float h = layers_[static_cast<std::size_t>(alayer)].height;
    for (int i = 1; i <= steps; ++i) {
        const int x = ax + static_cast<int>(std::lround(static_cast<double>(bx - ax) * i / steps));
        const int z = az + static_cast<int>(std::lround(static_cast<double>(bz - az) * i / steps));
        const int l = layer_near(x, z, h, settings_.step);
        if (l < 0 || !layers_[static_cast<std::size_t>(l)].walkable || (i < steps && avoided(x, z, avoid))) return false;
        h = layers_[static_cast<std::size_t>(l)].height;
    }
    return std::abs(h - layers_[static_cast<std::size_t>(blayer)].height) <= settings_.step;
}

bool NavGrid::find_path(const Vec3 &from, const Vec3 &to, std::vector<Vec3> &out, const std::vector<Circle> &avoid_in) const {
    out.clear();
    Vec3 start, goal;
    why_.clear();
    if (!snap(from, settings_.agent_radius * 4.0f, start)) { why_ = "start is not near walkable ground"; return false; }
    if (!snap(to, settings_.agent_radius * 4.0f, goal)) { why_ = "goal is not near walkable ground"; return false; }
    // Circles around the start or the goal would wall them in: drop those.
    std::vector<Circle> avoid;
    for (const Circle &c : avoid_in)
        if (std::hypot(start.x - c.centre.x, start.z - c.centre.z) > c.radius &&
            std::hypot(goal.x - c.centre.x, goal.z - c.centre.z) > c.radius)
            avoid.push_back(c);
    int sx, sz, gx, gz;
    cell_of(start.x, start.z, sx, sz);
    cell_of(goal.x, goal.z, gx, gz);
    const int s = layer_near(sx, sz, start.y, 1.0f), g = layer_near(gx, gz, goal.y, 1.0f);
    if (s < 0 || g < 0) return false;
    // A* over layers; each layer knows its cell through a side table.
    std::vector<int> layer_cell(layers_.size());
    for (int i = 0; i < width_ * depth_; ++i)
        for (int k = 0; k < cells_[static_cast<std::size_t>(i)].count; ++k) layer_cell[cells_[static_cast<std::size_t>(i)].first + k] = i;
    std::vector<float> cost(layers_.size(), std::numeric_limits<float>::max());
    std::vector<int> parent(layers_.size(), -1);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    const auto heuristic = [&](int l) {
        const int c = layer_cell[static_cast<std::size_t>(l)];
        return std::hypot(static_cast<float>(c % width_ - gx), static_cast<float>(c / width_ - gz));
    };
    cost[static_cast<std::size_t>(s)] = 0.0f;
    open.push({heuristic(s), s});
    const int dx8[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dz8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    bool reached = false;
    while (!open.empty()) {
        const auto [f, l] = open.top();
        open.pop();
        if (l == g) { reached = true; break; }
        const int c = layer_cell[static_cast<std::size_t>(l)];
        const int cx = c % width_, cz = c / width_;
        const float h = layers_[static_cast<std::size_t>(l)].height;
        if (f - heuristic(l) > cost[static_cast<std::size_t>(l)] + 1e-3f) continue;
        for (int d = 0; d < 8; ++d) {
            const int nx = cx + dx8[d], nz = cz + dz8[d];
            if (nx < 0 || nz < 0 || nx >= width_ || nz >= depth_) continue;
            const float limit = d < 4 ? settings_.step : settings_.step * 1.4142f;
            const int n = layer_near(nx, nz, h, limit);
            if (n < 0 || !layers_[static_cast<std::size_t>(n)].walkable) continue;
            if (n != g && !avoid.empty() && avoided(nx, nz, avoid)) continue;
            if (d >= 4) {  // no corner cutting
                if (layer_near(cx + dx8[d], cz, h, settings_.step * 1.5f) < 0 || layer_near(cx, cz + dz8[d], h, settings_.step * 1.5f) < 0) continue;
            }
            const float step_cost = d < 4 ? 1.0f : 1.4142f;
            const float next = cost[static_cast<std::size_t>(l)] + step_cost;
            if (next < cost[static_cast<std::size_t>(n)]) {
                cost[static_cast<std::size_t>(n)] = next;
                parent[static_cast<std::size_t>(n)] = l;
                open.push({next + heuristic(n), n});
            }
        }
        // Ledge links: a climb or a drop costs its length plus a fixed
        // penalty, so routes keep to level ground when it is not much longer.
        for (const std::uint32_t n : links_[static_cast<std::size_t>(l)]) {
            const int nc = layer_cell[n];
            if (static_cast<int>(n) != g && !avoid.empty() && avoided(nc % width_, nc / width_, avoid)) continue;
            const float next = cost[static_cast<std::size_t>(l)] +
                               std::hypot(static_cast<float>(nc % width_ - cx), static_cast<float>(nc / width_ - cz)) + 8.0f;
            if (next < cost[n]) {
                cost[n] = next;
                parent[n] = l;
                open.push({next + heuristic(static_cast<int>(n)), static_cast<int>(n)});
            }
        }
    }
    if (!reached) {
        std::size_t seen = 0u;
        for (const float c : cost) seen += c < std::numeric_limits<float>::max() ? 1u : 0u;
        why_ = "not connected: " + std::to_string(seen) + " cells reachable from the start";
        return false;
    }
    std::vector<int> chain;
    for (int l = g; l != -1; l = parent[static_cast<std::size_t>(l)]) chain.push_back(l);
    std::reverse(chain.begin(), chain.end());
    // String pulling: from each kept point, jump to the farthest point in sight.
    std::size_t i = 0;
    while (i + 1 < chain.size()) {
        std::size_t j = chain.size() - 1;
        const int a = layer_cell[static_cast<std::size_t>(chain[i])];
        while (j > i + 1) {
            const int b = layer_cell[static_cast<std::size_t>(chain[j])];
            if (line_clear(a % width_, a / width_, chain[i], b % width_, b / width_, chain[j], avoid)) break;
            --j;
        }
        const int b = layer_cell[static_cast<std::size_t>(chain[j])];
        out.push_back({min_x_ + (b % width_ + 0.5f) * settings_.cell, layers_[static_cast<std::size_t>(chain[j])].height,
                       min_z_ + (b / width_ + 0.5f) * settings_.cell});
        i = j;
    }
    if (out.empty()) out.push_back(goal);
    return true;
}

std::string NavGrid::describe() const {
    std::size_t walkable = 0;
    for (const Layer &l : layers_) walkable += l.walkable ? 1u : 0u;
    std::ostringstream text;
    text << width_ << "x" << depth_ << " cells of " << settings_.cell << ", " << layers_.size() << " layers, " << walkable
         << " walkable, x " << min_x_ << ".." << (min_x_ + width_ * settings_.cell) << " z " << min_z_ << ".."
         << (min_z_ + depth_ * settings_.cell);
    if (const std::size_t links = link_count()) text << ", " << links << " ledge links";
    return text.str();
}

bool NavGrid::write_ppm(const std::string &path, const std::vector<Vec3> &route) const {
    if (empty()) return false;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width_) * depth_ * 3u, 0u);
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (const Layer &l : layers_) { lo = std::min(lo, l.height); hi = std::max(hi, l.height); }
    for (int i = 0; i < width_ * depth_; ++i) {
        const Cell &c = cells_[static_cast<std::size_t>(i)];
        if (c.count == 0) continue;
        const Layer &top = layers_[c.first + c.count - 1u];
        const float t = hi > lo ? (top.height - lo) / (hi - lo) : 0.5f;
        std::uint8_t *p = &rgb[static_cast<std::size_t>(i) * 3u];
        bool any = false;
        for (int k = 0; k < c.count; ++k) any = any || layers_[c.first + k].walkable;
        if (any) { p[0] = 30; p[1] = static_cast<std::uint8_t>(90 + 160 * t); p[2] = static_cast<std::uint8_t>(200 - 150 * t); }
        else { p[0] = 170; p[1] = 30; p[2] = 30; }
    }
    for (const Vec3 &v : route) {
        int cx, cz;
        if (!cell_of(v.x, v.z, cx, cz)) continue;
        for (int oz = -1; oz <= 1; ++oz)
            for (int ox = -1; ox <= 1; ++ox) {
                const int x = cx + ox, z = cz + oz;
                if (x < 0 || z < 0 || x >= width_ || z >= depth_) continue;
                std::uint8_t *p = &rgb[static_cast<std::size_t>(index(x, z)) * 3u];
                p[0] = 255; p[1] = 255; p[2] = 0;
            }
    }
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    file << "P6\n" << width_ << ' ' << depth_ << "\n255\n";
    file.write(reinterpret_cast<const char *>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return file.good();
}

} // namespace host::nav
