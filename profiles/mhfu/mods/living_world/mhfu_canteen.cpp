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
#include <array>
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
constexpr float kPlate = 306.0f, kEaves = 378.0f, kRidge = 640.0f;
constexpr float kRidgeZ = (kFront + kBack) * 0.5f;
constexpr float kPosts[] = {4650.0f, 5905.0f};

float roof_at(float z) { return std::lerp(kEaves, kRidge, 1.0f - std::fabs(z - kRidgeZ) / (kBack - kRidgeZ)); }

// The fires: the hearth in the north-east corner, a bowl hung over each
// table, bowls on stands by the doors, the stove. Where, how far it lights
// and how much; the flame's height, or 0 where none is drawn.
struct Fire { Vec at; float reach, light, flame; };
constexpr Vec kHearth{5800.0f, 40.0f, 6385.0f};
constexpr float kBowlY = 322.0f;
constexpr Fire kFires[] = {
    {kHearth, 620.0f, 1.25f, 150.0f}, {{5748.0f, 25.0f, 6345.0f}, 0.0f, 0.0f, 105.0f}, {{5868.0f, 25.0f, 6440.0f}, 0.0f, 0.0f, 115.0f},
    {{kCanteenTables[0].x, kBowlY + 20.0f, kCanteenTables[0].z}, 430.0f, 1.05f, 66.0f},
    {{kCanteenTables[1].x, kBowlY + 20.0f, kCanteenTables[1].z}, 430.0f, 1.05f, 66.0f},
    {{kCanteenTables[2].x, kBowlY + 20.0f, kCanteenTables[2].z}, 430.0f, 1.05f, 66.0f},
    {{4090.0f, 112.0f, 6130.0f}, 300.0f, 0.90f, 62.0f}, {{4975.0f, 112.0f, 6130.0f}, 300.0f, 0.90f, 62.0f},
    {{4075.0f, 112.0f, 7545.0f}, 290.0f, 0.85f, 62.0f}, {{4590.0f, 112.0f, 7545.0f}, 290.0f, 0.85f, 62.0f},
    {{3965.0f, 40.0f, 7340.0f}, 260.0f, 0.75f, 0.0f}, {{4040.0f, 190.0f, 6680.0f}, 260.0f, 0.70f, 0.0f}, {{4040.0f, 190.0f, 6950.0f}, 260.0f, 0.70f, 0.0f},
    {{4720.0f, 240.0f, 6230.0f}, 280.0f, 0.70f, 0.0f}, {{5950.0f, 200.0f, 7300.0f}, 300.0f, 0.60f, 0.0f},
};
// Dim and cool where none of them reaches.
Vec firelight(const Vec &p) {
    Vec c{0.225f, 0.215f, 0.235f};
    for (const Fire &f : kFires) {
        if (f.reach == 0.0f) continue;
        const float dx = p.x - f.at.x, dy = (p.y - f.at.y) * 0.8f, dz = p.z - f.at.z;
        const float l = f.light * std::exp(-(dx * dx + dy * dy + dz * dz) / (f.reach * f.reach));
        c.x += l;
        c.y += l * 0.70f;
        c.z += l * 0.40f;
    }
    // Daylight on the floor by the way out.
    const float door = 0.45f * std::exp(-std::hypot(p.x - (kDoor0 + kDoor1) * 0.5f, p.z - kBack, p.y * 0.8f) / 190.0f);
    return {std::min(1.0f, c.x + door), std::min(1.0f, c.y + door), std::min(1.0f, c.z + door * 1.1f)};
}

float glow(float, float y, float) { return y < 250.0f ? 1.0f : std::max(0.55f, 1.0f - (y - 250.0f) / 700.0f); }

// A quad as two triangles, its front towards `in`: a landscape laid so is one
// block (Group's own quads get one for every plane they lie in).
void lay_quad(Group &g, const std::array<Vertex, 4> &q, const Vec &in) {
    const Vec e{q[2].p.x - q[0].p.x, q[2].p.y - q[0].p.y, q[2].p.z - q[0].p.z}, f{q[3].p.x - q[1].p.x, q[3].p.y - q[1].p.y, q[3].p.z - q[1].p.z};
    const Vec to{in.x - q[0].p.x, in.y - q[0].p.y, in.z - q[0].p.z};
    const bool front = (e.y * f.z - e.z * f.y) * to.x + (e.z * f.x - e.x * f.z) * to.y + (e.x * f.y - e.y * f.x) * to.z >= 0.0f;
    const auto corner = [&](std::size_t k) {
        const auto grey = std::clamp(std::lround(q[k].light * 15.0f), 0l, 15l);
        return Group::Corner{q[k].p, q[k].u, q[k].v, static_cast<std::uint16_t>(0xF000l | grey << 8 | grey << 4 | grey)};
    };
    g.triangle({corner(0), corner(front ? 1 : 2), corner(front ? 2 : 1)});
    g.triangle({corner(0), corner(front ? 2 : 3), corner(front ? 3 : 2)});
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
// ---- Flames and their glow ----
// The hall's own flames are not in its model, but their pictures are among
// its textures (26: sixteen flames in four rows; 24: a round glow), and the
// game keeps a short GE list for each. So these blocks set a picture
// themselves, add what they draw to what is there, and put all back after.
// Their corners are written each vblank, to face the eye.
constexpr std::uint32_t kFlameMark = 0x4D414C46u;   // "FLAM"
constexpr std::uint32_t kFlameTextures[2] = {26u, 24u}, kFlameNominal = 10u;   // the third is the group's own (mesh 3, material 0)
enum FlameWord : std::uint32_t { kFwTexture = 6, kFwBlend = 15, kFwPrim = 19, kFwAfter = 20, kFwRestore = 24, kFwMark = 35, kFwCount = 40 };
struct Glow { Vec at; float half; bool floor; Vec colour; };
std::vector<Glow> glows() {
    std::vector<Glow> g;
    for (const Fire &f : kFires) {
        if (f.flame == 0.0f) continue;
        const bool big = f.flame > 90.0f;
        if (f.reach > 0.0f) g.push_back({{f.at.x, f.at.y + f.flame * 0.35f, f.at.z}, big ? 330.0f : 105.0f, false, big ? Vec{0.60f, 0.42f, 0.22f} : Vec{0.55f, 0.40f, 0.22f}});
        if (f.reach > 0.0f && f.at.y < 150.0f) g.push_back({{f.at.x - (big ? 130.0f : 0.0f), 9.0f, f.at.z + (big ? 130.0f : 0.0f)}, big ? 420.0f : 170.0f, true, {0.42f, 0.27f, 0.12f}});
    }
    return g;
}
ExtraGroup flame_group(int which, std::size_t quads) {
    ExtraGroup g;
    g.mesh = 3;
    g.material = 0;
    const std::uint32_t vat = (kFwCount * 4u + 15u) & ~15u, iat = vat + static_cast<std::uint32_t>(quads) * 80u;
    std::array<std::uint32_t, kFwCount> w{};
    w[0] = 0x14000000u;
    w[1] = 0x10000000u;
    w[2] = 0x02000000u | iat;
    w[3] = 0x01000000u | vat;
    w[4] = 0x1200119Au;
    w[5] = 0x9B000000u;
    w[14] = 0xCB000000u;                         // TEXFLUSH
    w[kFwBlend] = 0xDF0000A2u;                   // source by its alpha, plus all that is there
    w[kFwBlend + 1u] = 0xE0FFFFFFu;
    w[kFwBlend + 2u] = 0xE1FFFFFFu;
    w[kFwBlend + 3u] = 0xE7000001u;              // no depth written
    w[kFwPrim] = 0x04030000u;
    w[kFwAfter] = 0xE7000000u;
    std::copy(std::begin(kGameBlend), std::end(kGameBlend), w.begin() + kFwAfter + 1u);
    w[32] = 0xCB000000u;
    w[33] = 0x13000000u;
    w[34] = 0x0B000000u;
    w[kFwMark] = kFlameMark;
    w[kFwMark + 1u] = static_cast<std::uint32_t>(which);
    w[kFwMark + 2u] = static_cast<std::uint32_t>(quads);
    for (const std::uint32_t v : w) put32(g.block, v);
    g.block.resize(iat);
    for (std::size_t q = 0; q < quads; ++q)
        for (const int k : {0, 1, 2, 0, 2, 3}) put16(g.block, static_cast<std::uint16_t>(q * 4u + static_cast<std::size_t>(k)));
    while (g.block.size() % 16u != 0u) g.block.push_back(0);
    g.vertices_at = vat;
    g.indices_at = iat;
    return g;
}
std::size_t flame_count() { return static_cast<std::size_t>(std::count_if(std::begin(kFires), std::end(kFires), [](const Fire &f) { return f.flame > 0.0f; })); }

void push_flames(GuestMemory &m, const float *eye, const float *hunter) {
    static std::uint32_t known = 0u, block[2] = {};
    static float scale[3], uv[2];
    static unsigned now = 0u;
    ++now;
    const std::uint32_t model = m.load32(0x09D63AE0u);
    if (model != known) {
        known = model;
        block[0] = block[1] = 0u;
        // Another stage's program stands here at the Farm, and any number with it:
        // it was taken for an address (0x4604A03C) and the game stopped.
        if (model < 0x08800000u || (model & 3u) != 0u || !m.contains(model, 0x3DA60u)) return;   // (ours is in mod memory, past 0x0A000000)
        const std::uint32_t size = m.load32(model + 8u), lists = m.load32(0x09D63AE0u + 0x24u), count = m.load32(0x09D63AE0u + 0x28u);
        if (m.load32(model) != 0x006F6D70u) return;
        if (size < 0x3DA60u || size > 0x400000u || !m.contains(model, size) || count != 29u || lists < 0x08800000u || lists >= 0x0A000000u) return;
        Bytes all(size);
        m.copy_out(model, all);
        for (std::size_t p = 0; p + kFwCount * 4u <= all.size(); p += 16u)
            if (r32(all, p) == 0x14000000u && r32(all, p + kFwMark * 4u) == kFlameMark && r32(all, p + (kFwMark + 1u) * 4u) < 2u)
                block[r32(all, p + (kFwMark + 1u) * 4u)] = model + static_cast<std::uint32_t>(p);
        for (std::size_t k = 0; k < 3u; ++k) scale[k] = rf(all, 0x10u + 4u * k);
        for (std::size_t k = 0; k < 2u; ++k) uv[k] = rf(all, r32(all, 0x20u) + 3u * 0x18u + 4u * k);
        for (std::uint32_t which = 0; which < 2u; ++which) {
            if (block[which] == 0u) continue;
            for (std::uint32_t k = 0; k < 8u; ++k) {
                m.store32(block[which] + (kFwTexture + k) * 4u, m.load32(lists + kFlameTextures[which] * 32u + k * 4u));
                m.store32(block[which] + (kFwRestore + k) * 4u, m.load32(lists + kFlameNominal * 32u + k * 4u));
            }
        }
        std::fprintf(stderr, "[canteen] flames %s\n", block[0] != 0u && block[1] != 0u ? "lit" : "not found");
    }
    if (block[0] == 0u || block[1] == 0u || eye == nullptr) return;
    // As the free things of the room: in sight from the hall, or in here.
    const bool seen = eye[2] < kFront || (hunter != nullptr && canteen_holds(hunter));
    static const std::vector<Glow> glow = glows();
    for (std::uint32_t which = 0; which < 2u; ++which) {
        const std::uint32_t quads = m.load32(block[which] + (kFwMark + 2u) * 4u);
        m.store32(block[which] + kFwPrim * 4u, 0x04030000u | (seen ? quads * 6u : 0u));
        if (!seen) continue;
        std::uint32_t v = block[which] + (m.load32(block[which] + 12u) & 0xFFFFFFu);
        const auto corner = [&](const Vec &p, float tu, float tv, std::uint16_t colour) {
            m.store16(v, static_cast<std::uint16_t>(std::clamp(std::lround(tu / uv[0] * 32768.0f), 0l, 65535l)));
            m.store16(v + 2u, static_cast<std::uint16_t>(std::clamp(std::lround(tv / uv[1] * 32768.0f), 0l, 65535l)));
            m.store32(v + 4u, colour);
            m.store32(v + 8u, std::bit_cast<std::uint32_t>(p.x / scale[0]));
            m.store32(v + 12u, std::bit_cast<std::uint32_t>(p.y / scale[1]));
            m.store32(v + 16u, std::bit_cast<std::uint32_t>(p.z / scale[2]));
            v += 20u;
        };
        const auto across = [&](const Vec &at, float half) {
            const float dx = at.x - eye[0], dz = at.z - eye[2], len = std::max(1.0f, std::hypot(dx, dz));
            return Vec{-dz / len * half, 0.0f, dx / len * half};
        };
        const auto rgb = [](const Vec &c, float k) {
            const auto level = [k](float of) { return static_cast<unsigned>(std::clamp(std::lround(of * k * 15.0f), 0l, 15l)); };
            return static_cast<std::uint16_t>(0xF000u | level(c.z) << 8 | level(c.y) << 4 | level(c.x));
        };
        unsigned n = 0u;
        if (which == 0u) {
            for (const Fire &f : kFires) {
                if (f.flame == 0.0f) continue;
                const unsigned cell = (now / 4u + n++ * 7u) % 16u;
                const float u0 = static_cast<float>(cell % 4u) * 0.25f + 0.008f, v0 = static_cast<float>(cell / 4u) * 0.25f + 0.008f;
                const Vec r = across(f.at, f.flame * 0.5f);
                const float low = f.at.y - f.flame * 0.12f, top = low + f.flame;
                corner({f.at.x - r.x, top, f.at.z - r.z}, u0, v0, 0xFFFFu);
                corner({f.at.x + r.x, top, f.at.z + r.z}, u0 + 0.234f, v0, 0xFFFFu);
                corner({f.at.x + r.x, low, f.at.z + r.z}, u0 + 0.234f, v0 + 0.234f, 0xFFFFu);
                corner({f.at.x - r.x, low, f.at.z - r.z}, u0, v0 + 0.234f, 0xFFFFu);
            }
            continue;
        }
        for (const Glow &g : glow) {
            const float t = static_cast<float>(now) * 0.11f + static_cast<float>(n++) * 1.7f;
            const std::uint16_t c = rgb(g.colour, 0.92f + 0.05f * std::sin(t) + 0.04f * std::sin(t * 2.7f));
            const Vec r = g.floor ? Vec{g.half, 0.0f, 0.0f} : across(g.at, g.half);
            const Vec d = g.floor ? Vec{0.0f, 0.0f, g.half} : Vec{0.0f, -g.half, 0.0f};
            corner({g.at.x - r.x - d.x, g.at.y - d.y, g.at.z - r.z - d.z}, 0.02f, 0.02f, c);
            corner({g.at.x + r.x - d.x, g.at.y - d.y, g.at.z + r.z - d.z}, 0.98f, 0.02f, c);
            corner({g.at.x + r.x + d.x, g.at.y + d.y, g.at.z + r.z + d.z}, 0.98f, 0.98f, c);
            corner({g.at.x - r.x + d.x, g.at.y + d.y, g.at.z - r.z + d.z}, 0.02f, 0.98f, c);
        }
    }
}

constexpr float kTableX = 4908.0f, kTableZ = 5370.0f;
constexpr Thing kCounter{{4000, -8, 5028}, {4158, 175, 5496}};       // where quests are taken
constexpr Thing kShelves{{3735, -8, 4955}, {3858, 285, 5570}};       // behind it, with all on them
constexpr Thing kJars{{4530, -8, 4445}, {4745, 100, 4510}};
constexpr Thing kPots{{5915, -8, 4495}, {6115, 100, 4600}};
constexpr Thing kHearthThing{{3728, -20, 4338}, {4400, 720, 5016}};   // the great hearth, across its corner
constexpr Thing kBoard{{4320, 22, 4540}, {4742, 400, 4742}};          // the board with its papers, tusk and horned skull
constexpr Thing kStove{{4760, -8, 4360}, {5015, 300, 4665}};          // the Felynes' stove with its curtains
constexpr Thing kLarder{{5700, -8, 4880}, {6166, 470, 5352}};         // shelves, skull, cloth and log
constexpr Thing kStand{{4120, -8, 5478}, {4190, 140, 5545}};          // a fire bowl on its stand
constexpr Thing kBowl{{4776, 84, 5052}, {4824, 135, 5106}};           // the bowl alone
constexpr Thing kSacks{{5290, 240, 4400}, {5560, 320, 4445}};         // strung up
constexpr Thing kNoren{{4798, 230, 4640}, {5050, 350, 4656}};
constexpr Thing kRug{{4185, 1, 5725}, {4510, 8, 5990}};   // the carpet where the old way out was
constexpr Thing kJar{{4600, -8, 5680}, {4680, 80, 5750}};

class Mover {
public:
    // facing: where the eye must be (all zero: anywhere). mark: as Group's.
    explicit Mover(const Bytes &pmo, std::uint32_t mark = kMark, const Plane &facing = {}, const Plane &room = {}) : pmo_(pmo), mark_(mark), facing_(facing), room_(room) {
        for (int mesh = 1; mesh < 4; ++mesh) for (const ModelTriangle &t : model_triangles(pmo, mesh)) all_.push_back({mesh, t});
    }
    // What stands in the box, turned by quarters about (x, z) and moved by (dx, dz).
    // Flat things (rugs) are laid on the boards, all else leaves its floor behind.
    void put(const Thing &t, float x, float z, int quarters, float dx, float dz, bool flat = false, float dy = 0.0f) {
        static constexpr int cs[4] = {1, 0, -1, 0}, sn[4] = {0, 1, 0, -1};
        const float c = static_cast<float>(cs[quarters & 3]), s = static_cast<float>(sn[quarters & 3]);
        for (const auto &[mesh, tri] : all_) {
            // The hall's walls, ground and roof stay, whatever stands before them.
            if (mesh == 1 && !flat && (tri.material == 1 || tri.material == 6 || tri.material == 7 || tri.material == 11)) continue;
            bool in = true, low = true;
            for (const auto &p : tri.corner) {
                in = in && p.x > t.lo.x && p.x < t.hi.x && p.y > t.lo.y && p.y < t.hi.y && p.z > t.lo.z && p.z < t.hi.z;
                low = low && p.y < 10.0f;
            }
            if (!in || low != flat) continue;   // the floor's own boards stay
            std::array<Group::Corner, 3> out;
            for (std::size_t k = 0; k < 3u; ++k) {
                auto p = tri.corner[k];
                if (mesh == 2 && tri.material == 12 && p.x < 4680.0f && p.z > 4605.0f) p.z -= 24.0f;   // the board's papers hang 25 before it
                const float rx = p.x - x, rz = p.z - z;
                out[k] = {Vec{x + dx + rx * c - rz * s, p.y + dy + (flat ? 7.0f : 0.0f), z + dz + rx * s + rz * c}, p.u, p.v, p.colour};
            }
            const auto key = std::make_pair(mesh, tri.material);
            auto it = groups_.find(key);
            if (it == groups_.end()) {
                it = groups_.emplace(key, Group(pmo_, mesh, tri.material, room_, true, mark_)).first;
                it->second.colour = firelight;
                it->second.facing = facing_;
            }
            it->second.triangle(out);
            ++count_;
        }
    }
    void finish(std::vector<ExtraGroup> &out) const { for (const auto &[key, g] : groups_) g.finish(out); }
    int count() const { return count_; }

private:
    const Bytes &pmo_;
    std::uint32_t mark_;
    Plane facing_, room_;
    std::vector<std::pair<int, ModelTriangle>> all_;
    std::map<std::pair<int, std::uint8_t>, Group> groups_;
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
    block(w, 5676.0f, 7130.0f, kRight, kBack);    // the larder
    fence(w, 5400.0f, kFront, kRight, 6776.0f);   // the hearth, across its corner
    block(w, kLeft, 7195.0f, 4105.0f, 7480.0f);   // the stove
    for (const Fire &f : kFires) if (f.at.y == 112.0f) block(w, f.at.x - 38.0f, f.at.z - 38.0f, f.at.x + 38.0f, f.at.z + 38.0f);
    for (const float x : kPosts) block(w, x - 24.0f, kRidgeZ - 24.0f, x + 24.0f, kRidgeZ + 24.0f);
    return w;
}

constexpr std::uint32_t kHallRecord = 0x09D63AE0u, kWallPointer = 0x09D19A90u, kHits = 0x53544948u;
// The way out: the sixth of the stage's spots, type 1.
constexpr std::uint32_t kZones = 0x09999900u;
constexpr std::uint32_t kExit = 0x09D63518u + 5u * 24u;
constexpr float kExitZ = 5837.0f, kExitNow = kBack - 60.0f;
// Where the game puts whoever comes in: 139 before that spot, looking into the
// hall. With the door moved he comes in as far before the new one (the owner,
// 2026-12-24). PSPRECOMP_MHFU_HALL_ARRIVE=0 leaves him in the old place (a control).
constexpr Vec kArrival{4322.0f, 5.0f, 5698.0f};
bool g_arrival_open = false, g_arrival_ready = false;
Vec g_arrival{};
void arrive(const float *hunter) {
    if (!g_arrival_open || hunter == nullptr) return;
    // Until the game has placed him he still has the village's numbers.
    if (hunter[0] < 2800.0f || hunter[0] > 7500.0f || hunter[2] < 2000.0f || hunter[2] > 8000.0f || std::fabs(hunter[1]) > 60.0f) return;
    g_arrival_open = false;   // the first place he has in the hall decides
    if (std::hypot(hunter[0] - kArrival.x, hunter[2] - kArrival.z) > 60.0f) return;
    g_arrival = {hunter[0], hunter[1], hunter[2] + kExitNow - kExitZ};
    g_arrival_ready = true;
    std::fprintf(stderr, "[canteen] comes in by the new door: (%.0f, %.0f) -> (%.0f, %.0f)\n", hunter[0], hunter[2], g_arrival.x, g_arrival.z);
}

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

std::uint16_t canteen_shade(const float at[3], std::uint16_t baked) {
    if (at[0] < 4040.0f || at[0] > 4730.0f || at[1] > kPlate || at[2] < 5690.0f || at[2] > 6060.0f) return baked;
    const Vec fires = firelight({at[0], at[1], at[2]});
    const auto level = [&](unsigned shift, float most) {
        return static_cast<std::uint16_t>(std::min<long>(baked >> shift & 15u, std::lround(most * 15.0f)) << shift);
    };
    return static_cast<std::uint16_t>((baked & 0xF000u) | level(8u, fires.z) | level(4u, fires.y) | level(0u, fires.x));
}

void canteen_groups(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out) {
    // The front between the two rooms, seen from the hall: as in hall_front
    // (mhfu_map_look.cpp), but for the openings.
    constexpr Plane hall{0.0f, 0.0f, -1.0f, -kFront}, never{0.0f, 0.0f, -1.0f, 1e9f};
    const Vec north{4900.0f, 200.0f, 5300.0f}, south{4900.0f, 200.0f, 6700.0f};
    constexpr float roof_z = 5600.0f, roof_y = 546.0f;
    Group plaster(pmo, 1, 1, hall, true, kMarkCanteen), timber(pmo, 1, 13, hall, true, kMarkCanteen), roof(pmo, 1, 7, hall, true, kMarkCanteen);
    Group plaster_s(pmo, 1, 1, never, true, kMarkCanteen), timber_s(pmo, 1, 13, never, true, kMarkCanteen);
    plaster_s.colour = timber_s.colour = firelight;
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
    constexpr int kPanels = 16;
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
        for (const float at : {kLeft + 22.0f, 5190.0f, kRight - 40.0f, kWindows[0].a - 20.0f, kWindows[1].b + 20.0f})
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
    for (Group *g : {&in_plaster, &in_timber, &in_roof, &boards, &porch, &far_plaster, &far_timber, &side_plaster, &side_timber}) g->colour = firelight;
    // The floor: boards from wall to wall.
    constexpr int fx = 26, fz = 18;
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
    for (int i = -4; i < fx + 4; ++i)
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
        beam(side_timber, {at, kPlate, kFront}, {at, kPlate, kBack}, 40.0f, 0.85f, south, false, 212.0f, 232.0f);
        for (int k = 0; k <= 4; ++k) {
            const float z = std::lerp(kFront + 22.0f, kBack - 22.0f, static_cast<float>(k) / 4.0f);
            beam(side_timber, {at, -4.0f, z}, {at, roof_at(z), z}, 44.0f, 0.95f, south, false, 212.0f, 232.0f);
        }
    }
    const auto far_light = [](float a, float b) { return [=](float t, float y) { return glow(std::lerp(a, b, t), y, kBack - 40.0f); }; };
    wall(far_plaster, {kLeft, kBack, kDoor0, kBack, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, far_light(kLeft, kDoor0), 170.0f, 3}, south);
    wall(far_plaster, {kDoor1, kBack, kRight, kBack, level(-4.0f), level(kPlate), 250.0f, 311.0f, 311.0f, far_light(kDoor1, kRight), 170.0f, 3}, south);
    wall(far_timber, {kDoor0, kBack, kDoor1, kBack, level(kLintel), level(kPlate), 212.0f, 232.0f, kPlate, far_light(kDoor0, kDoor1), 170.0f, 1}, south);
    wall(far_timber, {kLeft, kBack, kRight, kBack, level(kPlate), level(kEaves + 6.0f), 212.0f, 232.0f, kEaves, far_light(kLeft, kRight), 170.0f, 1}, south);
    constexpr float fw = kBack - 5.0f;
    beam(far_timber, {kLeft, kPlate, fw}, {kRight, kPlate, fw}, 40.0f, 0.85f, south, true, 212.0f, 232.0f);
    for (const float at : {kLeft + 22.0f, 4880.0f, 5290.0f, 5700.0f, kRight - 22.0f})
        beam(far_timber, {at, -4.0f, fw - 1.0f}, {at, kEaves, fw - 1.0f}, 44.0f, 0.95f, south, true, 212.0f, 232.0f);
    for (const float at : {kDoor0 - 14.0f, kDoor1 + 14.0f}) beam(far_timber, {at, -4.0f, fw - 2.0f}, {at, kPlate, fw - 2.0f}, 40.0f, 0.75f, south, true, 212.0f, 232.0f);
    beam(far_timber, {kDoor0 - 34.0f, kLintel, fw - 2.0f}, {kDoor1 + 34.0f, kLintel, fw - 2.0f}, 34.0f, 0.7f, south, true, 212.0f, 232.0f);
    // The way out, as one sees it from in here: the door's two leaves open on to a
    // small porch, then snow with a fence, and the hall's landscape (mesh 0) round it.
    // (It was that landscape alone, close behind the opening, and looked like a screen.)
    // The clouds' corner of the picture is the snow.
    {
        constexpr float mid = (kDoor0 + kDoor1) * 0.5f, edge = kBack + 230.0f, ground_y = -26.0f;
        const Vec yard{mid, 120.0f, kBack + 60.0f};
        Group wood(pmo, 1, 13, inside, true);
        wood.tint = {0.90f, 0.95f, 1.0f};
        const auto day = [](float t, float) { return 0.42f + 0.40f * t; };
        for (const float s : {-1.0f, 1.0f}) {
            const float hinge = mid + s * (kDoor1 - mid), far_x = hinge + s * 34.0f, far_z = kBack + 176.0f;
            wall(wood, {hinge, kBack, far_x, far_z, level(4.0f), level(kLintel - 3.0f), 212.0f, 232.0f, kLintel, day, 90.0f, 1}, yard);
            for (const float y : {52.0f, 206.0f}) beam(wood, {hinge - s * 4.0f, y, kBack + 6.0f}, {far_x - s * 4.0f, y, far_z - 6.0f}, 20.0f, 0.5f, yard, false, 212.0f, 232.0f);
            box(wood, {mid + s * 205.0f - 13.0f, ground_y, edge - 26.0f}, {mid + s * 205.0f + 13.0f, 300.0f, edge}, 0.55f);
        }
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 2; ++j) {
                const auto at = [&](int a, int b) {
                    const float px = mid + 240.0f * (static_cast<float>(a) * 0.5f - 1.0f), pz = std::lerp(kBack, edge, static_cast<float>(b) * 0.5f);
                    return Vertex{{px, 4.0f, pz}, pz / 165.0f, px / 163.0f, 0.55f + 0.2f * static_cast<float>(b)};
                };
                wood.quad({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)}, yard);
                const auto over = [&](int a, int b) {
                    Vertex v = at(a, b);
                    v.p.y = 312.0f - 16.0f * static_cast<float>(b);
                    v.light = 0.22f + 0.1f * static_cast<float>(b);
                    return v;
                };
                wood.quad({over(i, j), over(i + 1, j), over(i + 1, j + 1), over(i, j + 1)}, yard);
            }
        // Boards hang from the roof in front and at both sides: over the landscape there is nothing.
        wall(wood, {mid - 240.0f, edge - 2.0f, mid + 240.0f, edge - 2.0f, level(196.0f), level(286.0f), 212.0f, 232.0f, 286.0f, [](float, float y) { return 0.44f - 0.0018f * (y - 196.0f); }, 120.0f, 1}, yard);
        for (const float s : {-1.0f, 1.0f})
            wall(wood, {mid + s * 240.0f, kBack, mid + s * 240.0f, edge, level(196.0f), level(312.0f), 212.0f, 232.0f, 312.0f, [](float t, float) { return 0.22f + 0.14f * t; }, 120.0f, 1}, yard);
        // The snow and what is round it, in a half circle: no wider than one sees through the door.
        struct Ring { float r, y, light; };
        static constexpr Ring rings[] = {{0.0f, ground_y, 1.0f}, {420.0f, ground_y, 1.0f}, {700.0f, -2.0f, 0.93f}, {1000.0f, 62.0f, 0.86f}, {1300.0f, 96.0f, 0.97f}};
        constexpr int kParts = 10;
        const auto out_there = [&](int i, float r, float y) {
            const float a = 3.14159265f * (static_cast<float>(i) / kParts - 0.5f);
            return Vec{mid + r * std::sin(a), y, edge - 40.0f + r * std::cos(a)};
        };
        // The picture's two sides do not join: it is laid to and fro. Once over all that
        // is straight ahead: where it turned back there, a hill stood beside its own mirror image.
        static constexpr float across[kParts + 1] = {0.745f, 0.5f, 0.255f, 0.01f, 0.255f, 0.5f, 0.745f, 0.99f, 0.745f, 0.5f, 0.255f};
        outside.facing = inside;
        for (int i = 0; i < kParts; ++i) {
            for (std::size_t j = 0; j + 1u < std::size(rings); ++j) {
                const auto at = [&](int k, const Ring &g) { return Vertex{out_there(k, g.r, g.y + (g.r > 500.0f && k % 2 == 1 ? 18.0f : 0.0f)), 0.02f + 0.07f * static_cast<float>(k % 3), 0.02f + 0.00012f * g.r, g.light}; };
                lay_quad(outside, {at(i, rings[j]), at(i + 1, rings[j]), at(i + 1, rings[j + 1u]), at(i, rings[j + 1u])}, yard);
            }
            const auto view = [&](int k, float y, float v) { return Vertex{out_there(k, 1300.0f, y), across[k], v, 1.0f}; };
            // No higher, and lower at the sides: over the roof or past it it would show from the hall.
            const auto top = [](int k) { return k > 2 && k < kParts - 2 ? 820.0f : k == 2 || k == kParts - 2 ? 640.0f : 400.0f; };
            lay_quad(outside, {view(i, 40.0f, 0.99f), view(i + 1, 40.0f, 0.99f), view(i + 1, top(i + 1), 0.01f), view(i, top(i), 0.01f)}, yard);
        }
        // The fence, with snow on its rail.
        constexpr float fence_z = edge + 330.0f;
        for (int k = -4; k <= 4; ++k) {
            if (k == 0) continue;
            const float px = mid - 40.0f + 150.0f * static_cast<float>(k);
            box(wood, {px - 9.0f, ground_y, fence_z - 9.0f}, {px + 9.0f, 66.0f, fence_z + 9.0f}, 0.6f);
        }
        for (const float s : {-1.0f, 1.0f}) {
            const float a = mid - 40.0f + s * 140.0f, b = mid - 40.0f + s * 640.0f;
            for (const float y : {14.0f, 48.0f}) beam(wood, {a, y, fence_z - 11.0f}, {b, y, fence_z - 11.0f}, 13.0f, 0.6f, yard, true, 212.0f, 232.0f);
            lay_quad(outside, {Vertex{{a, 54.0f, fence_z - 12.0f}, 0.03f, 0.10f, 0.9f}, Vertex{{b, 54.0f, fence_z - 12.0f}, 0.26f, 0.10f, 0.9f}, Vertex{{b, 63.0f, fence_z - 8.0f}, 0.26f, 0.06f, 1.0f}, Vertex{{a, 63.0f, fence_z - 8.0f}, 0.03f, 0.06f, 1.0f}}, yard);
        }
        wood.finish(out);
    }
    // The roof: two slopes, seen from below.
    for (int k = 0; k < kPanels; ++k)
        for (int r = 0; r < 8; ++r) {
            const auto at = [&](int i, int j) {
                const float px = std::lerp(kLeft, kRight, static_cast<float>(i) / kPanels), pz = std::lerp(kFront, kBack, static_cast<float>(j) / 8.0f);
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

    // What stands or hangs near the hall: out of its own camera's way.
    constexpr Plane from_south{0.0f, 0.0f, 1.0f, kFront};
    Mover furniture(pmo), front_things(pmo, kMarkCanteen, {}, hall), on_front(pmo, kMarkCanteen, from_south, hall);
    for (const CanteenTable &t : kCanteenTables) {
        furniture.put(kTable, kTableX, kTableZ, 0, t.x - kTableX, t.z - kTableZ);
        // A fire bowl over it, on two chains from the beam.
        furniture.put(kBowl, 4802.0f, 5079.0f, 0, t.x - 4802.0f, t.z - 5079.0f, false, kBowlY - 86.0f);
        for (const float s : {-1.0f, 1.0f}) box(in_timber, {t.x + s * 17.0f - 1.5f, kBowlY + 14.0f, t.z - 1.5f}, {t.x + s * 17.0f + 1.5f, roof_at(t.z), t.z + 1.5f}, 0.5f);
    }
    front_things.put(kHearthThing, 3730.0f, 4340.0f, 1, kRight - 3730.0f, kFront - 4340.0f);
    on_front.put(kBoard, 4540.0f, 4572.0f, 0, 4750.0f - 4540.0f, kFront + 6.0f - 4572.0f);
    for (const Fire &f : kFires) if (f.at.y == 112.0f) (f.at.z < 6300.0f ? front_things : furniture).put(kStand, 4154.5f, 5509.5f, 0, f.at.x - 4154.5f, f.at.z - 5509.5f);
    furniture.put(kCounter, 4080.0f, 5262.0f, 0, -72.0f, 6795.0f - 5262.0f);
    furniture.put(kShelves, 3797.0f, 5262.0f, 0, 42.0f, 6795.0f - 5262.0f);
    furniture.put(kStove, 4887.0f, 4510.0f, 3, 3950.0f - 4887.0f, 7340.0f - 4510.0f);
    furniture.put(kLarder, 5930.0f, 5100.0f, 0, -34.0f, 2240.0f);
    furniture.put(kRug, 4350.0f, 5857.0f, 0, -18.0f, 7425.0f - 5857.0f, true, -4.0f);
    furniture.put(kJar, 4640.0f, 5715.0f, 0, 3850.0f - 4640.0f, 7110.0f - 5715.0f);
    // Over the counter: cloths and sacks on a beam.
    box(in_timber, {4056.0f, 326.0f, 6520.0f}, {4076.0f, 346.0f, 7070.0f});
    for (const float z : {6528.0f, 7062.0f}) box(in_timber, {4054.0f, 0.0f, z - 11.0f}, {4078.0f, 400.0f, z + 11.0f});
    furniture.put(kNoren, 4923.0f, 4648.0f, 1, 4068.0f - 4923.0f, 6662.0f - 4648.0f);
    furniture.put(kNoren, 4923.0f, 4648.0f, 1, 4068.0f - 4923.0f, 6920.0f - 4648.0f);
    furniture.put(kSacks, 5424.0f, 4421.0f, 1, 3985.0f - 5424.0f, 6795.0f - 4421.0f, false, 20.0f);
    box(in_timber, {3976.0f, 334.0f, 6520.0f}, {3992.0f, 350.0f, 7070.0f});

    // Rugs: the red one before the hearth, the hall's own at the door.
    Group red(pmo, 3, 0, {}, true), yellow(pmo, 3, 4, {}, true);
    red.colour = yellow.colour = firelight;
    const auto rug = [&](Group &g, float cx, float cz, float half, float along, float turn) {
        const Vec a{std::cos(turn) * half, 0.0f, std::sin(turn) * half}, b{-std::sin(turn) * along, 0.0f, std::cos(turn) * along};
        const auto p = [&](float i, float j) { return Vec{cx + a.x * i + b.x * j, 8.0f, cz + a.z * i + b.z * j}; };
        g.quad({Vertex{p(-1, -1), 0.01f, 0.01f, 1.0f}, Vertex{p(1, -1), 0.99f, 0.01f, 1.0f}, Vertex{p(1, 1), 0.99f, 0.99f, 1.0f}, Vertex{p(-1, 1), 0.01f, 0.99f, 1.0f}}, Vec{cx, 200.0f, cz});
    };
    rug(red, 5585.0f, 6600.0f, 205.0f, 205.0f, -0.7854f);
    rug(yellow, 4332.0f, 6560.0f, 150.0f, 200.0f, 0.0f);
    // Bare stone round the hearth.
    Group stone(pmo, 1, 0, {}, true), ground(pmo, 1, 6, {}, true);
    stone.colour = ground.colour = firelight;
    for (Group *g : {&ground, &stone}) {
        const auto p = [&](float px, float pz) { return Vertex{{px, g == &stone ? 6.5f : 6.0f, pz}, px / 260.0f, pz / 260.0f, 1.0f}; };
        g->quad({p(5390.0f, kFront), p(kRight, kFront), p(kRight, 6786.0f), p(5760.0f, 6416.0f)}, Vec{5700.0f, 300.0f, 6300.0f});
    }
    // Blue banners: a quarter of one, mirrored, as the hall's own.
    Group cloth(pmo, 3, 2, {}, true), cloth_front(pmo, 3, 2, hall, true, kMarkCanteen), cloth_far(pmo, 3, 2, inside, true);
    cloth.colour = cloth_front.colour = cloth_far.colour = [](const Vec &p) { const Vec c = firelight(p); return Vec{std::min(1.0f, c.x * 1.25f), std::min(1.0f, c.y * 1.35f), std::min(1.0f, c.z * 1.7f)}; };
    const auto banner = [&](Group &g, const Vec &c, const Vec &half, float up, const Vec &in) {
        for (const float i : {-1.0f, 1.0f})
            for (const float j : {-1.0f, 1.0f}) {
                const auto p = [&](float a, float b, float u, float v) { return Vertex{{c.x + half.x * a, c.y + up * b, c.z + half.z * a}, u, v, 1.0f}; };
                g.quad({p(i, j, 0.51f, 0.51f), p(0, j, 0.99f, 0.51f), p(0, 0, 0.99f, 0.99f), p(i, 0, 0.51f, 0.99f)}, in);
            }
    };
    banner(cloth_front, {3960.0f, 205.0f, kFront + 8.0f}, {105.0f, 0.0f, 0.0f}, 92.0f, south);
    banner(cloth, {kRight - 10.0f, 200.0f, 6960.0f}, {0.0f, 0.0f, 105.0f}, 95.0f, south);
    banner(cloth_far, {5085.0f, 200.0f, kBack - 10.0f}, {105.0f, 0.0f, 0.0f}, 95.0f, south);
    banner(cloth_far, {5495.0f, 200.0f, kBack - 10.0f}, {105.0f, 0.0f, 0.0f}, 95.0f, south);
    // The Felynes' short cloths over the way out.
    for (int k = 0; k < 3; ++k) {
        const float a = std::lerp(kDoor0, kDoor1, static_cast<float>(k) / 3.0f) + 2.0f, b = a + (kDoor1 - kDoor0) / 3.0f - 4.0f, z = kBack - 12.0f;
        cloth_far.quad({Vertex{{a, 252.0f, z}, 0.02f, 0.515f, 1.0f}, Vertex{{b, 252.0f, z}, 0.485f, 0.515f, 1.0f}, Vertex{{b, 184.0f, z + 4.0f}, 0.485f, 0.985f, 1.0f}, Vertex{{a, 184.0f, z + 4.0f}, 0.02f, 0.985f, 1.0f}}, south);
    }
    for (const Group *g : {&plaster, &timber, &roof, &plaster_s, &timber_s, &in_plaster, &in_timber, &in_roof, &boards, &porch, &outside, &far_plaster, &far_timber, &side_plaster, &side_timber}) g->finish(out);
    for (const Group *g : {&ground, &stone, &red, &yellow, &cloth, &cloth_front, &cloth_far}) g->finish(out);
    for (const Mover *f : {&furniture, &front_things, &on_front}) f->finish(out);
    out.push_back(flame_group(1, glows().size()));
    out.push_back(flame_group(0, flame_count()));
    std::fprintf(stderr, "[canteen] built: %zu groups, %d triangles of the hall's furniture\n", out.size(), furniture.count() + front_things.count() + on_front.count());
}

namespace {
// Where the player may sit: four of the hall's spots (24 bytes from kExit: u16
// number, u16 type, x y z, radius, facing; type 8 is a seat, type 0 ends
// them). The game reads the records each time but goes on with the table it
// found when the hall was loaded, so no seats can be added: the four go to the
// table nearest the player. One that is taken has no radius, so no prompt.
constexpr std::uint32_t kSpotSize = 24u, kSeatType = 8u;
constexpr float kSeatRadius = 75.0f;
std::uint32_t g_taken = 0u;

void push_seats(GuestMemory &m, const float *hunter) {
    // PSPRECOMP_MHFU_HALL_SEATS=0: the player's seats stay at the hall's own table, taken or not (a control).
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_HALL_SEATS"); return v == nullptr || *v != '0'; }();
    if (!on || hunter == nullptr) return;
    std::array<std::uint32_t, 4> at{};   // by the game's number: 0 and 1 on the east side, 2 and 3 west
    for (std::uint32_t k = 0; k < 16u && m.load16(kExit + k * kSpotSize + 2u) != 0u; ++k) {
        const std::uint32_t r = kExit + k * kSpotSize;
        if (m.load16(r + 2u) == kSeatType && m.load16(r) < 4u) at[m.load16(r)] = r;
    }
    if (std::find(at.begin(), at.end(), 0u) != at.end()) return;
    // The hall's own, then the dining room's; a table keeps them until another is clearly nearer.
    static int now = 0;
    const auto middle = [](int t) { return t == 0 ? CanteenTable{kTableX, kTableZ} : kCanteenTables[t - 1]; };
    const auto far = [&](int t) { const CanteenTable c = middle(t); return std::hypot(hunter[0] - c.x, hunter[2] - c.z); };
    int best = now;
    for (int t = 0; t < kCanteenSeats / 4; ++t) if (far(t) < far(best) - (best == now ? 40.0f : 0.0f)) best = t;
    if (best != now) std::fprintf(stderr, "[canteen] the seats are at table %d\n", best);
    now = best;
    const CanteenTable c = middle(now);
    for (std::uint32_t k = 0; k < 4u; ++k) {
        const auto put = [&](std::uint32_t to, float v) { m.store32(at[k] + to, std::bit_cast<std::uint32_t>(v)); };
        put(4u, c.x + (k < 2u ? 122.0f : -118.0f));
        put(12u, c.z + (k % 2u == 0u ? -110.0f : 90.0f));
        put(16u, (g_taken >> (static_cast<std::uint32_t>(now) * 4u + (k + 2u) % 4u) & 1u) != 0u ? 0.0f : kSeatRadius);
    }
}
}  // namespace

void canteen_taken(std::uint32_t taken) { g_taken = taken; }

bool canteen_take_arrival(float to[3]) {
    if (!g_arrival_ready) return false;
    g_arrival_ready = false;
    to[0] = g_arrival.x, to[1] = g_arrival.y, to[2] = g_arrival.z;
    return true;
}

void canteen_vblank(psprecomp::Runtime &rt, const float *eye, const float *hunter) {
    if (!canteen_on()) return;
    GuestMemory &m = rt.memory();
    push_flames(m, eye, hunter);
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
    if (ours != 0u && m.load32(kWallPointer) == ours) { push_seats(m, hunter); arrive(hunter); }
    const std::uint32_t pointer = m.load32(kWallPointer);
    // Another stage's walls are looked at again only now and then.
    static std::uint32_t looked = 0u;
    static unsigned wait = 0u;
    if (pointer < 0x08800008u || (pointer & 3u) != 0u || pointer == ours || (pointer == looked && wait-- != 0u)) return;
    looked = pointer;
    wait = 10u;
    const std::uint32_t at = pointer - 8u;
    if (!m.contains(at, 8u) || m.load32(at) != kHits) return;
    const std::uint32_t size = m.load32(at + 4u);
    if (size < 0x28u || size > 0x100000u || !m.contains(at, size)) return;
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
    static const bool by_new_door = [] { const char *v = std::getenv("PSPRECOMP_MHFU_HALL_ARRIVE"); return v == nullptr || *v != '0'; }();
    g_arrival_open = by_new_door && exit;
    g_arrival_ready = false;
    arrive(hunter);
    std::fprintf(stderr, "[canteen] open: %d walls of the hall gone, %zu new, the way out %s\n", gone, walls.size(), exit ? "moved" : "not found");
}

}  // namespace mhfu
