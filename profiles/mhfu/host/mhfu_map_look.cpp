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
#include "mhfu_canteen.hpp"
#include "mhfu_map_build.hpp"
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
#include <map>
#include <set>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;
using namespace map;

constexpr std::uint32_t kPmoMagic = 0x006F6D70u, kPmoVersion = 0x00302E31u;
constexpr std::uint32_t kVillageSize = 0x45BE0u, kHallSize = 0x3DA60u, kKitchenSize = 0x34400u, kKitchenMeshes = 7u, kFarmSize = 0x28D40u, kFarmMeshes = 9u, kFarmSecondSize = 0x254A0u, kFarmSecondMeshes = 73u;
constexpr std::uint16_t kVillageMeshes = 22u, kHallMeshes = 4u;
constexpr float kPi = 3.14159265f;

bool enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_MAP_LOOK");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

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
    // The roof of both parts is a few texels drawn out to the apex: pale fans
    // with a seam where they meet the clouds. No game camera looks up there; for
    // a turned one a dome stands inside it, in the one blue of the texture's top
    // row, which is what the clouds' upper edge has too. (Deeper overhead it was
    // rings: the picture has too few shades.)
    Group dome(pmo, 0, 0, {}, false, kMarkTurned);
    constexpr int kSides = 24;
    struct Ring { float out, up; bool foot; };   // of the rim's radius, of the apex's height
    static constexpr Ring rings[] = {{0.95f, 0.0f, true}, {0.931f, 0.025f, false}, {0.65f, 0.58f, false}, {0.0f, 0.85f, false}};
    // Its foot (and the ring over it, from there) is lower where the clouds are
    // low, down over the ends of the fans; half see-through, so no line is left.
    // (Not more than half: the game's alpha test would drop it.)
    static constexpr float foot_at[kSides] = {0.14f, 0.15f, 0.165f, 0.18f, 0.18f, 0.18f, 0.18f, 0.18f, 0.18f, 0.165f, 0.15f, 0.14f,
                                              0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f, 0.132f};
    const auto ring_at = [&](int side, const Ring &ring) {
        const float w = 2.0f * kPi * static_cast<float>(side) / kSides;
        const float up = ring.up < 0.1f ? foot_at[side % kSides] + ring.up : ring.up;
        float r = std::min(a[0].radius, b[0].radius);
        for (const auto &[along, centre, limit] : {std::array{std::cos(w), apex.x, scale[0]}, std::array{std::sin(w), apex.z, scale[2]}})
            if (std::fabs(along) > 1e-4f) r = std::min(r, (limit * 0.999f - std::copysign(centre, centre * along)) / std::fabs(along));
        return Group::Corner{{apex.x + r * ring.out * std::cos(w), apex.y * up, apex.z + r * ring.out * std::sin(w)}, 0.25f, 0.0156f,
                             static_cast<std::uint16_t>(ring.foot ? 0x9FFFu : 0xFFFFu)};
    };
    for (int side = 0; side < kSides; ++side)
        for (std::size_t k = 0; k + 1u < std::size(rings); ++k) {
            const Group::Corner a0 = ring_at(side, rings[k]), a1 = ring_at(side + 1, rings[k]), b0 = ring_at(side, rings[k + 1u]), b1 = ring_at(side + 1, rings[k + 1u]);
            dome.triangle({a0, a1, b1});
            if (rings[k + 1u].out > 0.0f) dome.triangle({a0, b1, b0});
        }
    dome.finish(out);
}

// ---- Rooms ----
// A quad as two triangles, its front towards `inside`: a landscape laid so is one
// block (Group's own quads get one for every plane they lie in).
void lay_quad(Group &g, const std::array<Vertex, 4> &q, const Vec &inside) {
    const Vec e{q[2].p.x - q[0].p.x, q[2].p.y - q[0].p.y, q[2].p.z - q[0].p.z}, f{q[3].p.x - q[1].p.x, q[3].p.y - q[1].p.y, q[3].p.z - q[1].p.z};
    const Vec to{inside.x - q[0].p.x, inside.y - q[0].p.y, inside.z - q[0].p.z};
    const bool front = (e.y * f.z - e.z * f.y) * to.x + (e.z * f.x - e.x * f.z) * to.y + (e.x * f.y - e.y * f.x) * to.z >= 0.0f;
    const auto corner = [&](std::size_t k) {
        const auto level = [&](float of) { return std::clamp(std::lround(q[k].light * of * 15.0f), 0l, 15l); };
        return Group::Corner{q[k].p, q[k].u, q[k].v, static_cast<std::uint16_t>(0xF000l | level(g.tint.z) << 8 | level(g.tint.y) << 4 | level(g.tint.x))};
    };
    g.triangle({corner(0), corner(front ? 1 : 2), corner(front ? 2 : 1)});
    g.triangle({corner(0), corner(front ? 2 : 3), corner(front ? 3 : 2)});
}

// The part of a triangle where a corner's axis (0 x, 2 z) is over, or under, a line.
std::vector<std::array<Group::Corner, 3>> clipped(const std::array<Group::Corner, 3> &t, int axis, float line, bool over) {
    const auto side = [&](const Group::Corner &c) { return ((axis == 0 ? c.p.x : c.p.z) - line) * (over ? 1.0f : -1.0f); };
    std::vector<Group::Corner> kept;
    for (std::size_t k = 0; k < 3u; ++k) {
        const Group::Corner &a = t[k], &b = t[(k + 1u) % 3u];
        const float da = side(a), db = side(b);
        if (da >= 0.0f) kept.push_back(a);
        if ((da >= 0.0f) == (db >= 0.0f)) continue;
        const float f = da / (da - db);
        Group::Corner c{{std::lerp(a.p.x, b.p.x, f), std::lerp(a.p.y, b.p.y, f), std::lerp(a.p.z, b.p.z, f)}, std::lerp(a.u, b.u, f), std::lerp(a.v, b.v, f), 0u};
        for (unsigned shift = 0u; shift < 16u; shift += 4u)
            c.colour = static_cast<std::uint16_t>(c.colour | std::lround(std::lerp(static_cast<float>(a.colour >> shift & 15u), static_cast<float>(b.colour >> shift & 15u), f)) << shift);
        kept.push_back(c);
    }
    std::vector<std::array<Group::Corner, 3>> out;
    for (std::size_t k = 2; k < kept.size(); ++k) out.push_back({kept[0], kept[k - 1u], kept[k]});
    return out;
}

// What the hunter's house has outside its door and the windows by the bed: the
// village, where the house stands in it (the owner, 2026-12-29: "looks just snow,
// when outside is the village?"). Room and village are one model, so its pieces
// (meshes 1 to 14, but the house's own) lie here once more, turned so that the
// front door is the room's, and the mountains (mesh 15) go on behind them. The
// game's own view has the windows by the bed in it and stays as it is: what only
// they show is there once the camera is turned.
void village_outside(const Bytes &pmo, const Plane &room, std::vector<ExtraGroup> &out) {
    constexpr int kHouse = 7, kHost = 18;
    constexpr Vec door{10240.0f, -216.0f, 11397.0f}, sill{2730.0f, -24.0f, 1205.0f};
    constexpr float kTurn = 0.184f, kFar = 4200.0f;   // the front looks that much south of east
    const float c = std::cos(kTurn), s = std::sin(kTurn);
    const auto here = [&](float x, float y, float z) {
        const float dx = x - door.x, dz = z - door.z;
        return Vec{sill.x + c * dx + s * dz, sill.y + y - door.y, sill.z - s * dx + c * dz};
    };
    // Where the room is, nothing; nor what neither the door nor the windows can show.
    constexpr float x0 = 1500.0f, x1 = 2728.0f, z0 = 395.0f, z1 = 1780.0f, low = -240.0f;
    std::size_t taken = 0;
    for (int mesh = 1; mesh <= 14; ++mesh) {
        if (mesh == kHouse) continue;
        // (its material, twice; and one, where only the windows by the bed show it)
        std::vector<std::pair<int, Group>> groups;
        for (const ModelTriangle &t : model_triangles(pmo, mesh)) {
            std::array<Group::Corner, 3> k;
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (std::size_t j = 0; j < 3u; ++j) {
                const auto &p = t.corner[j];
                k[j] = {here(p.x, p.y, p.z), p.u, p.v, p.colour};
                const float at[3] = {k[j].p.x, k[j].p.y, k[j].p.z};
                for (std::size_t a = 0; a < 3u; ++a) { lo[a] = std::min(lo[a], at[a]); hi[a] = std::max(hi[a], at[a]); }
            }
            std::vector<std::array<Group::Corner, 3>> parts{k};
            if (hi[0] > x0 && lo[0] < x1 && hi[2] > z0 && lo[2] < z1 && hi[1] > low) {   // in the room: what of it is past its walls
                if (lo[2] < z0 && hi[0] < x1 && lo[1] > 40.0f) continue;   // a tree in the window: not half of it
                parts = clipped(k, 0, x1, true);
                for (const auto &rest : clipped(k, 0, x1, false))
                    for (const auto &part : clipped(rest, 2, z0, false)) parts.push_back(part);
            }
            const bool by_door = hi[0] > x1, by_window = lo[2] < z0;
            if (!by_door && !by_window) continue;
            if (std::hypot((lo[0] + hi[0]) * 0.5f - 2300.0f, (lo[2] + hi[2]) * 0.5f - 900.0f) > kFar) continue;
            const int key = 2 * t.material + (by_door ? 0 : 1);
            auto g = std::find_if(groups.begin(), groups.end(), [&](const auto &have) { return have.first == key; });
            if (g == groups.end()) g = groups.insert(groups.end(), {key, Group(pmo, kHost, t.material, room, false, by_door ? kMark : kMarkTurned)});
            for (const auto &part : parts) g->second.triangle(part);
            ++taken;
        }
        const std::size_t from = out.size();
        for (const auto &[key, g] : groups) g.finish(out);
        for (std::size_t k = from; k < out.size(); ++k) out[k].material_mesh = mesh;
    }
    // The game has mountains (mesh 15) only before the windows, from the west to the north:
    // they go on past their end, mirrored there so that they meet, round to the south-east.
    const std::vector<ModelTriangle> range = model_triangles(pmo, 15);
    constexpr float mid_x = 2100.0f, mid_z = 900.0f;
    const auto angle = [](float x, float z) { return std::atan2(z - mid_z, x - mid_x); };
    float left = 10.0f, right = -10.0f;
    for (const ModelTriangle &t : range)
        for (const auto &p : t.corner) { left = std::min(left, angle(p.x, p.z)); right = std::max(right, angle(p.x, p.z)); }
    const float wide = right - left;
    for (int n = 1; !range.empty() && n <= 2; ++n) {
        Group more(pmo, 15, range.front().material, room);
        more.facing = room;
        for (const ModelTriangle &t : range) {
            std::array<Group::Corner, 3> to;
            for (std::size_t j = 0; j < 3u; ++j) {
                const auto &p = t.corner[j];
                const float r = std::hypot(p.x - mid_x, p.z - mid_z), in = angle(p.x, p.z) - left, a = left + wide * static_cast<float>(n) + (n % 2 != 0 ? wide - in : in);
                to[j] = {{mid_x + r * std::cos(a), p.y, mid_z + r * std::sin(a)}, p.u, p.v, p.colour};
            }
            more.triangle(to);
        }
        more.finish(out);
    }
    std::fprintf(stderr, "[map] outside the hunter's house: %zu triangles of the village, mountains %.0f to %.0f degrees\n", taken, static_cast<double>(left * 180.0f / kPi), static_cast<double>((left + 3.0f * wide) * 180.0f / kPi));
}

// The hunter's house (meshes 18 to 21 of the village model): the wall on the
// side of the game's camera (+x), under the edge of the roof that is there,
// and the two corners beside it. Mesh 18's material 4 is the plaster of the
// room's other walls, 5 its planks. The door on to the earth floor stands open:
// the game painted daylight there. Outside it lies the village.
void house_walls(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    constexpr Plane room{-1.0f, 0.0f, 0.0f, -2700.0f};
    Group plaster(pmo, 18, 4, room), planks(pmo, 18, 5, room);
    const Vec inside{2300.0f, 150.0f, 1100.0f};
    constexpr float x = 2706.0f, z0 = 500.0f, z1 = 1659.0f, foot = -22.0f, eaves = 306.0f, under = -70.0f;   // under: the floor of the window side lies lower at the wall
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
    constexpr float door0 = 1119.0f, door1 = 1291.0f, lintel = 214.0f;
    auto panel = [&](float a, float b, float low, int rows) {  // a little of the daylight beside the door
        wall(plaster, {x, a, x, b, level(low), level(eaves), 171.0f, 306.0f, 295.0f, [=](float t, float y) {
            const float z = std::lerp(a, b, t), away = std::hypot(std::max({0.0f, door0 - z, z - door1}), std::max(0.0f, y - lintel));
            return dim((z - z0) / (z1 - z0), y) + 0.10f * std::exp(-away / 90.0f);
        }, 110.0f, rows}, inside);
    };
    panel(z0, door0, under, 3);
    panel(door0, door1, lintel, 1);
    panel(door1, z1, under, 3);
    // The gable: rows of planks, split where the roof's edge bends, and on behind
    // the roof: looking up from close by one saw the sky over their edge.
    for (int k = 0; k < 6; ++k) {
        const float a = std::max(z0, roof[k][0]), b = std::min(z1, roof[k + 1][0]);
        if (a >= b) continue;
        wall(planks, {x, a, x, b, level(eaves), [=](float t) { return roof_at(std::lerp(a, b, t)) + 140.0f; }, 140.0f, 148.0f, 850.0f,
                      [=](float t, float y) { return dim((std::lerp(a, b, t) - z0) / (z1 - z0), y); }, 115.0f, 2}, inside);
    }
    // The corners: beside the door side, and the end of the window side.
    wall(plaster, {2249.0f, z1 + 2.0f, x, z1, level(under), level(490.0f), 171.0f, 306.0f, 295.0f, [dim](float t, float y) { return 0.8f * std::min(1.0f, 0.35f + 2.0f * t) * dim(0.3f + 0.6f * t, y); }, 75.0f, 3}, inside);
    // A post where it meets the game's own wall, which is darker and stands a little back.
    beam(planks, {2249.0f, foot, z1 - 4.0f}, {2249.0f, 372.0f, z1 - 4.0f}, 34.0f, 0.26f, inside, true, 140.0f, 148.0f);
    wall(plaster, {2636.0f, z0, x, z0, level(under), level(375.0f), 171.0f, 306.0f, 295.0f, [dim](float, float y) { return 0.7f * dim(0.2f, y); }, 130.0f, 3}, inside);
    // Two slits where the sky shone in (2026-12-28): that end's return, back to
    // the recess, and behind the pillar by the item box.
    wall(plaster, {2637.0f, z0 + 1.0f, 2637.0f, 440.0f, level(under), level(375.0f), 171.0f, 306.0f, 295.0f, [dim](float, float y) { return 0.4f * dim(0.2f, y); }, 130.0f, 3}, inside);
    wall(plaster, {1676.0f, 1466.0f, 1762.0f, 1420.0f, level(under), level(240.0f), 171.0f, 306.0f, 295.0f, [](float, float) { return 0.10f; }, 130.0f, 2}, inside);
    // Beams and posts, and the door on the earth floor: open outward, on to the snow.
    constexpr float in = x - 4.0f;
    const float wood = 0.45f;
    beam(planks, {in, eaves, z0}, {in, eaves, z1}, 34.0f, wood, inside, false, 140.0f, 148.0f);
    for (const auto &[a, b] : {std::array{z0, door0}, std::array{door1, z1}}) beam(planks, {in, foot + 12.0f, a}, {in, foot + 12.0f, b}, 26.0f, wood * 0.8f, inside, false, 140.0f, 148.0f);
    for (const float z : {z0 + 14.0f, 800.0f, 1105.0f, 1305.0f, z1 - 14.0f})
        beam(planks, {in - 1.0f, foot, z}, {in - 1.0f, eaves + 12.0f, z}, 28.0f, wood, inside, false, 140.0f, 148.0f);
    beam(planks, {in - 1.0f, 226.0f, 1105.0f}, {in - 1.0f, 226.0f, 1305.0f}, 24.0f, wood, inside, false, 140.0f, 148.0f);
    // The earth floor ends a little before the wall: a dark strip under that gap.
    planks.quad({Vertex{{2670.0f, foot - 5.0f, 1000.0f}, 0.0f, 0.0f, 0.12f}, Vertex{{2670.0f, foot - 5.0f, z1}, 0.0f, 1.5f, 0.12f}, Vertex{{x + 1.0f, foot - 5.0f, z1}, 0.25f, 1.5f, 0.12f}, Vertex{{x + 1.0f, foot - 5.0f, 1000.0f}, 0.25f, 0.0f, 0.12f}}, inside);
    {
        const Vec yard{x + 90.0f, 100.0f, (door0 + door1) * 0.5f};
        constexpr float sill = x + 24.0f, open_x = sill + 168.0f, open_z = door1 + 26.0f;   // how thick the wall is; where the door's far edge stands
        const auto day = [](float t, float) { return 0.55f + 0.35f * t; };
        for (const float z : {door0, door1}) wall(planks, {x - 4.0f, z, sill, z, level(foot), level(lintel), 140.0f, 148.0f, lintel, day, 90.0f, 1}, yard);
        planks.quad({Vertex{{x - 4.0f, lintel, door0}, 0.0f, 0.0f, 0.4f}, Vertex{{x - 4.0f, lintel, door1}, 0.0f, 1.16f, 0.4f}, Vertex{{sill, lintel, door1}, 0.2f, 1.16f, 0.6f}, Vertex{{sill, lintel, door0}, 0.2f, 0.0f, 0.6f}}, yard);
        planks.quad({Vertex{{x - 6.0f, foot + 3.0f, door0}, 0.0f, 0.0f, 0.6f}, Vertex{{x - 6.0f, foot + 3.0f, door1}, 0.0f, 1.16f, 0.6f}, Vertex{{sill, foot + 3.0f, door1}, 0.2f, 1.16f, 0.9f}, Vertex{{sill, foot + 3.0f, door0}, 0.2f, 0.0f, 0.9f}}, yard);
        planks.quad({Vertex{{x - 6.0f, foot - 14.0f, door0}, 0.0f, 0.0f, 0.35f}, Vertex{{x - 6.0f, foot - 14.0f, door1}, 0.0f, 1.16f, 0.35f}, Vertex{{x - 6.0f, foot + 3.0f, door1}, 0.12f, 1.16f, 0.5f}, Vertex{{x - 6.0f, foot + 3.0f, door0}, 0.12f, 0.0f, 0.5f}}, inside);
        wall(planks, {sill, door1, open_x, open_z, level(foot + 4.0f), level(lintel - 2.0f), 140.0f, 148.0f, lintel, day, 90.0f, 2}, yard);
        for (const float y : {60.0f, 160.0f}) beam(planks, {sill + 3.0f, y, door1 - 2.0f}, {open_x - 4.0f, y, open_z - 3.0f}, 16.0f, 0.5f, yard, true, 140.0f, 148.0f);
    }
    {   // A plank before the sill: the ground outside does not reach it everywhere.
        const Vec above{x + 60.0f, 200.0f, 1205.0f};
        constexpr float top = foot + 2.5f, near_x = x + 22.0f, far_x = x + 72.0f, a = 1108.0f, b = 1350.0f;
        planks.quad({Vertex{{near_x, top, a}, 0.0f, 0.0f, 0.7f}, Vertex{{near_x, top, b}, 0.0f, 1.6f, 0.7f}, Vertex{{far_x, top, b}, 0.34f, 1.6f, 0.8f}, Vertex{{far_x, top, a}, 0.34f, 0.0f, 0.8f}}, above);
    }
    // A dark shell close behind it all. The game's roof and walls do not quite meet
    // (a slit along the ridge beam, hairlines between the roof's pieces), and over
    // the cloths of the way to the Kitchen there was sky: found by casting rays from
    // forty places in the room (2026-12-29).
    {
        Group shell(pmo, 18, 5, room);
        constexpr float west = 1470.0f, east = x + 2.0f, floor = -78.0f, dark = 0.05f;
        static constexpr float over[][2] = {{470, 345}, {591, 405}, {700, 460}, {801, 515}, {900, 672}, {1026, 876}, {1150, 726}, {1335, 516}, {1562, 406}, {1700, 368}, {1764, 350}};
        const auto dim_quad = [&](const Vec &a, const Vec &b, const Vec &c, const Vec &d) { shell.quad({Vertex{a, 0, 0, dark}, Vertex{b, 1, 0, dark}, Vertex{c, 1, 1, dark}, Vertex{d, 0, 1, dark}}, inside); };
        for (std::size_t k = 0; k + 1u < std::size(over); ++k) {
            const float za = over[k][0], zb = over[k + 1u][0], ya = over[k][1], yb = over[k + 1u][1];
            dim_quad({west, ya, za}, {east, ya, za}, {east, yb, zb}, {west, yb, zb});
            dim_quad({west, floor, za}, {west, floor, zb}, {west, yb, zb}, {west, ya, za});
        }
        dim_quad({west, floor, 1764.0f}, {east, floor, 1764.0f}, {east, 350.0f, 1764.0f}, {west, 350.0f, 1764.0f});
        dim_quad({west, floor, 470.0f}, {east, floor, 470.0f}, {east, floor, 1764.0f}, {west, floor, 1764.0f});
        shell.finish(out);
    }
    village_outside(pmo, room, out);
    // The room's own things once more, on the bare wall: its hide between two posts,
    // and a shelf with the jug, a bowl and books from the dresser.
    struct Kept { int mesh; std::uint8_t material; Vec lo, hi; };
    const auto lay = [&](const Kept &from, const std::function<Vec(const Vec &)> &to, float light) {
        Group g(pmo, from.mesh, from.material, room);
        g.colour = [light](const Vec &) { return Vec{light, light, light}; };
        for (const ModelTriangle &t : model_triangles(pmo, from.mesh)) {
            if (t.material != from.material) continue;
            std::array<Group::Corner, 3> c;
            bool all = true;
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto &p = t.corner[k];
                all = all && p.x > from.lo.x && p.x < from.hi.x && p.y > from.lo.y && p.y < from.hi.y && p.z > from.lo.z && p.z < from.hi.z;
                c[k] = {to({p.x, p.y, p.z}), p.u, p.v, p.colour};
            }
            if (all) g.triangle(c);
        }
        g.finish(out);
    };
    lay({20, 1, {1900, -5, 680}, {2350, 5, 1100}}, [](const Vec &p) { return Vec{2697.0f, 152.0f + (p.x - 2127.0f) * 0.52f, 952.0f + (p.z - 892.0f) * 0.58f}; }, 0.62f);
    constexpr float shelf = 190.0f;
    planks.quad({Vertex{{in, shelf, 560.0f}, 0.0f, 0.0f, 0.3f}, Vertex{{in, shelf, 752.0f}, 0.0f, 1.3f, 0.3f}, Vertex{{in - 58.0f, shelf, 752.0f}, 0.4f, 1.3f, 0.42f}, Vertex{{in - 58.0f, shelf, 560.0f}, 0.4f, 0.0f, 0.42f}}, {2500.0f, 400.0f, 656.0f});
    planks.quad({Vertex{{in, shelf - 8.0f, 560.0f}, 0.0f, 0.0f, 0.1f}, Vertex{{in, shelf - 8.0f, 752.0f}, 0.0f, 1.3f, 0.1f}, Vertex{{in - 58.0f, shelf - 8.0f, 752.0f}, 0.4f, 1.3f, 0.16f}, Vertex{{in - 58.0f, shelf - 8.0f, 560.0f}, 0.4f, 0.0f, 0.16f}}, {2500.0f, 0.0f, 656.0f});
    beam(planks, {in - 58.0f, shelf - 4.0f, 560.0f}, {in - 58.0f, shelf - 4.0f, 752.0f}, 9.0f, 0.5f, inside, false, 140.0f, 148.0f);
    // Its ends, and two brackets under it that run out from the wall.
    Group small(pmo, 18, 5, room);
    small.facing = room;
    for (const auto &[z, out_z] : {std::array{560.0f, 0.0f}, std::array{752.0f, 1300.0f}})
        lay_quad(small, {Vertex{{in, shelf - 8.5f, z}, 0.0f, 0.0f, 0.3f}, Vertex{{in - 58.0f, shelf - 8.5f, z}, 0.0f, 0.4f, 0.4f}, Vertex{{in - 58.0f, shelf + 0.5f, z}, 0.06f, 0.4f, 0.45f}, Vertex{{in, shelf + 0.5f, z}, 0.06f, 0.0f, 0.35f}}, {in - 29.0f, shelf, out_z});
    for (const float z : {585.0f, 727.0f}) {
        constexpr float low = shelf - 56.0f, top = shelf - 8.0f, half = 6.0f;
        for (const float s : {-half, half})
            lay_quad(small, {Vertex{{in, low, z + s}, 0.0f, 0.0f, 0.2f}, Vertex{{in - 10.0f, low, z + s}, 0.07f, 0.0f, 0.24f}, Vertex{{in - 46.0f, top, z + s}, 0.33f, 0.32f, 0.3f}, Vertex{{in, top, z + s}, 0.0f, 0.32f, 0.2f}}, {in - 20.0f, shelf, z + 100.0f * s});
        lay_quad(small, {Vertex{{in - 10.0f, low, z - half}, 0.0f, 0.0f, 0.4f}, Vertex{{in - 10.0f, low, z + half}, 0.09f, 0.0f, 0.4f}, Vertex{{in - 46.0f, top, z + half}, 0.09f, 0.4f, 0.3f}, Vertex{{in - 46.0f, top, z - half}, 0.0f, 0.4f, 0.3f}}, inside);
    }
    small.finish(out);
    const auto stand_on = [&](const Kept &from, float z) {
        lay(from, [&](const Vec &p) { return Vec{in - 29.0f + p.x - (from.lo.x + from.hi.x) * 0.5f, shelf + p.y - from.lo.y - 1.0f, z + p.z - (from.lo.z + from.hi.z) * 0.5f}; }, 0.8f);
    };
    stand_on({19, 0, {2186, 43, 1502}, {2225, 105, 1556}}, 720.0f);
    stand_on({19, 0, {1840, 35, 1129}, {1911, 89, 1206}}, 648.0f);
    stand_on({19, 0, {1829, 54, 817}, {1878, 92, 876}}, 588.0f);
    plaster.finish(out);
    planks.finish(out);
}

// The Felyne Kitchen: the front (+z), where the game's camera stands. The
// hunter's house lies behind it (one comes in there through a passage with two
// blue cloths before it), so it has no windows (it had two; the owner,
// 2026-12-29): planks under the edge of the roof, the end of that passage with
// the same cloths, and shelves; and the roof, the sills and the awnings of the
// side windows on to it. In mesh 2:
// material 3 is the room's planks (they run along u), 0 its timber (a strip of
// the texture), 1 and 2 the roof from below. The sky (mesh 0) is a ring with one
// side left out, behind this wall; and some of the food that hangs about hangs
// here too (mesh 5).
void kitchen_front(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    constexpr float z = 6291.0f, foot = -4.0f, plate = 338.0f;
    constexpr Plane room{0.0f, 0.0f, -1.0f, -z};
    Group planks(pmo, 2, 3, room), timber(pmo, 2, 0, room), low_roof(pmo, 2, 1, room), high_roof(pmo, 2, 2, room);
    const Vec inside{4950.0f, 150.0f, 5700.0f};
    constexpr float door0 = 4785.0f, door1 = 4955.0f, lintel = 222.0f, passage = 190.0f;
    // The game's own edges (x, y, z), and where they meet the wall (x, y).
    struct Edge { float x, y, z, to_x, to_y, v, light; };
    static constexpr Edge roof[] = {{4260, 351, 6099, 4180, 345, 0.98f, 0.04f}, {4460, 442, 6179, 4434, 445, 0.50f, 0.04f}, {4778, 560, 6195, 4776, 563, 0.02f, 0.02f},
                                    {4895, 695, 6195, 4895, 695, 0.50f, 0.02f}, {5015, 897, 6195, 5015, 897, 0.02f, 0.02f}, {5138, 695, 6195, 5138, 695, 0.50f, 0.02f},
                                    {5240, 541, 6192, 5240, 541, 0.98f, 0.04f}, {5423, 430, 6192, 5430, 430, 0.50f, 0.20f}, {5641, 376, 6192, 5649, 375, 0.98f, 0.20f}};
    static constexpr Edge left[] = {{4260, 351, 6099, 4180, 345, 1.26f, 0.14f}, {4167, 236, 6099, 4095, 247, 0.28f, 0.14f}, {4102, 174, 6089, 4028, 185, 0.57f, 0.35f}, {4037, 115, 6078, 3965, 127, 1.12f, 0.8f}};
    static constexpr Edge right[] = {{5626, 380, 6208, 5640, 379, 1.11f, 0.2f}, {5793, 305, 6208, 5798, 305, 0.27f, 0.2f}, {5873, 273, 6208, 5880, 273, 0.58f, 0.3f}, {5953, 256, 6208, 5958, 256, 1.15f, 0.85f}};
    auto carry = [&](Group &g, const Edge &a, const Edge &b, float va, float vb) {  // from a little over the game's own, so no gap shows
        g.quad({Vertex{{a.x, a.y + 4.0f, a.z - 24.0f}, 0.0f, va, a.light}, Vertex{{b.x, b.y + 4.0f, b.z - 24.0f}, 0.0f, vb, b.light},
                Vertex{{b.to_x, b.to_y, z}, 0.45f, vb, b.light}, Vertex{{a.to_x, a.to_y, z}, 0.45f, va, a.light}}, inside);
    };
    for (int k = 0; k < 8; ++k) carry(k < 2 || k > 5 ? low_roof : high_roof, roof[k], roof[k + 1], k == 2 ? 0.98f : k == 6 ? 0.02f : roof[k].v, roof[k + 1].v);
    for (int k = 0; k < 3; ++k) {
        carry(planks, left[k], left[k + 1], k == 1 ? 0.02f : left[k].v, left[k + 1].v);
        carry(planks, right[k], right[k + 1], k == 1 ? 0.01f : right[k].v, right[k + 1].v);
    }
    // The wall's outline, from awning to awning.
    std::vector<std::array<float, 2>> top;
    for (int k = 3; k > 0; --k) top.push_back({left[k].to_x, left[k].to_y});
    for (const Edge &e : roof) top.push_back({e.to_x, e.to_y});
    for (int k = 1; k < 4; ++k) top.push_back({right[k].to_x, right[k].to_y});
    auto dim = [](float x, float y) {  // light of the side windows and the hearth; dark under the roof
        const float side = std::exp(-std::max(0.0f, std::min(x - 4260.0f, 5650.0f - x)) / 150.0f);
        const float up = y < 80.0f ? 0.65f + 0.35f * std::max(0.0f, y) / 80.0f : std::max(0.12f, 1.0f - std::max(0.0f, y - 180.0f) / 330.0f);
        return (0.38f + 0.12f * side) * up;
    };
    auto panel = [&](float x0, float x1, float y0, const std::function<float(float)> &y1, float most) {
        const int n = std::max(1, static_cast<int>(std::ceil((x1 - x0) / 110.0f)));
        const int rows = std::max(1, static_cast<int>(std::ceil((most - y0) / 110.0f)));
        auto at = [&](float x, float h) {
            const float y = std::lerp(y0, y1(x), h);
            return Vertex{{x, y, z}, (x - 3900.0f) / 300.0f, (1000.0f - y) / 125.0f, dim(x, y)};
        };
        for (int k = 0; k < n; ++k)
            for (int r = 0; r < rows; ++r) {
                const float a = std::lerp(x0, x1, static_cast<float>(k) / n), b = std::lerp(x0, x1, static_cast<float>(k + 1) / n);
                const float c = static_cast<float>(r) / rows, d = static_cast<float>(r + 1) / rows;
                planks.quad({at(a, c), at(b, c), at(b, d), at(a, d)}, inside);
            }
    };
    // Up to the plate with the doorway, and the gable over it.
    panel(4260.0f, door0, foot, level(plate), plate);
    panel(door0, door1, lintel, level(plate), plate);
    panel(door1, 5640.0f, foot, level(plate), plate);
    for (std::size_t k = 0; k + 1 < top.size(); ++k) {
        const auto p = top[k], q = top[k + 1];
        // A little way up behind the roof, so no gap shows.
        auto under = [=](float x) { return 12.0f + std::lerp(p[1], q[1], (x - p[0]) / (q[0] - p[0])); };
        const float most = std::max(p[1], q[1]);
        if (q[0] <= 4260.0f || p[0] >= 5640.0f) panel(p[0], q[0], foot, under, most);
        else {
            if (p[0] < 4260.0f) panel(p[0], 4260.0f, foot, under, most);
            if (q[0] > 5640.0f) panel(5640.0f, q[0], foot, under, most);
            panel(std::max(p[0], 4260.0f), std::min(q[0], 5640.0f), plate, under, most);
        }
    }
    // The passage to the house: into the dark, as its other end is.
    {
        const Vec middle{(door0 + door1) * 0.5f, 111.0f, z + 20.0f};
        for (int k = 0; k < 2; ++k) {
            const float a = z + passage * 0.5f * static_cast<float>(k), b = a + passage * 0.5f, la = k == 0 ? 0.24f : 0.07f, lb = k == 0 ? 0.07f : 0.0f;
            auto at = [&](float x, float y, bool far, float u, float v) { return Vertex{{x, y, far ? b : a}, u, v, far ? lb : la}; };
            for (const float x : {door0, door1})
                for (int r = 0; r < 2; ++r) {
                    const float y0 = 111.0f * static_cast<float>(r), y1 = y0 + 111.0f;
                    planks.quad({at(x, y0, false, 0.0f, 1.0f), at(x, y0, true, 0.32f, 1.0f), at(x, y1, true, 0.32f, 0.11f), at(x, y1, false, 0.0f, 0.11f)}, middle);
                }
            for (const float y : {1.0f, lintel})
                planks.quad({at(door0, y, false, 0.0f, 0.0f), at(door1, y, false, 0.57f, 0.0f), at(door1, y, true, 0.57f, 0.76f), at(door0, y, true, 0.0f, 0.76f)}, middle);
        }
        auto end = [&](float x, float y) { return Vertex{{x, y, z + passage - 1.0f}, 0.1f, 0.1f, 0.0f}; };
        planks.quad({end(door0, 0.0f), end(door1, 0.0f), end(door1, lintel), end(door0, lintel)}, middle);
    }
    // Timber along the wall and up it, a strip of the texture for every 172 units.
    auto strip = [&](float x0, float y0, float x1, float y1, float width, float light, float in) {
        const bool up = std::fabs(y1 - y0) > std::fabs(x1 - x0);
        const float length = std::hypot(x1 - x0, y1 - y0);
        const int n = std::max(1, static_cast<int>(std::ceil(length / 172.0f)));
        for (int k = 0; k < n; ++k) {
            auto at = [&](float t, float s, float v) {
                const float x = std::lerp(x0, x1, t) + (up ? s * width * 0.5f : 0.0f), y = std::lerp(y0, y1, t) + (up ? 0.0f : s * width * 0.5f);
                return Vertex{{x, y, z - in}, s < 0.0f ? 0.09f : 0.25f, v, light * (s < 0.0f ? 0.7f : 1.0f)};
            };
            const float a = static_cast<float>(k) / n, b = static_cast<float>(k + 1) / n;
            timber.quad({at(a, -1.0f, 0.66f), at(b, -1.0f, 0.97f), at(b, 1.0f, 0.97f), at(a, 1.0f, 0.66f)}, inside);
        }
    };
    strip(4180.0f, plate, 5649.0f, plate, 40.0f, 0.30f, 4.0f);
    for (const float x : {4275.0f, 4725.0f, 5015.0f, 5632.0f}) strip(x, foot, x, x == 5015.0f ? 880.0f : plate, 44.0f, 0.38f, 6.0f);
    // A shelf to either side: two of the back wall's, with all that stands on them, turned round.
    struct Shelf { float x0, x1, x; };   // where it is on the back wall, and its middle here
    static constexpr Shelf shelves[] = {{4650.0f, 4944.0f, 4550.0f}, {4999.0f, 5294.0f, 5240.0f}};
    struct Part { int mesh; std::uint8_t material; };
    static constexpr Part kept[] = {{3, 9}, {4, 0}, {4, 1}, {4, 4}, {4, 5}, {4, 6}, {5, 4}, {5, 12}, {5, 14}};
    constexpr float back = 4526.0f, deep = 103.0f;
    // (An eye right at the wall, where the player's camera can stand, would be among the jars: not drawn from there.)
    static constexpr Plane before{0.0f, 0.0f, -1.0f, -(z - deep - 30.0f)};
    for (const Part &p : kept) {
        Group g(pmo, p.mesh, p.material, room);
        g.facing = before;
        for (const ModelTriangle &t : model_triangles(pmo, p.mesh)) {
            if (t.material != p.material) continue;
            for (const Shelf &s : shelves) {
                std::array<Group::Corner, 3> c;
                bool in = true;
                for (std::size_t k = 0; k < 3u; ++k) {
                    const auto &q = t.corner[k];
                    in = in && q.x > s.x0 && q.x < s.x1 && q.y > 95.0f && q.y < 312.0f && q.z > back - 2.0f && q.z < back + 122.0f;
                    c[k] = {Vec{s.x - (q.x - (s.x0 + s.x1) * 0.5f), q.y, z - 1.0f - (q.z - back)}, q.u, q.v, q.colour};
                }
                if (in) g.triangle(c);
            }
        }
        g.finish(out);
    }
    Group ends(pmo, 2, 3, room);
    ends.facing = before;
    for (const Shelf &s : shelves)
        for (const float side : {-1.0f, 1.0f}) {
            const float x = s.x + side * ((s.x1 - s.x0) * 0.5f - 2.0f);
            auto at = [&](float y, float zz, unsigned light) { return Group::Corner{{x, y, zz}, (y - 92.0f) / 300.0f, (z - zz) / 125.0f, static_cast<std::uint16_t>(0xF000u | light * 0x111u)}; };
            const Group::Corner a = at(92.0f, z, 3u), b = at(92.0f, z - deep, 5u), c = at(307.0f, z - deep, 4u), d = at(307.0f, z, 2u);
            for (const auto &t : {std::array{a, b, c}, std::array{a, c, d}, std::array{c, b, a}, std::array{d, c, a}}) ends.triangle(t);   // (seen from both sides)
        }
    ends.finish(out);
    for (const float x : {door0, door1}) strip(x, foot, x, lintel, 26.0f, 0.46f, 5.0f);
    strip(door0 - 13.0f, lintel, door1 + 13.0f, lintel, 28.0f, 0.46f, 6.0f);
    strip(door0, 206.0f, door1, 206.0f, 10.0f, 0.5f, 12.0f);
    // The passage's two cloths: the half with the mark of the one the room has by its way in, twice.
    {
        Group cloth(pmo, 5, 1, room);
        cloth.facing = {0.0f, 0.0f, -1.0f, -z};
        for (const ModelTriangle &t : model_triangles(pmo, 5)) {
            if (t.material != 1 || !std::all_of(std::begin(t.corner), std::end(t.corner), [](const auto &q) { return q.x > 4465.0f && q.x < 4545.0f && q.y > 295.0f && q.z > 5880.0f; })) continue;
            for (const float from : {door0 + 3.0f, door1 - 83.0f}) {
                std::array<Group::Corner, 3> c;
                for (std::size_t k = 0; k < 3u; ++k) {
                    const auto &q = t.corner[k];
                    const float along = std::clamp(((q.x - 4474.0f) * 0.857f - (q.z - 5928.0f) * 0.515f) / 71.0f, 0.0f, 1.0f), down = (403.0f - q.y) / 103.0f;
                    c[k] = {Vec{from + 80.0f * (1.0f - along), 206.0f - 92.0f * down, z - 13.0f - 5.0f * down * (0.5f - along)}, 0.59f + (q.u - 0.59f) * 0.86f, q.v, 0xF999u};   // short of the slit in the cloth
                }
                cloth.triangle(c);
            }
        }
        cloth.finish(out);
    }
    // The low walls under the side windows, and their sills.
    auto low_wall = [&](float x0, float z0, float x1, float sill0, float sill1, float light) {
        auto at = [&](float x, float y, float zz, float u, float v, float l) { return Vertex{{x, y, zz}, u, v, l}; };
        planks.quad({at(x0, 0.0f, z0, 0.0f, 1.0f, light * 0.5f), at(x1, 0.0f, z, 0.45f, 1.0f, light * 0.5f), at(x1, 74.0f, z, 0.45f, 0.14f, light), at(x0, 74.0f, z0, 0.0f, 0.14f, light)}, inside);
        planks.quad({at(x0, 75.0f, z0, 0.0f, 0.14f, light), at(x1, 75.0f, z, 0.45f, 0.14f, light), at(x1 + sill1 - sill0, 76.0f, z, 0.45f, 0.0f, 0.85f), at(x0 + sill1 - sill0, 76.0f, z0, 0.0f, 0.0f, 0.85f)}, {inside.x, 400.0f, inside.z});
    };
    low_wall(4297.0f, 6150.0f, 4287.0f, 27.0f, 0.0f, 0.30f);
    low_wall(5620.0f, 6206.0f, 5620.0f, 0.0f, 34.0f, 0.36f);
    for (const Group *g : {&planks, &timber, &low_roof, &high_roof}) g->finish(out);
    Group sky(pmo, 0, 0, room);
    for (int k = 0; k < 2; ++k) {
        auto at = [&](float t, float y, float v) { return Vertex{{std::lerp(60946.0f, -46893.0f, t), y, std::lerp(50138.0f, 43864.0f, t)}, t * 2.0f, v, 1.0f}; };
        const float a = 0.5f * static_cast<float>(k), b = a + 0.5f;
        sky.quad({at(a, -19584.0f, 0.99f), at(b, -19584.0f, 0.99f), at(b, 7534.0f, 0.01f), at(a, 7534.0f, 0.01f)}, inside);
    }
    sky.finish(out);
    // From the left wall (+x) to this one, a quarter turn.
    struct Hung { std::uint8_t material; float x0, x1, z0, z1, x, dy; };
    static constexpr Hung hung[] = {{18, 4525, 4552, 5780, 5830, 4725, 50}, {18, 4525, 4552, 5780, 5830, 5015, 50},
                                    {16, 4475, 4525, 5590, 5670, 4340, 12}, {16, 4530, 4575, 5715, 5780, 5505, 58}};
    const std::vector<ModelTriangle> food = model_triangles(pmo, 5);
    for (const Hung &h : hung) {
        Group g(pmo, 5, h.material, room);
        g.facing = {0.0f, 0.0f, -1.0f, -z};
        const float xc = (h.x0 + h.x1) * 0.5f, zc = (h.z0 + h.z1) * 0.5f, back = (h.x1 - h.x0) * 0.5f + 6.0f;
        for (const ModelTriangle &t : food) {
            if (t.material != h.material) continue;
            std::array<Group::Corner, 3> c;
            bool in = true;
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto &p = t.corner[k];
                in = in && p.x > h.x0 && p.x < h.x1 && p.z > h.z0 && p.z < h.z1;
                c[k] = {Vec{h.x + p.z - zc, p.y + h.dy, z - back + xc - p.x}, p.u, p.v, p.colour};
            }
            if (in) g.triangle(c);
        }
        g.finish(out);
    }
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
    std::vector<std::array<float, 4>> round{};   // the middle and radius of each piece (piece_bounds)
    std::vector<float> screens{};  // of each piece that is a screen fence
    TownView view = TownView::Other;
};

// ---- The clouds round the village ----
// The game's second model has a ring of cloud (mesh 1) that turns about world
// (6017, 0, -15508). Its wall is ten flat panels: 31047 out in their middles,
// 32645 at the corners (29530 was a first reckoning, kept as room), and one end of the lane's springs is 31600 out: the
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

// ---- Things that hang in the air ----
// The two sheets of papers on the Guild Hall's quest board stand 25 units
// before it (z 4610; the board is at 4584.6). From the game's own camera,
// straight in front, that does not show; from the side they float (the owner,
// 2026-12-24). They go back against the board as the camera turns, in step
// with the fading, and forward again with it: the game's view stays its own.
struct Nudge { int mesh; std::uint8_t material; Vec lo, hi, by; };
constexpr Nudge kHallNudges[] = {
    {2, 12, {4385, 70, 4605}, {4680, 195, 4615}, {0, 0, -24.0f}},
    // The papers on two posts are flat and wider than the posts: their edges, in to the posts'.
    {2, 12, {4720, 70, 4595}, {4735, 160, 4606}, {5.0f, 0, 0}}, {2, 12, {4760, 70, 4595}, {4772, 160, 4606}, {-6.0f, 0, 0}},
    {2, 12, {5050, 115, 4595}, {5064, 215, 4607}, {6.0f, 0, 0}}};
struct NudgePoint { std::uint32_t at; std::int16_t from, by; };   // one number of one corner
std::vector<NudgePoint> g_nudged;
float g_nudge = 0.0f;
// Each of a mesh's own corners (12 bytes, s16 positions): of(material, where it is in the model).
template <typename Of>
void each_corner(const Bytes &model, int mesh_number, const Of &of) {
    const std::uint32_t groups = r32(model, 0x24u), data = r32(model, 0x34u);
    const std::uint32_t mesh = r32(model, 0x20u) + static_cast<std::uint32_t>(mesh_number) * 24u;
    for (std::uint32_t g = 0; g < r16(model, mesh + 20u); ++g) {
        const std::uint32_t head = groups + (r16(model, mesh + 22u) + g) * 16u, base = data + r32(model, head + 4u);
        if (head >= model.size()) continue;
        std::uint32_t vertices = 0, indices = 0, wide = 0;
        bool plain = false;
        for (std::uint32_t p = base; p + 4u <= model.size(); p += 4u) {
            const std::uint32_t w = r32(model, p), arg = w & 0xFFFFFFu;
            if (w >> 24u == 0x0Bu) break;
            if (w >> 24u == 1u) vertices = arg;
            if (w >> 24u == 2u) indices = arg;
            if (w >> 24u == 0x12u) { plain = (arg & ~0x1800u) == 0x11Au; wide = arg >> 11u & 3u; }
            if (w >> 24u != 4u || !plain) continue;
            for (std::uint32_t k = 0; k < (arg & 0xFFFFu); ++k, indices += wide) {
                const std::uint32_t v = base + vertices + (wide == 2u ? r16(model, base + indices) : wide == 1u && base + indices < model.size() ? model[base + indices] : k) * 12u;
                if (v + 12u <= model.size()) of(model[head], v);
            }
        }
    }
}
// The hall's own corners in the old way out: no daylight there now that a room is behind it.
int shade_old_entrance(Bytes &model) {
    std::map<std::uint32_t, std::uint16_t> to;   // corners are shared: each once
    const float size[3] = {rf(model, 0x10u), rf(model, 0x14u), rf(model, 0x18u)};
    for (int mesh = 1; mesh < kHallMeshes; ++mesh)
        each_corner(model, mesh, [&](std::uint8_t, std::uint32_t v) {
            float at[3];
            for (std::uint32_t j = 0; j < 3u; ++j) at[j] = static_cast<float>(static_cast<std::int16_t>(r16(model, v + 6u + 2u * j))) / 32768.0f * size[j];
            const std::uint16_t was = r16(model, v + 4u), now = canteen_shade(at, was);
            if (now != was) to[v + 4u] = now;
        });
    for (const auto &[v, colour] : to) {
        model[v] = static_cast<std::uint8_t>(colour & 0xFFu);
        model[v + 1u] = static_cast<std::uint8_t>(colour >> 8u);
    }
    return static_cast<int>(to.size());
}
// The hall's second model has its lights: a white sheet over the floor of the old way out (mesh 0, its
// other half is a window's). With a room behind it that has no light to come from: it is black there,
// and what is black adds nothing. The game draws it from its copy in video memory, which the record's
// second word points to; what is changed in the model alone does not show.
void clear_entrance_light(GuestMemory &m) {
    constexpr std::uint32_t kLights = 0x09D63C60u, kSize = 0x3750u;
    static std::uint32_t corner = 0u;   // one that had light, where it is drawn from, to see the model come in anew
    const std::uint32_t p = m.load32(kLights);
    if (!canteen_on() || p < 0x08800000u || p >= 0x0A000000u || (p & 3u) != 0u || m.load32(p) != kPmoMagic || m.load32(p + 8u) != kSize || m.load16(p + 0x1Cu) != 9u) {
        corner = 0u;
        return;
    }
    const std::uint32_t data = m.load32(p + 0x34u), drawn = m.load32(kLights + 4u);
    if (data >= kSize || drawn < 0x04000000u || drawn >= 0x0A000000u) return;
    if (corner > drawn && corner < drawn + kSize && m.load16(corner) == 0u) return;
    Bytes model(kSize);
    m.copy_out(p, model);
    const float size[3] = {rf(model, 0x10u), rf(model, 0x14u), rf(model, 0x18u)};
    std::set<std::uint32_t> lit;
    each_corner(model, 0, [&](std::uint8_t, std::uint32_t v) {
        float at[3];
        for (std::uint32_t j = 0; j < 3u; ++j) at[j] = static_cast<float>(static_cast<std::int16_t>(r16(model, v + 6u + 2u * j))) / 32768.0f * size[j];
        if (at[0] < 4600.0f && at[1] < 30.0f && at[2] > 5780.0f && v >= data && m.load16(drawn + v + 4u - data) != 0u) lit.insert(v + 4u);
    });
    for (const std::uint32_t v : lit) m.store16(drawn + v - data, 0u);
    if (lit.empty()) return;
    corner = drawn + *lit.begin() - data;
    std::fprintf(stderr, "[canteen] the light on the old entrance's floor is out: %zu corners\n", lit.size());
}
void read_nudges(const Bytes &model, std::uint32_t at) {
    g_nudged.clear();
    g_nudge = 0.0f;
    std::map<std::uint32_t, NudgePoint> points;   // corners are shared: each once
    for (const Nudge &n : kHallNudges)
        each_corner(model, n.mesh, [&](std::uint8_t material, std::uint32_t corner) {
            if (material != n.material) return;
            const std::uint32_t v = corner + 6u;
            std::int16_t raw[3];
            float q[3], size[3];
            for (std::uint32_t j = 0; j < 3u; ++j) {
                size[j] = rf(model, 0x10u + 4u * j);
                raw[j] = static_cast<std::int16_t>(r16(model, v + 2u * j));
                q[j] = static_cast<float>(raw[j]) / 32768.0f * size[j];
            }
            if (q[0] < n.lo.x || q[0] > n.hi.x || q[1] < n.lo.y || q[1] > n.hi.y || q[2] < n.lo.z || q[2] > n.hi.z) return;
            const float by[3] = {n.by.x, n.by.y, n.by.z};
            for (std::uint32_t j = 0; j < 3u; ++j)
                if (by[j] != 0.0f) points[v + 2u * j] = {at + v + 2u * j, raw[j], static_cast<std::int16_t>(std::lround(by[j] / size[j] * 32768.0f))};
        });
    for (const auto &[where, p] : points) g_nudged.push_back(p);
}
void nudge(GuestMemory &m, float shown) {
    const float k = shown * shown * (3.0f - 2.0f * shown);
    if (k == g_nudge) return;
    g_nudge = k;
    for (const NudgePoint &p : g_nudged)
        m.store16(p.at, static_cast<std::uint16_t>(static_cast<std::int16_t>(p.from + std::lround(static_cast<float>(p.by) * k))));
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
bool g_look_known = false;
float g_look[3]{};   // the way the camera looks
Record g_editor{0x09D639E0u, "village (editor)"};  // the editor's own model, with these pieces in it
unsigned g_editor_generation = 0;
std::vector<float> g_walls;  // the houses' backs, 9 floats a triangle (map_look_walls)
Record g_records[] = {{0x09D639E0u, "village"}, {0x09D63960u, "house"}, {0x09D63AE0u, "hall"}, {0x09D63B60u, "hot spring"}, {0x09D63D60u, "kitchen"}, {0x09D64F60u, "farm"}, {0x09D650E0u, "farm, second"}};
constexpr std::size_t kHallRecord = 2, kSpringRecord = 3;   // the village's second model: its own pool, and the lane's (mhfu_lane.cpp)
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
    if (!((size == kVillageSize && meshes == kVillageMeshes) || (size == kHallSize && meshes == kHallMeshes) || (size == kKitchenSize && meshes == kKitchenMeshes) || (size == kFarmSize && meshes == kFarmMeshes) || (size == kFarmSecondSize && meshes == kFarmSecondMeshes) || (size == kSecondSize && meshes == kSecondMeshes))) return 0u;
    for (std::uint32_t k = 0; k < 3u; ++k)
        if (m.load32(record + 0x10u + 4u * k) != m.load32(p + 0x10u + 4u * k)) return 0u;
    return p;
}

// The marks of a model's blocks.
std::vector<std::uint32_t> find_pieces(const Bytes &model, std::uint32_t at) {
    std::vector<std::uint32_t> out;
    for (std::size_t p = kStreamWords * 4u; p + kMarkWords * 4u <= model.size(); p += 4u)
        if ((r32(model, p) == kMark || r32(model, p) == kMarkCanteen || r32(model, p) == kMarkTurned || r32(model, p) == kMarkRound || r32(model, p) == kMarkScreen) && r32(model, p - 4u) == 0x0B000000u && r32(model, p - kStreamWords * 4u) == 0x14000000u)
            out.push_back(at + static_cast<std::uint32_t>(p));
    return out;
}

// A ball round each block, to know which the camera cannot see.
std::vector<std::array<float, 4>> piece_bounds(const Bytes &model, const std::vector<std::uint32_t> &pieces, std::uint32_t at) {
    std::vector<std::array<float, 4>> out;
    for (const std::uint32_t piece : pieces) {
        const std::size_t mark = piece - at, block = mark - kStreamWords * 4u;
        const std::size_t vat = block + (r32(model, block + 12u) & 0xFFFFFFu), end = block + (r32(model, block + 8u) & 0xFFFFFFu);
        const bool floats = (r32(model, block + 16u) & 0x180u) == 0x180u;
        const std::size_t each = floats ? 20u : 12u;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (std::size_t v = vat; v + each <= end; v += each)
            for (std::size_t k = 0; k < 3u; ++k) {
                // Both are in the model's own scale, the floats too.
                const float q = rf(model, 0x10u + 4u * k) * (floats ? rf(model, v + 8u + 4u * k) : static_cast<float>(static_cast<std::int16_t>(r16(model, v + 6u + 2u * k))) / 32768.0f);
                lo[k] = std::min(lo[k], q);
                hi[k] = std::max(hi[k], q);
            }
        out.push_back({(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f,
                       0.5f * std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]))});
    }
    return out;
}

// Is the ball outside a cone about the view? The picture's corners are about
// 50 degrees off its middle; the cone is wider, since the camera may have
// turned by the time this is drawn. PSPRECOMP_MHFU_MAP_CULL=0 draws everything.
bool out_of_view(const std::array<float, 4> &ball, const float eye[3]) {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_MAP_CULL");
        return v == nullptr || std::atoi(v) != 0;
    }();
    if (!on || !g_look_known) return false;
    constexpr float kCos = 0.342f, kSin = 0.940f;   // 70 degrees
    const float d[3] = {ball[0] - eye[0], ball[1] - eye[1], ball[2] - eye[2]};
    const float along = d[0] * g_look[0] + d[1] * g_look[1] + d[2] * g_look[2];
    const float aside = std::sqrt(std::max(0.0f, d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - along * along));
    return aside * kCos - along * kSin > ball[3] + 50.0f;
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

// The same of a house: a box about the line, so deep to either side of it. The
// eye may be in it; what the hunter stands next to does not count.
bool house_between(const float p[4], float top, float deep, const float eye[3], const float hunter[3]) {
    const float dx = p[2] - p[0], dz = p[3] - p[1], len = std::max(1.0f, std::hypot(dx, dz)), x = dx / len, z = dz / len;
    const auto along = [&](const float at[3]) { return (at[0] - p[0]) * x + (at[2] - p[1]) * z; };
    const auto aside = [&](const float at[3]) { return (at[2] - p[1]) * x - (at[0] - p[0]) * z; };
    const float from[2] = {along(eye), aside(eye)}, to[2] = {along(hunter), aside(hunter)}, low[2] = {0.0f, -deep}, high[2] = {len, deep};
    float t0 = 0.0f, t1 = 1.0f - std::min(0.9f, 60.0f / std::max(1.0f, std::hypot(to[0] - from[0], to[1] - from[1])));
    for (int k = 0; k < 2; ++k) {
        const float go = to[k] - from[k];
        if (std::fabs(go) < 1e-3f) { if (from[k] < low[k] || from[k] > high[k]) return false; continue; }
        const float a = (low[k] - from[k]) / go, b = (high[k] - from[k]) / go;
        t0 = std::max(t0, std::min(a, b));
        t1 = std::min(t1, std::max(a, b));
    }
    return t0 < t1 && eye[1] + (hunter[1] - eye[1]) * t1 < top;   // lowest where it is nearest the hunter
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
        const bool away = piece < r.round.size() && out_of_view(r.round[piece], eye);
        if (m.load32(mark) == kMarkScreen) {
            float p[6];
            for (std::uint32_t k = 0; k < 6u; ++k) p[k] = std::bit_cast<float>(m.load32(mark + 4u + k * 4u));
            float &shown = r.screens[piece];
            shown = std::clamp(shown + (g_hunter_known && (p[5] > 0.0f ? house_between(p, p[4], p[5], eye, g_hunter) : screen_between(p, p[4], eye, g_hunter)) ? -fade_step() : fade_step()), 0.0f, 1.0f);
            const auto now = static_cast<std::uint32_t>(std::lround(shown * shown * (3.0f - 2.0f * shown) * 255.0f));
            std::uint32_t with[kFadeWords] = {}, after[kFadeWords] = {};
            fade(now, with, after);
            const std::uint32_t block = mark - kStreamWords * 4u;
            put(block + kPrimWord * 4u, now != 0u && !away ? m.load32(mark + 36u) : 0x04030000u);
            for (std::uint32_t k = 0; k < kFadeWords; ++k) {
                put(block + (kFadeOn + k) * 4u, with[k]);
                put(block + (kFadeOff + k) * 4u, after[k]);
            }
            drawn += now != 0u && !away ? 1 : 0;
            continue;
        }
        if (m.load32(mark) == kMarkCanteen) {
            // Seen by the eye in front of it while the hunter is in the same
            // room as the eye: else it would stand between the two.
            const auto before = [&](std::uint32_t s) {
                float p[4];
                for (std::uint32_t k = 0; k < 4u; ++k) p[k] = std::bit_cast<float>(m.load32(mark + 4u + s * 16u + k * 4u));
                return p[0] * eye[0] + p[1] * eye[1] + p[2] * eye[2] > p[3];
            };
            const bool there = g_hunter_known && canteen_holds(g_hunter), from_hall = before(1u);
            // A thing that stands free has no front: in sight from the hall too.
            const bool free = m.load32(mark + 4u) == 0u && m.load32(mark + 8u) == 0u && m.load32(mark + 12u) == 0u;
            const bool seen = free ? from_hall || there : before(0u) && from_hall != there;
            float &shown = r.screens[piece];
            // From the hall at once, as the walls there always were; the rest fades.
            shown = from_hall || r.drawn < 0 ? (seen ? 1.0f : 0.0f) : std::clamp(shown + (seen ? fade_step() : -fade_step()), 0.0f, 1.0f);
            if (!free && !before(0u)) shown = 0.0f;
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
        const bool round = m.load32(mark) == kMarkRound, back = m.load32(mark) == kMarkTurned || (round && eye[0] <= std::bit_cast<float>(m.load32(mark + 16u)));
        bool seen = !away && (!back || level != 0u);
        for (std::uint32_t s = 0; s < 2u && !round; ++s) {
            float p[4];
            for (std::uint32_t k = 0; k < 4u; ++k) p[k] = std::bit_cast<float>(m.load32(mark + 4u + s * 16u + k * 4u));
            if (p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f) seen = seen && p[0] * eye[0] + p[1] * eye[1] + p[2] * eye[2] > p[3];
        }
        drawn += seen ? 1 : 0;
        const std::uint32_t block = mark - kStreamWords * 4u;
        put(block + kPrimWord * 4u, seen ? m.load32(mark + 36u) : 0x04030000u);
        if (!back && !round) continue;
        for (std::uint32_t k = 0; k < kFadeWords; ++k) {
            put(block + (kFadeOn + k) * 4u, back ? on[k] : 0u);
            put(block + (kFadeOff + k) * 4u, back ? off[k] : 0u);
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
        if (canteen_on()) canteen_groups(pmo, out);
        else hall_front(pmo, out);
    } else if (size == kKitchenSize && r16(pmo, 0x1Cu) == kKitchenMeshes) {
        kitchen_front(pmo, out);
    } else if (size == kFarmSize && r16(pmo, 0x1Cu) == kFarmMeshes) {
        farm_back(pmo, out);
    } else if (size == kFarmSecondSize && r16(pmo, 0x1Cu) == kFarmSecondMeshes) {
        farm_back_second(pmo, out);
    }
    return out;
}

void map_look_vblank(psprecomp::Runtime &rt, const float eye[3], const float target[3], const float hunter[3]) {
    if (!enabled()) return;
    g_look_known = false;
    if (eye != nullptr && target != nullptr) {
        const float d[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l > 1.0f) {
            for (int k = 0; k < 3; ++k) g_look[k] = d[k] / l;
            g_look_known = true;
        }
    }
    g_hunter_known = hunter != nullptr;
    if (g_hunter_known) std::copy_n(hunter, 3, g_hunter);
    GuestMemory &m = rt.memory();
    ++g_vblank;
    clear_entrance_light(m);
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
                if (eye != nullptr && &r == &g_records[kHallRecord]) nudge(m, r.shown);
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
                g_editor.round = piece_bounds(model, g_editor.pieces, theirs);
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
        Bytes built = stage_model_with_groups(src, groups);
        if (&r == &g_records[kHallRecord] && !built.empty() && canteen_on())
            std::fprintf(stderr, "[canteen] the old entrance: %d corners without its daylight\n", shade_old_entrance(built));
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
        r.round = piece_bounds(built, r.pieces, at);
        if (&r == &g_records[0]) read_walls(built);
        if (spring) {
            read_clouds(built, at);
            std::fprintf(stderr, "[map] the cloud wall: %zu points\n", g_cloud_wall.size());
        }
        if (&r == &g_records[kHallRecord]) {
            read_nudges(built, at);
            std::fprintf(stderr, "[map] hall: %zu corners of papers go to their board as the camera turns\n", g_nudged.size());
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

// Its panels are nearest in their middle: 31046 at the top, 2850 to 5500 up, and 32520 at the
// foot, so 31470 or more at 900 up. Above that this is within all of them; lower down, behind
// the mountains, only within their corners: three homes of the hollow stand 31800 out.
std::array<float, 4> map_look_clouds() {
    if (g_rt == nullptr || g_cloud_wall.empty()) return {};
    const Record &r = g_records[kSpringRecord];
    const float k = r.ours != 0u && g_rt->memory().load32(r.at) == r.ours ? g_cloud_out : 1.0f;   // else the game's own
    return {kCloudX, kCloudZ, 31964.0f * k, -0.55f * k};
}

} // namespace mhfu
