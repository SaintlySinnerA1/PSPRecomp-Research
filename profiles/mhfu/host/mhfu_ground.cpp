// New ground round Pokke Village (LEARNINGS 2026-12-19, "A bigger Pokke").
//
// The village is a raised island of ground with cliff edges; past them only
// the far backdrop is drawn. The new ground is a height field over a grid
// of quads that continues the island at its own floor height:
// - each quad takes the height of the nearest walkable village floor, a
//   little lower (an underlay: where the village is drawn, it stays on top
//   and looks the same), with gentle hills growing away from the island,
//   hills rising at the outer edges and a cliff on the north edge (the
//   mountain view stays open);
// - a quad is drawn only where the village draws nothing, or where what it
//   draws is far below (cliff faces, which get buried), and next to such
//   quads (to tuck under the island's edge). Never where the village draws
//   something just below (the river bed would vanish);
// - "open" quads (nothing of the village above them) are walkable: their
//   triangles go to the floor block, and the village's edge walls with open
//   ground behind them can be dropped.
// Textures are the village's own grass and snow (mesh 9's materials,
// DATA.BIN 0x16F2), colours are baked from the slope like the game's.

#include "mhfu_ground.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mhfu {
namespace {

std::uint32_t r32(const std::vector<std::uint8_t> &b, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4u <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}
std::uint16_t r16(const std::vector<std::uint8_t> &b, std::size_t at) {
    std::uint16_t v = 0;
    if (at + 2u <= b.size()) std::memcpy(&v, b.data() + at, 2);
    return v;
}
float rf(const std::vector<std::uint8_t> &b, std::size_t at) { return std::bit_cast<float>(r32(b, at)); }
void put32(std::vector<std::uint8_t> &b, std::uint32_t v) {
    const std::size_t o = b.size();
    b.resize(o + 4u);
    std::memcpy(b.data() + o, &v, 4);
}
void put16(std::vector<std::uint8_t> &b, std::uint16_t v) {
    const std::size_t o = b.size();
    b.resize(o + 2u);
    std::memcpy(b.data() + o, &v, 2);
}
float smoothstep(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Value noise (fixed seed, so the ground is the same every visit).
float hash2(int x, int z) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(z) * 668265263u + 0x5EEDu;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}
float noise(float x, float z) {
    const int ix = static_cast<int>(std::floor(x)), iz = static_cast<int>(std::floor(z));
    const float fx = x - ix, fz = z - iz;
    const float sx = fx * fx * (3 - 2 * fx), sz = fz * fz * (3 - 2 * fz);
    const float a = hash2(ix, iz), b = hash2(ix + 1, iz), c = hash2(ix, iz + 1), d = hash2(ix + 1, iz + 1);
    return a + (b - a) * sx + (c - a) * sz + (a - b - c + d) * sx * sz;
}
float fbm(float x, float z) {
    return 0.55f * noise(x / 2600.0f, z / 2600.0f) + 0.3f * noise(x / 1100.0f + 17.0f, z / 1100.0f) +
           0.15f * noise(x / 450.0f, z / 450.0f + 31.0f);
}

} // namespace

// The floor's "skirt": long, nearly flat fans from the village's walkable
// edge out to the grid's border (a corner at x or z 4 or 20040). They make
// an invisible floor round the whole island (the edge walls are what stop
// the hunter), and some of the village's own floor (the plaza east of
// x 10800) is made of them.
bool is_skirt(const float *p) {
    for (int k = 0; k < 9; k += 3)
        if (p[k] <= 5.0f || p[k] >= 20035.0f || p[k + 2] <= 5.0f || p[k + 2] >= 20035.0f) return true;
    return false;
}

namespace {

// The floor block, read on the host. Walkable = a surface group (flags &
// 0xFF0000) and not steeper than the game's 0.35.
struct FloorBlock {
    const std::vector<std::uint8_t> *b = nullptr;
    std::uint32_t at = 0, cell_x = 0, cell_z = 0, cols = 0, rows = 0, table = 0;
    bool load(const std::vector<std::uint8_t> &bytes, std::uint32_t address) {
        b = &bytes;
        at = address;
        cell_x = r32(bytes, 8);
        cell_z = r32(bytes, 0xC);
        cols = r32(bytes, 0x10);
        rows = r32(bytes, 0x14);
        table = r32(bytes, 0x20) - address;
        return cell_x != 0u && cell_z != 0u && cols * rows != 0u && cols * rows <= 4096u && table == 0x28u;
    }
    bool height(float x, float z, float &y, bool skirt = true) const {
        if (x < 0.0f || z < 0.0f) return false;
        const std::uint32_t cx = static_cast<std::uint32_t>(x) / cell_x, cz = static_cast<std::uint32_t>(z) / cell_z;
        if (cx >= cols || cz >= rows) return false;
        bool found = false;
        std::uint32_t p = r32(*b, table + (cx * rows + cz) * 4u) - at;
        for (int guard = 0; guard < 10000 && p + 4u <= b->size(); ++guard, p += 4u) {
            const std::uint32_t t = r32(*b, p);
            if (t == 0xFFFFFFFFu) break;
            const std::size_t o = t - at;
            if ((r32(*b, o) & 0xFF0000u) == 0u) continue;
            float f[13];
            for (int k = 0; k < 13; ++k) f[k] = rf(*b, o + 4u + 4u * k);
            if (f[10] < 0.35f || (!skirt && is_skirt(f))) continue;
            const float d0 = (f[3] - f[0]) * (z - f[2]) - (f[5] - f[2]) * (x - f[0]);
            const float d1 = (f[6] - f[3]) * (z - f[5]) - (f[8] - f[5]) * (x - f[3]);
            const float d2 = (f[0] - f[6]) * (z - f[8]) - (f[2] - f[8]) * (x - f[6]);
            if ((d0 < 0 || d1 < 0 || d2 < 0) && (d0 > 0 || d1 > 0 || d2 > 0)) continue;
            const float hy = -(f[9] * x + f[11] * z + f[12]) / f[10];
            if (!found || hy > y) y = hy;
            found = true;
        }
        return found;
    }
};

// Every triangle of a PMO mesh (positions in game units).
template <typename Fn>
void for_each_triangle(const std::vector<std::uint8_t> &p, int mesh, Fn &&fn) {
    const std::uint32_t mesh_hdr = r32(p, 0x20), group_hdr = r32(p, 0x24), mesh_data = r32(p, 0x34);
    const float scale[3] = {rf(p, 0x10), rf(p, 0x14), rf(p, 0x18)};
    const std::size_t h = mesh_hdr + static_cast<std::uint32_t>(mesh) * 0x18u;
    const std::uint32_t first = r16(p, h + 0x16), count = r16(p, h + 0x14);
    for (std::uint32_t g = first; g < first + count; ++g) {
        const std::size_t base = mesh_data + r32(p, group_hdr + g * 16u + 4u);
        std::size_t at = base;
        std::uint32_t vaddr = 0, iaddr = 0, vtype = 0;
        int face = 0;
        for (int guard = 0; guard < 200000 && at + 4u <= p.size(); ++guard) {
            const std::uint32_t w = r32(p, at), cmd = w >> 24, arg = w & 0xFFFFFFu;
            at += 4u;
            if (cmd == 0x0B) break;
            if (cmd == 0x01) vaddr = arg;
            else if (cmd == 0x02) iaddr = arg;
            else if (cmd == 0x12) vtype = arg;
            else if (cmd == 0x9B) face = static_cast<int>(arg & 1u);
            else if (cmd == 0x04) {
                const std::uint32_t n = arg & 0xFFFFu, type = (arg >> 16) & 7u;
                const std::uint32_t uv = vtype & 3u, col = (vtype >> 2) & 7u, nor = (vtype >> 5) & 3u, pos = (vtype >> 7) & 3u,
                                    idx = (vtype >> 11) & 3u;
                if (pos != 2u || ((vtype >> 9) & 3u) != 0u) return;  // only the village's own formats
                static const std::uint32_t sz[4] = {0, 1, 2, 4};
                std::uint32_t o = 0, al = 1;
                auto place = [&](std::uint32_t s) { o = (o + s - 1u) & ~(s - 1u); al = std::max(al, s); };
                if (uv) { place(sz[uv]); o += sz[uv] * 2u; }
                if (col) { const std::uint32_t c = col == 7u ? 4u : 2u; place(c); o += c; }
                if (nor) { place(sz[nor]); o += sz[nor] * 3u; }
                place(2u);
                const std::uint32_t po = o, stride = ((o + 6u) + al - 1u) & ~(al - 1u);
                auto vert = [&](std::uint32_t i, float *v) {
                    const std::size_t a = base + vaddr + i * stride + po;
                    for (int k = 0; k < 3; ++k) v[k] = static_cast<std::int16_t>(r16(p, a + 2u * k)) / 32768.0f * scale[k];
                };
                std::vector<std::uint32_t> ix(n);
                for (std::uint32_t k = 0; k < n; ++k)
                    ix[k] = idx == 1u ? p[std::min(base + iaddr + k, p.size() - 1)] : idx == 2u ? r16(p, base + iaddr + k * 2u) : k;
                if (idx) iaddr += n * sz[idx];
                else vaddr += n * stride;
                float t[9];
                if (type == 3u) {
                    for (std::uint32_t k = 0; k + 2u < n; k += 3u) {
                        vert(ix[k], t); vert(ix[k + 1], t + 3); vert(ix[k + 2], t + 6);
                        fn(t);
                    }
                } else if (type == 4u) {
                    for (std::uint32_t k = 0; k + 2u < n; ++k) {
                        vert(ix[k], t); vert(ix[k + 1], t + 3); vert(ix[k + 2], t + 6);
                        fn(t);
                    }
                }
                (void)face;
            }
        }
    }
}

constexpr int kGroundMesh = 9;  // the village ground mesh whose materials the new ground uses
// Its material offsets and the texture each should show (checked at load).
struct Layer { std::uint8_t offset; std::int32_t texture; std::uint32_t flags; };
constexpr Layer kGrass{7, 18, 0x10300u}, kDirt{0, 21, 0x10300u}, kSnow{2, 28, 0x10300u};

} // namespace

bool Ground::is_open(float x, float z) const {
    const int i = static_cast<int>(std::floor((x - x0) / step)), j = static_cast<int>(std::floor((z - z0) / step));
    if (i < 0 || j < 0 || i >= nx || j >= nz) return false;
    return open[static_cast<std::size_t>(j) * nx + i] != 0;
}

bool Ground::height(float x, float z, float &y) const {
    if (!is_open(x, z)) return false;
    const float fx = (x - x0) / step, fz = (z - z0) / step;
    const int i = std::clamp(static_cast<int>(std::floor(fx)), 0, nx - 1), j = std::clamp(static_cast<int>(std::floor(fz)), 0, nz - 1);
    const float u = fx - static_cast<float>(i), v = fz - static_cast<float>(j);
    auto at = [&](int a, int b) { return heights[static_cast<std::size_t>(b) * (nx + 1) + a]; };
    // The quad's two triangles, split as the floor triangles are (corner 10 to 01).
    if (u + v <= 1.0f) y = at(i, j) + (at(i + 1, j) - at(i, j)) * u + (at(i, j + 1) - at(i, j)) * v;
    else y = at(i + 1, j + 1) + (at(i, j + 1) - at(i + 1, j + 1)) * (1.0f - u) + (at(i + 1, j) - at(i + 1, j + 1)) * (1.0f - v);
    return true;
}

bool make_ground(const GroundSpec &spec, const std::vector<std::uint8_t> &pmo, const std::vector<std::uint8_t> &floor_bytes,
                 std::uint32_t floor_at, const std::vector<WallSegment> &walls, Ground &out) {
    out = Ground{};
    FloorBlock floor;
    if (!floor.load(floor_bytes, floor_at)) {
        std::fprintf(stderr, "[ground] the floor block is not what this expects\n");
        return false;
    }
    // The ground mesh's materials must be the textures expected.
    const std::uint32_t mesh_hdr = r32(pmo, 0x20), remap = r32(pmo, 0x28), materials = r32(pmo, 0x30);
    const std::size_t gh = mesh_hdr + kGroundMesh * 0x18u;
    const std::uint16_t first_material = r16(pmo, gh + 0x12);
    const float uv_scale[2] = {rf(pmo, gh), rf(pmo, gh + 4u)};
    for (const Layer &l : {kGrass, kDirt, kSnow}) {
        const std::uint32_t index = remap != 0u ? pmo[remap + first_material + l.offset] : first_material + l.offset;
        const std::int32_t tex = static_cast<std::int32_t>(r32(pmo, materials + index * 16u + 8u));
        if (tex != l.texture) {
            std::fprintf(stderr, "[ground] mesh %d material %u shows texture %d, not %d\n", kGroundMesh, l.offset, tex, l.texture);
            return false;
        }
    }
    if (!(uv_scale[0] > 0.1f && uv_scale[1] > 0.1f)) return false;
    const float scale[3] = {rf(pmo, 0x10), rf(pmo, 0x14), rf(pmo, 0x18)};

    const float step = std::max(50.0f, spec.step);
    const int nx = static_cast<int>(std::ceil((spec.x1 - spec.x0) / step)), nz = static_cast<int>(std::ceil((spec.z1 - spec.z0) / step));
    if (nx <= 2 || nz <= 2 || nx * nz > 400000) return false;
    const std::size_t nq = static_cast<std::size_t>(nx) * nz;
    auto qx = [&](int i) { return spec.x0 + (static_cast<float>(i) + 0.5f) * step; };
    auto qz = [&](int j) { return spec.z0 + (static_cast<float>(j) + 0.5f) * step; };

    // What the village draws over each quad: the highest point of anything
    // (drawn) and of its flat parts (flat; cliff faces left out). Backdrop
    // meshes (0, 8, 15, 16, 17) and the trees (3) do not count.
    std::vector<float> drawn(nq, -1e30f), flat(nq, -1e30f);
    const int meshes = r16(pmo, 0x1C);
    for (int m = 0; m < meshes; ++m) {
        if (m == 0 || m == 3 || m == 8 || m == 15 || m == 16 || m == 17) continue;
        for_each_triangle(pmo, m, [&](const float *t) {
            const float lx = std::min({t[0], t[3], t[6]}), hx = std::max({t[0], t[3], t[6]});
            const float lz = std::min({t[2], t[5], t[8]}), hz = std::max({t[2], t[5], t[8]});
            const float ty = std::max({t[1], t[4], t[7]});
            const float e1[3] = {t[3] - t[0], t[4] - t[1], t[5] - t[2]}, e2[3] = {t[6] - t[0], t[7] - t[1], t[8] - t[2]};
            const float cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
            const float len = std::sqrt(cx * cx + cy * cy + cz * cz);
            const bool level = len > 0.0f && std::fabs(cy) / len >= 0.5f;
            const int i0 = std::max(0, static_cast<int>(std::floor((lx - spec.x0) / step)));
            const int i1 = std::min(nx - 1, static_cast<int>(std::floor((hx - spec.x0) / step)));
            const int j0 = std::max(0, static_cast<int>(std::floor((lz - spec.z0) / step)));
            const int j1 = std::min(nz - 1, static_cast<int>(std::floor((hz - spec.z0) / step)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    drawn[j * nx + i] = std::max(drawn[j * nx + i], ty);
                    if (level) flat[j * nx + i] = std::max(flat[j * nx + i], ty);
                }
        });
    }
    // The village floor under each quad (centre and four inset corners):
    // walkable where the village also draws something at that height (the
    // skirt's invisible floor out in the open does not count). solid: every
    // sample has floor that is not skirt.
    std::vector<std::uint8_t> walk(nq, 0), solid(nq, 0);
    std::vector<float> walk_h(nq, -1e30f);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            static const float off[5][2] = {{0, 0}, {-0.3f, -0.3f}, {0.3f, -0.3f}, {-0.3f, 0.3f}, {0.3f, 0.3f}};
            const std::size_t q = j * nx + i;
            int n = 0, firm = 0;
            float best = -1e30f;
            for (const auto &o : off) {
                float y, y2;
                const float x = qx(i) + o[0] * step, z = qz(j) + o[1] * step;
                if (floor.height(x, z, y) && drawn[q] >= y - 80.0f) { ++n; best = std::max(best, y); }
                if (floor.height(x, z, y2, false)) ++firm;
            }
            walk[q] = static_cast<std::uint8_t>(n);
            solid[q] = firm == 5;
            walk_h[q] = best;
        }
    // The village's inside: its firm floor, and floor quads that see their
    // nearest firm floor without one of the village's walls in between
    // (the walls round the island have gaps, so a flood would leak). Past
    // the edge walls is what the new ground may take.
    auto crosses = [&](float px, float pz, float qx2, float qz2) {
        for (const WallSegment &s : walls) {
            const float d1 = (s.bx - s.ax) * (pz - s.az) - (s.bz - s.az) * (px - s.ax);
            const float d2 = (s.bx - s.ax) * (qz2 - s.az) - (s.bz - s.az) * (qx2 - s.ax);
            const float d3 = (qx2 - px) * (s.az - pz) - (qz2 - pz) * (s.ax - px);
            const float d4 = (qx2 - px) * (s.bz - pz) - (qz2 - pz) * (s.bx - px);
            if (((d1 < 0) != (d2 < 0)) && ((d3 < 0) != (d4 < 0))) return true;
        }
        return false;
    };
    std::vector<std::uint8_t> inside(nq, 0);
    {
        std::vector<float> d(nq, 1e30f);
        std::vector<std::int32_t> near(nq, -1);
        for (std::size_t q = 0; q < nq; ++q)
            if (solid[q] && walk[q] != 0) { d[q] = 0.0f; near[q] = static_cast<std::int32_t>(q); inside[q] = 1; }
        for (int pass = 0; pass < 2; ++pass) {
            for (int j = 0; j < nz; ++j)
                for (int i = 0; i < nx; ++i)
                    for (const auto &o : {std::pair{-1, 0}, std::pair{0, -1}, std::pair{-1, -1}, std::pair{1, -1}}) {
                        const int a2 = i + o.first, b2 = j + o.second;
                        if (a2 < 0 || b2 < 0 || a2 >= nx) continue;
                        const std::size_t r = static_cast<std::size_t>(b2) * nx + a2, q = static_cast<std::size_t>(j) * nx + i;
                        const float w = (o.first != 0 && o.second != 0) ? step * 1.41421356f : step;
                        if (d[r] + w < d[q]) { d[q] = d[r] + w; near[q] = near[r]; }
                    }
            for (int j = nz - 1; j >= 0; --j)
                for (int i = nx - 1; i >= 0; --i)
                    for (const auto &o : {std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}, std::pair{-1, 1}}) {
                        const int a2 = i + o.first, b2 = j + o.second;
                        if (a2 < 0 || a2 >= nx || b2 >= nz) continue;
                        const std::size_t r = static_cast<std::size_t>(b2) * nx + a2, q = static_cast<std::size_t>(j) * nx + i;
                        const float w = (o.first != 0 && o.second != 0) ? step * 1.41421356f : step;
                        if (d[r] + w < d[q]) { d[q] = d[r] + w; near[q] = near[r]; }
                    }
        }
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i) {
                const std::size_t q = static_cast<std::size_t>(j) * nx + i;
                if (inside[q] || walk[q] == 0 || near[q] < 0) continue;
                const int a2 = near[q] % nx, b2 = near[q] / nx;
                inside[q] = !crosses(qx(i), qz(j), qx(a2), qz(b2));
            }
    }

    // Distance to the inside, carrying its floor height (chamfer passes).
    std::vector<float> dist(nq, 1e30f), edge(nq, 0.0f);
    bool any = false;
    for (std::size_t q = 0; q < nq; ++q)
        if (inside[q] != 0) { dist[q] = 0.0f; edge[q] = walk_h[q]; any = true; }
    if (!any) {
        std::fprintf(stderr, "[ground] no village floor inside the area\n");
        return false;
    }
    const float diag = step * 1.41421356f;
    for (int pass = 0; pass < 3; ++pass) {
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i) {
                const std::size_t q = j * nx + i;
                const int nb[4][2] = {{-1, 0}, {0, -1}, {-1, -1}, {1, -1}};
                for (const auto &d : nb) {
                    const int a = i + d[0], b = j + d[1];
                    if (a < 0 || b < 0 || a >= nx) continue;
                    const float w = (d[0] != 0 && d[1] != 0) ? diag : step;
                    if (dist[b * nx + a] + w < dist[q]) { dist[q] = dist[b * nx + a] + w; edge[q] = edge[b * nx + a]; }
                }
            }
        for (int j = nz - 1; j >= 0; --j)
            for (int i = nx - 1; i >= 0; --i) {
                const std::size_t q = j * nx + i;
                const int nb[4][2] = {{1, 0}, {0, 1}, {1, 1}, {-1, 1}};
                for (const auto &d : nb) {
                    const int a = i + d[0], b = j + d[1];
                    if (a < 0 || a >= nx || b >= nz) continue;
                    const float w = (d[0] != 0 && d[1] != 0) ? diag : step;
                    if (dist[b * nx + a] + w < dist[q]) { dist[q] = dist[b * nx + a] + w; edge[q] = edge[b * nx + a]; }
                }
            }
    }
    // Heights at the grid's corners.
    const int vx = nx + 1, vz = nz + 1;
    std::vector<float> hgt(static_cast<std::size_t>(vx) * vz);
    for (int j = 0; j < vz; ++j)
        for (int i = 0; i < vx; ++i) {
            float e = 0, d = 0;
            int n = 0;
            for (int b = j - 1; b <= j; ++b)
                for (int a = i - 1; a <= i; ++a) {
                    if (a < 0 || b < 0 || a >= nx || b >= nz) continue;
                    e += edge[b * nx + a];
                    d += dist[b * nx + a];
                    ++n;
                }
            e /= static_cast<float>(n);
            d /= static_cast<float>(n);
            const float x = spec.x0 + i * step, z = spec.z0 + j * step;
            float y = e - 25.0f;                                                // under the island's own ground
            y += smoothstep(400.0f, 4000.0f, d) * 700.0f * (fbm(x, z) - 0.35f);  // rolling ground away from it
            const float rim = std::min({x - spec.x0, spec.x1 - x, spec.z1 - z});  // east, west, south: hills
            const float r = smoothstep(kHillWidth, 0.0f, rim);
            y += r * r * (2600.0f + 1400.0f * fbm(x * 1.7f, z * 1.7f));
            y -= smoothstep(kCliffTop, 0.0f, z - spec.z0) * 3500.0f;            // north: a cliff, the view stays open
            hgt[j * vx + i] = y;
        }
    // Smooth it away from the village: each source quad's height reaches
    // out unchanged, so where two sources meet there is a step. Corners of
    // the inside's quads stay put, so the join to the island does not move.
    {
        std::vector<std::uint8_t> fixed(hgt.size(), 0);
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i)
                if (inside[static_cast<std::size_t>(j) * nx + i])
                    for (int b = j; b <= j + 1; ++b)
                        for (int a = i; a <= i + 1; ++a) fixed[static_cast<std::size_t>(b) * vx + a] = 1;
        std::vector<float> next(hgt.size());
        for (int pass = 0; pass < 6; ++pass) {
            for (int j = 0; j < vz; ++j)
                for (int i = 0; i < vx; ++i) {
                    const std::size_t c = static_cast<std::size_t>(j) * vx + i;
                    if (fixed[c]) { next[c] = hgt[c]; continue; }
                    float sum = 0;
                    int n = 0;
                    for (int b = std::max(0, j - 1); b <= std::min(vz - 1, j + 1); ++b)
                        for (int a = std::max(0, i - 1); a <= std::min(vx - 1, i + 1); ++a) { sum += hgt[static_cast<std::size_t>(b) * vx + a]; ++n; }
                    next[c] = sum / static_cast<float>(n);
                }
            hgt.swap(next);
        }
    }
    auto H = [&](int i, int j) { return hgt[static_cast<std::size_t>(j) * vx + i]; };

    // Which quads are new ground, and which of them can be walked.
    std::vector<std::uint8_t> open(nq, 0), danger(nq, 0), draw(nq, 0);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const std::size_t q = j * nx + i;
            const float h = 0.25f * (H(i, j) + H(i + 1, j) + H(i, j + 1) + H(i + 1, j + 1));
            if (inside[q]) continue;
            // Something of the village's stands up through the new ground
            // here (a rock, a building): not walkable. Its flat ground just
            // below the new ground's (the river bed): left uncovered.
            const bool tall = drawn[q] > h + 150.0f;
            danger[q] = flat[q] >= h - 300.0f && flat[q] < h - 25.0f;
            open[q] = !tall && !danger[q];
        }
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            if (danger[j * nx + i]) continue;
            bool near = false;
            for (int b = std::max(0, j - 2); b <= std::min(nz - 1, j + 2) && !near; ++b)
                for (int a = std::max(0, i - 2); a <= std::min(nx - 1, i + 2) && !near; ++a) near = open[b * nx + a] != 0;
            draw[j * nx + i] = near;
        }

    // Far ground in big quads. Where a block of quads one texture period
    // across (kPeriod / step a side: 4 x 4 at step 125) is all open new
    // ground at least kMergeFrom from the village, and one quad over it
    // (split as the small ones are) stays within kMergeError of their
    // corners, it is drawn and walked as that one quad: about a sixteenth
    // of the memory, so a bigger area fits in the mod heap. The small
    // corners in and round such a block are set on the big quad's surface,
    // so small quads beside it meet it without cracks and Ground::height()
    // gives the surface walked on. PSPRECOMP_MHFU_GROUND_MERGE=0: none.
    constexpr float kPeriod = 500.0f;  // texture repeat: a whole number of quads, so it has no seams
    constexpr float kMergeFrom = 2000.0f, kMergeError = 60.0f;
    std::vector<std::int32_t> block_of(nq, -1);  // a merged quad's block (its first quad)
    int merge = 1;
    {
        const char *env = std::getenv("PSPRECOMP_MHFU_GROUND_MERGE");
        const float per = kPeriod / step;
        if (!(env != nullptr && env[0] == '0') && per >= 2.0f && std::fabs(per - std::round(per)) < 1e-3f)
            merge = static_cast<int>(std::lround(per));
    }
    if (merge > 1) {
        const int K = merge;
        for (int j0 = 0; j0 + K <= nz; j0 += K)
            for (int i0 = 0; i0 + K <= nx; i0 += K) {
                bool ok = true;
                for (int b = j0; b < j0 + K && ok; ++b)
                    for (int a = i0; a < i0 + K && ok; ++a) {
                        const std::size_t q = static_cast<std::size_t>(b) * nx + a;
                        ok = draw[q] && open[q] && !inside[q] && dist[q] >= kMergeFrom;
                    }
                if (!ok) continue;
                const float c00 = H(i0, j0), c10 = H(i0 + K, j0), c01 = H(i0, j0 + K), c11 = H(i0 + K, j0 + K);
                auto surface = [&](int a, int b) {
                    const float u = static_cast<float>(a - i0) / K, v = static_cast<float>(b - j0) / K;
                    return u + v <= 1.0f ? c00 + (c10 - c00) * u + (c01 - c00) * v
                                         : c11 + (c01 - c11) * (1.0f - u) + (c10 - c11) * (1.0f - v);
                };
                for (int b = j0; b <= j0 + K && ok; ++b)
                    for (int a = i0; a <= i0 + K && ok; ++a) ok = std::fabs(H(a, b) - surface(a, b)) <= kMergeError;
                if (!ok) continue;
                for (int b = j0; b <= j0 + K; ++b)
                    for (int a = i0; a <= i0 + K; ++a) hgt[static_cast<std::size_t>(b) * vx + a] = surface(a, b);
                for (int b = j0; b < j0 + K; ++b)
                    for (int a = i0; a < i0 + K; ++a) block_of[static_cast<std::size_t>(b) * nx + a] = j0 * nx + i0;
                ++out.merged;
            }
    }

    // Debugging: the classes, one byte a quad (1 village floor, 2 open, 4 kept
    // clear, 8 drawn, 16 firm floor), after a header of nx, nz, x0, z0, step.
    if (const char *dump = std::getenv("PSPRECOMP_MHFU_GROUND_DUMP"); dump != nullptr && *dump != '\0') {
        if (std::FILE *fp = std::fopen(dump, "wb")) {
            const float hdr[5] = {static_cast<float>(nx), static_cast<float>(nz), spec.x0, spec.z0, step};
            std::fwrite(hdr, sizeof hdr, 1, fp);
            for (std::size_t q = 0; q < nq; ++q) {
                const std::uint8_t c = static_cast<std::uint8_t>((walk[q] ? 1 : 0) | (open[q] ? 2 : 0) | (danger[q] ? 4 : 0) |
                                                                 (draw[q] ? 8 : 0) | (solid[q] ? 16 : 0) | (inside[q] ? 32 : 0));
                std::fputc(c, fp);
            }
            std::fclose(fp);
        }
    }

    // The groups: a vertex per quad corner (each quad gets its own UVs, so
    // the texture repeats every kPeriod units), two triangles per quad.
    constexpr std::uint32_t kVtype = 0x111Au;  // u16 UV, RGBA4444, s16 position, u16 indexes (the village's own)
    struct Builder { const Layer *layer; std::vector<std::uint8_t> v; std::vector<std::uint16_t> idx; int quads = 0; };
    std::vector<Builder> builders;
    auto flush = [&](Builder &b) {
        if (b.quads == 0) return;
        ExtraGroup g;
        g.mesh = kGroundMesh;
        g.material = b.layer->offset;
        // Stream: ORIGIN, BASE 0, IADDR, VADDR, VTYPE, FACE, PRIMs, OFFSET 0, RET.
        const std::uint32_t prims = (static_cast<std::uint32_t>(b.idx.size()) + 65534u) / 65535u;
        const std::uint32_t stream_words = 6u + prims + 2u;
        const std::uint32_t vat = (stream_words * 4u + 15u) & ~15u;
        const std::uint32_t iat = (vat + static_cast<std::uint32_t>(b.v.size()) + 3u) & ~3u;
        put32(g.block, 0x14000000u);
        put32(g.block, 0x10000000u);
        put32(g.block, 0x02000000u | iat);
        put32(g.block, 0x01000000u | vat);
        put32(g.block, 0x12000000u | kVtype);
        put32(g.block, 0x9B000000u);
        std::uint32_t left = static_cast<std::uint32_t>(b.idx.size());
        while (left > 0u) {
            const std::uint32_t n = std::min<std::uint32_t>(left, 65535u / 3u * 3u);
            put32(g.block, 0x04000000u | (3u << 16) | n);  // independent triangles
            left -= n;
        }
        put32(g.block, 0x13000000u);
        put32(g.block, 0x0B000000u);
        g.block.resize(vat);
        g.block.insert(g.block.end(), b.v.begin(), b.v.end());
        g.block.resize(iat);
        for (const std::uint16_t k : b.idx) put16(g.block, k);
        while (g.block.size() % 16u) g.block.push_back(0);
        g.vertices_at = vat;
        g.indices_at = iat;
        out.groups.push_back(std::move(g));
        b.v.clear();
        b.idx.clear();
        b.quads = 0;
    };
    const Layer *layers[3] = {&kGrass, &kDirt, &kSnow};
    for (const Layer *l : layers) builders.push_back({l, {}, {}, 0});
    auto s16 = [&](float v, int k) {
        return static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(std::round(v / scale[k] * 32768.0f), -32768.0f, 32767.0f)));
    };
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            std::size_t q = j * nx + i;
            if (!draw[q]) continue;
            // A merged block is drawn once, from its first quad, one period across.
            int span = 1;
            if (block_of[q] >= 0) {
                if (block_of[q] != static_cast<std::int32_t>(q)) continue;
                span = merge;
                q = static_cast<std::size_t>(j + span / 2) * nx + i + span / 2;  // its middle, for texture and light
            }
            const float size = step * static_cast<float>(span);
            const float x0 = spec.x0 + i * step, z0 = spec.z0 + j * step, x1 = x0 + size, z1 = z0 + size;
            const float y00 = H(i, j), y10 = H(i + span, j), y01 = H(i, j + span), y11 = H(i + span, j + span);
            // Quad normal from its diagonals.
            const float ax = size, ay = y11 - y00, az = size, bx = -size, by = y01 - y10, bz = size;
            float n[3] = {ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (float &c : n) c /= len;
            if (n[1] < 0) for (float &c : n) c = -c;
            const float h = 0.25f * (y00 + y10 + y01 + y11);
            const float xm = x0 + size * 0.5f, zm = z0 + size * 0.5f;
            // Grass; snow high up (with a ragged line) or on steep slopes far
            // from the village. (Dirt patches came out square-edged: a quad
            // takes one texture, there is no blending between them yet.)
            int layer = 0;
            const float snow_line = edge[q] + 700.0f + 300.0f * noise(xm / 700.0f, zm / 700.0f + 9.0f);
            if (h > snow_line || (n[1] < 0.6f && dist[q] > 1500.0f)) layer = 2;
            Builder &b = builders[layer];
            if (b.quads >= 16000) flush(b);
            // Baked light, like the game's vertex colours (RGBA4444).
            const float lit = 0.72f + 0.28f * std::max(0.0f, n[0] * 0.40f + n[1] * 0.80f + n[2] * 0.45f);
            const std::uint16_t g4 = static_cast<std::uint16_t>(std::clamp(std::lround(lit * 15.0f), 0L, 15L));
            const std::uint16_t colour = static_cast<std::uint16_t>(0xF000u | (g4 << 8) | (g4 << 4) | g4);
            const float u0 = std::fmod(i * step, kPeriod) / kPeriod, v0 = std::fmod(j * step, kPeriod) / kPeriod;
            const float du = size / kPeriod;  // a merged block: the whole period, 0 to 1
            const std::uint16_t base = static_cast<std::uint16_t>(b.quads * 4);
            const float corner[4][5] = {{x0, y00, z0, u0, v0}, {x1, y10, z0, u0 + du, v0}, {x0, y01, z1, u0, v0 + du},
                                        {x1, y11, z1, u0 + du, v0 + du}};
            for (const auto &c : corner) {
                const std::size_t o = b.v.size();
                b.v.resize(o + 12u);
                const std::uint16_t uv[2] = {static_cast<std::uint16_t>(std::lround(c[3] / uv_scale[0] * 32768.0f)),
                                             static_cast<std::uint16_t>(std::lround(c[4] / uv_scale[1] * 32768.0f))};
                const std::uint16_t p[3] = {s16(c[0], 0), s16(c[1], 1), s16(c[2], 2)};
                std::memcpy(b.v.data() + o, uv, 4);
                std::memcpy(b.v.data() + o + 4u, &colour, 2);
                std::memcpy(b.v.data() + o + 6u, p, 6);
            }
            // Wound like the game's floor: cross(v1 - v0, v2 - v0) points up.
            for (const int k : {0, 2, 1, 1, 2, 3}) b.idx.push_back(static_cast<std::uint16_t>(base + k));
            ++b.quads;
            ++out.drawn;
            if (open[q]) {
                const float c00[3] = {x0, y00, z0}, c10[3] = {x1, y10, z0}, c01[3] = {x0, y01, z1}, c11[3] = {x1, y11, z1};
                HitsTriangle t1{b.layer->flags, {c00[0], c00[1], c00[2], c01[0], c01[1], c01[2], c10[0], c10[1], c10[2]}};
                HitsTriangle t2{b.layer->flags, {c10[0], c10[1], c10[2], c01[0], c01[1], c01[2], c11[0], c11[1], c11[2]}};
                out.floor.push_back(t1);
                out.floor.push_back(t2);
            }
        }
    for (Builder &b : builders) flush(b);

    // The island's own floor where it was skirt (the skirt is left out of
    // the floor block): a quad at the skirt's height, corner by corner.
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const std::size_t q = j * nx + i;
            if (!inside[q] || solid[q]) continue;
            const float x0 = spec.x0 + i * step, z0 = spec.z0 + j * step, x1 = x0 + step, z1 = z0 + step;
            float y[4];
            const float cx[4] = {x0, x1, x0, x1}, cz[4] = {z0, z0, z1, z1};
            for (int k = 0; k < 4; ++k)
                if (!floor.height(cx[k], cz[k], y[k])) y[k] = walk_h[q];
            out.floor.push_back({0x10300u, {x0, y[0], z0, x0, y[2], z1, x1, y[1], z0}});
            out.floor.push_back({0x10300u, {x1, y[1], z0, x0, y[2], z1, x1, y[3], z1}});
            ++out.patched;
        }

    // Walls round the outer edge of the area, both ways, where it is walkable.
    auto wall = [&](float ax, float az, float bx, float bz, float ya, float yb) {
        const float lo = std::min(ya, yb) - 300.0f, hi = std::max(ya, yb) + 4000.0f;
        const HitsTriangle f1{0u, {ax, lo, az, bx, lo, bz, ax, hi, az}}, f2{0u, {bx, lo, bz, bx, hi, bz, ax, hi, az}};
        const HitsTriangle r1{0u, {ax, lo, az, ax, hi, az, bx, lo, bz}}, r2{0u, {bx, lo, bz, ax, hi, az, bx, hi, bz}};
        out.walls.insert(out.walls.end(), {f1, f2, r1, r2});
    };
    for (int i = 0; i < nx; ++i) {
        const float xa = spec.x0 + i * step, xb = xa + step;
        if (open[i]) wall(xa, spec.z0, xb, spec.z0, H(i, 0), H(i + 1, 0));
        if (open[(nz - 1) * nx + i]) wall(xa, spec.z1, xb, spec.z1, H(i, nz), H(i + 1, nz));
    }
    for (int j = 0; j < nz; ++j) {
        const float za = spec.z0 + j * step, zb = za + step;
        if (open[j * nx]) wall(spec.x0, za, spec.x0, zb, H(0, j), H(0, j + 1));
        if (open[j * nx + nx - 1]) wall(spec.x1, za, spec.x1, zb, H(nx, j), H(nx, j + 1));
    }
    // And walls at the foot of the edge hills (east, west, south) and the
    // top of the north cliff, where the new ground beyond is open. The
    // village camera sits (267, 380, 378) from the hunter, fixed in the
    // world: up the hills it ends inside the slope (the picture shows the
    // hill's underside and the black beyond it) and from the crest the
    // void past the area shows (runs rimdef, rimfix, 2026-12-20). At
    // kHillFoot in the hills are under 300 high and the camera clears the
    // slope beyond. The hills stay as scenery.
    {
        const int foot = static_cast<int>(std::ceil(kHillFoot / step)), cliff = static_cast<int>(std::ceil(kCliffTop / step));
        const int ie = foot, iw = nx - foot, jn = cliff, js = nz - foot;  // the walkable quads: ie..iw-1, jn..js-1
        if (ie < iw && jn < js) {
            for (int i = ie; i < iw; ++i) {
                const float xa = spec.x0 + i * step, xb = xa + step;
                if (open[static_cast<std::size_t>(jn - 1) * nx + i])
                    wall(xa, spec.z0 + jn * step, xb, spec.z0 + jn * step, H(i, jn), H(i + 1, jn));
                if (open[static_cast<std::size_t>(js) * nx + i])
                    wall(xa, spec.z0 + js * step, xb, spec.z0 + js * step, H(i, js), H(i + 1, js));
            }
            for (int j = jn; j < js; ++j) {
                const float za = spec.z0 + j * step, zb = za + step;
                if (open[static_cast<std::size_t>(j) * nx + ie - 1])
                    wall(spec.x0 + ie * step, za, spec.x0 + ie * step, zb, H(ie, j), H(ie, j + 1));
                if (open[static_cast<std::size_t>(j) * nx + iw])
                    wall(spec.x0 + iw * step, za, spec.x0 + iw * step, zb, H(iw, j), H(iw, j + 1));
            }
        }
    }
    out.x0 = spec.x0;
    out.z0 = spec.z0;
    out.step = step;
    out.nx = nx;
    out.nz = nz;
    out.open = std::move(open);
    out.heights = std::move(hgt);
    return true;
}

} // namespace mhfu
