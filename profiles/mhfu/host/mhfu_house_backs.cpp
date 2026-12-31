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
    bool free = false;               // a small house by itself: its other slope is in sight from the ends too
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
        // The two small houses far below the shops: fronts to the south-east.
        {12, 2, 12530, 8083, 856, -628, 0.59f, 0.81f, 497, -20, {{1, {12995, -2122, 7788}}}, 0, true, 16, 0, true},
        {12, 2, 11924, 7770, 316, -449, 0.82f, 0.58f, 505, -20, {{1, {12112, -2178, 7568}}}, 0, true, 16, 0, true},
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
        // The small houses: the back over the inside of the game's thin wall, and the east end.
        {10, 497, -200, -20, -200, -2790, -2470, kNoGable, 0, -1},
        {10, 497, -200, 497, 236, -2790, -2470, -2115, 1, 0, 0.46f},
        {11, 554, -196, -20, -196, -2815, -2490, kNoGable, 0, -1},
        {11, 554, -196, 505, 240, -2815, -2490, -2140, 1, 0, 0.45f},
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
            if (h.free) return {};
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
        for (const int m : {1, 3, 4, 6, 7, 9, 12}) meshes_[m] = read_mesh(pmo, m);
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
            // One of the small houses has the end of this slope, a little lower:
            // the mirrored corners go to its own, or the two were a step.
            if (h.free)
                for (Corner &c : o.c) {
                    float best = 35.0f * 35.0f;
                    const Vec from = c.p;
                    for (const Triangle &e : m.triangles)
                        if (e.piece == t.piece)
                            for (const Corner &q : e.c)
                                if (const Vec d = q.p - from; dot(q.p - f.o, f.a) < -20.0f && dot(d, d) < best) { best = dot(d, d); c.p = q.p; }
                }
            const Vec n = o.normal();
            // (The dormer's shade is baked into the hunter's house's front slope; none falls on this one.)
            if (h.mesh == 7 && t.piece == wanted.front() && n.y > 0.2f)
                for (Corner &c : o.c)
                    for (const unsigned shift : {0u, 4u, 8u}) c.colour = static_cast<std::uint16_t>((c.colour & ~(15u << shift)) | std::max(c.colour >> shift & 15u, 12u) << shift);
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
        auto rise_at = [&](float a) {   // at the nearest place in from the ends that has roof at both
            if (h.free) return -13.0f;   // the ridge's caps, alike at both ends; the measure below fell on other slopes there, and they hung in the air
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
                    // (The small houses: the board under the cap goes on in to the ridge, or its end hung under the roof.)
                    const bool in = h.free && n.y < 0.0f && s > lo + 50.0f;
                    const Vec q = f.at(in ? hi - 297.0f : lo + hi - s, over ? -a : a);
                    c.p = {q.x, c.p.y + rise(a) + (over ? h.lift * std::fabs(a) / 260.0f : 0.0f), q.z};
                }
                if (!over) std::swap(o.c[1], o.c[2]);
                const Vec centre = (o.c[0].p + o.c[1].p + o.c[2].p) * (1.0f / 3.0f);
                if (dot(centre - f.o, f.r) < (lo + hi) * 0.5f || there_already(m, o, h.same)) continue;
                if (h.free && std::fabs(dot(centre - f.o, f.a)) > 90.0f) continue;   // their eaves are not alike: the boards from there were loose splinters
                add(h.mesh, o, h.free ? Plane{} : Plane{f.r.x, 0, f.r.z, dot(f.r, f.at(h.end0, 0))});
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
    // a second card across each. And three are cut off flat where the game's
    // cameras end: a tip on them, as its whole firs of this texture have (the
    // boughs end at v 0.5; the tip, turned over, is the next quarter).
    void tip(const Triangle &t) {
        for (std::size_t k = 0; k < 3u; ++k) {
            const Corner &a = t.c[k], &b = t.c[(k + 1u) % 3u];
            const Corner &in = a.u > b.u ? a : b, &out = a.u > b.u ? b : a;
            if (std::max(a.v, b.v) > 0.51f || in.u < 0.49f || out.u > 0.3f || out.u < 0.26f) continue;
            const float high = 2.49f * std::hypot(out.p.x - in.p.x, out.p.z - in.p.z);
            Triangle o{{Corner{in.p, 0.25f, 0.998f, in.colour}, Corner{out.p, 0.03f, 0.998f, out.colour}, Corner{in.p + Vec{0, high, 0}, 0.25f, 0.504f, in.colour}}, t.material, -1};
            add(3, o, {});
        }
    }
    void trees() {
        const Mesh &m = meshes_[3];
        struct Card { Vec lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}, n; bool flat = true, whole = false; };
        std::map<int, Card> cards;
        for (const Triangle &t : m.triangles) {
            const auto [it, fresh] = cards.try_emplace(t.piece);
            Card &c = it->second;
            const Vec n = t.normal();
            if (fresh) c.n = n;
            else if (std::fabs(dot(n, c.n)) < 0.97f) c.flat = false;
            for (const Corner &q : t.c) {
                c.whole = c.whole || q.u < 0.24f || q.v < 0.49f;
                c.lo = {std::min(c.lo.x, q.p.x), std::min(c.lo.y, q.p.y), std::min(c.lo.z, q.p.z)};
                c.hi = {std::max(c.hi.x, q.p.x), std::max(c.hi.y, q.p.y), std::max(c.hi.z, q.p.z)};
            }
        }
        for (const Triangle &t : m.triangles) {
            const Card &c = cards[t.piece];
            const Vec mid = (c.lo + c.hi) * 0.5f;
            const bool cut = !c.whole && c.hi.y - c.lo.y > 600.0f;
            if (cut) tip(t);
            if (!c.flat || c.hi.y - c.lo.y < 900.0f || std::hypot(c.hi.x - c.lo.x, c.hi.z - c.lo.z) < 350.0f) continue;
            const bool crossed = std::any_of(cards.begin(), cards.end(), [&](const auto &q) {
                const Vec o = (q.second.lo + q.second.hi) * 0.5f;
                return q.second.hi.y - q.second.lo.y > 700.0f && std::hypot(o.x - mid.x, o.z - mid.z) < 160.0f && std::fabs(dot(q.second.n, c.n)) < 0.8f;
            });
            if (crossed) continue;
            Triangle o = t;
            for (Corner &q : o.c) q.p = {mid.x - (q.p.z - mid.z), q.p.y, mid.z + (q.p.x - mid.x)};
            add(3, o, {});
            if (cut) tip(o);
        }
    }

    // A sheet of rows and columns of points, its front towards `towards`
    // (or drawn from everywhere: `plane` all zero).
    struct Point { Vec p; float u, v, light; };
    void sheet(int mesh, std::uint8_t material, const std::vector<std::vector<Point>> &rows, const Vec &towards, const Plane &plane = {}, bool hill = false) {
        for (std::size_t r = 0; r + 1u < rows.size(); ++r)
            for (std::size_t c = 0; c + 1u < rows[r].size(); ++c) {
                const Vec face = cross(rows[r + 1u][c + 1u].p - rows[r][c].p, rows[r + 1u][c].p - rows[r][c + 1u].p);
                for (const auto &k : {std::array{&rows[r][c], &rows[r][c + 1u], &rows[r + 1u][c + 1u]}, std::array{&rows[r][c], &rows[r + 1u][c + 1u], &rows[r + 1u][c]}}) {
                    Triangle t{{}, material, -1};
                    for (std::size_t q = 0; q < 3u; ++q) {
                        const auto level = static_cast<std::uint16_t>(std::clamp(std::lround(k[q]->light * 15.0f), 0l, 15l));
                        t.c[q] = {k[q]->p, k[q]->u, k[q]->v, static_cast<std::uint16_t>(0xF000u | level << 8 | level << 4 | level)};
                        if (hill) {
                            t.c[q].u += hill_across(k[q]->p, face);
                            t.c[q].v += hill_down(k[q]->p);
                        }
                    }
                    const Vec area = cross(t.c[1].p - t.c[0].p, t.c[2].p - t.c[0].p);
                    if (dot(area, area) < 1.0f) continue;
                    if (dot(area, towards - t.c[0].p) < 0.0f) std::swap(t.c[1], t.c[2]);
                    add(mesh, t, plane);
                }
            }
    }
    // A hillside, its picture as hill_down() and hill_across() lay it: a point's
    // own u and v are what is added to that.
    void hill(const std::vector<std::vector<Point>> &rows, const Vec &towards) { sheet(10, 0, rows, towards, {}, true); }
    // What to add at `p` for the picture to be at v there, as on the edge of the
    // game's own card, when the hill's other pieces meet it at `middle`.
    static float meet(const Vec &p, float v, const Vec &middle, float v_middle) { return v - hill_down(p) - std::round(v_middle - hill_down(middle)); }

    // The hunter's house: the hole the dormer leaves in the mirrored slope,
    // and the wall the entrance lacks on the side the game's camera is on.
    void hunters_house() {
        const House &h = houses()[0];
        const Frame f(h);
        // Between the corners of the hole itself (along, across, height): a sheet
        // laid straight over that place stood out of the slope in patches, with slits.
        // On one side it goes on over the roof's brown edge, which the dormer hides in front.
        struct Rim { float s0, a0, y0, s1, a1, y1, s2, a2, y2, u, v; };
        std::vector<std::vector<Point>> snow;
        for (const Rim &e : {Rim{140, 156, 261, 200, 166, 266, 292, 163, 262, 0.36f, 0.385f}, Rim{140, 240, 204, 200, 244, 216, 292, 235, 206, 0.36f, 0.505f}, Rim{140, 313, 148, 200, 320, 154, 292, 311, 146, 0.36f, 0.603f},
                             Rim{150, 391, 131, 200, 399, 131, 292, 387, 128, 0.39f, 0.702f}, Rim{150, 366, 96, 200, 372, 92, 292, 360, 91, 0.39f, 0.831f}}) {
            Vec p = f.at(e.s0, -e.a0), o = f.at(e.s1, -e.a1), q = f.at(e.s2, -e.a2);
            p.y = e.y0;
            o.y = e.y1;
            q.y = e.y2;
            snow.push_back({{p, e.u, e.v, 0.8f}, {o, std::lerp(e.u, 0.93f, (e.s1 - e.s0) / (e.s2 - e.s0)), e.v, 0.8f}, {q, 0.93f, e.v, 0.8f}});   // (the texture's sides are brown)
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
            {2.0f, {9127, 110, 11341}, {9040, -120, 11330}, {8980, -480, 11300}, {8910, -900, 11230}, {8850, -2300, 11130}, 0.6f}};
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
        // The ground from the house's corner out to that edge and up to the hill,
        // in the cliff's grass and rock (as snow it was a white slab beside the wall).
        // v goes along it, not down: the first of it is flat.
        sheet(9, 8, {{{{9643, -211, 10915}, 0.0f, 0.02f, 0.9f}, {{9480, -198, 10960}, 0.0f, 0.10f, 0.9f}, {{9330, -185, 11080}, 0.0f, 0.42f, 0.85f}, {{9215, -20, 11220}, 0.0f, 1.0f, 0.85f}, {{9127, 110, 11341}, 0.0f, 1.6f, 0.8f}},
                     {{{9640, -199, 10960}, 0.11f, 0.02f, 0.9f}, {{9589, -196, 11121}, 0.48f, 0.12f, 0.9f}, {{9560, -180, 11250}, 0.70f, 0.42f, 0.85f}, {{9500, -112, 11364}, 0.82f, 1.0f, 0.8f}, {{9304, -107, 11305}, 0.9f, 1.8f, 0.75f}}}, {9900, 1500, 10800});
        // And on under the house, as its wall is not quite where that ends.
        const auto under = [](const Vec &p) { return Point{p, p.x / 406.0f, 0.1f + (p.z - 11000.0f) / 1500.0f, 0.6f}; };
        sheet(9, 8, {{under({9589, -196, 11121}), under({9560, -180, 11250}), under({9500, -112, 11364})}, {under({9818, -164, 11007}), under({9800, -170, 11350}), under({9700, -142, 11425})}}, {9600, 3000, 11300});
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
        // own: the first points down the first column, where the card's edge is not straight.
        // v0, v_by: the picture down that edge; two columns on it is the hill's own.
        const auto slope = [&](const std::vector<Column> &columns, float v0, float v_by, const Vec &towards, const std::vector<Vec> &own) {
            constexpr int n = 10;
            std::vector<std::vector<Point>> rows(n + 1);
            float along = 0.0f;
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (c > 0u) along += std::hypot(columns[c].top.x - columns[c - 1u].top.x, columns[c].top.z - columns[c - 1u].top.z);
                for (int r = 0; r <= n; ++r) {
                    const float k = static_cast<float>(r) / n;
                    Vec p = columns[c].top + (columns[c].foot - columns[c].top) * k;
                    if (c == 0u) {
                        const auto q = static_cast<std::size_t>(r), last = own.size() - 1u;
                        p = q <= last ? own[q] : own[last] + (columns[0].foot - own[last]) * (static_cast<float>(q - last) / static_cast<float>(n - static_cast<int>(last)));
                    }
                    if (c > 0u && r > 0 && r < n) p = p + Vec{40.0f * std::sin(along * 0.011f + 2.0f * static_cast<float>(r)), 0, 30.0f * std::sin(along * 0.007f + 3.0f * static_cast<float>(r))};
                    const float still = c == 0u ? 1.0f : c == 1u ? 0.5f : 0.0f;
                    rows[static_cast<std::size_t>(r)].push_back({p, 0.0f, still * meet(p, v0 + (columns[0].top.y - p.y) / v_by, own[2], v0 + (columns[0].top.y - own[2].y) / v_by), 1.0f - 0.03f * static_cast<float>(c)});
                }
            }
            hill(rows, towards);
        };
        // The high one, behind the bell tower. Its card has one picture four times
        // across and five times down: a grid of stripes, plain to see from the bridge.
        // One hillside from the north round to the south, just before the card.
        static constexpr Column round[] = {
            {{6600, -200, 7600}, {7360, -800, 7300}}, {{6600, 330, 8020}, {7380, -800, 7680}}, {{6560, 760, 8380}, {7330, -800, 8060}}, {{6480, 1010, 8700}, {7260, -760, 8430}},
            {{6473, 1252, 8993}, {7237, -685, 8783}}, {{6392, 1285, 10140}, {7299, -822, 10223}}, {{6300, 1130, 10420}, {7640, -1700, 10620}}, {{6260, 850, 10760}, {7560, -1700, 11060}},
            {{6200, 620, 11180}, {7430, -1700, 11560}}, {{6120, 250, 11640}, {7240, -1700, 12080}}, {{6010, -160, 12100}, {7000, -1700, 12580}}, {{5850, -700, 12600}, {6640, -1700, 13040}},
            {{5680, -1300, 13050}, {6200, -1700, 13300}}};
        // s: along it, in columns; down: 0 its ridge, 1 its foot.
        const auto hillside = [&](float s, float down) {
            const auto c = std::min<std::size_t>(static_cast<std::size_t>(s), std::size(round) - 2u);
            const float f = s - static_cast<float>(c);
            const Vec top = round[c].top + (round[c + 1u].top - round[c].top) * f, foot = round[c].foot + (round[c + 1u].foot - round[c].foot) * f;
            const Vec p = top + (foot - top) * down;
            // Knolls and gullies, always before the card, and none at the ridge.
            const float out = 12.0f + std::min(1.0f, down * 6.0f) * (20.0f + 150.0f * rough(p.z / 430.0f, p.y / 520.0f) + 50.0f * rough(p.z / 170.0f + 9.0f, p.y / 190.0f));
            return p + Vec{0.92f, 0.39f, 0.0f} * out;
        };
        // It is tall and faces east: bent more, along it, or its moss lay in level stripes still.
        const auto along_it = [](float z) { return 0.8f * rough(z / 560.0f + 3.0f, 0.5f) + 0.35f * rough(z / 220.0f, 5.5f); };
        const auto wild = [&](const Vec &p) { return Point{p, 0.0f, along_it(p.z), 0.72f + 0.28f * rough(p.z / 330.0f + 1.0f, p.y / 300.0f)}; };
        {
            constexpr int kDown = 15;
            std::vector<std::vector<Point>> rows(kDown + 1);
            for (std::size_t c = 0; c + 1u < std::size(round); ++c) {
                const int parts = std::max(1, static_cast<int>(std::lround(std::hypot(round[c + 1u].top.x - round[c].top.x, round[c + 1u].top.z - round[c].top.z) / 170.0f)));
                for (int k = c == 0u ? 0 : 1; k <= parts; ++k) {
                    const float s = static_cast<float>(c) + static_cast<float>(k) / static_cast<float>(parts);
                    for (int r = 0; r <= kDown; ++r) {
                        rows[static_cast<std::size_t>(r)].push_back(wild(hillside(std::min(s, static_cast<float>(std::size(round)) - 1.001f), static_cast<float>(r) / kDown)));
                    }
                }
            }
            hill(rows, {12000, 800, 10000});
        }
        // Its lower row is the hillside's first.
        const auto ridge = [&](float x, float y, float z) { return wild({x + 11.0f, y + 4.7f, z}); };
        hill({{ridge(6300, 1130, 10420), ridge(6330, 1350, 10140), ridge(6290, 1470, 9890), ridge(6330, 1390, 9610), ridge(6320, 1500, 9330), ridge(6410, 1370, 9040), ridge(6480, 1010, 8700)},
                      {ridge(6300, 1130, 10420), ridge(6392, 1285, 10140), ridge(6412, 1277, 9853), ridge(6432, 1269, 9566), ridge(6452, 1261, 9280), ridge(6473, 1252, 8993), ridge(6480, 1010, 8700)}},
             {12000, 1400, 9600});
        // The low one, by the hunter's house: on towards the south.
        slope({{{9868, 769, 12886}, {10396, -1700, 12400}}, {{9850, 700, 13060}, {10560, -1700, 12900}}, {{9790, 520, 13290}, {10580, -1700, 13360}}, {{9690, 330, 13540}, {10480, -1700, 13800}},
               {{9560, 40, 13800}, {10260, -1700, 14180}}, {{9400, -350, 14050}, {9960, -1700, 14480}}, {{9200, -900, 14320}, {9560, -1700, 14640}}}, 0.47f, 370.0f, {12000, 500, 13500},
              {{9868, 769, 12886}, {9854, 583, 12865}, {9906, 396, 12863}, {9965, 240, 12848}, {10017, 72, 12749}});
        // Its other edge, over the pond, stood upright and its top was a flat
        // line: a shoulder that falls away behind it, down on to the cliff's end
        // (ground()), and an uneven crest over the top.
        struct Edge { Vec p; float v; };
        static constexpr Edge edge[] = {{{9052, 756, 11839}, 0.47f}, {{9084, 573, 11849}, 0.80f}, {{9073, 327, 11707}, 1.47f}, {{9070, 226, 11593}, 1.80f}, {{9127, 110, 11341}, 2.4f},
                                        {{9040, -120, 11330}, 3.1f}, {{8980, -480, 11300}, 4.1f}, {{8910, -900, 11230}, 5.2f}, {{8875, -1300, 11190}, 6.3f}, {{8860, -1700, 11170}, 7.4f}};
        struct Turn { float x, z, high; };
        // (Well out to the side: straight back it lay in the card's shadow from before the house.)
        static constexpr Turn turns[] = {{0, 0, 1.0f}, {-260, 60, 0.94f}, {-520, 180, 0.82f}, {-760, 380, 0.66f}, {-930, 680, 0.47f}, {-1000, 1040, 0.28f}};
        const auto shoulder = [&](std::size_t c, std::size_t r) {
            const float down = static_cast<float>(r) / 9.0f, out = c > 0u ? 1.0f : 0.0f;
            const Vec &p = edge[r].p;
            const float rough = out * (r > 0u ? 1.0f : 0.0f);
            return Vec{p.x + turns[c].x * (1.0f + 0.3f * down) + rough * 35.0f * std::sin(static_cast<float>(c) * 2.3f + static_cast<float>(r) * 1.7f), -1700.0f + (p.y + 1700.0f) * turns[c].high,
                       p.z + turns[c].z * (1.0f - 0.35f * down) + rough * 30.0f * std::sin(static_cast<float>(c) * 1.1f + static_cast<float>(r) * 2.9f)};
        };
        std::vector<std::vector<Point>> side(std::size(edge));
        for (std::size_t r = 0; r < std::size(edge); ++r)
            for (std::size_t c = 0; c < std::size(turns); ++c) {
                const Vec p = shoulder(c, r);
                const float still = c == 0u ? 1.0f : c == 1u ? 0.5f : 0.0f;   // from the card's picture to the hill's own
                side[r].push_back({p, 0.0f, still * meet(edge[r].p, edge[r].v, edge[2].p, edge[2].v), 1.0f - 0.03f * static_cast<float>(c)});
            }
        hill(side, {6000, 800, 11000});
        // Between the foot of the card's own edge and the cliff's end: a dark gap from before the house.
        const Point end{edge[4].p, 2.65f, 2.2f, 1.0f};
        sheet(10, 0, {{{edge[3].p, 2.0f, 1.8f, 1.0f}, end}, {{{9048, -3, 11471}, 2.0f, 2.47f, 1.0f}, end}, {{{9072, -248, 11274}, 2.0f, 3.13f, 1.0f}, end}}, {10270, 600, 10100});
        // s: along the front from the pond's end to the lane's; b: back from it.
        const auto crest = [&](float s, float b) {
            static constexpr Vec lane[] = {{9839, 733, 12276}, {9846, 745, 12480}, {9857, 757, 12680}, {9868, 769, 12886}};
            static constexpr float rise[4][6] = {{0, 0, 0, 0, 0, 0}, {0, 200, 130, 210, 100, 0}, {0, 380, 330, 250, 110, 0}, {0, 40, 60, 40, 20, 0}};
            const auto k = std::min<std::size_t>(static_cast<std::size_t>(b), 2u), q = std::min<std::size_t>(static_cast<std::size_t>(s * 5.0f), 4u);
            const float f = b - static_cast<float>(k), g = s * 5.0f - static_cast<float>(q);
            const Vec pond = shoulder(k, 0) + (shoulder(k + 1u, 0) - shoulder(k, 0)) * f, far = lane[k] + (lane[k + 1u] - lane[k]) * f;
            Vec p = pond + (far - pond) * s;
            p.y += std::lerp(std::lerp(rise[k][q], rise[k][q + 1u], g), std::lerp(rise[k + 1u][q], rise[k + 1u][q + 1u], g), f);
            return p;
        };
        std::vector<std::vector<Point>> top(4);
        for (int b = 0; b < 4; ++b)
            for (int s = 0; s < 6; ++s) {
                const Vec p = crest(static_cast<float>(s) / 5.0f, static_cast<float>(b));
                top[static_cast<std::size_t>(b)].push_back({p, 0.0f, b == 0 ? meet(p, 0.47f, edge[2].p, edge[2].v) : 0.0f, 1.0f});
            }
        hill(top, {9500, 9000, 11000});
        // Firs along the edges, as the village's own are made: two crossed cards.
        struct Fir { float x, y, z, high, turn; };
        static constexpr Fir firs[] = {
            {6420, 1180, 10180, 760, 0.3f}, {6390, 1000, 10440, 900, 1.0f}, {6420, 700, 10800, 820, 0.6f}, {6370, 470, 11150, 940, 0.1f}, {6330, 120, 11560, 800, 1.3f}, {6250, -300, 12050, 880, 0.8f},
            {6400, 1330, 9860, 640, 0.9f}, {6430, 1270, 9500, 820, 0.2f}, {6440, 1360, 9290, 600, 1.2f}, {6520, 1120, 8930, 860, 0.5f}, {6560, 860, 8640, 780, 1.1f}, {6660, 540, 8280, 900, 0.4f},
            {9880, 690, 12960, 420, 0.4f}, {9860, 560, 13170, 520, 1.1f}, {9800, 380, 13400, 470, 0.7f}, {9700, 150, 13660, 560, 0.2f}, {9860, 700, 12700, 360, 1.3f},
            {9850, 700, 12500, 430, 0.9f}};
        std::vector<Fir> all(std::begin(firs), std::end(firs));
        // On the crest: s, b, height, turn (they stood in one row on its edge).
        for (const auto &c : {std::array{0.04f, 0.35f, 420.0f, 0.6f}, std::array{0.17f, 1.3f, 760.0f, 0.1f}, std::array{0.33f, 0.45f, 500.0f, 1.0f}, std::array{0.42f, 2.3f, 820.0f, 0.3f}, std::array{0.58f, 1.5f, 640.0f, 0.5f},
                              std::array{0.72f, 0.3f, 380.0f, 1.2f}, std::array{0.80f, 1.8f, 720.0f, 0.8f}, std::array{0.95f, 0.5f, 540.0f, 0.2f}}) {
            const Vec p = crest(c[0], c[1]);
            all.push_back({p.x, p.y - 40.0f, p.z, c[2], c[3]});
        }
        // Over the high hill's side: along, down, height, turn.
        for (const auto &c : {std::array{2.6f, 0.30f, 520.0f, 0.3f}, std::array{3.7f, 0.42f, 470.0f, 1.0f}, std::array{4.12f, 0.17f, 430.0f, 0.5f}, std::array{4.21f, 0.52f, 560.0f, 1.2f}, std::array{4.34f, 0.31f, 480.0f, 0.1f},
                              std::array{4.52f, 0.60f, 600.0f, 0.8f}, std::array{4.60f, 0.20f, 400.0f, 1.4f}, std::array{4.77f, 0.40f, 540.0f, 0.4f}, std::array{4.93f, 0.64f, 580.0f, 1.1f}, std::array{5.3f, 0.24f, 500.0f, 0.7f},
                              std::array{5.8f, 0.40f, 560.0f, 0.2f}, std::array{6.7f, 0.33f, 520.0f, 1.3f}, std::array{7.6f, 0.45f, 580.0f, 0.6f}}) {
            const Vec p = hillside(c[0], c[1]);
            all.push_back({p.x - 25.0f, p.y - 40.0f, p.z, c[2], c[3]});
        }
        // And on the shoulder: column, row, height, turn.
        for (const auto &c : {std::array{1.0f, 1.0f, 560.0f, 0.4f}, std::array{2.0f, 2.0f, 700.0f, 1.1f}, std::array{3.0f, 1.0f, 620.0f, 0.7f}, std::array{2.0f, 5.0f, 640.0f, 0.2f}, std::array{4.0f, 3.0f, 760.0f, 0.9f}}) {
            const Vec p = shoulder(static_cast<std::size_t>(c[0]), static_cast<std::size_t>(c[1]));
            all.push_back({p.x, p.y - 60.0f, p.z, c[2], c[3]});
        }
        for (const Fir &f : all)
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
