// The Guild Hall's dining room (see the header, and LEARNINGS 2026-12-23,
// "A room more for the Guild Hall").
//
// The hall's floor to stand on is one flat sheet of 20040 units, so only
// invisible walls end it. The model's positions end at z 6057: what lies
// beyond is written as floats, which the console's own vertex format has too.
// The furniture is the hall's: its triangles are read from the model as the
// game loads it, and laid down again elsewhere.

#include "mhfu_canteen.hpp"

#include "mhfu_map_build.hpp"
#include "mhfu_stage_edit.hpp"

#include "lua/console_lua.hpp"
#include "mod/mod_hooks.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace mhfu {
namespace {

using namespace map;
using psprecomp::GuestMemory;

constexpr float kFront = kCanteenFrom, kBack = kCanteenTo, kLeft = 3790.0f, kRight = 6130.0f;
constexpr float kDoor0 = 4153.0f, kDoor1 = 4511.0f, kLintel = 262.0f, kPlate = 306.0f, kEaves = 378.0f, kRidge = 640.0f;
constexpr float kRidgeZ = (kFront + kBack) * 0.5f;
constexpr float kSill = 104.0f;
// The front's openings: the doorway, and two over a low wall.
struct Opening { float a, b; };
constexpr Opening kWindows[] = {{4902.0f, 5268.0f}, {5312.0f, 5678.0f}};
constexpr float kOutside = kBack + 48.0f;
constexpr Vec kWarm{1.0f, 0.86f, 0.68f};
constexpr float kPosts[] = {4650.0f, 5905.0f};

float roof_at(float z) { return std::lerp(kEaves, kRidge, 1.0f - std::fabs(z - kRidgeZ) / (kBack - kRidgeZ)); }

// Lamplight over the tables and the kitchen, daylight from the way out.
float glow(float x, float y, float z) {
    float l = 0.34f;
    for (const CanteenTable &t : kCanteenTables) {
        const float d = std::hypot(x - t.x, z - t.z);
        l += 0.36f * std::exp(-d * d / (430.0f * 430.0f));
    }
    const float k = std::hypot(x - 3900.0f, z - 6790.0f), door = std::hypot(x - (kDoor0 + kDoor1) * 0.5f, z - kBack);
    l += 0.50f * std::exp(-k * k / (520.0f * 520.0f)) + 0.45f * std::exp(-door / 260.0f);
    return std::clamp(l * (y < 250.0f ? 1.0f : std::max(0.35f, 1.0f - (y - 250.0f) / 480.0f)), 0.1f, 1.0f);
}

// A squared timber: six sides, seen from everywhere.
void box(Group &g, const Vec &lo, const Vec &hi, float dark = 1.0f) {
    const Vec mid{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const auto corner = [&](int k) { return Vec{k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z}; };
    static constexpr int faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 4, 6, 2}, {1, 5, 7, 3}, {0, 1, 5, 4}, {2, 3, 7, 6}};
    static constexpr float side[6] = {0.8f, 1.0f, 0.75f, 0.9f, 0.6f, 1.1f};
    for (int f = 0; f < 6; ++f) {
        std::array<Vertex, 4> q;
        const Vec a = corner(faces[f][0]), c = corner(faces[f][2]);
        // The grain runs along the longer side.
        const Vec d{std::fabs(c.x - a.x), std::fabs(c.y - a.y), std::fabs(c.z - a.z)};
        const int axis = d.x >= d.y && d.x >= d.z ? 0 : d.y >= d.z ? 1 : 2;
        for (int k = 0; k < 4; ++k) {
            const Vec p = corner(faces[f][k]);
            const float along = axis == 0 ? p.x - lo.x : axis == 1 ? p.y - lo.y : p.z - lo.z;
            const float across = axis == 0 ? (p.y - lo.y) + (p.z - lo.z) : axis == 1 ? (p.x - lo.x) + (p.z - lo.z) : (p.x - lo.x) + (p.y - lo.y);
            q[static_cast<std::size_t>(k)] = Vertex{p, across / 212.0f, along / 232.0f, std::min(1.0f, dark * side[f] * 1.25f * glow(p.x, p.y, p.z))};
        }
        g.quad(q, Vec{a.x + c.x - mid.x, a.y + c.y - mid.y, a.z + c.z - mid.z});
    }
}

// The hall's own things, by the box they stand in.
struct Thing { Vec lo, hi; };
constexpr Thing kTable{{4700, -8, 5128}, {5122, 170, 5632}};
constexpr float kTableX = 4908.0f, kTableZ = 5370.0f;
constexpr Thing kCounter{{4000, -8, 5028}, {4158, 175, 5496}};       // where quests are taken
constexpr Thing kShelves{{3735, -8, 4955}, {3858, 285, 5570}};       // behind it, with all on them
constexpr Thing kJars{{4530, -8, 4445}, {4745, 100, 4510}};
constexpr Thing kPots{{5915, -8, 4495}, {6115, 100, 4600}};
constexpr Thing kRug{{4148, -3, 5394}, {4480, 3, 5710}};
constexpr Thing kJar{{4600, -8, 5680}, {4680, 80, 5750}};

class Mover {
public:
    explicit Mover(const Bytes &pmo) : pmo_(pmo), all_(model_triangles(pmo, 1)) {}
    // What stands in the box, turned by quarters about (x, z) and moved by (dx, dz).
    // Flat things (rugs) are laid on the boards, all else leaves its floor behind.
    void put(const Thing &t, float x, float z, int quarters, float dx, float dz, bool flat = false) {
        static constexpr int cs[4] = {1, 0, -1, 0}, sn[4] = {0, 1, 0, -1};
        const float c = static_cast<float>(cs[quarters & 3]), s = static_cast<float>(sn[quarters & 3]);
        for (const ModelTriangle &tri : all_) {
            bool in = true, low = true;
            for (const auto &p : tri.corner) {
                in = in && p.x > t.lo.x && p.x < t.hi.x && p.y > t.lo.y && p.y < t.hi.y && p.z > t.lo.z && p.z < t.hi.z;
                low = low && p.y < 10.0f;
            }
            if (!in || low != flat) continue;   // the floor's own boards stay
            std::array<Group::Corner, 3> out;
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto &p = tri.corner[k];
                const float rx = p.x - x, rz = p.z - z;
                out[k] = {Vec{x + dx + rx * c - rz * s, p.y + (flat ? 7.0f : 0.0f), z + dz + rx * s + rz * c}, p.u, p.v, p.colour};
            }
            auto it = groups_.find(tri.material);
            if (it == groups_.end()) it = groups_.emplace(tri.material, Group(pmo_, 1, tri.material, {}, true)).first;
            it->second.triangle(out);
            ++count_;
        }
    }
    void finish(std::vector<ExtraGroup> &out) const { for (const auto &[material, g] : groups_) g.finish(out); }
    int count() const { return count_; }

private:
    const Bytes &pmo_;
    std::vector<ModelTriangle> all_;
    std::map<std::uint8_t, Group> groups_;
    int count_ = 0;
};

// ---- Walls to walk against: both sides of a line on the floor.
void fence(std::vector<HitsTriangle> &out, float ax, float az, float bx, float bz) {
    constexpr float lo = -1000.0f, hi = 1000.0f;
    const float q[4][9] = {{ax, lo, az, bx, lo, bz, ax, hi, az}, {bx, lo, bz, bx, hi, bz, ax, hi, az},
                           {ax, lo, az, ax, hi, az, bx, lo, bz}, {bx, lo, bz, ax, hi, az, bx, hi, bz}};
    for (const auto &t : q) {
        HitsTriangle h{};
        std::copy(std::begin(t), std::end(t), h.p);
        out.push_back(h);
    }
}
void block(std::vector<HitsTriangle> &out, float x0, float z0, float x1, float z1) {
    fence(out, x0, z0, x1, z0);
    fence(out, x1, z0, x1, z1);
    fence(out, x1, z1, x0, z1);
    fence(out, x0, z1, x0, z0);
}
std::vector<HitsTriangle> room_walls() {
    std::vector<HitsTriangle> w;
    // From the ends of the hall's own on to the doorway's posts.
    fence(w, 4155.0f, 5905.0f, 4168.0f, kFront);
    fence(w, 4472.0f, 5871.0f, 4497.0f, kFront);
    fence(w, 4168.0f, kFront, kLeft + 14.0f, kFront);
    fence(w, 4497.0f, kFront, kRight - 14.0f, kFront);
    fence(w, kLeft + 14.0f, kFront, kLeft + 14.0f, kBack);
    fence(w, kRight - 14.0f, kFront, kRight - 14.0f, kBack);
    fence(w, kLeft + 14.0f, kBack - 14.0f, kRight - 14.0f, kBack - 14.0f);
    for (const CanteenTable &t : kCanteenTables) block(w, t.x - 90.0f, t.z - 232.0f, t.x + 90.0f, t.z + 232.0f);
    block(w, kLeft, 6540.0f, 4040.0f, 7170.0f);   // the kitchen behind its counter
    block(w, 5840.0f, 7440.0f, kRight, kBack);    // jars and barrels in the corners
    block(w, 5990.0f, kFront, kRight, 6340.0f);
    block(w, 4560.0f, 7500.0f, 4640.0f, kBack);
    for (const float x : kPosts) block(w, x - 24.0f, kRidgeZ - 24.0f, x + 24.0f, kRidgeZ + 24.0f);
    return w;
}

constexpr std::uint32_t kHallRecord = 0x09D63AE0u, kWallPointer = 0x09D19A90u, kHits = 0x53544948u;
// The way out: the sixth of the stage's spots, type 1.
constexpr std::uint32_t kZones = 0x09999900u;
constexpr std::uint32_t kExit = 0x09D63518u + 5u * 24u;
constexpr float kExitZ = 5837.0f, kExitNow = kBack - 60.0f;

// The game's camera follows the hunter inside a zone (mhfu_stage_edit.cpp,
// widen_camera_zone): four corners' x, then their z. The hall's reaches a
// little past its front. While the hunter is in our room it reaches round
// that; in the hall it is the game's own.
void camera_zone(GuestMemory &m, bool inside) {
    static std::uint32_t area = 0u;
    static std::uint32_t kept[8], put[8];
    const auto good = [](std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u && (a & 3u) == 0u; };
    if (!inside) {
        // Only while it is still what we wrote: with the hall gone something
        // else may be there.
        bool still = area != 0u;
        for (std::uint32_t k = 0; still && k < 8u; ++k) still = m.load32(area + 4u * k) == put[k];
        for (std::uint32_t k = 0; still && k < 8u; ++k) m.store32(area + 4u * k, kept[k]);
        area = 0u;
        return;
    }
    if (area != 0u) return;
    const std::uint32_t record = m.load32(kZones);
    if (!good(record)) return;
    const std::uint32_t at = m.load32(record + 0x18u);
    if (!good(at)) return;
    float x[4], z[4];
    for (std::uint32_t k = 0; k < 4u; ++k) {
        kept[k] = m.load32(at + 4u * k);
        kept[4u + k] = m.load32(at + 16u + 4u * k);
        x[k] = std::bit_cast<float>(kept[k]);
        z[k] = std::bit_cast<float>(kept[4u + k]);
    }
    const auto [lx, hx] = std::minmax_element(x, x + 4);
    const auto [lz, hz] = std::minmax_element(z, z + 4);
    if (!(*lx < 4332.0f && *hx > 4332.0f && *lz < 5700.0f && *hz > 5700.0f && *hz < 9000.0f)) return;
    const float cx = (*lx + *hx) * 0.5f, cz = (*lz + *hz) * 0.5f;
    std::fprintf(stderr, "[canteen] the camera's zone: x %.0f to %.0f, z %.0f to %.0f, wider while in the room\n", *lx, *hx, *lz, *hz);
    for (std::uint32_t k = 0; k < 4u; ++k) {
        put[k] = std::bit_cast<std::uint32_t>(x[k] < cx ? 1000.0f : 9000.0f);
        put[4u + k] = std::bit_cast<std::uint32_t>(z[k] < cz ? 3000.0f : 11000.0f);
    }
    for (std::uint32_t k = 0; k < 8u; ++k) m.store32(at + 4u * k, put[k]);
    area = at;
}

}  // namespace

bool canteen_on() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_HALL_ROOM"), *people = std::getenv("PSPRECOMP_MHFU_VILLAGE");
        if (v != nullptr && *v != '\0') return *v != '0';
        return people != nullptr && *people != '\0' && *people != '0';
    }();
    return on;
}

void canteen_groups(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out) {
    // The front between the two rooms, seen from the hall: as in hall_front
    // (mhfu_map_look.cpp), but for the openings.
    constexpr Plane hall{0.0f, 0.0f, -1.0f, -kFront}, never{0.0f, 0.0f, -1.0f, 1e9f};
    const Vec north{4900.0f, 200.0f, 5300.0f}, south{4900.0f, 200.0f, 6700.0f};
    constexpr float roof_z = 5600.0f, roof_y = 546.0f;
    Group plaster(pmo, 1, 1, hall, true, kMarkCanteen), timber(pmo, 1, 13, hall, true, kMarkCanteen), roof(pmo, 1, 7, hall, true, kMarkCanteen);
    Group plaster_s(pmo, 1, 1, never, true, kMarkCanteen), timber_s(pmo, 1, 13, never, true, kMarkCanteen);
    plaster_s.tint = timber_s.tint = kWarm;
    const auto lit_n = [](float x, float y) {
        float away = std::max({0.0f, kDoor0 - x, x - kDoor1});
        for (const Opening &w : kWindows) away = std::min(away, 90.0f + std::max({0.0f, w.a - x, x - w.b}));
        return (0.27f + 0.16f * std::exp(-away / 220.0f)) * (y < 60.0f ? 0.7f + 0.3f * std::max(0.0f, y) / 60.0f : std::max(0.35f, 1.0f - std::max(0.0f, y - 150.0f) / 420.0f));
    };
    const auto lit_s = [](float x, float y) { return glow(x, y, kFront + 60.0f); };
    const auto front = [&](bool wood, float a, float b, float low, float high, float base, int rows) {
        for (const bool back : {false, true}) {
            const auto light = [=](float t, float y) { const float x = std::lerp(a, b, t); return back ? lit_s(x, y) : lit_n(x, y); };
            wall(wood ? (back ? timber_s : timber) : (back ? plaster_s : plaster),
                 {a, kFront, b, kFront, level(low), level(high), wood ? 212.0f : 250.0f, wood ? 232.0f : 311.0f, base, light, 170.0f, rows}, back ? south : north);
        }
    };
    float x = kDoor1;
    front(false, kLeft, kDoor0, -4.0f, kPlate, kPlate + 5.0f, 3);
    for (const Opening &w : kWindows) {
        front(false, x, w.a, -4.0f, kPlate, kPlate + 5.0f, 3);
        front(true, w.a, w.b, -4.0f, kSill, kSill, 1);
        front(true, w.a, w.b, kLintel, kPlate, kPlate, 1);
        x = w.b;
    }
    front(false, x, kRight, -4.0f, kPlate, kPlate + 5.0f, 3);
    front(true, kDoor0, kDoor1, kLintel, kPlate, kPlate, 1);
    front(true, kLeft, kRight, kPlate, kEaves + 6.0f, kEaves, 1);
    // The hall's side walls' ends and the last strip of its roof.
    for (const float side : {kLeft, kRight - 18.0f}) {
        auto top = [](float t) { return std::lerp(roof_y, kEaves + 6.0f, t); };
        auto light = [=](float, float y) { return 0.85f * lit_n(side, y); };
        wall(plaster, {side, roof_z, side, kFront, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, light, 140.0f, 3}, north);
        wall(timber, {side, roof_z, side, kFront, level(kPlate), top, 212.0f, 232.0f, kEaves, light, 140.0f, 1}, north);
    }
    constexpr int kPanels = 12;
    for (int k = 0; k < kPanels; ++k) {
        const float a = std::lerp(kLeft, kRight, static_cast<float>(k) / kPanels), b = std::lerp(kLeft, kRight, static_cast<float>(k + 1) / kPanels);
        roof.quad({Vertex{{a, roof_y, roof_z}, a / 425.0f, 0.0f, 0.2f}, Vertex{{b, roof_y, roof_z}, b / 425.0f, 0.0f, 0.2f},
                   Vertex{{b, kEaves, kFront}, b / 425.0f, 0.9f, 0.28f}, Vertex{{a, kEaves, kFront}, a / 425.0f, 0.9f, 0.28f}}, north);
    }
    // Its posts and frames, on both sides.
    for (const bool back : {false, true}) {
        Group &g = back ? timber_s : timber;
        const Vec &in = back ? south : north;
        const float z = back ? kFront + 5.0f : kFront - 5.0f, nearer = back ? 1.0f : -1.0f;
        const auto lit = [&](float at) { return std::min(0.7f, 1.35f * (back ? lit_s(at, 120.0f) : lit_n(at, 120.0f))); };
        beam(g, {kLeft, kPlate, z}, {kRight, kPlate, z}, 40.0f, lit(4900.0f), in, true, 212.0f, 232.0f);
        for (const float at : {kLeft + 22.0f, 5290.0f, kRight - 40.0f, kWindows[0].a - 20.0f, kWindows[1].b + 20.0f})
            beam(g, {at, -4.0f, z + nearer}, {at, kEaves, z + nearer}, 44.0f, lit(at), in, true, 212.0f, 232.0f);
        for (const float at : {kDoor0 - 14.0f, kDoor1 + 14.0f})
            beam(g, {at, -4.0f, z + nearer * 2.0f}, {at, kPlate, z + nearer * 2.0f}, 40.0f, lit(at), in, true, 212.0f, 232.0f);
        beam(g, {kDoor0 - 34.0f, kLintel, z + nearer * 2.0f}, {kDoor1 + 34.0f, kLintel, z + nearer * 2.0f}, 34.0f, lit(kDoor0), in, true, 212.0f, 232.0f);
        for (const Opening &w : kWindows) {
            beam(g, {w.a - 34.0f, kLintel, z + nearer * 2.0f}, {w.b + 34.0f, kLintel, z + nearer * 2.0f}, 34.0f, lit(w.a), in, true, 212.0f, 232.0f);
            beam(g, {w.a - 34.0f, kSill, z + nearer * 2.0f}, {w.b + 34.0f, kSill, z + nearer * 2.0f}, 26.0f, lit(w.a), in, true, 212.0f, 232.0f);
        }
    }

    // ---- The room: warm light on the hall's own materials.
    constexpr Plane inside{0.0f, 0.0f, -1.0f, -(kBack - 8.0f)};   // the eye north of its far wall
    Group in_plaster(pmo, 1, 1, {}, true), in_timber(pmo, 1, 13, {}, true), in_roof(pmo, 1, 7, {}, true), boards(pmo, 1, 13, {}, true), porch(pmo, 1, 13, Plane{0.0f, 0.0f, 1.0f, kBack}, true), outside(pmo, 0, 0, inside, true);
    Group far_plaster(pmo, 1, 1, inside, true), far_timber(pmo, 1, 13, inside, true), side_plaster(pmo, 1, 1, {}, true), side_timber(pmo, 1, 13, {}, true);
    for (Group *g : {&in_plaster, &in_timber, &in_roof, &boards, &porch, &far_plaster, &far_timber, &side_plaster, &side_timber}) g->tint = kWarm;
    // The floor: boards from wall to wall.
    constexpr int fx = 12, fz = 9;
    for (int i = 0; i < fx; ++i)
        for (int j = 0; j < fz; ++j) {
            const auto at = [&](int a, int b) {
                const float px = std::lerp(kLeft, kRight, static_cast<float>(a) / fx), pz = std::lerp(kFront, kBack, static_cast<float>(b) / fz);
                return Vertex{{px, 4.5f, pz}, pz / 165.0f, px / 163.0f, std::min(1.0f, 1.2f * glow(px, 0.0f, pz))};
            };
            boards.quad({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)}, south);
        }
    // A porch before the way out: the camera stands out there when the
    // hunter is at the door, and looks in over it.
    for (int i = -2; i < fx + 2; ++i)
        for (int j = 0; j < 4; ++j) {
            const auto at = [&](int a, int b) {
                const float px = std::lerp(kLeft, kRight, static_cast<float>(a) / fx), pz = kBack + 170.0f * static_cast<float>(b);
                return Vertex{{px, 4.0f, pz}, pz / 165.0f, px / 163.0f, std::min(1.0f, 1.2f * glow(px, 0.0f, kBack)) * (1.0f - 0.2f * static_cast<float>(b))};
            };
            porch.quad({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)}, Vec{4900.0f, 300.0f, kBack + 300.0f});
        }
    for (const float side : {kLeft, kRight}) {
        const auto light = [=](float t, float y) { return glow(side, y, kBack) * (1.0f - 0.7f * t); };
        wall(porch, {side, kBack, side, kBack + 560.0f, level(-4.0f), level(kRidge), 212.0f, 232.0f, kEaves, light, 140.0f, 3}, Vec{4900.0f, 300.0f, kBack + 300.0f});
    }
    // Under the front, where the hall's own boards end short of it.
    for (int i = 0; i < fx; ++i) {
        const auto at = [&](int a, float pz) {
            const float px = std::lerp(kLeft, kRight, static_cast<float>(a) / fx);
            return Vertex{{px, 1.5f, pz}, pz / 165.0f, px / 163.0f, 0.8f * glow(px, 0.0f, kFront)};
        };
        boards.quad({at(i, 5960.0f), at(i + 1, 5960.0f), at(i + 1, kFront), at(i, kFront)}, south);
    }
    // The side walls, and the far one with the way out.
    for (const float side : {kLeft, kRight}) {
        const auto light = [=](float t, float y) { return glow(side, y, std::lerp(kFront, kBack, t)); };
        const auto top = [](float t) { return roof_at(std::lerp(kFront, kBack, t)); };
        wall(side_plaster, {side, kFront, side, kBack, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, light, 150.0f, 3}, south);
        wall(side_timber, {side, kFront, side, kBack, level(kPlate), top, 212.0f, 232.0f, kEaves, light, 107.0f, 2}, south);
        const float at = side + (side == kLeft ? 6.0f : -6.0f);
        beam(side_timber, {at, kPlate, kFront}, {at, kPlate, kBack}, 40.0f, 0.42f, south, false, 212.0f, 232.0f);
        for (int k = 0; k <= 4; ++k) {
            const float z = std::lerp(kFront + 22.0f, kBack - 22.0f, static_cast<float>(k) / 4.0f);
            beam(side_timber, {at, -4.0f, z}, {at, roof_at(z), z}, 44.0f, std::min(0.7f, 1.4f * glow(side, 120.0f, z)), south, false, 212.0f, 232.0f);
        }
    }
    const auto far_light = [](float a, float b) { return [=](float t, float y) { return glow(std::lerp(a, b, t), y, kBack - 40.0f); }; };
    wall(far_plaster, {kLeft, kBack, kDoor0, kBack, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, far_light(kLeft, kDoor0), 170.0f, 3}, south);
    wall(far_plaster, {kDoor1, kBack, kRight, kBack, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, far_light(kDoor1, kRight), 170.0f, 3}, south);
    wall(far_timber, {kDoor0, kBack, kDoor1, kBack, level(kLintel), level(kPlate), 212.0f, 232.0f, kPlate, far_light(kDoor0, kDoor1), 170.0f, 1}, south);
    wall(far_timber, {kLeft, kBack, kRight, kBack, level(kPlate), level(kEaves + 6.0f), 212.0f, 232.0f, kEaves, far_light(kLeft, kRight), 170.0f, 1}, south);
    constexpr float fw = kBack - 5.0f;
    beam(far_timber, {kLeft, kPlate, fw}, {kRight, kPlate, fw}, 40.0f, 0.42f, south, true, 212.0f, 232.0f);
    for (const float at : {kLeft + 22.0f, 4880.0f, 5290.0f, 5700.0f, kRight - 22.0f})
        beam(far_timber, {at, -4.0f, fw - 1.0f}, {at, kEaves, fw - 1.0f}, 44.0f, std::min(0.7f, 1.4f * glow(at, 120.0f, kBack)), south, true, 212.0f, 232.0f);
    for (const float at : {kDoor0 - 14.0f, kDoor1 + 14.0f}) beam(far_timber, {at, -4.0f, fw - 2.0f}, {at, kPlate, fw - 2.0f}, 40.0f, 0.75f, south, true, 212.0f, 232.0f);
    beam(far_timber, {kDoor0 - 34.0f, kLintel, fw - 2.0f}, {kDoor1 + 34.0f, kLintel, fw - 2.0f}, 34.0f, 0.7f, south, true, 212.0f, 232.0f);
    constexpr float mid = (kDoor0 + kDoor1) * 0.5f;
    for (const float s : {-1.0f, 1.0f})
        outside.quad({Vertex{{mid, 350.0f, kOutside}, 1.5f, 0.0f, 1.0f}, Vertex{{mid + s * 480.0f, 350.0f, kOutside}, 1.5f + s * 0.96f, 0.0f, 1.0f},
                      Vertex{{mid + s * 480.0f, -40.0f, kOutside}, 1.5f + s * 0.96f, 0.99f, 1.0f}, Vertex{{mid, -40.0f, kOutside}, 1.5f, 0.99f, 1.0f}}, south);
    // The roof: two slopes, seen from below.
    for (int k = 0; k < kPanels; ++k)
        for (int r = 0; r < 4; ++r) {
            const auto at = [&](int i, int j) {
                const float px = std::lerp(kLeft, kRight, static_cast<float>(i) / kPanels), pz = std::lerp(kFront, kBack, static_cast<float>(j) / 4.0f);
                return Vertex{{px, roof_at(pz), pz}, px / 425.0f, std::fabs(pz - kRidgeZ) / 830.0f, 0.75f * glow(px, 420.0f, pz)};
            };
            in_roof.quad({at(k, r), at(k + 1, r), at(k + 1, r + 1), at(k, r + 1)}, Vec{4900.0f, 100.0f, kRidgeZ});
        }
    // What holds it up.
    box(in_timber, {kLeft, kRidge - 46.0f, kRidgeZ - 20.0f}, {kRight, kRidge - 6.0f, kRidgeZ + 20.0f});
    for (const float at : kPosts) {
        box(in_timber, {at - 20.0f, 0.0f, kRidgeZ - 20.0f}, {at + 20.0f, kRidge - 46.0f, kRidgeZ + 20.0f});
        box(in_timber, {at - 17.0f, kEaves + 8.0f, kFront + 2.0f}, {at + 17.0f, kEaves + 42.0f, kBack - 2.0f});
    }

    Mover furniture(pmo);
    for (const CanteenTable &t : kCanteenTables) furniture.put(kTable, kTableX, kTableZ, 0, t.x - kTableX, t.z - kTableZ);
    furniture.put(kCounter, 4080.0f, 5262.0f, 0, -72.0f, 6795.0f - 5262.0f);
    furniture.put(kShelves, 3797.0f, 5262.0f, 0, 42.0f, 6795.0f - 5262.0f);
    furniture.put(kRug, 4313.0f, 5552.0f, 0, 19.0f, 7390.0f - 5552.0f, true);
    furniture.put(kJars, 4637.0f, 4477.0f, 0, 5960.0f - 4637.0f, 7530.0f - 4477.0f);
    furniture.put(kPots, 6015.0f, 4547.0f, 1, 6060.0f - 6015.0f, 6250.0f - 4547.0f);
    furniture.put(kJar, 4640.0f, 5715.0f, 0, 3850.0f - 4640.0f, 7130.0f - 5715.0f);
    furniture.put(kJar, 4640.0f, 5715.0f, 1, 4600.0f - 4640.0f, 7540.0f - 5715.0f);
    for (const Group *g : {&plaster, &timber, &roof, &plaster_s, &timber_s, &in_plaster, &in_timber, &in_roof, &boards, &porch, &outside, &far_plaster, &far_timber, &side_plaster, &side_timber}) g->finish(out);
    furniture.finish(out);
    std::fprintf(stderr, "[canteen] built: %zu groups, %d triangles of the hall's furniture\n", out.size(), furniture.count());
}

void canteen_vblank(psprecomp::Runtime &rt, const float *hunter) {
    if (!canteen_on()) return;
    GuestMemory &m = rt.memory();
    static std::uint32_t ours = 0u, theirs = 0u;   // the wall block in use, if it is ours, and the game's own
    static std::vector<std::uint32_t> done;        // blocks of ours from earlier visits, freed once the next one stands
    static GuestMemory *memory = nullptr;
    if (memory == nullptr) {
        memory = &m;
        // A console reset frees mod memory: the game gets its own walls back first.
        vcs::lua_console_on_reset([] {
            if (ours != 0u && memory->load32(kWallPointer) == ours) memory->store32(kWallPointer, theirs);
            ours = 0u;
            done.clear();
        });
    }
    const std::uint32_t model = m.load32(kHallRecord);
    static bool was_inside = false;
    const bool inside = model != 0u && ours != 0u && m.load32(kWallPointer) == ours && hunter != nullptr && hunter[2] > 5950.0f && hunter[2] < kBack;
    if (inside || was_inside) camera_zone(m, inside);
    was_inside = inside;
    if (model == 0u) return;
    const std::uint32_t pointer = m.load32(kWallPointer);
    // Another stage's walls are looked at again only now and then.
    static std::uint32_t looked = 0u;
    static unsigned wait = 0u;
    if (pointer < 0x08800008u || pointer == ours || (pointer == looked && wait-- != 0u)) return;
    looked = pointer;
    wait = 10u;
    const std::uint32_t at = pointer - 8u;
    if (at >= 0x0A000000u || m.load32(at) != kHits) return;
    const std::uint32_t size = m.load32(at + 4u);
    if (size < 0x28u || size > 0x100000u) return;
    std::vector<std::uint8_t> block(size);
    m.copy_out(at, block);
    int opened = 0;
    // The line across the hall's end, and one in the dark behind it.
    const auto drop = [&opened](const float *c, const float *) {
        bool line = true, behind = true;
        for (int k = 0; k < 9; k += 3) {
            line = line && std::fabs(c[k + 2] - 5772.0f) < 3.0f && c[k] > 3870.0f && c[k] < 4800.0f;
            behind = behind && std::fabs(c[k + 2] - 6095.0f) < 5.0f && c[k] > 4800.0f && c[k] < 5700.0f;
        }
        opened += line ? 1 : 0;
        return line || behind;
    };
    const std::vector<HitsTriangle> walls = room_walls();
    const std::size_t need = stage_hits(block, at, 0u, walls, drop).size();
    const int gone = opened;
    // Another stage's walls, still or already: the hall's have that line.
    if (need == 0u || gone == 0) return;
    const std::uint32_t to = vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(need));
    if (to == 0u) return;
    m.copy_in(to, stage_hits(block, at, to, walls, drop));
    for (const std::uint32_t old : done) vcs::mod::mod_free(old);
    done.assign(1, to);
    theirs = pointer;
    ours = to + 8u;
    looked = 0u;
    m.store32(kWallPointer, ours);
    bool exit = false;
    if (m.load16(kExit + 2u) == 1u && std::fabs(std::bit_cast<float>(m.load32(kExit + 12u)) - kExitZ) < 3.0f) {
        m.store32(kExit + 12u, std::bit_cast<std::uint32_t>(kExitNow));
        exit = true;
    }
    std::fprintf(stderr, "[canteen] open: %d walls of the hall gone, %zu new, the way out %s\n", gone, walls.size(), exit ? "moved" : "not found");
}

}  // namespace mhfu
