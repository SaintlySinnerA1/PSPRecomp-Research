// The sides of the town maps that were never built (see the header).
//
// The PMO and the record the game draws it from are described in
// mhfu_stage_edit.cpp; as there, extra groups go into existing meshes, with
// those meshes' own materials, and the record's +0 (the file) and +4 (its
// mesh data) are pointed at the bigger copy. The hunter's house (stage066)
// is part of the village's model, drawn from a record of its own.

#include "mhfu_map_look.hpp"
#include "mhfu_lane.hpp"
#include "mhfu_camera.hpp"
#include "mhfu_map_parts.hpp"
#include "mhfu_stage_edit.hpp"

#include "lua/console_lua.hpp"
#include "mod/mod_hooks.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;
using namespace map;

constexpr std::uint32_t kPmoMagic = 0x006F6D70u, kPmoVersion = 0x00302E31u;
constexpr std::uint32_t kVillageSize = 0x45BE0u, kHallSize = 0x3DA60u;
constexpr std::uint16_t kVillageMeshes = 22u, kHallMeshes = 4u;
constexpr float kPi = 3.14159265f;

bool enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_MAP_LOOK");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

struct Vertex { Vec p; float u, v; float light; };  // light 0..1, grey

// Triangles in one of a mesh's materials, one group for each plane they lie in.
class Group {
public:
    // room: the plane of the room's open side (all zero: none).
    Group(const Bytes &pmo, int mesh, std::uint8_t material, const Plane &room = {}) : mesh_(mesh), material_(material), room_(room) {
        for (std::size_t k = 0; k < 3u; ++k) scale_[k] = rf(pmo, 0x10u + 4u * k);
        const std::size_t h = r32(pmo, 0x20u) + static_cast<std::size_t>(mesh) * 0x18u;
        for (std::size_t k = 0; k < 2u; ++k) uv_scale_[k] = rf(pmo, h + 4u * k);
    }

    // A quad a b c d (in order round it), its front towards `inside`.
    void quad(std::array<Vertex, 4> q, const Vec &inside) {
        // Whole textures off the UVs, so they fit the format (0 up to twice the mesh's scale).
        const float du = std::floor(std::min({q[0].u, q[1].u, q[2].u, q[3].u}) + 1e-4f);
        const float dv = std::floor(std::min({q[0].v, q[1].v, q[2].v, q[3].v}) + 1e-4f);
        const Vec e{q[2].p.x - q[0].p.x, q[2].p.y - q[0].p.y, q[2].p.z - q[0].p.z};
        const Vec f{q[3].p.x - q[1].p.x, q[3].p.y - q[1].p.y, q[3].p.z - q[1].p.z};
        Vec n{e.y * f.z - e.z * f.y, e.z * f.x - e.x * f.z, e.x * f.y - e.y * f.x};
        const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (length < 1e-3f) return;
        const float side = n.x * (inside.x - q[0].p.x) + n.y * (inside.y - q[0].p.y) + n.z * (inside.z - q[0].p.z);
        const float sign = (side >= 0.0f ? 1.0f : -1.0f) / length;
        const bool room = room_.x != 0.0f || room_.y != 0.0f || room_.z != 0.0f;
        Plane plane;  // the sky has none: the eye is never outside it
        if (room) plane = {n.x * sign, n.y * sign, n.z * sign, 0.0f};
        plane.d = plane.x * q[0].p.x + plane.y * q[0].p.y + plane.z * q[0].p.z;
        // Beams a few units in front of a wall go with it.
        auto part = std::find_if(parts_.begin(), parts_.end(), [&plane](const Part &p) {
            return p.plane.x * plane.x + p.plane.y * plane.y + p.plane.z * plane.z > (plane.x == 0.0f && plane.y == 0.0f && plane.z == 0.0f ? -1.0f : 0.999f) &&
                   std::fabs(p.plane.d - plane.d) < 12.0f;
        });
        if (part == parts_.end()) part = parts_.insert(parts_.end(), Part{plane, {}, {}, 0});
        const auto first = static_cast<std::uint16_t>(part->count);
        for (const Vertex &w : q) {
            put16(part->v, uv(w.u - du, 0));
            put16(part->v, uv(w.v - dv, 1));
            const auto level = static_cast<std::uint16_t>(std::clamp(std::lround(w.light * 15.0f), 0l, 15l));
            put16(part->v, static_cast<std::uint16_t>(0xF000u | level << 8 | level << 4 | level));
            put16(part->v, position(w.p.x, 0));
            put16(part->v, position(w.p.y, 1));
            put16(part->v, position(w.p.z, 2));
            ++part->count;
        }
        static constexpr std::array<int, 6> front{0, 1, 2, 0, 2, 3}, back{0, 2, 1, 0, 3, 2};
        for (const int k : side >= 0.0f ? front : back) part->i.push_back(static_cast<std::uint16_t>(first + k));
    }

    void finish(std::vector<ExtraGroup> &out) const {
        for (const Part &p : parts_) out.push_back(faced_group(mesh_, material_, p.v, p.i, p.plane, room_));
    }

private:
    struct Part {
        Plane plane;
        Bytes v;
        std::vector<std::uint16_t> i;
        std::uint32_t count = 0;
    };
    std::uint16_t uv(float t, std::size_t k) const {
        return static_cast<std::uint16_t>(std::clamp(std::lround(t / uv_scale_[k] * 32768.0f), 0l, 65535l));
    }
    // A position beyond the model's scale does not fit the format: it would
    // land on the edge of it (a landscape meant for z 6264 stood at 6057, in
    // front of the hall's camera).
    std::uint16_t position(float t, std::size_t k) const {
        const long v = std::lround(t / scale_[k] * 32768.0f);
        if (v < -32768l || v > 32767l)
            std::fprintf(stderr, "[map] mesh %d: %.0f on axis %zu is beyond the model's %.0f\n", mesh_, t, k, scale_[k]);
        return static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(v, -32768l, 32767l)));
    }
    int mesh_;
    std::uint8_t material_;
    Plane room_;
    float scale_[3]{}, uv_scale_[2]{};
    std::vector<Part> parts_;
};

// ---- The village's sky ----
// Mesh 0 is a cone over the village: an apex, and rim columns with four
// heights each, but only over 159 degrees, where the fixed cameras look.
// The rest is made here between its two end columns. The texture is a
// panorama in two rows, laid along the rim back and forth; the path below
// goes on from one end's place in it (second row, 0.69) to the other's
// (first row, 0.63) at about the game's own pace, changing rows at 0.578,
// where the two differ least (8 levels of 255 at worst; 26 where the game
// changes, out of its cameras' sight).
constexpr float kFloorPast = 0.6f;   // radians
void village_sky(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    const std::uint32_t mesh_hdr = r32(pmo, 0x20u), group_hdr = r32(pmo, 0x24u), data = r32(pmo, 0x34u);
    const float scale[3] = {rf(pmo, 0x10u), rf(pmo, 0x14u), rf(pmo, 0x18u)};
    const std::size_t base = data + r32(pmo, group_hdr + r16(pmo, mesh_hdr + 0x16u) * 0x10u + 4u);
    // The stream's vertices (VTYPE 0x91A: 12 bytes each, u8 indexes).
    std::uint32_t vaddr = 0, iaddr = 0, vertices = 0;
    for (std::size_t p = base; p + 4u <= pmo.size(); p += 4u) {
        const std::uint32_t w = r32(pmo, p), cmd = w >> 24, arg = w & 0xFFFFFFu;
        if (cmd == 0x0Bu) break;
        if (cmd == 0x01u) vaddr = arg;
        if (cmd == 0x02u) iaddr = arg;
        if (cmd == 0x12u && arg != 0x91Au) return;
        if (cmd == 0x04u) {
            for (std::uint32_t k = 0; k < (arg & 0xFFFFu) && base + iaddr + k < pmo.size(); ++k)
                vertices = std::max<std::uint32_t>(vertices, pmo[base + iaddr + k] + 1u);
            iaddr += arg & 0xFFFFu;
        }
    }
    std::vector<Vec> points;
    Vec apex{0, -1e30f, 0};
    for (std::uint32_t k = 0; k < vertices; ++k) {
        const std::size_t at = base + vaddr + k * 12u + 6u;
        float c[3];
        for (std::size_t j = 0; j < 3u; ++j) c[j] = static_cast<std::int16_t>(r16(pmo, at + 2u * j)) / 32768.0f * scale[j];
        points.push_back({c[0], c[1], c[2]});
        if (c[1] > apex.y) apex = points.back();
    }
    // The end columns: either side of the widest gap round the apex.
    auto angle = [&apex](const Vec &p) { return std::atan2(p.z - apex.z, p.x - apex.x); };
    std::vector<float> angles;
    std::vector<Vec> rim;
    for (const Vec &p : points)
        if (p.y < apex.y - 1000.0f) { rim.push_back(p); angles.push_back(angle(p)); }
    if (rim.size() < 8u) return;
    std::sort(angles.begin(), angles.end());
    float from = angles.back(), gap = angles.front() + 2.0f * kPi - angles.back();
    for (std::size_t k = 1; k < angles.size(); ++k)
        if (angles[k] - angles[k - 1u] > gap) { gap = angles[k] - angles[k - 1u]; from = angles[k - 1u]; }
    if (gap < 1.0f) return;  // closed already
    struct Level { float y, radius; };
    auto column = [&](float a) {
        std::vector<Level> c;
        for (const Vec &p : rim) {
            if (std::fabs(std::remainder(angle(p) - a, 2.0f * kPi)) > 0.01f) continue;
            if (std::none_of(c.begin(), c.end(), [&p](const Level &l) { return std::fabs(l.y - p.y) < 500.0f; }))
                c.push_back({p.y, std::hypot(p.x - apex.x, p.z - apex.z)});
        }
        std::sort(c.begin(), c.end(), [](const Level &l, const Level &r) { return l.y > r.y; });
        return c;
    };
    const std::vector<Level> a = column(from), b = column(from + gap);
    if (a.size() != 4u || b.size() != 4u) {
        std::fprintf(stderr, "[map] the village sky's ends have %zu and %zu heights, not 4: left as it is\n", a.size(), b.size());
        return;
    }
    struct Leg { float u0, u1, row; int panels; };
    static constexpr Leg legs[] = {{0.69f, 0.02f, 0.5f, 3}, {0.02f, 0.578f, 0.5f, 3}, {0.578f, 0.02f, 0.0f, 3},
                                   {0.02f, 0.99f, 0.0f, 4}, {0.99f, 0.63f, 0.0f, 2}};
    static constexpr float kV[4] = {0.015f, 0.135f, 0.27f, 0.37f};  // the four heights in a row of the texture
    float total = 0.0f;
    for (const Leg &l : legs) total += std::fabs(l.u1 - l.u0);
    Group sky(pmo, 0, 0);
    const Vec inside{apex.x, 0.0f, apex.z};
    float done = 0.0f;
    for (const Leg &l : legs)
        for (int k = 0; k < l.panels; ++k) {
            const float u[2] = {std::lerp(l.u0, l.u1, static_cast<float>(k) / l.panels), std::lerp(l.u0, l.u1, static_cast<float>(k + 1) / l.panels)};
            const float t[2] = {done / total, (done + std::fabs(u[1] - u[0])) / total};
            done += std::fabs(u[1] - u[0]);
            auto at = [&](int end, std::size_t level) {
                const float w = from + gap * t[end];
                float r = std::lerp(a[level].radius, b[level].radius, t[end]);
                // Closer where the circle would leave the model's range.
                for (const auto &[along, centre, limit] : {std::array{std::cos(w), apex.x, scale[0]}, std::array{std::sin(w), apex.z, scale[2]}})
                    if (std::fabs(along) > 1e-4f) r = std::min(r, (limit * 0.999f - std::copysign(centre, centre * along)) / std::fabs(along));
                return Vertex{{apex.x + r * std::cos(w), std::lerp(a[level].y, b[level].y, t[end]), apex.z + r * std::sin(w)},
                              u[end], kV[level] + l.row, 1.0f};
            };
            for (std::size_t level = 0; level + 1u < 4u; ++level)
                sky.quad({at(0, level), at(1, level), at(1, level + 1u), at(0, level + 1u)}, inside);
            // The roof, and a floor of the horizon's blue under the edge of the village.
            Vertex r0 = at(0, 0), r1 = at(1, 0), top = r0, top1 = r1;
            r0.v = r1.v = l.row + 0.05f;
            top.p = top1.p = apex;
            top.v = top1.v = l.row + 0.03f;
            sky.quad({r0, r1, top1, top}, inside);
            Vertex f0 = at(0, 3), f1 = at(1, 3), mid = f0, mid1 = f1;
            mid.p = mid1.p = {apex.x, f0.p.y, apex.z};
            sky.quad({f0, f1, mid1, mid}, inside);
        }
    // That floor goes on a way under the game's own part at both ends: from
    // the rock before the bridge a black triangle showed there, beside the
    // mountain (2026-12-22; the game has nothing under its sky).
    std::vector<Vec> feet;   // the lowest point of each of the game's columns, by angle from the end of the gap
    for (const Vec &p : rim) {
        const float w = std::remainder(angle(p) - (from + gap), 2.0f * kPi);
        const auto same = std::find_if(feet.begin(), feet.end(), [&](const Vec &q) { return std::fabs(std::remainder(angle(q) - (from + gap), 2.0f * kPi) - w) < 0.01f; });
        if (same == feet.end()) feet.push_back(p);
        else if (p.y < same->y) *same = p;
    }
    const auto past = [&](const Vec &p) { const float w = std::remainder(angle(p) - (from + gap), 2.0f * kPi); return w < -0.01f ? w + 2.0f * kPi : w; };
    std::sort(feet.begin(), feet.end(), [&](const Vec &l, const Vec &r) { return past(l) < past(r); });
    const float own = 2.0f * kPi - gap;
    for (std::size_t k = 0; k + 1u < feet.size(); ++k) {
        const bool first = past(feet[k]) < kFloorPast, last = past(feet[k + 1u]) > own - kFloorPast;
        if (!first && !last) continue;
        const float u = first ? legs[4].u1 : legs[0].u0, v = kV[3] + (first ? legs[4].row : legs[0].row);
        const Vertex f0{feet[k], u, v, 1.0f}, f1{feet[k + 1u], u, v, 1.0f};
        Vertex mid = f0, mid1 = f1;
        mid.p = {apex.x, f0.p.y, apex.z};
        mid1.p = {apex.x, f1.p.y, apex.z};
        sky.quad({f0, f1, mid1, mid}, inside);
    }
    std::fprintf(stderr, "[map] the village sky: %.0f degrees added from %.0f, its floor at %.0f, %zu of the game's columns\n", static_cast<double>(gap * 180.0f / kPi),
                 static_cast<double>(from * 180.0f / kPi), static_cast<double>(a[3].y), feet.size());
    sky.finish(out);
}

// ---- Rooms ----
// A wall over the floor line a-b, between two heights that may vary along it.
struct Wall {
    float ax, az, bx, bz;
    std::function<float(float)> low, high;  // of the fraction along a-b
    float u_size, v_size;                   // game units a texture is wide and high
    float v_base;                           // the height where the texture's top row is
    std::function<float(float, float)> light;  // of the fraction along, and the height
    float step = 150.0f;
    int rows = 2;
};

void wall(Group &g, const Wall &w, const Vec &inside) {
    const float length = std::hypot(w.bx - w.ax, w.bz - w.az);
    const int n = std::max(1, static_cast<int>(std::ceil(length / w.step)));
    auto at = [&](float t, float h) {
        const float y = std::lerp(w.low(t), w.high(t), h);
        return Vertex{{std::lerp(w.ax, w.bx, t), y, std::lerp(w.az, w.bz, t)}, t * length / w.u_size, (w.v_base - y) / w.v_size, w.light(t, y)};
    };
    for (int k = 0; k < n; ++k)
        for (int r = 0; r < w.rows; ++r) {
            const float t0 = static_cast<float>(k) / n, t1 = static_cast<float>(k + 1) / n;
            const float h0 = static_cast<float>(r) / w.rows, h1 = static_cast<float>(r + 1) / w.rows;
            g.quad({at(t0, h0), at(t1, h0), at(t1, h1), at(t0, h1)}, inside);
        }
}

std::function<float(float)> level(float y) { return [y](float) { return y; }; }

// A flat strip of wood on a wall: a beam or a post (`grow` units wide, a
// little in front of the wall; no thickness, as its sides would show from
// the game's camera outside).
void beam(Group &g, const Vec &a, const Vec &b, float width, float light, const Vec &inside, bool wall_along_x, float u_size, float v_size) {
    const bool upright = std::fabs(b.y - a.y) > std::hypot(b.x - a.x, b.z - a.z);
    const float length = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
    // Across the beam: up for a level or sloping one, along the wall for a post.
    Vec w{0, width * 0.5f, 0};
    if (upright) w = wall_along_x ? Vec{width * 0.5f, 0, 0} : Vec{0, 0, width * 0.5f};
    const int n = std::max(1, static_cast<int>(std::ceil(length / (v_size * 2.0f))));
    for (int k = 0; k < n; ++k) {
        const float t0 = static_cast<float>(k) / n, t1 = static_cast<float>(k + 1) / n;
        auto at = [&](float t, float s) {
            return Vertex{{std::lerp(a.x, b.x, t) + w.x * s, std::lerp(a.y, b.y, t) + w.y * s, std::lerp(a.z, b.z, t) + w.z * s},
                          (s * 0.5f + 0.5f) * width / u_size, t * length / v_size, s > 0.0f ? light : light * 0.55f};
        };
        g.quad({at(t0, -1.0f), at(t1, -1.0f), at(t1, 1.0f), at(t0, 1.0f)}, inside);
    }
}

// The hunter's house (meshes 18 to 21 of the village model): the wall on the
// side of the game's camera (+x), under the edge of the roof that is there,
// and the two corners beside it. Mesh 18's material 4 is the plaster of the
// room's other walls, 5 its planks.
void house_walls(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    constexpr Plane room{-1.0f, 0.0f, 0.0f, -2700.0f};
    Group plaster(pmo, 18, 4, room), planks(pmo, 18, 5, room);
    const Vec inside{2300.0f, 150.0f, 1100.0f};
    constexpr float x = 2706.0f, z0 = 500.0f, z1 = 1659.0f, foot = -22.0f, eaves = 306.0f;
    // The roof's edge, a little over it so no gap shows.
    static constexpr float roof[7][2] = {{454, 322}, {591, 378}, {801, 487}, {1026, 843}, {1335, 485}, {1562, 376}, {1754, 322}};
    auto roof_at = [](float z) {
        for (int k = 0; k < 6; ++k)
            if (z <= roof[k + 1][0]) return std::lerp(roof[k][1], roof[k + 1][1], std::clamp((z - roof[k][0]) / (roof[k + 1][0] - roof[k][0]), 0.0f, 1.0f));
        return roof[6][1];
    };
    auto dim = [](float t, float y) {  // darker to the corners, the floor and the roof
        const float across = 1.0f - 0.45f * std::pow(std::fabs(2.0f * t - 1.0f), 3.0f);
        const float up = y < 100.0f ? 0.6f + 0.4f * std::max(0.0f, y + 22.0f) / 122.0f : std::max(0.25f, 1.0f - (y - 100.0f) / 520.0f);
        return 0.42f * across * up;
    };
    wall(plaster, {x, z0, x, z1, level(foot), level(eaves), 171.0f, 306.0f, 295.0f, dim, 150.0f, 3}, inside);
    // The gable: rows of planks to the roof, split where the roof's edge bends.
    for (int k = 0; k < 6; ++k) {
        const float a = std::max(z0, roof[k][0]), b = std::min(z1, roof[k + 1][0]);
        if (a >= b) continue;
        wall(planks, {x, a, x, b, level(eaves), [=](float t) { return roof_at(std::lerp(a, b, t)) + 14.0f; }, 140.0f, 148.0f, 850.0f,
                      [=](float t, float y) { return dim((std::lerp(a, b, t) - z0) / (z1 - z0), y); }, 115.0f, 2}, inside);
    }
    // The corners: beside the door side, and the end of the window side.
    wall(plaster, {2249.0f, z1 + 2.0f, x, z1, level(foot), level(375.0f), 171.0f, 306.0f, 295.0f, [dim](float t, float y) { return 0.8f * dim(0.3f + 0.6f * t, y); }, 130.0f, 3}, inside);
    wall(plaster, {2636.0f, z0, x, z0, level(foot), level(375.0f), 171.0f, 306.0f, 295.0f, [dim](float, float y) { return 0.7f * dim(0.2f, y); }, 130.0f, 3}, inside);
    // Beams and posts, and a plank door on the earth floor.
    constexpr float in = x - 4.0f;
    const float wood = 0.45f;
    beam(planks, {in, eaves, z0}, {in, eaves, z1}, 34.0f, wood, inside, false, 140.0f, 148.0f);
    beam(planks, {in, foot + 12.0f, z0}, {in, foot + 12.0f, z1}, 26.0f, wood * 0.8f, inside, false, 140.0f, 148.0f);
    for (const float z : {z0 + 14.0f, 800.0f, 1105.0f, 1305.0f, z1 - 14.0f})
        beam(planks, {in - 1.0f, foot, z}, {in - 1.0f, eaves + 12.0f, z}, 28.0f, wood, inside, false, 140.0f, 148.0f);
    beam(planks, {in - 1.0f, 226.0f, 1105.0f}, {in - 1.0f, 226.0f, 1305.0f}, 24.0f, wood, inside, false, 140.0f, 148.0f);
    wall(planks, {in, 1119.0f, in, 1291.0f, level(foot), level(214.0f), 140.0f, 148.0f, 214.0f, [](float t, float y) { return 0.34f + 0.12f * t + 0.04f * y / 214.0f; }, 90.0f, 2}, inside);
    beam(planks, {in - 2.0f, 60.0f, 1121.0f}, {in - 2.0f, 60.0f, 1289.0f}, 16.0f, wood * 0.75f, inside, false, 140.0f, 148.0f);
    beam(planks, {in - 2.0f, 160.0f, 1121.0f}, {in - 2.0f, 160.0f, 1289.0f}, 16.0f, wood * 0.75f, inside, false, 140.0f, 148.0f);
    plaster.finish(out);
    planks.finish(out);
}

// The Guild Hall: the front (+z), where the game's camera stands: a wall with
// the doorway the carpet runs out of, the landscape the hall's other doorway
// shows behind it, the last strip of the roof, and the ends of the side
// walls. Mesh 1's material 1 is the hall's plaster over planks, 7 its roof,
// 13 its timber; mesh 0 is that landscape.
void hall_front(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    constexpr Plane room{0.0f, 0.0f, -1.0f, -5996.0f};
    Group plaster(pmo, 1, 1, room), timber(pmo, 1, 13, room), roof(pmo, 1, 7, room), outside(pmo, 0, 0, room);
    const Vec inside{4900.0f, 200.0f, 5300.0f};
    constexpr float z = 6004.0f, x0 = 3790.0f, x1 = 6130.0f, door0 = 4153.0f, door1 = 4511.0f, lintel = 262.0f, plate = 306.0f;
    constexpr float roof_z = 5600.0f, roof_y = 546.0f, eaves = 378.0f;
    auto dim = [](float x, float y) {  // the daylight of the doorway, falling off along the wall
        const float away = std::max({0.0f, door0 - x, x - door1});
        const float day = 0.28f * std::exp(-away / 220.0f);
        const float up = y < 60.0f ? 0.7f + 0.3f * std::max(0.0f, y) / 60.0f : std::max(0.35f, 1.0f - std::max(0.0f, y - 150.0f) / 420.0f);
        return (0.27f + day) * up;
    };
    auto front = [&](Group &g, float a, float b, float low, float high, float u, float v, float base, int rows) {
        wall(g, {a, z, b, z, level(low), level(high), u, v, base, [=](float t, float y) { return dim(std::lerp(a, b, t), y); }, 170.0f, rows}, inside);
    };
    front(plaster, x0, door0, -4.0f, plate, 250.0f, 311.0f, 311.0f, 3);
    front(plaster, door1, x1, -4.0f, plate, 250.0f, 311.0f, 311.0f, 3);
    front(timber, door0, door1, lintel, plate, 212.0f, 232.0f, plate, 1);
    front(timber, x0, x1, plate, eaves + 6.0f, 212.0f, 232.0f, eaves, 1);
    // The side walls' ends, up to the roof.
    for (const float x : {x0, x1 - 18.0f}) {
        auto top = [](float t) { return std::lerp(roof_y, eaves + 6.0f, t); };
        auto light = [=](float, float y) { return 0.85f * dim(x, y); };
        wall(plaster, {x, roof_z, x, z, level(-4.0f), level(plate), 250.0f, 311.0f, 311.0f, light, 140.0f, 3}, inside);
        wall(timber, {x, roof_z, x, z, level(plate), top, 212.0f, 232.0f, eaves, light, 140.0f, 1}, inside);
    }
    // The roof, on down from its open edge.
    constexpr int kRoofPanels = 12;
    for (int k = 0; k < kRoofPanels; ++k) {
        const float a = std::lerp(x0, x1, static_cast<float>(k) / kRoofPanels), b = std::lerp(x0, x1, static_cast<float>(k + 1) / kRoofPanels);
        roof.quad({Vertex{{a, roof_y, roof_z}, a / 425.0f, 0.0f, 0.2f}, Vertex{{b, roof_y, roof_z}, b / 425.0f, 0.0f, 0.2f},
                   Vertex{{b, eaves, z}, b / 425.0f, 0.9f, 0.28f}, Vertex{{a, eaves, z}, a / 425.0f, 0.9f, 0.28f}}, inside);
    }
    // Timber: the plate, posts, and the doorway's frame.
    constexpr float in = z - 5.0f;
    auto lit = [&](float x) { return std::min(0.6f, 1.35f * dim(x, 120.0f)); };
    beam(timber, {x0, plate, in}, {door0, plate, in}, 40.0f, lit(door0 - 150.0f), inside, true, 212.0f, 232.0f);
    beam(timber, {door0, plate, in}, {door1, plate, in}, 40.0f, lit(door0), inside, true, 212.0f, 232.0f);
    beam(timber, {door1, plate, in}, {x1, plate, in}, 40.0f, lit(door1 + 250.0f), inside, true, 212.0f, 232.0f);
    for (const float x : {x0 + 22.0f, 4880.0f, 5290.0f, 5700.0f, x1 - 40.0f})
        beam(timber, {x, -4.0f, in - 1.0f}, {x, eaves, in - 1.0f}, 44.0f, lit(x), inside, true, 212.0f, 232.0f);
    for (const float x : {door0 - 14.0f, door1 + 14.0f})
        beam(timber, {x, -4.0f, in - 2.0f}, {x, plate, in - 2.0f}, 40.0f, lit(x), inside, true, 212.0f, 232.0f);
    beam(timber, {door0 - 34.0f, lintel, in - 2.0f}, {door1 + 34.0f, lintel, in - 2.0f}, 34.0f, lit(door0), inside, true, 212.0f, 232.0f);
    // Outside: the landscape, in daylight, close behind the doorway (the model's
    // positions end at z 6057) and about its size, so it is not a blur.
    constexpr float far = z + 48.0f, mid = (door0 + door1) * 0.5f;
    for (const float s : {-1.0f, 1.0f})  // two halves: the texture's seam stays outside the doorway
        outside.quad({Vertex{{mid, 350.0f, far}, 1.5f, 0.0f, 1.0f}, Vertex{{mid + s * 480.0f, 350.0f, far}, 1.5f + s * 0.96f, 0.0f, 1.0f},
                      Vertex{{mid + s * 480.0f, -40.0f, far}, 1.5f + s * 0.96f, 0.99f, 1.0f}, Vertex{{mid, -40.0f, far}, 1.5f, 0.99f, 1.0f}}, inside);
    plaster.finish(out);
    timber.finish(out);
    roof.finish(out);
    outside.finish(out);
}

// ---- The records the game draws the maps from ----
struct Record {
    std::uint32_t at;
    const char *what;
    std::uint32_t ours = 0, original = 0, original_data = 0;
    std::vector<std::uint32_t> pieces{};  // the marks of its blocks (face_pieces)
    int drawn = -1;
    float shown = 0.0f;  // of the houses' backs, 0..1
    std::vector<float> screens{};  // of each piece that is a screen fence
    TownView view = TownView::Other;
};

// ---- The clouds round the village ----
// The game's second model has a ring of cloud (mesh 1) that turns about world
// (6017, 0, -15508). Its wall has ten corners 31047 out, so between them it
// comes in to 29530, and one end of the lane's springs is 31600 out: the
// camera stood in the cloud, which hid the people and the water behind its
// depth (run sp_c, 2026-12-22; LEARNINGS 2026-12-19 for the first time). The
// model is our copy while the lane is up, with the lane's water in it, so not
// its scale but the wall's own points move out, as far as the camera needs.
// In the village and on the lane's road they are where the game has them.
constexpr float kCloudX = 6017.0f, kCloudZ = -15508.0f, kCloudIn = 29530.0f, kCloudRoom = 700.0f, kCloudWallTo = 40000.0f;
struct CloudPoint { std::uint32_t at; std::int16_t x, z; };
std::vector<CloudPoint> g_cloud_wall;
float g_cloud_out = 1.0f;
void read_clouds(const Bytes &model, std::uint32_t at) {
    g_cloud_wall.clear();
    g_cloud_out = 1.0f;
    const std::uint32_t mesh = r32(model, 0x20u) + 24u, group = r32(model, 0x24u) + r16(model, mesh + 22u) * 16u;
    const std::uint32_t base = r32(model, 0x34u) + r32(model, group + 4u);
    const float sx = rf(model, 0x10u), sz = rf(model, 0x18u);
    std::uint32_t vertices = 0, indices = 0, wide = 2;   // an index of one byte or two
    std::vector<std::uint32_t> seen;
    for (std::uint32_t p = base; p + 4u <= model.size(); p += 4u) {
        const std::uint32_t w = r32(model, p), arg = w & 0xFFFFFFu;
        if (w >> 24u == 0x0Bu) break;
        if (w >> 24u == 1u) vertices = arg;
        if (w >> 24u == 2u) indices = arg;
        if (w >> 24u == 0x12u) wide = (arg >> 11u & 3u) == 1u ? 1u : 2u;
        if (w >> 24u != 4u) continue;
        for (std::uint32_t k = 0; k < (arg & 0xFFFFu); ++k, indices += wide) seen.push_back(base + vertices + (wide == 1u ? model[base + indices] : r16(model, base + indices)) * 12u + 6u);
    }
    std::sort(seen.begin(), seen.end());
    seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
    for (const std::uint32_t v : seen) {
        const auto x = static_cast<std::int16_t>(r16(model, v)), z = static_cast<std::int16_t>(r16(model, v + 4u));
        const float out = std::hypot(static_cast<float>(x) / 32768.0f * sx, static_cast<float>(z) / 32768.0f * sz);
        if (out > 30000.0f && out < kCloudWallTo) g_cloud_wall.push_back({at + v, x, z});
    }
}
void push_clouds(GuestMemory &m, const float eye[3]) {
    const float k = std::clamp((std::hypot(eye[0] - kCloudX, eye[2] - kCloudZ) + kCloudRoom) / kCloudIn, 1.0f, 1.2f);
    if (std::fabs(k - g_cloud_out) < 2e-4f && (k > 1.0f || g_cloud_out == 1.0f)) return;
    g_cloud_out = k;
    for (const CloudPoint &c : g_cloud_wall) {
        m.store16(c.at, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(static_cast<float>(c.x) * k))));
        m.store16(c.at + 4u, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(static_cast<float>(c.z) * k))));
    }
}

// How much of the fade a vblank does: 0.4 s in all. PSPRECOMP_MHFU_BACKS_FADE=0
// has the backs there at once, to compare.
float fade_step() {
    static const float step = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_BACKS_FADE");
        return v != nullptr && std::atoi(v) == 0 ? 1.0f : 1.0f / 24.0f;
    }();
    return step;
}
bool g_hunter_known = false;
float g_hunter[3]{};
Record g_editor{0x09D639E0u, "village (editor)"};  // the editor's own model, with these pieces in it
unsigned g_editor_generation = 0;
std::vector<float> g_walls;  // the houses' backs, 9 floats a triangle (map_look_walls)
Record g_records[] = {{0x09D639E0u, "village"}, {0x09D63960u, "house"}, {0x09D63AE0u, "hall"}, {0x09D63B60u, "hot spring"}};
constexpr std::size_t kSpringRecord = 3;   // the village's second model: its own pool, and the lane's (mhfu_lane.cpp)
constexpr std::uint32_t kSecondSize = 0x7330u, kSecondMeshes = 20u;
std::vector<std::pair<std::uint32_t, unsigned>> g_free_later;  // display lists may still CALL into these
unsigned g_vblank = 0;
constexpr unsigned kFreeAfter = 8u;
psprecomp::Runtime *g_rt = nullptr;

// A record in use: it points at one of the maps' own files, and holds that
// file's scale (+0x10), as the game fills it in at load.
std::uint32_t known_map(GuestMemory &m, std::uint32_t record) {
    const std::uint32_t p = m.load32(record);
    if (p < 0x08800000u || p >= 0x0A000000u || (p & 3u) != 0u) return 0u;
    if (m.load32(p) != kPmoMagic || m.load32(p + 4u) != kPmoVersion) return 0u;
    const std::uint32_t size = m.load32(p + 8u), meshes = m.load16(p + 0x1Cu);
    if (!((size == kVillageSize && meshes == kVillageMeshes) || (size == kHallSize && meshes == kHallMeshes) || (size == kSecondSize && meshes == kSecondMeshes))) return 0u;
    for (std::uint32_t k = 0; k < 3u; ++k)
        if (m.load32(record + 0x10u + 4u * k) != m.load32(p + 0x10u + 4u * k)) return 0u;
    return p;
}

// The marks of a model's blocks.
std::vector<std::uint32_t> find_pieces(const Bytes &model, std::uint32_t at) {
    std::vector<std::uint32_t> out;
    for (std::size_t p = kStreamWords * 4u; p + kMarkWords * 4u <= model.size(); p += 4u)
        if ((r32(model, p) == kMark || r32(model, p) == kMarkTurned || r32(model, p) == kMarkScreen) && r32(model, p - 4u) == 0x0B000000u && r32(model, p - kStreamWords * 4u) == 0x14000000u)
            out.push_back(at + static_cast<std::uint32_t>(p));
    return out;
}

// The triangles of the backs, for the free camera to stop at.
void read_walls(const Bytes &model) {
    g_walls.clear();
    const float scale[3] = {rf(model, 0x10u), rf(model, 0x14u), rf(model, 0x18u)};
    for (const std::uint32_t mark : find_pieces(model, 0u)) {
        if (r32(model, mark) != kMarkTurned) continue;
        const std::size_t block = mark - kStreamWords * 4u, iat = block + (r32(model, block + 8u) & 0xFFFFFFu), vat = block + (r32(model, block + 12u) & 0xFFFFFFu);
        for (std::uint32_t k = 0; k + 2u < (r32(model, mark + 36u) & 0xFFFFu); k += 3u) {
            float c[9];
            for (std::uint32_t j = 0; j < 9u; ++j)
                c[j] = static_cast<std::int16_t>(r16(model, vat + r16(model, iat + 2u * (k + j / 3u)) * 12u + 6u + 2u * (j % 3u))) / 32768.0f * scale[j % 3u];
            // The country round the village is out of any camera's reach.
            if (std::hypot(c[0] - 11000.0f, c[2] - 10500.0f) < 5000.0f && c[1] > -3000.0f) g_walls.insert(g_walls.end(), std::begin(c), std::end(c));
        }
    }
}

// Only what faces the eye, nothing with the eye outside the room, and no
// backs of houses in the game's own view.
// Does the fence from (p0, p1) to (p2, p3), this high, hide any of the hunter from the eye?
bool screen_between(const float p[4], float top, const float eye[3], const float hunter[3]) {
    constexpr float kPast = 45.0f;   // beyond its ends, for his width
    const float dx = p[2] - p[0], dz = p[3] - p[1], len = std::max(1.0f, std::hypot(dx, dz));
    const auto side = [&](const float *q) { return (dx * (q[2] - p[1]) - dz * (q[0] - p[0])) / len; };
    const float a = side(eye), b = side(hunter);
    if (a * b >= 0.0f) return false;
    const float t = a / (a - b), x = eye[0] + (hunter[0] - eye[0]) * t, z = eye[2] + (hunter[2] - eye[2]) * t;
    const float along = (dx * (x - p[0]) + dz * (z - p[1])) / len;
    return along > -kPast && along < len + kPast && eye[1] + (hunter[1] - eye[1]) * t < top;
}

void face_pieces(GuestMemory &m, Record &r, const float eye[3]) {
    // The backs fade in as the player turns the camera from the game's view
    // and out as it comes back; where the game cuts to or from another camera
    // they are there or not at once.
    const TownView view = town_view(eye);
    if (view == TownView::Other) r.shown = 0.0f;
    else if (r.view == TownView::Other) r.shown = view == TownView::Turned ? 1.0f : 0.0f;
    else r.shown = std::clamp(r.shown + (view == TownView::Turned ? fade_step() : -fade_step()), 0.0f, 1.0f);
    r.view = view;
    const auto level = static_cast<std::uint32_t>(std::lround(r.shown * r.shown * (3.0f - 2.0f * r.shown) * 255.0f));
    const auto fade = [](std::uint32_t of, std::uint32_t on[kFadeWords], std::uint32_t off[kFadeWords]) {
        if (of == 0u || of == 255u) return;
        on[0] = 0xDF0000AAu;                           // both factors constant
        on[1] = 0xE0000000u | of * 0x010101u;          // the piece's
        on[2] = 0xE1000000u | (255u - of) * 0x010101u; // what is behind it
        std::copy(std::begin(kGameBlend), std::end(kGameBlend), off);
    };
    std::uint32_t on[kFadeWords] = {}, off[kFadeWords] = {};
    fade(level, on, off);
    if (r.screens.size() != r.pieces.size()) r.screens.assign(r.pieces.size(), 1.0f);
    const auto put = [&m](std::uint32_t at, std::uint32_t v) { if (m.load32(at) != v) m.store32(at, v); };
    int drawn = 0;
    for (std::size_t piece = 0; piece < r.pieces.size(); ++piece) {
        const std::uint32_t mark = r.pieces[piece];
        if (m.load32(mark) == kMarkScreen) {
            float p[5];
            for (std::uint32_t k = 0; k < 5u; ++k) p[k] = std::bit_cast<float>(m.load32(mark + 4u + k * 4u));
            float &shown = r.screens[piece];
            shown = std::clamp(shown + (g_hunter_known && screen_between(p, p[4], eye, g_hunter) ? -fade_step() : fade_step()), 0.0f, 1.0f);
            const auto now = static_cast<std::uint32_t>(std::lround(shown * shown * (3.0f - 2.0f * shown) * 255.0f));
            std::uint32_t with[kFadeWords] = {}, after[kFadeWords] = {};
            fade(now, with, after);
            const std::uint32_t block = mark - kStreamWords * 4u;
            put(block + kPrimWord * 4u, now != 0u ? m.load32(mark + 36u) : 0x04030000u);
            for (std::uint32_t k = 0; k < kFadeWords; ++k) {
                put(block + (kFadeOn + k) * 4u, with[k]);
                put(block + (kFadeOff + k) * 4u, after[k]);
            }
            drawn += now != 0u ? 1 : 0;
            continue;
        }
        const bool back = m.load32(mark) == kMarkTurned;
        bool seen = !back || level != 0u;
        for (std::uint32_t s = 0; s < 2u; ++s) {
            float p[4];
            for (std::uint32_t k = 0; k < 4u; ++k) p[k] = std::bit_cast<float>(m.load32(mark + 4u + s * 16u + k * 4u));
            if (p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f) seen = seen && p[0] * eye[0] + p[1] * eye[1] + p[2] * eye[2] > p[3];
        }
        drawn += seen ? 1 : 0;
        const std::uint32_t block = mark - kStreamWords * 4u;
        put(block + kPrimWord * 4u, seen ? m.load32(mark + 36u) : 0x04030000u);
        if (!back) continue;
        for (std::uint32_t k = 0; k < kFadeWords; ++k) {
            put(block + (kFadeOn + k) * 4u, on[k]);
            put(block + (kFadeOff + k) * 4u, off[k]);
        }
    }
    static const bool log = std::getenv("PSPRECOMP_MHFU_LOG_POS") != nullptr;
    if (log && drawn != r.drawn)
        std::fprintf(stderr, "[map] %s: %d of %zu pieces drawn, eye (%.0f, %.0f, %.0f), %s view, backs shown %.2f\n", r.what, drawn, r.pieces.size(), eye[0], eye[1], eye[2], view == TownView::Game ? "game's" : view == TownView::Turned ? "turned" : "other", r.shown);
    r.drawn = drawn;
}

} // namespace

std::vector<ExtraGroup> map_look_groups(const std::vector<std::uint8_t> &pmo, bool house) {
    std::vector<ExtraGroup> out;
    if (!enabled() || pmo.size() < 0x40u) return out;
    const std::uint32_t size = r32(pmo, 8u);
    if (size == kVillageSize && r16(pmo, 0x1Cu) == kVillageMeshes) {
        village_sky(pmo, out);
        if (house) house_walls(pmo, out);
        else house_backs(pmo, out);
    } else if (size == kHallSize && r16(pmo, 0x1Cu) == kHallMeshes) {
        hall_front(pmo, out);
    }
    return out;
}

void map_look_vblank(psprecomp::Runtime &rt, const float eye[3], const float hunter[3]) {
    if (!enabled()) return;
    g_hunter_known = hunter != nullptr;
    if (g_hunter_known) std::copy_n(hunter, 3, g_hunter);
    GuestMemory &m = rt.memory();
    ++g_vblank;
    if (g_rt == nullptr) {
        g_rt = &rt;
        // A console reset frees mod memory: the game gets its own models back first.
        vcs::lua_console_on_reset([] {
            if (g_rt == nullptr) return;
            GuestMemory &mem = g_rt->memory();
            for (Record &r : g_records) {
                if (r.ours != 0u && mem.load32(r.at) == r.ours) {
                    mem.store32(r.at, r.original);
                    mem.store32(r.at + 4u, r.original_data);
                }
                r.ours = 0;
            }
            g_editor.ours = 0;
            g_walls.clear();
            g_free_later.clear();
        });
    }
    std::erase_if(g_free_later, [](const std::pair<std::uint32_t, unsigned> &f) {
        if (static_cast<int>(g_vblank - f.second) < 0) return false;
        vcs::mod::mod_free(f.first);
        return true;
    });
    for (Record &r : g_records) {
        const bool spring = &r == &g_records[kSpringRecord];
        if (spring && r.ours != 0u && !stage_edit_lane_up() && m.load32(r.at) == r.ours) {   // the lane went
            m.store32(r.at, r.original);
            m.store32(r.at + 4u, r.original_data);
        }
        if (r.ours != 0u) {
            if (m.load32(r.at) == r.ours) {
                if (eye != nullptr) face_pieces(m, r, eye);
                if (eye != nullptr && spring) push_clouds(m, eye);
                continue;
            }
            g_free_later.emplace_back(r.ours, g_vblank + kFreeAfter);  // the stage went
            r.ours = 0;
            if (&r == &g_records[0]) g_walls.clear();
        }
        // The village editor builds its own model, with these groups in it.
        if (&r == &g_records[0] && stage_edit_has_layout()) {
            const std::uint32_t theirs = stage_edit_model();
            if (theirs == 0u || m.load32(r.at) != theirs) {
                if (g_editor.ours != 0u) g_walls.clear();
                g_editor.ours = 0;
                continue;
            }
            if (g_editor.ours != theirs || g_editor_generation != stage_edit_model_generation()) {
                Bytes model(m.load32(theirs + 8u));
                m.copy_out(theirs, model);
                g_editor.ours = theirs;
                g_editor_generation = stage_edit_model_generation();
                g_editor.pieces = find_pieces(model, theirs);
                g_editor.drawn = -1;
                g_editor.screens.clear();
                read_walls(model);
            }
            if (eye != nullptr) face_pieces(m, g_editor, eye);
            continue;
        }
        if (spring && !stage_edit_lane_up()) continue;
        const std::uint32_t p = known_map(m, r.at);
        if (p == 0u || spring != (m.load32(p + 8u) == kSecondSize)) continue;
        const auto started = std::chrono::steady_clock::now();
        Bytes src(m.load32(p + 8u));
        m.copy_out(p, src);
        const std::vector<ExtraGroup> groups = spring ? spring_groups(src) : map_look_groups(src, &r == &g_records[1]);
        const Bytes built = stage_model_with_groups(src, groups);
        const std::uint32_t at = built.empty() ? 0u : vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(built.size()));
        if (at == 0u) {
            static bool said = false;
            if (!said) std::fprintf(stderr, "[map] %s: no model built (%zu bytes)\n", r.what, built.size());
            said = true;
            continue;
        }
        m.copy_in(at, built);
        r.original = p;
        r.original_data = m.load32(r.at + 4u);
        r.ours = at;
        r.pieces = spring ? std::vector<std::uint32_t>{} : find_pieces(built, at);
        if (&r == &g_records[0]) read_walls(built);
        if (spring) {
            read_clouds(built, at);
            std::fprintf(stderr, "[map] the cloud wall: %zu points\n", g_cloud_wall.size());
        }
        r.drawn = -1;
        if (eye != nullptr) face_pieces(m, r, eye);
        m.store32(r.at + 4u, at + r32(built, 0x34u));
        m.store32(r.at, at);
        std::fprintf(stderr, "[map] %s: %zu groups added at 0x%08X (%zu bytes, was 0x%08X), %.1f ms\n", r.what, groups.size(), at, built.size(), p,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    }
}

const std::vector<float> &map_look_walls() { return g_walls; }

} // namespace mhfu
