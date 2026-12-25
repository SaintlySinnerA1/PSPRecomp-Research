// The backs of Pokke's houses. The village was built for a fixed camera:
// each house is one slope of its roof, the long wall under it and the gable
// that shows, and nothing behind. Everything here is made from those pieces:
// mirrored over the house's ridge, and the hunter's house's own gable wall,
// stretched, for the ends and the long walls that have no other side to copy.
// The game's own triangles are not touched, and a mirrored triangle that
// would lie on one of them is left out. None of it is drawn in the game's own
// view, only once the free camera is turned from it (kMarkTurned).

#include "mhfu_map_parts.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <map>
#include <numeric>

namespace mhfu {
namespace {

using namespace map;

Vec operator+(const Vec &a, const Vec &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(const Vec &a, const Vec &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(const Vec &a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(const Vec &a, const Vec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(const Vec &a, const Vec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(const Vec &a) { return a * (1.0f / std::max(1e-6f, std::sqrt(dot(a, a)))); }

struct Corner {
    Vec p;
    float u, v;            // in textures
    std::uint16_t colour;  // RGBA4444, the light baked into the model
};
struct Triangle {
    std::array<Corner, 3> c;
    std::uint8_t material;
    int piece = -1;
    Vec normal() const { return unit(cross(c[1].p - c[0].p, c[2].p - c[0].p)); }
};
struct Mesh {
    float uv_scale[2]{};
    std::vector<Triangle> triangles;
};

// A mesh's triangles, and which connected piece (of one material, corners
// within 3 units) each belongs to.
Mesh read_mesh(const Bytes &pmo, int index) {
    Mesh out;
    const float scale[3] = {rf(pmo, 0x10u), rf(pmo, 0x14u), rf(pmo, 0x18u)};
    const std::size_t h = r32(pmo, 0x20u) + static_cast<std::size_t>(index) * 0x18u, groups = r32(pmo, 0x24u), data = r32(pmo, 0x34u);
    for (std::size_t k = 0; k < 2u; ++k) out.uv_scale[k] = rf(pmo, h + 4u * k);
    for (std::uint32_t g = 0; g < r16(pmo, h + 0x14u); ++g) {
        const std::size_t head = groups + (r16(pmo, h + 0x16u) + g) * 0x10u, base = data + r32(pmo, head + 4u);
        std::uint32_t vaddr = 0, iaddr = 0, face = 0, wide = 0;
        for (std::size_t p = base; p + 4u <= pmo.size(); p += 4u) {
            const std::uint32_t w = r32(pmo, p), cmd = w >> 24, arg = w & 0xFFFFFFu;
            if (cmd == 0x0Bu) break;
            if (cmd == 0x01u) vaddr = arg;
            if (cmd == 0x02u) iaddr = arg;
            if (cmd == 0x9Bu) face = arg & 1u;
            if (cmd == 0x12u && (arg & ~0x1800u) != 0x11Au) return {};  // 12-byte vertices
            if (cmd == 0x12u) wide = (arg >> 11) & 3u;                  // indexes: 1 for u8, 2 for u16
            if (cmd != 0x04u) continue;
            const std::uint32_t n = arg & 0xFFFFu, type = (arg >> 16) & 7u;
            auto corner = [&](std::uint32_t k) {
                const std::size_t at = base + vaddr + (wide == 2u ? r16(pmo, base + iaddr + 2u * k) : base + iaddr + k < pmo.size() ? pmo[base + iaddr + k] : 0u) * 12u;
                Corner c;
                c.u = static_cast<float>(r16(pmo, at)) / 32768.0f * out.uv_scale[0];
                c.v = static_cast<float>(r16(pmo, at + 2u)) / 32768.0f * out.uv_scale[1];
                c.colour = r16(pmo, at + 4u);
                float q[3];
                for (std::size_t j = 0; j < 3u; ++j) q[j] = static_cast<std::int16_t>(r16(pmo, at + 6u + 2u * j)) / 32768.0f * scale[j];
                c.p = {q[0], q[1], q[2]};
                return c;
            };
            auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
                Triangle t{{corner(a), corner(b), corner(c)}, pmo[head], -1};
                const Vec area = cross(t.c[1].p - t.c[0].p, t.c[2].p - t.c[0].p);
                if (dot(area, area) > 1.0f) out.triangles.push_back(t);
            };
            if (type == 3u)
                for (std::uint32_t k = 0; k + 2u < n; k += 3u) add(k, k + 1u, k + 2u);
            else if (type == 4u)
                for (std::uint32_t k = 0; k + 2u < n; ++k) ((k + face) & 1u) != 0u ? add(k + 1u, k, k + 2u) : add(k, k + 1u, k + 2u);
            iaddr += n * wide;
        }
    }
    std::map<std::array<int, 4>, int> ids;
    std::vector<int> parent;
    std::function<int(int)> root = [&](int k) { return parent[static_cast<std::size_t>(k)] == k ? k : parent[static_cast<std::size_t>(k)] = root(parent[static_cast<std::size_t>(k)]); };
    for (Triangle &t : out.triangles)
        for (const Corner &c : t.c) {
            const std::array<int, 4> key{t.material, static_cast<int>(std::lround(c.p.x / 3.0f)), static_cast<int>(std::lround(c.p.y / 3.0f)), static_cast<int>(std::lround(c.p.z / 3.0f))};
            const auto [it, fresh] = ids.try_emplace(key, static_cast<int>(parent.size()));
            if (fresh) parent.push_back(it->second);
            if (t.piece < 0) t.piece = it->second;
            else parent[static_cast<std::size_t>(root(it->second))] = root(t.piece);
        }
    for (Triangle &t : out.triangles) t.piece = root(t.piece);
    return out;
}

// The piece a corner near this point belongs to.
struct Seed { std::uint8_t material; Vec at; };
int piece_at(const Mesh &m, const Seed &s) {
    float best = 40.0f * 40.0f;
    int piece = -1;
    for (const Triangle &t : m.triangles)
        if (t.material == s.material)
            for (const Corner &c : t.c)
                if (const Vec d = c.p - s.at; dot(d, d) < best) { best = dot(d, d); piece = t.piece; }
    if (piece < 0) std::fprintf(stderr, "[map] no piece of material %u at (%.0f, %.0f, %.0f)\n", s.material, s.at.x, s.at.y, s.at.z);
    return piece;
}

// p's distance from the triangle's plane, if it is over the triangle (a few units past its edges count).
float distance_over(const Triangle &t, const Vec &p) {
    constexpr float kReach = 24.0f;
    for (const auto axis : {&Vec::x, &Vec::y, &Vec::z}) {
        const auto [lo, hi] = std::minmax({t.c[0].p.*axis, t.c[1].p.*axis, t.c[2].p.*axis});
        if (p.*axis < lo - kReach || p.*axis > hi + kReach) return 1e9f;
    }
    const Vec n = t.normal();
    for (std::size_t k = 0; k < 3u; ++k) {
        const Vec &a = t.c[k].p, &b = t.c[(k + 1u) % 3u].p;
        if (dot(cross(n, unit(b - a)), p - a) < -4.0f) return 1e9f;
    }
    return std::fabs(dot(n, p - t.c[0].p));
}

// ---- What is built ----
// A house: its ridge line at the end `at`, `along` it (a direction), the
// side the game built (`built`, square to the ridge), and what to copy over.
struct House {
    int mesh;
    std::uint8_t wall;               // the mesh's material with the timbered wall (the village's texture 0)
    float x, z, along_x, along_z;    // the ridge
    float built_x, built_z;          // any vector towards the built side
    float end0, end1;                // where its end walls stand, along the ridge from (x, z); end0 > end1
    std::vector<Seed> mirrored;
    float lift = 0.0f;               // the mirrored eaves this much higher, over planks that are there
    bool far_trim = false;           // the roof's edge boards also on the other end
    float same = 16.0f;              // a triangle of the game's this near is the same surface
    float wall_in = 0.0f;            // the mirrored wall this much nearer the ridge: against the game's own there
};
constexpr float kNoGable = -1e9f;
// The hunter's house's gable wall, stretched between two corners.
struct Panel {
    int house;                       // whose frame the corners are in: along the ridge, and across to the built side
    float s0, a0, s1, a1;
    float floor, eaves, apex;        // kNoGable: the wall under the eaves only
    float out_s, out_a;              // which way it faces
    float ridge = 0.5f;              // where its top is, from the first corner to the second
    float eaves1 = kNoGable;         // the second corner's eaves, if they are not as high
};

const std::vector<House> &houses() {
    static const std::vector<House> list = {
        // The hunter's house: ridge north, its front east.
        {7, 2, 9799, 11602, 138, -815, 1, 0, 664, -75, {{1, {9937, 570, 10787}}, {2, {10222, 90, 11000}}, {2, {10091, 90, 11720}}}, 0, true},
        // Its dormer: the south slope is there.
        {7, 2, 9882, 11335, 442, 75, 0, 1, 440, 0, {{1, {10321, 498, 11428}}}},
        // The two shops on the square: ridges north, the east sides are there.
        // (The first shop has two thirds of its west wall, the door's part and the
        // one beyond; only the third by the north end is mirrored, in line with them.)
        {4, 3, 10922, 8549, 135, -933, 1, 0, -305, -812, {{2, {10958, 104, 8554}}, {3, {11141, -410, 8895}}}, 48, true, 5, 50},
        // (The smithy, the second, has its whole west wall; seen from the front,
        // a mirrored one 60 units before it was a double wall.)
        {4, 3, 11722, 9078, 489, -941, 1, 0, -300, -794, {{2, {11754, 124, 9095}}}, 24, true, 5},
        // The Guild's houses, west of the square.
        {6, 2, 9229, 9150, 976, 218, 0, 1, -197, -850, {{1, {9221, 73, 9185}}, {2, {8965, -400, 9384}}}},
        {6, 2, 8250, 9718, -209, 978, 1, 0, -210, -900, {{1, {8286, 74, 9729}}, {2, {8590, -400, 9580}}}},
        {6, 2, 8538, 7761, -216, 976, 1, 0, 914, 211, {{1, {8573, 74, 7769}}, {2, {8784, -399, 8031}}}},
        {6, 2, 9102, 8491, 978, 210, 0, 1, -90, -600, {{1, {9099, -13, 8509}}, {2, {8764, -229, 8502}}}},
        // The porch, and the tower.
        {6, 2, 9036, 9122, 257, 40, 0, 1, 260, 0, {{1, {9287, -172, 9180}}}},
        {6, 2, 8983, 9457, 976, 218, 0, 1, 0, -590, {{1, {8978, 604, 9483}}, {2, {8949, 549, 9469}}}},
    };
    return list;
}

const std::vector<Panel> &panels() {
    static const std::vector<Panel> list = {
        {0, 664, -315, 664, 312, -205, 135, 431, 1, 0},        // the hunter's house: north end
        {0, 667, -312, -70, -312, -205, 135, kNoGable, 0, -1},      //   and the back
        // (The west shop's north end went out to its eaves and stood 50 past its
        // west wall, which is that much nearer the ridge than the east one; the
        // east shop's let the smithy's own hearth through.  The owner's photos 5 and 6.)
        {2, -299, -206, -299, 262, -708, -292, -45, 1, 0, 0.44f, -388},     // the west shop: north end
        {3, -288, -250, -288, 262, -695, -372, -30, 1, 0, 0.488f, -380},    // the east shop: north end
        {2, -308, -176, -805, -176, -705, -385, kNoGable, 0, -1},  // behind the doors of its west side
        {4, -200, -292, -850, -292, -700, -375, kNoGable, 0, -1},   // the house with the porch: north wall
        {5, -212, -275, -900, -275, -700, -375, kNoGable, 0, -1},   // south of it: west wall
        {6, 211, -300, 211, 300, -702, -390, -50, -1, 0},      // the big house: north end
        {6, 914, -300, 914, 300, -702, -390, -60, 1, 0},       //   and south end
    };
    return list;
}

// The pieces hang on this mesh, the last one the village shows (nothing hung
// on 16, 17 or 18 came up there): a piece that fades in must be drawn over
// what is behind it, and in its own house's mesh it would come before the
// trees and the mountains and hide them.
constexpr int kDrawnLast = 14;

class Builder {
    struct Frame {
        Vec o, r, a;  // the ridge's end, along it, and towards the built side
        explicit Frame(const House &h) : o{h.x, 0, h.z}, r(unit({h.along_x, 0, h.along_z})), a{-r.z, 0, r.x} {
            if (a.x * h.built_x + a.z * h.built_z < 0.0f) a = a * -1.0f;
        }
        Vec at(float s, float across) const { return o + r * s + a * across; }
        // From where a mirrored triangle shows: an end's trim from beyond that
        // end, the rest from the side of the ridge with no building.
        Plane facing(const Vec &n, const House &h) const {
            const float along = dot(n, r);
            if (std::fabs(along) > 0.6f) {
                const Vec d = along > 0.0f ? r : r * -1.0f;
                return {d.x, 0, d.z, dot(d, at(along > 0.0f ? h.end0 : h.end1, 0))};
            }
            return {-a.x, 0, -a.z, -dot(a, o)};
        }
    };
public:
    explicit Builder(const Bytes &pmo) {
        for (std::size_t k = 0; k < 3u; ++k) scale_[k] = rf(pmo, 0x10u + 4u * k);
        for (std::size_t k = 0; k < 2u; ++k) uv_scale_[k] = rf(pmo, r32(pmo, 0x20u) + kDrawnLast * 0x18u + 4u * k);
        for (const int m : {1, 3, 4, 6, 7, 9}) meshes_[m] = read_mesh(pmo, m);
    }

    // The height of a roof's outside at a place along and across the ridge (-1e9: none there).
    static float roof_y(const Mesh &m, int roof, const Frame &f, float s, float a) {
        const Vec q = f.at(s, a);
        float y = -1e9f;
        for (const Triangle &t : m.triangles) {
            if (t.piece != roof) continue;
            const Vec &A = t.c[0].p, &B = t.c[1].p, &C = t.c[2].p;
            const float d = (B.z - C.z) * (A.x - C.x) + (C.x - B.x) * (A.z - C.z);
            if (std::fabs(d) < 1.0f) continue;
            const float u = ((B.z - C.z) * (q.x - C.x) + (C.x - B.x) * (q.z - C.z)) / d, w = ((C.z - A.z) * (q.x - C.x) + (A.x - C.x) * (q.z - C.z)) / d;
            if (u >= 0.0f && w >= 0.0f && u + w <= 1.0f && t.normal().y >= 0.2f) y = std::max(y, u * A.y + w * B.y + (1.0f - u - w) * C.y);
        }
        return y;
    }

    // Does the game have this surface there itself, in the same material (a
    // plank under the eaves is not the roof) and all along it, not only where
    // the two cross?
    static bool there_already(const Mesh &m, const Triangle &t, float same) {
        const Vec n = t.normal(), centre = (t.c[0].p + t.c[1].p + t.c[2].p) * (1.0f / 3.0f);
        return std::any_of(m.triangles.begin(), m.triangles.end(), [&](const Triangle &e) {
            if (e.material != t.material || distance_over(e, centre) >= same) return false;
            const Vec en = e.normal();
            return dot(en, n) > 0.75f && std::all_of(t.c.begin(), t.c.end(), [&](const Corner &c) { return std::fabs(dot(en, c.p - e.c[0].p)) < 2.0f * same; });
        });
    }

    static std::size_t first_of(const Mesh &m, int piece) {
        return static_cast<std::size_t>(std::find_if(m.triangles.begin(), m.triangles.end(), [&](const Triangle &t) { return t.piece == piece; }) - m.triangles.begin());
    }

    void mirror(const House &h) {
        const Mesh &m = meshes_[h.mesh];
        const Frame f(h);
        std::vector<int> wanted;
        for (const Seed &s : h.mirrored) wanted.push_back(piece_at(m, s));
        for (const Triangle &t : m.triangles) {
            if (std::find(wanted.begin(), wanted.end(), t.piece) == wanted.end()) continue;
            // What little of it reaches past the ridge would land on the built side.
            if (dot((t.c[0].p + t.c[1].p + t.c[2].p) * (1.0f / 3.0f) - f.o, f.a) < -20.0f) continue;
            Triangle o = t;
            for (Corner &c : o.c) c.p = c.p - f.a * (2.0f * dot(c.p - f.o, f.a));
            std::swap(o.c[1], o.c[2]);
            const Vec n = o.normal();
            for (Corner &c : o.c) c.p.y += h.lift * std::fabs(dot(c.p - f.o, f.a)) / 260.0f;
            if (there_already(m, o, h.same)) continue;   // where it will be: asked before the lift, the front corner was left open by as much
            if (t.piece != wanted.front())
                for (Corner &c : o.c) c.p = c.p + f.a * h.wall_in;
            add(h.mesh, o, f.facing(n, h));
        }
        if (!h.far_trim) return;
        // The roof's edge boards and what shows under its overhang, of the end
        // that has them, on the other end: this side of the ridge and that one.
        const int roof = wanted.front();
        float lo = 1e9f, hi = -1e9f;
        for (const Triangle &t : m.triangles)
            if (t.piece == roof)
                for (const Corner &c : t.c) { lo = std::min(lo, dot(c.p - f.o, f.r)); hi = std::max(hi, dot(c.p - f.o, f.r)); }
        if (h.lift > 0.0f) {
            // The raised slope stands over the game's own front board: a strip
            // down from its front edge to where that edge was.
            std::map<std::array<long, 6>, std::pair<int, std::array<Corner, 2>>> edges;
            for (const Triangle &t : m.triangles) {
                if (t.piece != roof || t.normal().y < 0.2f) continue;  // its top
                for (std::size_t k = 0; k < 3u; ++k) {
                    Corner a = t.c[k], b = t.c[(k + 1u) % 3u];
                    std::array<long, 3> ka{std::lround(a.p.x), std::lround(a.p.y), std::lround(a.p.z)}, kb{std::lround(b.p.x), std::lround(b.p.y), std::lround(b.p.z)};
                    if (kb < ka) { std::swap(ka, kb); std::swap(a, b); }
                    auto &e = edges[{ka[0], ka[1], ka[2], kb[0], kb[1], kb[2]}];
                    ++e.first;
                    e.second = {a, b};
                }
            }
            for (const auto &[key, e] : edges) {
                std::array<Corner, 2> low = e.second, high;
                const Vec d = low[1].p - low[0].p, mid = (low[0].p + low[1].p) * 0.5f - f.o;
                if (e.first != 1 || dot(mid, f.a) < 0.0f || dot(mid, f.r) > lo + (hi - lo) * 0.25f || std::fabs(dot(d, f.a)) < std::fabs(dot(d, f.r))) continue;
                if (std::max(std::fabs(dot(low[0].p - f.o, f.a)), std::fabs(dot(low[1].p - f.o, f.a))) > 300.0f) continue;  // the eaves' corner
                for (std::size_t k = 0; k < 2u; ++k) {
                    low[k].p = low[k].p - f.a * (2.0f * dot(low[k].p - f.o, f.a));
                    high[k] = low[k];
                    high[k].p.y += h.lift * std::fabs(dot(low[k].p - f.o, f.a)) / 260.0f;
                }
                if (dot(cross(low[1].p - low[0].p, high[1].p - low[0].p), f.r) > 0.0f) { std::swap(low[0], low[1]); std::swap(high[0], high[1]); }
                for (const auto &c : {std::array{low[0], low[1], high[1]}, std::array{low[0], high[1], high[0]}})
                    add(h.mesh, Triangle{c, m.triangles[first_of(m, roof)].material, -1}, {});
            }
        }
        // The two ends do not rise the same: each board goes as high over the
        // roof at its new end as it was at the old one.
        std::map<long, float> risen;  // by whole units across
        auto rise_at = [&](float a) {  // at the nearest place in from the ends that has roof at both
            for (float across = std::max(40.0f, std::fabs(a)); across > 20.0f; across -= 20.0f)
                for (const float in : {25.0f, 60.0f, 110.0f, 170.0f})
                    if (const float near = roof_y(m, roof, f, lo + in, across), far = roof_y(m, roof, f, hi - in, across); near > -1e8f && far > -1e8f) return far - near;
            return 0.0f;
        };
        auto rise = [&](float a) {
            const auto [it, fresh] = risen.try_emplace(std::lround(std::fabs(a)), 0.0f);
            if (fresh) it->second = rise_at(a);
            return it->second;
        };
        for (const Triangle &t : m.triangles) {
            const Vec n = t.normal();
            if (t.piece != roof || (std::fabs(dot(n, f.r)) < 0.5f && n.y > -0.2f)) continue;
            for (const bool over : {false, true}) {
                Triangle o = t;
                for (Corner &c : o.c) {
                    const float s = dot(c.p - f.o, f.r), a = dot(c.p - f.o, f.a);
                    const Vec q = f.at(lo + hi - s, over ? -a : a);
                    c.p = {q.x, c.p.y + rise(a) + (over ? h.lift * std::fabs(a) / 260.0f : 0.0f), q.z};
                }
                if (!over) std::swap(o.c[1], o.c[2]);
                const Vec centre = (o.c[0].p + o.c[1].p + o.c[2].p) * (1.0f / 3.0f);
                if (dot(centre - f.o, f.r) < (lo + hi) * 0.5f || there_already(m, o, h.same)) continue;
                add(h.mesh, o, {f.r.x, 0, f.r.z, dot(f.r, f.at(h.end0, 0))});
            }
        }
    }

    void panel(const Panel &p) {
        const House &h = houses()[static_cast<std::size_t>(p.house)];
        const Frame f(h);
        const Mesh &m = meshes_[7];
        static constexpr float x0 = 9474.0f, z0 = 11622.0f, x1 = 10091.0f, z1 = 11728.0f, foot = -203.0f, eaves = 135.0f, top = 431.0f;
        const int gable = piece_at(m, {2, {9776, 431, 11733}});
        const float width = std::hypot(x1 - x0, z1 - z0);
        const Vec from = f.at(p.s0, p.a0), to = f.at(p.s1, p.a1), out = unit(f.r * p.out_s + f.a * p.out_a);
        const bool flip = dot(cross(Vec{0, 1, 0}, to - from), out) < 0.0f;
        for (Triangle t : m.triangles) {
            if (t.piece != gable) continue;
            const bool upper = std::max({t.c[0].p.y, t.c[1].p.y, t.c[2].p.y}) > eaves + 2.0f;
            if (upper && p.apex <= p.eaves) continue;
            for (Corner &c : t.c) {
                float along = ((c.p.x - x0) * (x1 - x0) + (c.p.z - z0) * (z1 - z0)) / (width * width);
                // The wall itself stops 30 units short, behind its corner posts.
                if (along < 0.07f) along = 0.0f;
                if (along > 0.93f) along = 1.0f;
                const float lean = ((c.p.x - x0) * -(z1 - z0) + (c.p.z - z0) * (x1 - x0)) / width;
                float across = flip ? 1.0f - along : along;
                across = across < 0.5f ? 2.0f * across * p.ridge : std::lerp(p.ridge, 1.0f, 2.0f * across - 1.0f);
                const float under = std::lerp(p.eaves, p.eaves1 > kNoGable ? p.eaves1 : p.eaves, across);
                const float y = c.p.y <= eaves + 2.0f ? std::lerp(p.floor, under, std::min(1.0f, (c.p.y - foot) / (eaves - foot))) : std::lerp(under, p.apex, (c.p.y - eaves) / (top - eaves));
                c.p = from + (to - from) * across + out * lean;
                c.p.y = y;
            }
            if (dot(t.normal(), out) < 0.0f) std::swap(t.c[1], t.c[2]);
            t.material = h.wall;
            add(h.mesh, t, {out.x, 0.0f, out.z, dot(out, from)});
        }
    }

    // Laid stone from under a house's floor down into the snow, round these
    // corners in its frame. (The snow against it: snow_against(), mhfu_lane.cpp.)
    void footing(int house, const std::vector<std::array<float, 2>> &corners, float top, float ground) {
        const Frame f(houses()[static_cast<std::size_t>(house)]);
        for (std::size_t k = 0; k + 1u < corners.size(); ++k) {
            const Vec a = f.at(corners[k][0], corners[k][1]), b = f.at(corners[k + 1u][0], corners[k + 1u][1]), d = unit(b - a);
            Vec out{d.z, 0, -d.x};
            if (dot(out, a - f.at(-560.0f, 0.0f)) + dot(out, b - f.at(-560.0f, 0.0f)) < 0.0f) out = out * -1.0f;
            const float wide = std::sqrt(dot(b - a, b - a)) / 260.0f;
            const auto at = [&](const Vec &p, float o, float y, float u, float v, float light) { const bool corner = &p == &a ? k > 0u : k + 2u < corners.size();
                Vec q = p + out * o + d * (!corner ? 0.0f : &p == &a ? -o : o);
                q.y = y; return Point{q, u, v, light}; };
            sheet(14, 6, {{at(a, 0, top, 0, 0.02f, 0.8f), at(b, 0, top, wide, 0.02f, 0.8f)}, {at(a, 4, top, 0, 0.07f, 0.8f), at(b, 4, top, wide, 0.07f, 0.8f)}, {at(a, 5, ground - 60.0f, 0, 0.07f + (top - ground + 60.0f) / 260.0f, 0.5f), at(b, 5, ground - 60.0f, wide, 0.07f + (top - ground + 60.0f) / 260.0f, 0.5f)}}, a + out * 2000.0f + Vec{0, 900, 0});
        }
    }

    // Firs that are one flat card, seen edge-on from where no camera went:
    // a second card across each.
    void trees() {
        const Mesh &m = meshes_[3];
        struct Card { Vec lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}, n; bool flat = true; };
        std::map<int, Card> cards;
        for (const Triangle &t : m.triangles) {
            const auto [it, fresh] = cards.try_emplace(t.piece);
            Card &c = it->second;
            const Vec n = t.normal();
            if (fresh) c.n = n;
            else if (std::fabs(dot(n, c.n)) < 0.97f) c.flat = false;
            for (const Corner &q : t.c) {
                c.lo = {std::min(c.lo.x, q.p.x), std::min(c.lo.y, q.p.y), std::min(c.lo.z, q.p.z)};
                c.hi = {std::max(c.hi.x, q.p.x), std::max(c.hi.y, q.p.y), std::max(c.hi.z, q.p.z)};
            }
        }
        for (const Triangle &t : m.triangles) {
            const Card &c = cards[t.piece];
            const Vec mid = (c.lo + c.hi) * 0.5f;
            if (!c.flat || c.hi.y - c.lo.y < 900.0f || std::hypot(c.hi.x - c.lo.x, c.hi.z - c.lo.z) < 350.0f) continue;
            const bool crossed = std::any_of(cards.begin(), cards.end(), [&](const auto &q) {
                const Vec o = (q.second.lo + q.second.hi) * 0.5f;
                return q.second.hi.y - q.second.lo.y > 700.0f && std::hypot(o.x - mid.x, o.z - mid.z) < 160.0f && std::fabs(dot(q.second.n, c.n)) < 0.8f;
            });
            if (crossed) continue;
            Triangle o = t;
            for (Corner &q : o.c) q.p = {mid.x - (q.p.z - mid.z), q.p.y, mid.z + (q.p.x - mid.x)};
            add(3, o, {});
        }
    }

    // A sheet of rows and columns of points, its front towards `towards`
    // (or drawn from everywhere: `plane` all zero).
    struct Point { Vec p; float u, v, light; };
    void sheet(int mesh, std::uint8_t material, const std::vector<std::vector<Point>> &rows, const Vec &towards, const Plane &plane = {}) {
        for (std::size_t r = 0; r + 1u < rows.size(); ++r)
            for (std::size_t c = 0; c + 1u < rows[r].size(); ++c)
                for (const auto &k : {std::array{&rows[r][c], &rows[r][c + 1u], &rows[r + 1u][c + 1u]}, std::array{&rows[r][c], &rows[r + 1u][c + 1u], &rows[r + 1u][c]}}) {
                    Triangle t{{}, material, -1};
                    for (std::size_t q = 0; q < 3u; ++q) {
                        const auto level = static_cast<std::uint16_t>(std::clamp(std::lround(k[q]->light * 15.0f), 0l, 15l));
                        t.c[q] = {k[q]->p, k[q]->u, k[q]->v, static_cast<std::uint16_t>(0xF000u | level << 8 | level << 4 | level)};
                    }
                    const Vec area = cross(t.c[1].p - t.c[0].p, t.c[2].p - t.c[0].p);
                    if (dot(area, area) < 1.0f) continue;
                    if (dot(area, towards - t.c[0].p) < 0.0f) std::swap(t.c[1], t.c[2]);
                    add(mesh, t, plane);
                }
    }

    // The hunter's house: the hole the dormer leaves in the mirrored slope,
    // and the wall the entrance lacks on the side the game's camera is on.
    void hunters_house() {
        const House &h = houses()[0];
        const Frame f(h);
        const Mesh &m = meshes_[7];
        const int roof = piece_at(m, h.mirrored.front());
        std::vector<std::vector<Point>> snow;
        for (const float a : {110.0f, 135.0f, 160.0f, 190.0f, 220.0f, 260.0f, 300.0f, 340.0f}) {
            const float y0 = roof_y(m, roof, f, 60.0f, a), y1 = roof_y(m, roof, f, 560.0f, a);
            if (y0 < -1e8f || y1 < -1e8f) continue;
            std::vector<Point> row;
            for (const float s : {120.0f, 230.0f, 340.0f, 450.0f}) {
                Vec q = f.at(s, -a);
                q.y = std::lerp(y0, y1, (s - 60.0f) / 500.0f) - 5.0f;
                row.push_back({q, 1.0f - a / 470.0f, s / 498.0f, 1.0f});
            }
            snow.push_back(row);
        }
        sheet(7, 1, snow, f.at(300.0f, -2000.0f) + Vec{0, 3000, 0}, {-f.a.x, 0, -f.a.z, -dot(f.a, f.o)});
        // The front corner's post leans: a board from behind its edge to the end wall.
        std::vector<std::vector<Point>> board;
        struct Edge { float s, a, y; };
        for (const Edge &e : {Edge{638, 322, 140}, Edge{638, 322, 97}, Edge{650, 321, -3}, Edge{655, 321, -184}, Edge{655, 324, -205}}) {
            Vec post = f.at(e.s, e.a), wall = f.at(662, 308);
            post.y = wall.y = e.y;
            const float v = (140.0f - e.y) / 345.0f * 0.39f;
            board.push_back({{post, 0.55f, v, 0.4f}, {wall, 0.51f, v, 0.4f}});
        }
        sheet(7, 0, board, f.at(2000.0f, 900.0f));
        // The mirror of the entrance's other wall (planks, darker inwards).
        const Vec back{9895, 0, 11445}, middle{10017, 0, 11466}, front{10128, 0, 11485};
        std::vector<std::vector<Point>> planks;
        for (const bool top : {true, false}) {
            const float y = top ? 112.0f : -208.0f, v = top ? 0.0f : 0.39f;
            planks.push_back({{back + Vec{0, y, 0}, 0.83f, v, 0.0f}, {middle + Vec{0, y, 0}, 0.51f, v, top ? 0.0f : 0.4f}, {front + Vec{0, y, 0}, 0.80f, v, top ? 0.0f : 0.8f}});
        }
        const Vec in = unit({front.z - back.z, 0, back.x - front.x});
        sheet(7, 0, planks, {10060, -50, 11340}, {in.x, 0, in.z, dot(in, back)});
    }

    // The ground: the rock by the steps to the farm has no west face, and the
    // cliff under the hunter's house ends at a cut edge. Mesh 9's material 8
    // is the village's cliff (about 406 by 350 units a texture).
    void ground() {
        const auto rock = [](const Vec &p, float light) { return Point{p, 40.0f + (0.43f * p.z - 0.9f * p.x) / 406.0f, std::clamp((160.0f - p.y) / 380.0f, 0.02f, 0.98f), light}; };   // u along it: x + z hardly changes there, and was a smear
        // Between the rock's top edge and the end of the hill behind the house.
        sheet(9, 8, {{rock({10338, 83, 11905}, 0.9f), rock({10257, 133, 11960}, 0.9f), rock({10183, 147, 12031}, 0.9f), rock({10086, 156, 12045}, 0.9f), rock({9825, 140, 12142}, 0.9f)},
                     {rock({10281, -60, 11790}, 0.7f), rock({10180, -30, 11850}, 0.65f), rock({10110, -20, 11920}, 0.6f), rock({9990, -20, 11960}, 0.6f), rock({9860, 0, 12000}, 0.6f)},
                     {rock({10228, -208, 11674}, 0.75f), rock({10160, -190, 11722}, 0.6f), rock({10095, -175, 11771}, 0.55f), rock({9990, -165, 11860}, 0.5f), rock({9890, -155, 11945}, 0.5f)}},
              {10000, 700, 11400});
        // The cliff, on round behind the house to the hill.
        struct Column { float along; Vec top, upper, lower, foot, deep; float light; };
        static constexpr Column columns[] = {
            {0.0f, {9643, -211, 10915}, {9633, -326, 10910}, {9629, -503, 10799}, {9661, -855, 10667}, {9661, -2300, 10560}, 0.36f},
            {0.45f, {9480, -198, 10960}, {9462, -330, 10940}, {9440, -503, 10860}, {9430, -870, 10740}, {9420, -2300, 10620}, 0.45f},
            {0.95f, {9330, -185, 11080}, {9300, -325, 11050}, {9265, -510, 10985}, {9235, -880, 10880}, {9200, -2300, 10770}, 0.6f},
            {1.45f, {9215, -20, 11220}, {9165, -250, 11190}, {9120, -500, 11130}, {9070, -890, 11040}, {9020, -2300, 10930}, 0.55f},
            {2.0f, {9127, 210, 11341}, {9040, -120, 11330}, {8980, -480, 11300}, {8910, -900, 11230}, {8850, -2300, 11130}, 0.6f}};
        std::vector<std::vector<Point>> cliff(5);
        for (const Column &c : columns) {
            cliff[0].push_back({c.top, c.along, 0.03f, std::min(1.0f, c.light * 1.5f)});
            cliff[1].push_back({c.upper, c.along, 0.35f, c.light});
            cliff[2].push_back({c.lower, c.along, 0.80f, c.light * 0.75f});
            cliff[3].push_back({c.foot, c.along, 0.20f, c.light * 0.4f});
            cliff[4].push_back({c.deep, c.along, 0.95f, 0.05f});
        }
        sheet(9, 8, cliff, {9000, 0, 9500});
        // The end of the cliff that is there is black: the same rock over it.
        const auto lit = [](float x, float y, float z, float light) { return Point{{x - 4.0f, y, z - 7.0f}, x / 406.0f, std::clamp((-190.0f - y) / 350.0f, 0.02f, 1.98f), light}; };
        sheet(9, 8, {{lit(9839, -191, 10835, 0.5f), lit(9741, -201, 10875, 0.5f), lit(9643, -211, 10915, 0.54f)},
                     {lit(9825, -319, 10795, 0.36f), lit(9729, -322, 10852, 0.36f), lit(9633, -326, 10910, 0.36f)},
                     {lit(9809, -519, 10693, 0.3f), lit(9719, -511, 10746, 0.3f), lit(9629, -503, 10799, 0.3f)},
                     {lit(9841, -870, 10558, 0.16f), lit(9751, -862, 10612, 0.16f), lit(9661, -855, 10667, 0.16f)}}, {9500, -400, 9500});
        sheet(9, 8, {{lit(10001, -537, 10662, 0.46f), lit(9809, -519, 10693, 0.3f)}, {lit(10032, -888, 10530, 0.16f), lit(9841, -870, 10558, 0.16f)}}, {9900, -500, 9500});
        // The cliff that is there stops at y -855: down to where the new one ends.
        const auto dark = [](float x, float y, float z) { return Point{{x, y, z}, x / 406.0f, y < -1000.0f ? 0.95f : 0.5f, 0.05f}; };
        sheet(9, 8, {{dark(10032, -880, 10530), dark(9841, -862, 10558), dark(9661, -850, 10667)}, {dark(10032, -2300, 10430), dark(9841, -2300, 10450), dark(9661, -2300, 10560)}}, {9900, -1000, 9500});
        // A fir's trunk ends 210 over the pond (y -854), where the game's cameras
        // do not look: on down into the water.
        const auto trunk = [](float x, float y, float z, float u, float v) { return Point{{x, y, z}, u, v, 0.8f}; };
        sheet(3, 0, {{trunk(9507, -644, 10776, 0.45f, 0.48f), trunk(9553, -644, 10700, 0.24f, 0.48f)}, {trunk(9507, -900, 10778, 0.45f, 0.17f), trunk(9553, -900, 10698, 0.24f, 0.17f)}}, {9000, -700, 10400});
        // The snow the house stands on, out to that edge.
        const auto snow = [](const Vec &p) { return Point{p, p.x / 265.0f, p.z / 259.0f, 0.95f}; };
        sheet(1, 4, {{snow({9643, -211, 10915}), snow({9480, -198, 10960}), snow({9330, -185, 11080}), snow({9215, -20, 11220}), snow({9127, 210, 11341})},
                     {snow({9640, -199, 10960}), snow({9589, -196, 11121}), snow({9560, -180, 11250}), snow({9500, -112, 11364}), snow({9304, -107, 11305})}},
              {9500, 3000, 11100});
        sheet(1, 4, {{snow({9589, -196, 11121}), snow({9560, -180, 11250}), snow({9500, -112, 11364})}, {snow({9818, -164, 11007}), snow({9800, -170, 11350}), snow({9700, -142, 11425})}}, {9600, 3000, 11300});
        // The corner between two of the Guild's houses has no ground.
        const auto corner = [](float x, float z) { return Point{{x, -690, z}, (x - 8615.0f) / 492.0f + 1.0f, (z - 8618.0f) / 396.0f + 0.5f, 0.95f}; };
        sheet(1, 4, {{corner(8480, 8618), corner(8861, 8618)}, {corner(8480, 8816), corner(8814, 8816)}}, {8700, 3000, 8700});
    }

    // The two painted hillsides behind the village (mesh 10, material 0) are
    // cards for one view: from the lane and the east they stopped in a straight
    // upright edge and a flat top against the sky (runs l2, v5, 2026-12-24).
    // They go on round and down, their ridge rises and falls, and firs stand on it.
    void hills() {
        struct Column { Vec top, foot; };
        // From a hill's own edge outwards: rows between the top and the foot.
        const auto slope = [&](const std::vector<Column> &columns, float u0, float v0, float u_by, float v_by, const Vec &towards) {
            constexpr int n = 10;
            std::vector<std::vector<Point>> rows(n + 1);
            float along = 0.0f;
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (c > 0u) along += std::hypot(columns[c].top.x - columns[c - 1u].top.x, columns[c].top.z - columns[c - 1u].top.z);
                for (int r = 0; r <= n; ++r) {
                    const float k = static_cast<float>(r) / n;
                    Vec p = columns[c].top + (columns[c].foot - columns[c].top) * k;
                    if (c > 0u && r > 0 && r < n) p = p + Vec{40.0f * std::sin(along * 0.011f + 2.0f * static_cast<float>(r)), 0, 30.0f * std::sin(along * 0.007f + 3.0f * static_cast<float>(r))};
                    rows[static_cast<std::size_t>(r)].push_back({p, u0 + along / u_by, v0 + (columns[0].top.y - p.y) / v_by, 1.0f - 0.03f * static_cast<float>(c)});
                }
            }
            sheet(10, 0, rows, towards);
        };
        // The high one: on towards the south, on towards the north, and its ridge.
        slope({{{6392, 1285, 10140}, {7677, -1700, 10258}}, {{6300, 1130, 10420}, {7640, -1700, 10620}}, {{6260, 850, 10760}, {7560, -1700, 11060}}, {{6200, 620, 11180}, {7430, -1700, 11560}},
               {{6120, 250, 11640}, {7240, -1700, 12080}}, {{6010, -160, 12100}, {7000, -1700, 12580}}, {{5850, -700, 12600}, {6640, -1700, 13040}}, {{5680, -1300, 13050}, {6200, -1700, 13300}}}, 4.51f, 0.52f, 345.0f, 384.0f, {12000, 800, 11000});
        slope({{{6473, 1252, 8993}, {7237, -685, 8783}}, {{6480, 1010, 8700}, {7260, -760, 8430}}, {{6560, 760, 8380}, {7330, -800, 8060}}, {{6600, 330, 8020}, {7380, -800, 7680}},
               {{6600, -200, 7600}, {7360, -800, 7300}}}, 0.49f, 0.52f, 345.0f, 384.0f, {12000, 800, 9000});
        const auto ridge = [](float x, float y, float z, float u, float v) { return Point{{x, y, z}, u, v, 1.0f}; };
        sheet(10, 0, {{ridge(6300, 1130, 10420, 5.3f, 0.85f), ridge(6330, 1350, 10140, 4.5f, 0.35f), ridge(6290, 1470, 9890, 3.6f, 0.1f), ridge(6330, 1390, 9610, 2.7f, 0.25f), ridge(6320, 1500, 9330, 1.7f, 0.0f), ridge(6410, 1370, 9040, 0.7f, 0.25f), ridge(6480, 1010, 8700, -0.4f, 1.1f)},
                      {ridge(6300, 1130, 10420, 5.3f, 0.85f), ridge(6392, 1285, 10140, 4.51f, 0.52f), ridge(6412, 1277, 9853, 3.5f, 0.52f), ridge(6432, 1269, 9566, 2.5f, 0.52f), ridge(6452, 1261, 9280, 1.5f, 0.52f), ridge(6473, 1252, 8993, 0.49f, 0.52f), ridge(6480, 1010, 8700, -0.4f, 1.1f)}},
              {12000, 1400, 9600});
        // The low one, by the hunter's house: on towards the south.
        slope({{{9868, 769, 12886}, {10396, -1700, 12400}}, {{9850, 700, 13060}, {10560, -1700, 12900}}, {{9790, 520, 13290}, {10580, -1700, 13360}}, {{9690, 330, 13540}, {10480, -1700, 13800}},
               {{9560, 40, 13800}, {10260, -1700, 14180}}, {{9400, -350, 14050}, {9960, -1700, 14480}}, {{9200, -900, 14320}, {9560, -1700, 14640}}}, 1.5f, 0.47f, 430.0f, 370.0f, {12000, 500, 13500});
        // Firs along the edges, as the village's own are made: two crossed cards.
        struct Fir { float x, y, z, high, turn; };
        static constexpr Fir firs[] = {
            {6420, 1180, 10180, 760, 0.3f}, {6390, 1000, 10440, 900, 1.0f}, {6420, 700, 10800, 820, 0.6f}, {6370, 470, 11150, 940, 0.1f}, {6330, 120, 11560, 800, 1.3f}, {6250, -300, 12050, 880, 0.8f},
            {6400, 1330, 9860, 640, 0.9f}, {6430, 1270, 9500, 820, 0.2f}, {6440, 1360, 9290, 600, 1.2f}, {6520, 1120, 8930, 860, 0.5f}, {6560, 860, 8640, 780, 1.1f}, {6660, 540, 8280, 900, 0.4f},
            {9880, 690, 12960, 420, 0.4f}, {9860, 560, 13170, 520, 1.1f}, {9800, 380, 13400, 470, 0.7f}, {9700, 150, 13660, 560, 0.2f}, {9860, 700, 12700, 360, 1.3f},
            {9110, 690, 11880, 520, 0.6f}, {9330, 680, 12000, 620, 0.1f}, {9570, 680, 12135, 480, 1.0f}, {9790, 670, 12260, 580, 0.5f}, {9850, 700, 12500, 430, 0.9f}};
        for (const Fir &f : firs)
            for (const float turn : {f.turn, f.turn + 1.5708f})
                for (const float side : {-1.0f, 1.0f}) {
                    const Vec foot{f.x, f.y, f.z}, out{std::cos(turn) * side * 0.24f * f.high, 0, std::sin(turn) * side * 0.24f * f.high};
                    const auto at = [&](float up, float wide, float u, float v) { return Point{foot + out * wide + Vec{0, up * f.high, 0}, u, v, 0.8f}; };
                    sheet(3, 0, {{at(0.45f, 0.0f, 0.5f, 0.5f), at(0.45f, 0.91f, 0.28f, 0.5f)}, {at(0.0f, 0.0f, 0.5f, 0.94f), at(0.0f, 1.0f, 0.25f, 0.94f)}}, {12000, 500, 10500});
                    // The tip: a triangle (its other half has no size).
                    sheet(3, 0, {{at(1.0f, 0.0f, 0.25f, 0.5f), at(1.0f, 0.0f, 0.25f, 0.5f)}, {at(0.45f, 0.0f, 0.25f, 1.0f), at(0.45f, 0.91f, 0.03f, 1.0f)}}, {12000, 500, 10500});
                }
    }

    void finish(std::vector<ExtraGroup> &out) const {
        for (const Part &p : parts_) {
            out.push_back(faced_group(kDrawnLast, p.material, p.vertices, p.indexes, p.plane, {}, kMarkTurned));
            out.back().material_mesh = p.mesh;
        }
    }

private:
    struct Part {
        int mesh;
        std::uint8_t material;
        Plane plane;
        Bytes vertices;
        std::vector<std::uint16_t> indexes;
    };
    void add(int mesh, const Triangle &t, const Plane &plane) {
        auto part = std::find_if(parts_.begin(), parts_.end(), [&](const Part &p) {
            return p.mesh == mesh && p.material == t.material && std::fabs(p.plane.x - plane.x) + std::fabs(p.plane.z - plane.z) < 1e-3f && std::fabs(p.plane.d - plane.d) < 0.5f;
        });
        if (part == parts_.end()) part = parts_.insert(parts_.end(), Part{mesh, t.material, plane, {}, {}});
        // Whole textures off the UVs, so they fit the format.
        const float du = std::floor(std::min({t.c[0].u, t.c[1].u, t.c[2].u}) + 1e-3f), dv = std::floor(std::min({t.c[0].v, t.c[1].v, t.c[2].v}) + 1e-3f);
        for (const Corner &c : t.c) {
            part->indexes.push_back(static_cast<std::uint16_t>(part->vertices.size() / 12u));
            put16(part->vertices, static_cast<std::uint16_t>(std::clamp(std::lround((c.u - du) / uv_scale_[0] * 32768.0f), 0l, 65535l)));
            put16(part->vertices, static_cast<std::uint16_t>(std::clamp(std::lround((c.v - dv) / uv_scale_[1] * 32768.0f), 0l, 65535l)));
            put16(part->vertices, c.colour);
            const float q[3] = {c.p.x, c.p.y, c.p.z};
            for (std::size_t k = 0; k < 3u; ++k)
                put16(part->vertices, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(std::lround(q[k] / scale_[k] * 32768.0f), -32768l, 32767l))));
        }
    }
    float scale_[3]{}, uv_scale_[2]{};
    mutable std::map<int, Mesh> meshes_;
    std::vector<Part> parts_;
};

} // namespace

std::vector<ModelTriangle> model_triangles(const std::vector<std::uint8_t> &pmo, int mesh) {
    std::vector<ModelTriangle> out;
    for (const Triangle &t : read_mesh(pmo, mesh).triangles) {
        ModelTriangle m{};
        m.material = t.material;
        for (std::size_t k = 0; k < 3u; ++k) m.corner[k] = {t.c[k].p.x, t.c[k].p.y, t.c[k].p.z, t.c[k].u, t.c[k].v, t.c[k].colour};
        out.push_back(m);
    }
    return out;
}

void house_backs(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out) {
    Builder b(pmo);
    for (const House &h : houses()) b.mirror(h);
    for (const Panel &p : panels()) b.panel(p);
    b.footing(2, {{-299, 250}, {-299, -203}}, -704, -790);
    b.footing(3, {{-288, 250}, {-288, -250}}, -690, -760);
    b.trees();
    b.hunters_house();
    b.ground();
    b.hills();
    b.finish(out);
}

} // namespace mhfu
