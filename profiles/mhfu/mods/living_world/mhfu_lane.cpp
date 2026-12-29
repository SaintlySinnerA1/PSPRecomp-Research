// The lower lane: land, houses, a work yard and the bridge to them (see the
// header). The houses follow the hunter's house: its roof's curve, its eaves
// 345 over the floor and its ridge 710, the ridge's raised ends, the timbered
// plaster and the snow with its wooden edge.

#include "mhfu_lane.hpp"

#include "mhfu_map_parts.hpp"
#include "mhfu_village_ground.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>
#include <utility>

namespace mhfu {
namespace {

using namespace map;

Vec operator+(const Vec &a, const Vec &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(const Vec &a, const Vec &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(const Vec &a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(const Vec &a, const Vec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(const Vec &a, const Vec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(const Vec &a) { return a * (1.0f / std::max(1e-6f, std::sqrt(dot(a, a)))); }
constexpr Vec kUp{0, 1, 0};

float smooth(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float hash(int k) {
    std::uint32_t h = static_cast<std::uint32_t>(k) * 374761393u + 0x1A4Eu;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

// A material of the village's: the mesh it belongs to and its number there.
struct Material { int mesh; std::uint8_t number; int texture; };
constexpr Material kPlaster{7, 2, 0}, kRoof{7, 1, 1}, kWood{7, 0, 2}, kGrass{9, 7, 18}, kDirt{9, 0, 21}, kPath{9, 4, 22},
    kDirtEdge{9, 6, 23}, kSnow{9, 2, 28}, kSnowPatch{1, 1, 26}, kTree{3, 0, 14}, kRock{9, 8, 25}, kCloth{14, 1, 13}, kStone{14, 6, 31}, kMountain{8, 0, 17}, kForest{8, 1, 16}, kBoulder{18, 2, 8}, kGoods{14, 5, 4};
constexpr int kDrawnIn = 14;  // the mesh the pieces hang on: the last one the village shows

// A part of a texture.
struct Rect { float u0, v0, u1, v1; };
constexpr Rect kPlanks{0.51f, 0.0f, 0.83f, 0.39f}, kBark{0.0f, 0.62f, 0.86f, 0.94f}, kDoor{0.0f, 0.0f, 0.255f, 0.48f},
    kEaves{0.27f, 0.78f, 0.99f, 0.98f}, kRake{0.0f, 0.0f, 0.2f, 0.75f}, kRoofSnow{0.27f, 0.02f, 0.99f, 0.68f},
    kPlainWall{0.58f, 0.34f, 0.93f, 0.66f}, kSheet{0.42f, 0.11f, 0.86f, 0.33f}, kHide{0.76f, 0.52f, 0.98f, 0.98f}, kWoven{0.005f, 0.67f, 0.165f, 0.99f}, kBoulderPart{0.45f, 0.25f, 0.95f, 0.9f},
    kOranges{0.015f, 0.68f, 0.155f, 0.965f}, kApples{0.185f, 0.69f, 0.335f, 0.965f}, kCabbages{0.355f, 0.69f, 0.495f, 0.965f}, kPeppers{0.53f, 0.7f, 0.67f, 0.965f};

struct Corner { Vec p; float u, v, light, blue = 0.0f, red = 0.0f, alpha = 1.0f; };
struct Tint { float light, red, blue; };

class Maker {
public:
    explicit Maker(const Bytes &pmo, int mesh = kDrawnIn) : mesh_(mesh) {
        for (std::size_t k = 0; k < 3u; ++k) scale_[k] = rf(pmo, 0x10u + 4u * k);
        for (std::size_t k = 0; k < 2u; ++k) uv_scale_[k] = rf(pmo, r32(pmo, 0x20u) + static_cast<std::size_t>(mesh) * 0x18u + 4u * k);
    }
    // PSPRECOMP_MHFU_LANE_DUMP=<file>: all that is drawn, a triangle a line, for the audit of
    // edges without a rail (profiles/mhfu/tools/open_edges.js).
    static std::FILE *dump() {
        static std::FILE *const file = [] { const char *path = std::getenv("PSPRECOMP_MHFU_LANE_DUMP"); return path != nullptr && *path != 0 ? std::fopen(path, "w") : nullptr; }();
        return file;
    }
    static void dump(char what, const float *a, const float *b, const float *c) {
        std::fprintf(dump(), "%c %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f\n", what, static_cast<double>(a[0]), static_cast<double>(a[1]), static_cast<double>(a[2]), static_cast<double>(b[0]), static_cast<double>(b[1]),
                     static_cast<double>(b[2]), static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2]));
    }
    void quad(const Material &m, const Corner &a, const Corner &b, const Corner &c, const Corner &d) {
        if (dump() != nullptr) { dump('l', &a.p.x, &b.p.x, &c.p.x); dump('l', &a.p.x, &c.p.x, &d.p.x); }
        const float du = std::floor(std::min({a.u, b.u, c.u, d.u}) + 1e-3f), dv = std::floor(std::min({a.v, b.v, c.v, d.v}) + 1e-3f);
        // In squares of the map, so that those behind the camera can be left out.
        // The country stays whole: each piece costs time too (squares of 2000 with
        // the country in them made 2218, and no gain).
        const auto square = [](float v) { return static_cast<int>(std::floor(v / kSquare)); };
        const int cell = seen_ != 0 || mesh_ != kDrawnIn ? 0 : square((a.p.x + c.p.x) * 0.5f) * 1000 + square((a.p.z + c.p.z) * 0.5f);
        Part *part = &parts_[{m.mesh, m.number, seen_, cell}].emplace_front_if_full();
        last_ = part;
        const auto base = static_cast<std::uint16_t>(part->vertices.size() / 12u);
        for (const Corner &q : {a, b, c, d}) {
            const auto uv = [](float v, float s) { return static_cast<std::uint16_t>(std::clamp(std::lround(v / s * 32768.0f), 0l, 65535l)); };
            const auto level = static_cast<std::uint16_t>(std::clamp(std::lround(q.light * 15.0f), 0l, 15l));
            put16(part->vertices, uv(q.u - du, uv_scale_[0]));
            put16(part->vertices, uv(q.v - dv, uv_scale_[1]));
            const auto part_of = [](float v) { return static_cast<std::uint32_t>(std::clamp(std::lround(v * 15.0f), 0l, 15l)); };
            put16(part->vertices, static_cast<std::uint16_t>(part_of(q.alpha) << 12 | part_of(q.light + q.blue) << 8 | static_cast<std::uint32_t>(level) << 4 | part_of(q.light + q.red)));
            const float p[3] = {q.p.x, q.p.y, q.p.z};
            for (std::size_t k = 0; k < 3u; ++k)
                put16(part->vertices, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(std::lround(p[k] / scale_[k] * 32768.0f), -32768l, 32767l))));
        }
        for (const int k : {0, 1, 2, 0, 2, 3}) part->indexes.push_back(static_cast<std::uint16_t>(base + k));
        triangles += 2;
    }
    void triangle(const Material &m, const Corner &a, const Corner &b, const Corner &c) {
        quad(m, a, b, c, c);
        Part &part = *last_;
        part.vertices.resize(part.vertices.size() - 12u);
        part.indexes.resize(part.indexes.size() - 3u);
        --triangles;
    }
    // A flat face with a part of a texture on it: a at (u0, v1), b along u, d along v.
    void face(const Material &m, const Vec &a, const Vec &b, const Vec &c, const Vec &d, const Rect &r, float low, float high) {
        quad(m, {a, r.u0, r.v1, low}, {b, r.u1, r.v1, low}, {c, r.u1, r.v0, high}, {d, r.u0, r.v0, high});
    }
    // A box: its middle and three half sides. Each face is lit by the way it points.
    void box(const Material &m, const Vec &c, const Vec &x, const Vec &y, const Vec &z, const Rect &r, float light = 1.0f) {
        const std::array<std::array<Vec, 3>, 3> axes{{{x, y, z}, {y, z, x}, {z, x, y}}};
        for (const auto &[n, p, q] : axes)
            for (const float side : {1.0f, -1.0f}) {
                const Vec o = c + n * side;
                // The long way of a face takes the texture's grain (u).
                const bool turn = dot(p, p) < dot(q, q);
                const Vec &a = turn ? q : p, &b = turn ? p : q;
                const float l = light * (0.72f + 0.28f * dot(unit(n * side), unit({0.35f, 0.85f, 0.4f})));
                face(m, o - a - b, o + a - b, o + a + b, o - a + b, r, l, l);
            }
    }
    // A log from a to b.
    void log(const Vec &a, const Vec &b, float radius, float light = 1.0f) {
        const Vec along = unit(b - a), side = unit(cross(std::fabs(along.y) > 0.9f ? Vec{1, 0, 0} : kUp, along)), up = cross(along, side);
        constexpr int kSides = 6;
        for (int k = 0; k < kSides; ++k) {
            const auto at = [&](int j) { const float t = 6.2831853f * static_cast<float>(j) / kSides; return side * std::cos(t) + up * std::sin(t); };
            const Vec n0 = at(k), n1 = at(k + 1);
            const float l = light * (0.66f + 0.34f * unit(n0 + n1).y);
            face(kWood, a + n0 * radius, b + n0 * radius, b + n1 * radius, a + n1 * radius, {kBark.u0, kBark.v0 + 0.05f * static_cast<float>(k), kBark.u1, kBark.v0 + 0.05f * static_cast<float>(k + 1)}, l, l);
            if (k < kSides / 2) {
                for (const Vec &e : {a, b}) quad(kWood, {e, 0.55f, 0.2f, light * 0.95f}, {e + n0 * radius, 0.6f, 0.2f, light * 0.8f}, {e + n1 * radius, 0.6f, 0.25f, light * 0.8f}, {e, 0.55f, 0.25f, light * 0.95f});
                for (const Vec &e : {a, b}) quad(kWood, {e, 0.55f, 0.2f, light * 0.95f}, {e - n0 * radius, 0.6f, 0.2f, light * 0.8f}, {e - n1 * radius, 0.6f, 0.25f, light * 0.8f}, {e, 0.55f, 0.25f, light * 0.95f});
            }
        }
    }
    void finish(std::vector<ExtraGroup> &out) const {
        // What can fade comes last: half faded before the ground was drawn, it kept
        // the ground behind it out, and one saw the sky there.
        for (const bool fading : {false, true})
        for (const auto &[key, list] : parts_)
            for (const Part &p : list.parts) {
                const auto &[mesh, material, seen, cell] = key;
                if ((seen >= kScreens) != fading) continue;
                if (fading) {
                    const Screen &s = screens_[static_cast<std::size_t>(seen - kScreens)];
                    out.push_back(faced_group(mesh_, material, p.vertices, p.indexes, {s.a.x, s.a.z, s.b.x, s.b.z}, {s.top, s.deep, 0, 0}, kMarkScreen));
                    out.back().material_mesh = mesh;
                    continue;
                }
                out.push_back(faced_group(mesh_, material, p.vertices, p.indexes, seen == kRound ? Plane{1, 0, 0, kLaneSide} : Plane{}, {}, seen == kRound ? kMarkRound : kMark));
                out.back().material_mesh = mesh;
            }
    }
    // What is made from here on is drawn always (0), or from the village's side
    // only while the player has turned the camera from the game's own view.
    static constexpr int kRound = 1;
    static constexpr float kLaneSide = 13300.0f;
    void seen(int how) { seen_ = how; }
    // Or as a screen fence from a to b (kMarkScreen).
    void screen(const Vec &a, const Vec &b, float top, float deep = 0.0f) {
        screens_.push_back({a, b, top, deep});
        seen_ = kScreens + static_cast<int>(screens_.size()) - 1;
    }
    int triangles = 0;

private:
    struct Part { Bytes vertices; std::vector<std::uint16_t> indexes; };
    struct Parts {
        std::vector<Part> parts;
        Part &emplace_front_if_full() {
            if (parts.empty() || parts.back().indexes.size() > 40000u) parts.emplace_back();
            return parts.back();
        }
    };
    float scale_[3]{}, uv_scale_[2]{};
    static constexpr float kSquare = 3000.0f;
    std::map<std::tuple<int, std::uint8_t, int, int>, Parts> parts_;
    Part *last_ = nullptr;   // where the last face went
    static constexpr int kScreens = 100;
    struct Screen { Vec a, b; float top, deep; };
    std::vector<Screen> screens_;
    int seen_ = 0, mesh_;
};

// ---- The lay of the land ----
// The lane's middle, from the bridge's end eastwards, and its height there.
struct Row { Vec p, along, north; float s; };
constexpr float kRowEvery = 125.0f;
const std::vector<Row> &rows() {
    static const std::vector<Row> list = [] {
        static constexpr Vec knots[] = {{13450, -95, 11055}, {13950, -130, 11080}, {14550, -190, 11350}, {15150, -240, 11780}, {15800, -255, 11980},
                                        {16500, -245, 11830}, {17150, -215, 11560}, {17800, -190, 11450}, {18350, -180, 11520}, {18950, -175, 11640}};
        constexpr int n = static_cast<int>(std::size(knots));
        std::vector<Vec> fine;
        for (int k = 0; k + 1 < n; ++k)
            for (int j = 0; j < 40; ++j) {
                const Vec a = knots[std::max(0, k - 1)], b = knots[k], c = knots[k + 1], d = knots[std::min(n - 1, k + 2)];
                const float t = static_cast<float>(j) / 40.0f;
                fine.push_back((b * 2.0f + (c - a) * t + (a * 2.0f - b * 5.0f + c * 4.0f - d) * (t * t) + (b * 3.0f - a - c * 3.0f + d) * (t * t * t)) * 0.5f);
            }
        fine.push_back(knots[n - 1]);
        float length = 0.0f;
        std::vector<float> at{0.0f};
        for (std::size_t k = 1; k < fine.size(); ++k) {
            const Vec d = fine[k] - fine[k - 1];
            at.push_back(length += std::hypot(d.x, d.z));
        }
        const int count = static_cast<int>(length / kRowEvery);
        std::vector<Row> r;
        std::size_t k = 1;
        for (int j = 0; j <= count; ++j) {
            const float s = length * static_cast<float>(j) / static_cast<float>(count);
            while (k + 1 < fine.size() && at[k] < s) ++k;
            const Vec d = fine[k] - fine[k - 1];
            r.push_back({fine[k - 1] + d * ((s - at[k - 1]) / (at[k] - at[k - 1])), {}, {}, s});
        }
        for (std::size_t j = 0; j < r.size(); ++j) {
            const Vec d = r[std::min(j + 1, r.size() - 1)].p - r[j == 0 ? 0 : j - 1].p;
            r[j].along = unit({d.x, 0, d.z});
            r[j].north = {r[j].along.z, 0, -r[j].along.x};
        }
        return r;
    }();
    return list;
}
float length() { return rows().back().s; }
Row row_at(float s) {
    const auto &r = rows();
    const float f = std::clamp(s / length(), 0.0f, 1.0f) * static_cast<float>(r.size() - 1u);
    const std::size_t k = std::min(static_cast<std::size_t>(f), r.size() - 2u);
    const float t = f - static_cast<float>(k);
    const auto mix = [t](const Vec &a, const Vec &b) { return a + (b - a) * t; };
    return {mix(r[k].p, r[k + 1].p), unit(mix(r[k].along, r[k + 1].along)), unit(mix(r[k].north, r[k + 1].north)), s};
}

constexpr float kYardAt = 2350.0f, kYardOff = -430.0f, kYardAcross = 330.0f;  // the work yard: along, off the lane, its radius
constexpr float kPathHalf = 150.0f;
// The hot springs (the owner, 2026-12-22: "isn't Pokke village known for their
// hotsprings? We should make that", then "we need more hotsprings no?"): two
// pools on a ledge on the open side, a wide one on a shelf below it, looking
// out over the woods. Each one's middle, half its size along and across, and
// how far under the lane it lies. (The lane bends, so out there a step along
// is a third of one on the lane: hence 620 for a pool some 230 to each side.)
struct Pool { float s, off, along, across, drop; };
constexpr Pool kPools[] = {{4420, -700, 250, 200, 330}, {5300, -680, 180, 170, 330}, {4300, -1360, 430, 180, 405}};
constexpr float kBathAt = kPools[0].s, kBathDeep = 92.0f;
float pool_shape(float t) { return 1.0f + 0.07f * std::sin(3.0f * t + 0.5f) + 0.045f * std::sin(5.0f * t); }
// How far out of a pool's middle: 1 at its edge.
float bath_out(const Pool &q, float s, float off) {
    const float a = (s - q.s) / q.along, b = (off - q.off) / q.across;
    return std::hypot(a, b) / pool_shape(std::atan2(b, a));
}
// Its edge at an angle (along the lane 0, uphill a quarter turn), this much of it out.
std::pair<float, float> bath_edge(const Pool &q, float t, float out) {
    const float k = out * pool_shape(t);
    return {q.s + q.along * k * std::cos(t), q.off + q.across * k * std::sin(t)};
}
// The foot bath, a trough by the road: its middle, and half its size inside.
constexpr float kFootBathAt = 5010.0f, kFootBathOff = -248.0f, kFootBathLong = 150.0f, kFootBathWide = 34.0f, kFootBathHigh = 46.0f;
// The way uphill from the lane's north edge. Square to the lane all the way, it
// ran together inside the lane's bend: from 1250 up the land folded over
// itself, and two homes of the upper street stood in one another (run us_h).
Vec uphill(const Row &r) {
    static const Vec all = [] { const Vec d = rows().back().p - rows().front().p; return unit({d.z, 0, -d.x}); }();
    return unit(all * 0.75f + r.north * 0.25f);
}
Vec across(const Row &r, float off) { return off <= kPathHalf ? r.p + r.north * off : r.p + r.north * kPathHalf + uphill(r) * (off - kPathHalf); }
// How far the land reaches either side, and how far one can walk.
float ends(float s) { return smooth(-250.0f, 700.0f, s) * smooth(length() + 250.0f, length() - 700.0f, s); }
float south_of(float s) { return 260.0f + 170.0f * ends(s) + 480.0f * smooth(750.0f, 350.0f, std::fabs(s - kYardAt)) + 690.0f * smooth(1240.0f, 940.0f, std::fabs(s - 4300.0f)) + 790.0f * smooth(1050.0f, 780.0f, std::fabs(s - 4300.0f)) + 40.0f * std::sin(s / 310.0f); }
// And wide enough for the great steps' pools, east of the yard.
float south(float s) { return std::max(south_of(s), 430.0f + 2400.0f * smooth(1700.0f, 2400.0f, s) * smooth(4250.0f, 3850.0f, s)); }
// To the north it stays wide to its east end, where the palisade closes it.
float two_streets(float s) { return 420.0f + 1780.0f * smooth(-250.0f, 700.0f, s) + 70.0f * std::sin(s / 420.0f); }
constexpr float kTopDeep = 1130.0f;   // and the top street's land behind that
float north(float s) {   // (deeper in the lane's bend, whose dip the palisade would follow)
    const float bend = (s - 2700.0f) / 800.0f;
    return two_streets(s) + kTopDeep * smooth(600.0f, 1400.0f, s) + 420.0f * std::exp(-bend * bend);
}
float walk_south(float s) { return south(s) - 90.0f; }
float walk_north(float s) { return north(s) - 150.0f; }
// The upper street (the owner, 2026-12-22: "the new map should have a 2nd
// floor? Since this is a mountain village?"): the land behind the first row of
// homes is a terrace, held by a wall of stone. How high, where its wall's
// foot is, and its edge.
constexpr float kRise = 380.0f, kBatter = 35.0f;
float rise(float s) { return kRise * smooth(120.0f, 520.0f, s); }
float foot(float s) { return std::min(950.0f, two_streets(s) - 260.0f); }
float brink(float s) { return foot(s) + kBatter; }
// The top street (the owner's plan: families "uphill on sheltered ground",
// "Start with 12 visible family roofs", three hunters' cottages): one more
// terrace behind the upper street's homes. At its west end it comes down to
// that street's level as a slope, the way up behind the houses.
float top_rise(float s) { return kRise * smooth(800.0f, 1800.0f, s); }
float top_foot(float s) { return brink(s) + (two_streets(s) - brink(s)) * 0.9f; }
float top_brink(float s) { return top_foot(s) + std::min(kBatter, (north(s) - top_foot(s)) * 0.4f); }
// Which street's land a place is on: 0 the lane's, 1 the upper, 2 the top.
int street(float s, float off) { return off > top_foot(s) + kBatter * 0.5f ? 2 : off > foot(s) + kBatter * 0.5f ? 1 : 0; }
// The stairs: along the lane, how many rows of the land wide, and from which
// street they go up (0 the lane, 1 the upper).
struct Stair { float s; int cells, from; };
constexpr Stair kStairs[] = {{2125, 3, 0}, {3450, 2, 0}, {4170, 2, 1}};
std::pair<int, int> stair_rows(const Stair &q) {
    const int from = static_cast<int>(std::lround(q.s / length() * static_cast<float>(rows().size() - 1u) - static_cast<float>(q.cells) * 0.5f));
    return {from, from + q.cells};
}
float stair_foot(float s) { return kPathHalf + (foot(s) - kPathHalf) * 0.275f; }
float stair_foot(const Stair &q, float s) { return q.from == 0 ? stair_foot(s) : top_foot(s) - (top_foot(s) - brink(s)) * 0.555f; }
float stair_wall(const Stair &q, float s) { return q.from == 0 ? foot(s) : top_foot(s); }
float stair_head(const Stair &q, float s) { return q.from == 0 ? brink(s) : top_brink(s); }
bool on_stair(float s, float off, float room) {
    return std::any_of(std::begin(kStairs), std::end(kStairs), [&](const Stair &q) {
        const auto [a, b] = stair_rows(q);
        return s > rows()[static_cast<std::size_t>(a)].s - room && s < rows()[static_cast<std::size_t>(b)].s + room && off > stair_foot(q, s) - room && off < stair_head(q, s) + room;
    });
}
// The palisade and its gate, this far from the lane's east end.
constexpr float kPalisadeIn = 60.0f, kGateHalf = 165.0f;

// ---- What stands on it ----
// The smithy (a later pocket of the owner's plan: "a smithy annex on the shop
// side"): the first thing over the bridge. Its middle, half its size, and how
// far out of its middle the counter's line is that lane_stall counts from.
constexpr float kSmithyAt = 185.0f, kSmithyOff = 445.0f, kSmithyLong = 150.0f, kSmithyWide = 130.0f, kSmithyFront = 80.0f;
constexpr float kForgeX = -88.0f, kForgeZ = -62.0f, kChimneyHigh = 500.0f;
// A house: where (along, off the lane), turned from facing the lane, its half
// length and width of wall, heights over its floor, and what is built on.
struct House {
    float s, off, turn, half_length, half_width, eaves, ridge;
    int door;          // which panel of the front has it
    unsigned windows;  // one bit a panel of the front
    float porch;       // the covered entry's depth (0: none)
    int lean_to;       // -1, 1: at that end; 0: none
    bool walked;       // the hunter can come up to it
    enum Kind { kHome, kBath, kBunk, kGuest, kFelyne, kCottage } kind = kHome;
    bool hollow = false;   // stands in the hollow: s and off are the map's x and z, turn 0 looks south
    bool fades = false;    // one can walk behind it, where the game's own camera has it in the way
    bool low() const { return kind == kBath || hollow; }   // between the street and the game's own camera
};
constexpr House kHouses[] = {
    // The first block: a family home, and the hunters' cottage by the yard.
    {1180, 600, 4, 330, 225, 330, 650, 1, 0b0100, 190, 0, true},
    {2703, 640, -4, 198, 195, 285, 540, 0, 0b0010, 0, 0, true, House::kCottage},
    // More homes along the lane.
    {4020, 600, 3, 270, 205, 315, 600, 0, 0b0010, 160, 0, true},
    {4985, 520, -4, 260, 200, 300, 570, 1, 0b0001, 0, 0, true},
    // The upper street.
    {800, 1640, 8, 270, 205, 315, 600, 1, 0b0001, 0, 0, true, House::kHome, false, true},
    {1880, 1700, 4, 300, 215, 325, 630, 0, 0b0010, 0, 0, true},
    {3560, 1690, 0, 290, 210, 320, 620, 1, 0b0001, 0, -1, true},
    {4680, 1640, -6, 280, 205, 315, 600, 0, 0b0010, 150, 0, true},
    {4990, 2740, 3, 265, 200, 305, 580, 1, 0b0001, 0, 0, true},   // (on the top street)
    // The bathhouse, its door to the pool.
    {3735, -665, 90, 168, 145, 250, 425, 0, 0b0010, 0, 0, true, House::kBath},
    // The hollow, by the bridge: a bunkhouse for the hunters who pass through,
    // a guesthouse for those who come to bathe, three homes, and four of Felynes.
    {13300, 12560, 90, 340, 200, 310, 590, 0, 0b0010, 0, 1, true, House::kBunk, true},
    {14230, 13960, -90, 330, 215, 500, 830, 2, 0b0011, 0, 0, true, House::kGuest, true},
    {14290, 12750, -90, 280, 205, 315, 600, 0, 0b0010, 0, 0, true, House::kHome, true},
    {13290, 13810, 90, 280, 205, 320, 640, 0, 0b0010, 150, 0, true, House::kHome, true},
    {13390, 14680, 128, 265, 200, 300, 560, 1, 0b0001, 0, -1, true, House::kHome, true},
    {14290, 12010, 6, 135, 110, 170, 345, 0, 0b0010, 0, 0, true, House::kFelyne, true},
    {13200, 13085, 10, 130, 108, 165, 330, 1, 0b0001, 0, 0, true, House::kFelyne, true},
    {14310, 14740, -78, 138, 112, 172, 350, 0, 0b0010, 0, 0, true, House::kFelyne, true},
    {14080, 15110, 197, 128, 108, 165, 335, 1, 0b0001, 0, 0, true, House::kFelyne, true},
    // The top street: a family's home, a hunters' cottage and two Felyne homes
    // by the slope; and the third cottage, at the upper street's east end.
    // (In the lane's bend a step along is far less up here: 1650 of them are 780.)
    {3120, 2930, 8, 290, 210, 325, 640, 0, 0b0010, 170, 0, true},
    {4150, 2730, -5, 212, 195, 285, 540, 1, 0b0001, 0, 0, true, House::kCottage},
    {5430, 1690, 4, 205, 190, 280, 560, 0, 0b0010, 120, 0, true, House::kCottage},
    {1050, 2730, 12, 134, 110, 168, 345, 1, 0b0001, 0, 0, true, House::kFelyne},
    {1470, 2760, -9, 130, 108, 165, 330, 0, 0b0010, 0, 0, true, House::kFelyne},
};
constexpr std::size_t kBathhouse = 9;
static_assert(kHouses[kBathhouse].kind == House::kBath);

// The hollow (the plan's later pockets: "homes on the new land on the shop
// side", "a small bunkhouse", "a modest guesthouse"): two terraces of land
// under the lane's first stretch, south of it, where the road looked down a
// cliff. The village's Hall side has no way out that is not a wall of the
// game's, so the bunkhouse stands here, the nearest the lane comes to the Hall.
// The land's own directions are the map's: x east, z south.
constexpr float kHollowHigh = -480.0f, kHollowLow = -700.0f, kHollowNorth = 11430.0f, kHollowStep = 13270.0f, kHollowSouth = 15430.0f;
constexpr float kDownX = 13970.0f, kDownHalf = 108.0f, kDownHead = 11474.0f, kDownFoot = 12040.0f;   // the stair to it, straight south from the lane's edge
constexpr float kDown2X = 13770.0f, kDown2Half = 105.0f, kDown2Foot = 13640.0f;                      // and from one terrace to the other
constexpr Vec kWell{13840, 0, 14560};
// The game's Farm Lift lets its crates down here: over the cliff from the west at z
// 11640 to 11900, ever lower, round at x 13740 with their bottoms at -600, and back.
// So the land's north-west corner is a gully, its floor well under them.
constexpr float kGullyFloor = -690.0f, kGullyEast = 13800.0f, kGullySouth = 11950.0f, kGullyRim = 12022.0f;
bool in_gully(float x, float z) { return x < kGullyEast + 25.0f && z < kGullySouth; }
float hollow_step(float x) { return kHollowStep + 45.0f * std::sin(x / 230.0f); }   // the edge between the two
std::pair<float, float> hollow_sides(float z) {   // the east one runs in under the lane's own land
    const float t = smooth(kHollowSouth - 600.0f, kHollowSouth + 250.0f, z), f = 1.0f - 0.72f * t;
    return {13850.0f - (900.0f - 34.0f * std::sin(z / 260.0f) - 22.0f * std::sin(z / 97.0f)) * f, 13850.0f + 950.0f * f};
}
float hollow_only(float x, float z) {
    const float past = std::clamp((z - hollow_step(x)) / kBatter, 0.0f, 1.0f);
    return std::lerp(kHollowHigh, kHollowLow, past) + 8.0f * std::sin(x / 190.0f + z / 240.0f) + 5.0f * std::sin(z / 110.0f - x / 300.0f);
}
float hollow_y(float x, float z) {
    if (in_gully(x, z)) return kGullyFloor + 26.0f * std::sin(x / 130.0f + z / 90.0f) + 16.0f * std::sin(x / 61.0f - z / 47.0f) - 60.0f * smooth(13500.0f, 12950.0f, x);
    float y = hollow_only(x, z);
    for (const House &h : kHouses) {
        if (!h.hollow || (h.off > hollow_step(h.s)) != (z > hollow_step(x) + kBatter * 0.5f)) continue;
        const float t = h.turn * 3.14159265f / 180.0f, dx = x - h.s, dz = z - h.off;
        const float a = std::max(0.0f, std::fabs(dx * std::cos(t) - dz * std::sin(t)) - h.half_length), b = std::max(0.0f, std::fabs(dx * std::sin(t) + dz * std::cos(t)) - h.half_width);
        y = std::lerp(hollow_only(h.s, h.off), y, smooth(40.0f, 200.0f, std::hypot(a, b)));
    }
    return y;
}
Vec in_hollow(float x, float z) { return {x, hollow_y(x, z), z}; }
// How far outside it a place is.
float hollow_out(float x, float z) {
    const auto [west, east] = hollow_sides(std::clamp(z, kHollowNorth, kHollowSouth));
    return std::hypot(std::max({0.0f, west - x, x - east}), std::max({0.0f, kHollowNorth - z, z - kHollowSouth}));
}

// The great steps (the owner, 2026-12-22, of the basins by the stairs: "I want
// them a lot bigger ... The proper ones, I think should be heading downwards to
// the already existing pool spot"): from the road down to the springs, which
// lie in a dell 330 below it. A way of its own directions: u down it, v to its
// open side. A tier is a landing, with a stall's yard on the one side and on the
// other a terrace one walks all round a pool on, and the flight to the next.
// (Four tiers of 312 at first: "too cramped no? Vendors are too close to each
// other. Same with the hot springs. We need them far apart where people could
// walk and talk and a few could stand.")
constexpr float kDown = 330.0f, kTierLong = 560.0f, kLanding = 360.0f, kWayHalf = 190.0f, kPadOut = -640.0f, kTerraceOut = 1210.0f;
constexpr int kGreat = 3;
constexpr float kWayStallU = 170.0f, kWayStallV = -530.0f;   // a stall, from its landing's upper edge
constexpr float kStreamIn = 400.0f, kRunnelHalf = 30.0f;   // where the stream comes on to the first terrace; its channel
constexpr Vec kHead{16210, 0, 12530}, kAlongWay{0.5f, 0, 0.8660254f}, kOpenWay{-0.8660254f, 0, 0.5f};
constexpr float kHeadAt = 2850.0f;   // where one leaves the road for them
constexpr float kGreatU = 280.0f, kGreatV = 680.0f, kGreatHalfU = 175.0f, kGreatHalfV = 330.0f, kGreatDeep = 92.0f;
std::pair<float, float> on_way(const Vec &p) { const Vec d{p.x - kHead.x, 0, p.z - kHead.z}; return {dot(d, kAlongWay), dot(d, kOpenWay)}; }
float great_level(int tier) { static const float top = row_at(2900.0f).p.y; return top - kDown * static_cast<float>(tier) / kGreat; }
Vec way(float u, float v, float y) { Vec p = kHead + kAlongWay * u + kOpenWay * v; p.y = y; return p; }
// A pool's edge at an angle: 0 down the way, a quarter turn to the open side.
Vec great_edge(int tier, float t, float out, float y) {
    const float c = std::fabs(std::cos(t)), s = std::fabs(std::sin(t));
    const float r = out * std::pow(c * c * c + s * s * s, -1.0f / 3.0f) * (1.0f + 0.025f * std::sin(5.0f * t + static_cast<float>(tier) * 1.7f));
    return way(kTierLong * static_cast<float>(tier) + kGreatU + kGreatHalfU * r * std::cos(t), kGreatV + kGreatHalfV * r * std::sin(t), y);
}
// The wall that holds the road over the dell: how far out its top is.
bool on_steps(const Vec &p, float more = 0.0f) {   // the way's own stone, pools and pads
    const auto [u, v] = on_way(p);
    return u > -12.0f - more && u < kTierLong * kGreat + 8.0f + more && v > kPadOut - 10.0f - more && v < kTerraceOut + 10.0f + more;
}
float bank(float s) { return std::min(330.0f, 0.62f * south(s)); }
float dell(float s, float off) {
    const float past = std::clamp((-off - bank(s)) / kBatter, 0.0f, 1.0f) * smooth(5640.0f, 5560.0f, s);
    if (past <= 0.0f) return 0.0f;
    const auto [u, v] = on_way(across(row_at(s), off));
    const float down = std::clamp(kDown * (u + 20.0f + 3.0f * std::max(0.0f, -v - 720.0f)) / (kTierLong * kGreat), 0.0f, kDown);
    // Out of the way of the pools' beds.
    const float under = 130.0f * smooth(-20.0f, 60.0f, u) * smooth(kTierLong * kGreat - 20.0f, kTierLong * kGreat - 80.0f, u) * smooth(200.0f, 310.0f, v) * smooth(1150.0f, 1050.0f, v);
    const float way_under = 60.0f * smooth(-40.0f, 30.0f, u) * smooth(kTierLong * kGreat + 5.0f, kTierLong * kGreat - 60.0f, u) * smooth(kPadOut - 60.0f, kPadOut + 20.0f, v) * smooth(kTerraceOut + 60.0f, kTerraceOut - 20.0f, v);
    return (down + std::max(under, way_under)) * past;
}

float ground_only(float s, float off) {
    const float lane = row_at(s).p.y, edge = std::fabs(off);
    float y = lane - 5.0f;
    y += rise(s) * std::clamp((off - foot(s)) / kBatter, 0.0f, 1.0f);                       // the terraces
    y += top_rise(s) * std::clamp((off - top_foot(s)) / (top_brink(s) - top_foot(s)), 0.0f, 1.0f);
    y -= smooth(220.0f, 520.0f, -off) * 25.0f * smooth(500.0f, 900.0f, std::fabs(s - kYardAt));  // falls away to the south
    y += smooth(kPathHalf, 420.0f, edge) * smooth(600.0f, 900.0f, std::fabs(s - kYardAt) + (off > 0.0f ? 600.0f : 0.0f)) * (12.0f * std::sin(s / 170.0f + off / 260.0f) + 8.0f * std::sin(off / 130.0f - s / 330.0f));
    y -= dell(s, off);
    for (const Pool &q : kPools)
        if (const float out = bath_out(q, s, off); out < 2.0f) {   // level round the pool, and the pool itself
            y = std::lerp(row_at(q.s).p.y - 5.0f - q.drop, y, smooth(1.4f, 2.0f, out));
            y -= kBathDeep * smooth(1.0f, 0.66f, out);
        }
    return y;
}
float bath_rim(const Pool &q) { return row_at(q.s).p.y - 5.0f - q.drop; }
float bath_water(const Pool &q) { return bath_rim(q) - 15.0f; }
// Level under the houses, each on its own floor.
float ground_at(float s, float off) {
    float y = ground_only(s, off);
    for (const House &h : kHouses) {
        if (h.hollow || street(h.s, h.off) != street(s, off)) continue;
        const float ds = std::max(0.0f, std::fabs(s - h.s) - h.half_length), da = std::max(0.0f, std::fabs(off - h.off) - h.half_width);
        y = std::lerp(ground_only(h.s, h.off), y, smooth(40.0f, 230.0f, std::hypot(ds, da)));
    }
    if (const float ds = std::max(0.0f, std::fabs(s - kSmithyAt) - kSmithyLong), da = std::max(0.0f, std::fabs(off - kSmithyOff) - kSmithyWide); off < foot(s))
        y = std::lerp(ground_only(kSmithyAt, kSmithyOff), y, smooth(30.0f, 130.0f, std::hypot(ds, da)));
    return y;
}
Vec place(float s, float off) {
    const Row r = row_at(s);
    Vec p = across(r, off);
    p.y = ground_at(s, off);
    return p;
}

// Beside each stair hot water steps down from the terrace through five stone
// basins (the owner, 2026-12-22: "each stairs having spring pool going
// downwards and it leading to the stream"): the middle along the lane, and
// half the width.
struct Cascade { float s, half; };
constexpr Cascade kCascades[] = {{1794, 100}, {3194, 97}};
// A basin's front edge, off the lane, and its rim over the ground; the last
// front is the terrace's wall.
constexpr float kTierFront[] = {370, 500, 620, 740, 855, 945}, kTierHigh[] = {52, 132, 216, 300, 372};
constexpr int kTiers = 5;
// The lowest is for people's feet; the others, since the great steps, are the Felynes'.
float basin_deep(int tier) { return tier == 0 ? 87.0f : 48.0f; }
float tier_rim(const Cascade &q, int k) { return place(q.s, kTierFront[0]).y + kTierHigh[k]; }
// The stream it leads to: under the road, along its open side to the lowest
// place on the lane, and into the first of the great pools.
constexpr float kStreamOff = -188.0f, kStreamEnd = 2725.0f, kStreamHalf = 25.0f;
float stream_y(float s, float off) {   // near the first pool the land is dug out from under it
    const float y = place(s, off).y;
    return off < -520.0f ? std::max(y, great_level(0) - 6.0f) : y;
}
std::vector<Vec> stream_line(int k) {
    const float s = kCascades[k].s, way = k == 0 ? 1.0f : -1.0f;
    std::vector<Vec> out;   // x along, z off
    for (float o = kTierFront[0] - 12.0f; o > kStreamOff + 45.0f; o -= 45.0f) out.push_back({s + 7.0f * std::sin(o / 60.0f), 0, o});
    out.push_back({s + way * 12.0f, 0, kStreamOff + 14.0f});
    for (float a = s + way * 50.0f; (kStreamEnd - a) * way > 40.0f; a += way * 55.0f) out.push_back({a, 0, kStreamOff + 9.0f * std::sin(a / 90.0f)});
    if (k == 0) {
        out.push_back({kStreamEnd - 14.0f, 0, kStreamOff - 14.0f});
        for (float o = kStreamOff - 60.0f; o > -715.0f; o -= 45.0f) out.push_back({kStreamEnd + (o - kStreamOff) * 0.13f + 7.0f * std::sin(o / 50.0f), 0, o});
        out.push_back({kStreamEnd - 73.0f, 0, -748.0f});
    } else {
        out.push_back({kStreamEnd, 0, kStreamOff - 8.0f});
    }
    return out;
}

// The stalls for those who come to bathe: on the uphill side, where there is
// room between the homes (each stood in a roof's eaves, and the first in the
// drying rail, until the owner saw it), so that their awnings do not stand between the
// game's own camera (south of the hunter) and the hunter (run hs_a).
struct Stall { float s, off, turn; int kind; bool other = false; };   // other: another cloth, and folded ones among its keepsakes
constexpr Stall kStalls[] = {{2925, 222, -4, 0}, {635, 262, 0, 1}, {4505, 262, 0, 2}, {1490, 250, 4, 3}, {2600, 1350, 0, 1, true}};
constexpr int kWayWares[] = {3, 4, 2};   // of the stalls down the great steps

class Builder {
public:
    Builder(const Bytes &pmo, Lane &out) : m_(pmo), out_(out), village_(pmo) { ground_ = &village_; }
    ~Builder() { ground_ = nullptr; }

    void build(const Bytes &pmo) {
        land();
        hollow_land();
        terrace();
        yard();
        for (const House &h : kHouses) {
            // The bathhouse stands between the street and the game's camera: it fades like the fence. So does the hollow.
            const Spot p = stand_of(h);
            if (h.hollow) {
                veil(p, h.half_length + (h.lean_to != 0 ? 240.0f : 100.0f), h.half_width + (h.kind == House::kGuest || h.kind == House::kBunk ? 120.0f : 70.0f), h.ridge + 30.0f);
                if (h.kind == House::kFelyne) felyne_things(p, h);
            } else if (h.fades) veil(p, h.half_length + 100.0f, h.half_width + 100.0f, h.ridge + 30.0f);
            else if (h.low()) m_.screen(p.at(-h.half_length - 60.0f, 0, 0), p.at(h.half_length + 60.0f, 0, 0), p.o.y + h.ridge + 20.0f);
            if (!h.hollow && h.kind == House::kFelyne) felyne_things(p, h);
            house(h);
            m_.seen(0);
        }
        belongings();
        hollow();
        top_street();
        bath();
        grounds();
        for (const Cascade &q : kCascades) cascade(q);
        stream();
        for (const Stall &q : kStalls) stall(q);
        for (int k = 0; k < kGreat; ++k) stall(way_stall(k), kWayWares[k]);
        smithy();
        for (const float s : {1640.0f, 4640.0f, 5420.0f}) bunting(s);
        growth(pmo);
        rail();
        palisade();
        gate();
        tower(length() - 290.0f, 560.0f);
        ballista(length() - 420.0f, brink(length()) + 130.0f, -16.0f);
        bridge();
        edge_walls();
        below();
        valley();
        spur();
        if (with_round()) guard_rails();
        road_on();
        if (with_round()) lift_posts();
        if (std::getenv("PSPRECOMP_MHFU_LOG_POS") != nullptr) std::fprintf(stderr, "[lane] %d triangles before the range\n", m_.triangles);
        range(pmo);
        if (Maker::dump() != nullptr) {
            for (int mesh = 0; mesh < static_cast<int>((r32(pmo, 0x24u) - r32(pmo, 0x20u)) / 0x18u); ++mesh) for (const ModelTriangle &t : model_triangles(pmo, mesh)) Maker::dump('v', &t.corner[0].x, &t.corner[1].x, &t.corner[2].x);
            std::fflush(Maker::dump());
        }
        m_.finish(out_.groups);
        out_.houses = static_cast<int>(std::size(kHouses));
        out_.triangles = m_.triangles;
        out_.lo[0] = out_.lo[1] = out_.lo[2] = 1e30f;
        out_.hi[0] = out_.hi[1] = out_.hi[2] = -1e30f;
        for (const HitsTriangle &t : out_.floor)
            for (std::size_t k = 0; k < 9u; ++k) {
                out_.lo[k % 3u] = std::min(out_.lo[k % 3u], t.p[k]);
                out_.hi[k % 3u] = std::max(out_.hi[k % 3u], t.p[k]);
            }
    }

private:
    static float shade(const Vec &a, const Vec &b, const Vec &d) {
        Vec n = unit(cross(d - a, b - a));
        if (n.y < 0.0f) n = n * -1.0f;
        return 0.62f + 0.38f * std::max(0.0f, dot(n, unit({0.35f, 0.85f, 0.4f})));
    }
    // Two walkable triangles, wound so that their normals point up.
    void floor(const Vec &a, const Vec &b, const Vec &c, const Vec &d) {
        for (auto t : {std::array{a, b, c}, std::array{a, c, d}}) {
            if (std::fabs(cross(t[1] - t[0], t[2] - t[0]).y) < 1.0f) continue;
            if (cross(t[1] - t[0], t[2] - t[0]).y < 0.0f) std::swap(t[1], t[2]);
            out_.floor.push_back({0x10300u, {t[0].x, t[0].y, t[0].z, t[1].x, t[1].y, t[1].z, t[2].x, t[2].y, t[2].z}});
        }
    }
    // A wall one cannot pass, from either side.
    void wall(const Vec &a, const Vec &b, float low = -400.0f, float high = 1500.0f) {
        const float y0 = std::min(a.y, b.y) + low, y1 = std::max(a.y, b.y) + high;
        out_.walls.push_back({0u, {a.x, y0, a.z, b.x, y0, b.z, a.x, y1, a.z}});
        out_.walls.push_back({0u, {b.x, y0, b.z, b.x, y1, b.z, a.x, y1, a.z}});
        out_.walls.push_back({0u, {a.x, y0, a.z, a.x, y1, a.z, b.x, y0, b.z}});
        out_.walls.push_back({0u, {b.x, y0, b.z, a.x, y1, a.z, b.x, y1, b.z}});
    }
    void block(const Vec &c, const Vec &x, const Vec &z, float high) {
        const Vec k[4] = {c - x - z, c + x - z, c + x + z, c - x + z};
        for (std::size_t j = 0; j < 4u; ++j) wall(k[j], k[(j + 1u) % 4u], -100.0f, high);
    }

    // ---- Land ----
    // Up the hill it is all snow.
    static float snow_line(float s) { return 1560.0f + 90.0f * std::sin(s / 240.0f) + 50.0f * std::sin(s / 97.0f); }
    static Corner planar(const Vec &p, float period, float light) { return {p, p.x / period, p.z / period, light}; }

    void land() {
        const auto &rs = rows();
        constexpr std::size_t kSouth = 26, kBankColumn = kSouth - 3u;   // rows of ground to the south
        const auto offsets = [](float s) {
            const float a = south(s), b = north(s);
            std::vector<float> o{-a};
            const float w = bank(s);
            for (std::size_t k = 1; k <= kBankColumn; ++k) o.push_back(-std::lerp(a, w + kBatter, static_cast<float>(k) / static_cast<float>(kBankColumn)));
            o.push_back(-w);
            o.push_back(-(w + kPathHalf) * 0.5f);
            o.push_back(-kPathHalf);
            o.push_back(kPathHalf);
            const float f = stair_foot(s), e = foot(s), top = brink(s), left = two_streets(s) - top;
            for (int k = 0; k <= 5; ++k) o.push_back(std::lerp(f, e, static_cast<float>(k) / 5.0f));
            o.push_back(top);
            const float in = std::min(50.0f, left * 0.2f), out = std::min(290.0f, left * 0.3f);
            o.push_back(top + in);
            o.push_back(top + out);
            const float f2 = stair_foot(kStairs[2], s), e2 = top_foot(s), top2 = top_brink(s), left2 = b - top2;
            for (int k = 0; k <= 5; ++k) o.push_back(std::lerp(f2, e2, static_cast<float>(k) / 5.0f));
            o.push_back(top2);
            o.push_back(top2 + std::min(50.0f, left2 * 0.2f));
            for (int k = 0; k <= 6; ++k) o.push_back(std::lerp(top2 + std::min(290.0f, left2 * 0.5f), b, static_cast<float>(k) / 6.0f));
            return o;
        };
        constexpr std::size_t kPathColumn = kSouth, kStairColumn = kSouth + 2u, kWallColumn = kSouth + 7u, kUpperPath = kSouth + 9u;
        constexpr std::size_t kStair2 = kSouth + 11u, kWall2 = kSouth + 16u, kTopPath = kSouth + 18u;
        const auto stair_at = [](std::size_t j, int from) {
            return std::any_of(std::begin(kStairs), std::end(kStairs), [&](const Stair &q) { const auto [a, b] = stair_rows(q); return q.from == from && static_cast<int>(j) >= a && static_cast<int>(j) < b; });
        };
        std::vector<std::vector<Vec>> at;
        for (const Row &r : rs) {
            std::vector<Vec> line;
            for (const float o : offsets(r.s)) line.push_back(place(r.s, o));
            at.push_back(line);
        }
        const std::size_t columns = at[0].size();
        for (std::size_t j = 0; j + 1u < at.size(); ++j)
            for (std::size_t c = 0; c + 1u < columns; ++c) {
                const Vec &a = at[j][c], &b = at[j + 1u][c], &d = at[j][c + 1u], &e = at[j + 1u][c + 1u];
                if (c >= kStairColumn && c <= kWallColumn && stair_at(j, 0)) {
                    if (c == kStairColumn) steps(a, b, at[j + 1u][kWallColumn + 1u], at[j][kWallColumn + 1u]);
                    continue;
                }
                if (c >= kStair2 && c <= kWall2 && stair_at(j, 1)) {
                    if (c == kStair2) steps(a, b, at[j + 1u][kWall2 + 1u], at[j][kWall2 + 1u]);
                    continue;
                }
                if ((c == kWallColumn || c == kWall2) && e.y - b.y > 30.0f) { retaining(a, b, e, d, rs[j].s, rs[j + 1u].s); continue; }
                if (c == kBankColumn && std::max(d.y - a.y, e.y - b.y) > 30.0f) { retaining(a, b, e, d, rs[j].s, rs[j + 1u].s); continue; }
                const auto covered = [](const Vec &p) { const auto [u, v] = on_way(p); return u > 5.0f && u < kTierLong * kGreat - 8.0f && v > kPadOut + 8.0f && v < kTerraceOut - 8.0f; };
                if (!(c < kBankColumn && covered(a) && covered(b) && covered(d) && covered(e))) floor(a, b, e, d);
                float l = shade(a, b, d);
                if (c > kWall2) l = std::lerp(l, 0.98f, 0.6f);   // the slope's snow: lit cell by cell it was all facets
                if (c == kPathColumn || ((c == kUpperPath || (c == kTopPath && rs[j].s > 1000.0f)) && rs[j].s > 480.0f && rs[j + 1u].s < length() - 200.0f)) {
                    const float u0 = rs[j].s / 300.0f, u1 = rs[j + 1u].s / 300.0f;
                    m_.quad(kPath, {a, u0, 1, l}, {b, u1, 1, l}, {e, u1, 0, l}, {d, u0, 0, l});
                    continue;
                }
                const float off = (offsets(rs[j].s)[c] + offsets(rs[j].s)[c + 1u]) * 0.5f;
                const bool snow = off > snow_line(rs[j].s);
                const Material &m = snow ? kSnow : kGrass;
                const float period = snow ? 260.0f : 300.0f;
                m_.quad(m, planar(a, period, l), planar(b, period, l), planar(e, period, l), planar(d, period, l));
            }
        // Rock all round, down into the clouds.
        std::vector<std::pair<Vec, Vec>> rim;  // the land's edge and the way out
        for (std::size_t j = 0; j < at.size(); ++j) rim.emplace_back(at[j].front(), rs[j].north * -1.0f);
        for (std::size_t c = 1; c + 1u < columns; ++c) rim.emplace_back(at.back()[c], rs.back().along);
        for (std::size_t j = at.size(); j-- > 0u;) rim.emplace_back(at[j].back(), uphill(rs[j]));
        for (std::size_t c = columns - 1u; c-- > 1u;) rim.emplace_back(at.front()[c], rs.front().along * -1.0f);
        rock_rim(rim);
        // Where the hill's snow begins: blots over the edge, so that it is no line.
        for (int k = 0; k < 40; ++k) {
            const float s = length() * (static_cast<float>(k) + 0.5f) / 40.0f, o = snow_line(s) + 60.0f * hash(k + 500) - 30.0f, size = 330.0f + 130.0f * hash(k + 600);
            if (o + size * 0.5f < north(s) && s > size * 0.5f && s < length() - size * 0.5f) patch(s, o, size);
        }
        // Snow lying about, old and a little grey: as bright as the hill's it was paint on the grass.
        blot_light_ = 0.84f;
        for (int k = 0; k < 46; ++k) {
            const float s = 200.0f + (length() - 400.0f) * (static_cast<float>(k) + hash(k + 200)) / 46.0f;
            const float o = std::lerp(-walk_south(s) + 90.0f, 880.0f, hash(k + 300)), size = 210.0f + 230.0f * hash(k + 400);
            // Off the trodden lane and the yard.
            if (std::fabs(o) < kPathHalf + size * 0.42f || std::hypot((s - kYardAt) / 1.25f, o - kYardOff) < kYardAcross + size * 0.3f || (o < 0.0f && s > 2850.0f && s < 5450.0f) || on_steps(place(s, o), 330.0f)) continue;
            // Nor where it is trodden, or warm.
            const auto by = [&](float a, float b, float room) { return std::hypot(s - a, o - b) < size * 0.45f + room; };
            if (by(kSmithyAt, kSmithyOff - 60.0f, 200.0f)) continue;
            if (std::any_of(std::begin(kStalls), std::end(kStalls), [&](const Stall &q) { return by(q.s, q.off - 45.0f, 150.0f); }) || std::any_of(std::begin(kCascades), std::end(kCascades), [&](const Cascade &q) { return by(q.s, 300.0f, 170.0f); }) ||
                (o < 0.0f && o > -330.0f && s > kCascades[0].s - 100.0f && s < kCascades[1].s + 100.0f)) continue;
            patch(s, o, size);
        }
        blot_light_ = 1.0f;
    }
    // Rock from the edge of the land down into the clouds: its points, and the way out from each.
    void rock_rim(const std::vector<std::pair<Vec, Vec>> &rim) {
        struct Ring { float out, down, v, light; };
        // The texture at one size all the way: its moss once, at the brink, then
        // the bare rock in its middle, to and fro; more moss made a layer cake.
        static constexpr Ring rings[] = {{0, 0, 0.02f, 0.85f}, {45, 150, 0.42f, 0.72f}, {72, 280, 0.62f, 0.62f}, {66, 400, 0.46f, 0.58f}, {105, 560, 0.33f, 0.52f}, {90, 720, 0.5f, 0.46f}, {130, 890, 0.64f, 0.4f}, {112, 1070, 0.46f, 0.34f}, {120, 1300, 0.33f, 0.27f}, {80, 1700, 0.62f, 0.17f}, {0, 2700, 0.33f, 0.05f}};
        float run = 0.0f;
        for (std::size_t k = 0; k < rim.size(); ++k) {
            const auto &[p, outward] = rim[k];
            const auto &[q, outward2] = rim[(k + 1u) % rim.size()];
            // (Round a corner the rock is wider than the edge over it: by the edge alone it was drawn out into bands.)
            const Vec under = q + outward2 * 90.0f - p - outward * 90.0f;
            const float next = run + std::max(std::hypot(q.x - p.x, q.z - p.z), std::hypot(under.x, under.z)) / 420.0f;
            const auto point = [&](const Vec &e, const Vec &o, const Ring &r, float along) {
                const float wave = r.out == 0.0f ? 0.0f : 45.0f * std::sin(along * 5.0f + r.down * 0.004f) + 25.0f * std::sin(along * 11.0f);
                return Corner{e + o * (r.out + wave) - kUp * r.down, along, r.v, r.light * (0.9f + 0.1f * std::sin(along * 7.0f))};
            };
            const float close = k + 1u == rim.size() ? 0.0f : next;
            for (std::size_t r = 0; r + 1u < std::size(rings); ++r) {
                Corner a = point(p, outward, rings[r], run), b = point(q, outward2, rings[r], close), c = point(q, outward2, rings[r + 1u], close), d = point(p, outward, rings[r + 1u], run);
                b.u = c.u = next;
                m_.quad(kRock, a, b, c, d);
            }
            run = next;
        }
    }
    // A sheet over the ground, a little above it.
    void patch(float s, float off, float size) {
        // Not over the terrace's edge, the stairs or the upper street.
        if (std::fabs(off - foot(s)) < size * 0.5f + 40.0f || std::fabs(off - brink(s) - 170.0f) < 100.0f + size * 0.42f || std::fabs(off - top_foot(s)) < size * 0.5f + 40.0f || on_stair(s, off, size * 0.5f)) return;
        // Not where the ground is snow already: its grey rim drew rings on the white.
        blot(size, static_cast<int>(s + off), [&](float a, float b) { return place(s + a, off + b); }, [&](float a, float b) { return off + b > snow_line(s + a) + 40.0f || off + b + size * 0.2f > north(s + a) - 85.0f; });
    }
    float blot_light_ = 1.0f;
    // The two big blots on the snow's texture. Beside the second, in two corners
    // of its square, lie square chips of the small ones: those pieces (of five
    // by five) are left out, they looked like cut paper.
    static constexpr Rect kBlot{0.51f, 0.02f, 0.99f, 0.46f}, kChipped{0.01f, 0.5f, 0.49f, 0.956f};
    static bool chip(int i, int j) { return (j == 0 && i < 3) || (j == 4 && i > 2); }
    template <class At> void blot(float size, int seed, const At &at) { blot(size, seed, at, [](float, float) { return false; }); }
    template <class At, class White> void blot(float size, int seed, const At &at, const White &white) {
        constexpr int n = 5;
        const bool second = hash(seed) > 0.5f;
        const Rect &blot = second ? kBlot : kChipped;
        const auto corner = [&](int i, int j) {
            const float u = static_cast<float>(i) / n, v = static_cast<float>(j) / n;
            Vec p = at((u - 0.5f) * size, (v - 0.5f) * size);
            p.y = on_ground(p) + 5.0f;
            return Corner{p, std::lerp(blot.u0, blot.u1, u), std::lerp(blot.v0, blot.v1, v), blot_light_};
        };
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                if ((second || !chip(i, j)) && (!white((static_cast<float>(i) / n - 0.5f) * size, (static_cast<float>(j) / n - 0.5f) * size) || !white((static_cast<float>(i + 1) / n - 0.5f) * size, (static_cast<float>(j) / n - 0.5f) * size))) m_.quad(kSnowPatch, corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1));
    }
    // ---- The terrace ----
    // One row's width of a stair: the slope one walks, and the steps drawn on it.
    void steps(const Vec &a, const Vec &b, const Vec &c, const Vec &d, int n = 19) {
        floor(a, b, c, d);
        const auto at = [&](const Vec &from, const Vec &to, int k, int level) {
            Vec p = from + (to - from) * (static_cast<float>(k) / static_cast<float>(n));
            p.y = std::lerp(from.y, to.y, (static_cast<float>(level) + 0.35f) / static_cast<float>(n));
            return p;
        };
        const auto stone = [&](const Vec &p, const Vec &q, const Vec &r, const Vec &s, float v0, float v1, float light) {
            const float u0 = p.x / 260.0f, u1 = u0 + std::hypot(q.x - p.x, q.z - p.z) / 260.0f;
            m_.quad(kStone, {p, u0, v1, light}, {q, u1, v1, light}, {r, u1, v0, light}, {s, u0, v0, light});
        };
        for (int k = 0; k < n; ++k) {
            const float worn = 0.93f + 0.07f * hash(k + 77), v = 0.13f * static_cast<float>(k % 5);
            stone(k == 0 ? a - kUp * 12.0f : at(a, d, k, k - 1), k == 0 ? b - kUp * 12.0f : at(b, c, k, k - 1), at(b, c, k, k), at(a, d, k, k), v, v + 0.09f, 0.6f * worn);
            stone(at(a, d, k, k), at(b, c, k, k), at(b, c, k + 1, k), at(a, d, k + 1, k), v, v + 0.13f, worn);
        }
        stone(at(a, d, n, n - 1), at(b, c, n, n - 1), c, d, 0.3f, 0.36f, 0.6f);   // up on to what they lead to
    }
    // The terrace's wall over one row: a, b its foot, d, e its top.
    void retaining(const Vec &a, const Vec &b, const Vec &e, const Vec &d, float s0, float s1) {
        const float high = std::max(e.y - b.y, d.y - a.y);
        const int courses = std::max(1, static_cast<int>(std::lround(high / 130.0f)));
        for (int k = 0; k < courses; ++k) {
            const float t0 = static_cast<float>(k) / static_cast<float>(courses), t1 = static_cast<float>(k + 1) / static_cast<float>(courses);
            const auto up = [&](const Vec &p, const Vec &q, float t) { Vec r = p + (q - p) * t; if (t == 0.0f) r.y -= 15.0f; return r; };
            const float shift = 0.37f * static_cast<float>(k), l0 = 0.72f + 0.2f * t0, l1 = 0.72f + 0.2f * t1;
            m_.quad(kStone, {up(a, d, t0), s0 / 260.0f + shift, 0.5f, l0}, {up(b, e, t0), s1 / 260.0f + shift, 0.5f, l0}, {up(b, e, t1), s1 / 260.0f + shift, 0.02f, l1}, {up(a, d, t1), s0 / 260.0f + shift, 0.02f, l1});
        }
        // Its timbers: an upright, and the beam along its top.
        const Vec out = unit(Vec{a.x - d.x, 0, a.z - d.z});
        m_.log(a + out * 4.0f - kUp * 20.0f, d + out * 4.0f + kUp * 6.0f, 11, 0.85f);
        m_.log(d + out * 6.0f, e + out * 6.0f, 13, 0.95f);
    }
    void post_rail(const std::vector<Vec> &posts) {
        for (std::size_t k = 0; k < posts.size(); ++k) {
            m_.box(kWood, posts[k] + kUp * 34.0f, Vec{7, 0, 0}, kUp * 46.0f, Vec{0, 0, 7}, kBark, 0.9f);
            if (k + 1u < posts.size())
                for (const float y : {34.0f, 68.0f}) m_.log(posts[k] + kUp * y, posts[k + 1u] + kUp * y, 6, 0.95f);
        }
    }
    // The rail along its edge, the stairs' sides, and what stops the hunter.
    void terrace() { terrace_edge(0); terrace_edge(1); }
    void terrace_edge(int from_street) {
        const float starts = from_street == 0 ? 300.0f : 1080.0f;   // where it is high enough for a rail
        const auto edge = [&](float s) { return from_street == 0 ? brink(s) : top_brink(s); };
        const auto top = [&](float s, float in) { Vec p = place(s, edge(s) + in); p.y = on_ground(p); return p; };
        const auto &rs = rows();
        // Open where the stairs come up.
        std::vector<std::pair<float, float>> runs;
        float from = from_street == 0 ? rs.front().s : 1000.0f;
        for (const Stair &q : kStairs) {
            if (q.from != from_street) continue;
            const auto [a, b] = stair_rows(q);
            runs.emplace_back(from, rs[static_cast<std::size_t>(a)].s);
            from = rs[static_cast<std::size_t>(b)].s;
        }
        runs.emplace_back(from, length() - kPalisadeIn);
        for (const auto &[a, b] : runs) {
            std::vector<Vec> posts;
            const float first = std::max(a, starts);
            const int n = std::max(1, static_cast<int>(std::lround((b - first) / 200.0f)));
            for (int k = 0; k <= n; ++k) posts.push_back(top(std::lerp(first, b, static_cast<float>(k) / static_cast<float>(n)), 12.0f));
            post_rail(posts);
            const int m = std::max(1, static_cast<int>(std::lround((b - a) / 125.0f)));
            for (int k = 0; k < m; ++k)
                for (const float in : {-kBatter - 12.0f, 18.0f}) {
                    const float s0 = std::lerp(a, b, static_cast<float>(k) / static_cast<float>(m)), s1 = std::lerp(a, b, static_cast<float>(k + 1) / static_cast<float>(m));
                    wall(place(s0, edge(s0) + in), place(s1, edge(s1) + in));
                }
        }
        for (const Stair &q : kStairs) {
            if (q.from != from_street) continue;
            const auto [a, b] = stair_rows(q);
            for (const int side : {a, b}) {
                const float s = rs[static_cast<std::size_t>(side)].s;
                const float at_foot = stair_foot(q, s), at_wall = stair_wall(q, s), at_head = stair_head(q, s);
                const Vec low = place(s, at_foot), high = place(s, at_head);
                std::vector<Vec> posts;
                constexpr int n = 4;
                for (int k = 0; k <= n; ++k) posts.push_back(low + (high - low) * (static_cast<float>(k) / n));
                post_rail(posts);
                // Its side, of the wall's stone, down to the ground.
                constexpr int m = 5;
                for (int k = 0; k < m; ++k) {
                    const float t0 = static_cast<float>(k) / m, t1 = static_cast<float>(k + 1) / m;
                    const auto ground = [&](float t) { Vec p = place(s, std::lerp(at_foot, at_wall, t)); p.y -= 15.0f; return p; };
                    const auto slope = [&](float t) { const Vec g = ground(t); Vec p = low + (high - low) * ((std::lerp(at_foot, at_wall, t) - at_foot) / (at_head - at_foot)); return Vec{g.x, p.y + 9.0f, g.z}; };
                    const Vec g0 = ground(t0), g1 = ground(t1), p0 = slope(t0), p1 = slope(t1);
                    const float u0 = 2.2f * t0, u1 = 2.2f * t1, l = side == a ? 0.72f : 0.84f;
                    const auto v = [](const Vec &g, const Vec &p) { return std::max(0.02f, 0.5f - (p.y - g.y) / 520.0f); };
                    m_.quad(kStone, {g0, u0, 0.5f, l * 0.85f}, {g1, u1, 0.5f, l * 0.85f}, {p1, u1, v(g1, p1), l}, {p0, u0, v(g0, p0), l});
                }
                m_.log(low + kUp * 6.0f, high + kUp * 6.0f, 10, 0.95f);
                wall(low, place(s, at_head + 18.0f));
            }
        }
    }

    // ---- What keeps the monsters out ----
    // A palisade along the hill and across the lane's end, its gate, and the
    // tower beside it. The south is a cliff.
    void stake(const Vec &foot_at, float radius, float high, const Vec &lean, float light) {
        constexpr int kSides = 5;
        const Vec low = foot_at - kUp * 40.0f, neck = foot_at + kUp * high + lean, tip = neck + kUp * 62.0f + lean * 0.2f;
        const float turn = 6.28f * hash(static_cast<int>(foot_at.x + foot_at.z));
        for (int k = 0; k < kSides; ++k) {
            const auto way = [&](int j) { const float t = turn + 6.2831853f * static_cast<float>(j) / kSides; return Vec{std::cos(t), 0, std::sin(t)}; };
            const Vec n0 = way(k), n1 = way(k + 1);
            const float l = light * (0.72f + 0.28f * std::max(0.0f, dot(unit(n0 + n1), unit({0.6f, 0.0f, 0.7f})))), v0 = 0.62f + 0.06f * static_cast<float>(k), v1 = v0 + 0.06f;
            m_.quad(kWood, {low + n0 * radius, 0.0f, v0, l * 0.8f}, {low + n1 * radius, 0.0f, v1, l * 0.8f}, {neck + n1 * radius * 0.92f, 0.86f, v1, l}, {neck + n0 * radius * 0.92f, 0.86f, v0, l});
            m_.quad(kWood, {neck + n0 * radius * 0.92f, 0.25f, 0.76f, std::min(1.0f, l * 1.2f)}, {neck + n1 * radius * 0.92f, 0.25f, 0.8f, std::min(1.0f, l * 1.2f)}, {tip, 0.4f, 0.78f, 1.0f}, {tip, 0.4f, 0.78f, 1.0f});
        }
    }
    void palisade() {
        // Along the hill, then across the lane's end, from its two sides to the gate.
        std::vector<Vec> hill, upper, lower;
        const float end = length() - kPalisadeIn;
        for (float s = 0.0f; s < end; s += 60.0f) hill.push_back(place(s, north(s) - 85.0f));
        hill.push_back(place(end, north(end) - 85.0f));
        for (float o = north(end) - 85.0f; o > kGateHalf + 30.0f; o -= 30.0f) upper.push_back(place(end, o));
        upper.push_back(place(end, kGateHalf + 30.0f));
        for (float o = -kGateHalf - 30.0f; o > 40.0f - south(end); o -= 30.0f) lower.push_back(place(end, o));
        int count = 0;
        for (const std::vector<Vec> &line : {hill, upper, lower}) {
            float want = 0.0f, run = 0.0f;
            std::vector<Vec> feet;
            for (std::size_t k = 0; k + 1u < line.size(); ++k) {
                const Vec d = line[k + 1u] - line[k];
                const float len = std::hypot(d.x, d.z);
                for (; want <= run + len; want += 49.0f) feet.push_back(line[k] + d * ((want - run) / std::max(1.0f, len)));
                run += len;
            }
            if (feet.size() < 2u) continue;
            const float side = -1.0f;   // which side of the way along is inside
            for (std::size_t k = 0; k < feet.size(); ++k, ++count) {
                const Vec d = unit([&] { Vec q = feet[std::min(k + 1u, feet.size() - 1u)] - feet[k == 0u ? 0u : k - 1u]; q.y = 0; return q; }());
                const Vec in = Vec{d.z, 0, -d.x} * side;
                stake(feet[k], 25.0f + 5.0f * hash(count + 1500), 285.0f + 65.0f * hash(count + 1600), Vec{12.0f * hash(count + 1700) - 6.0f, 0, 12.0f * hash(count + 1800) - 6.0f}, 0.82f + 0.18f * hash(count + 1900));
                if (k % 5u != 0u || k + 1u == feet.size()) continue;
                // Held by rails inside, and a brace to the ground.
                const std::size_t next = std::min(k + 5u, feet.size() - 1u);
                for (const float y : {95.0f, 225.0f}) m_.log(feet[k] + in * 32.0f + kUp * y, feet[next] + in * 32.0f + kUp * y, 9, 0.85f);
                if (k % 10u == 0u) m_.log(feet[k] + in * 120.0f - kUp * 15.0f, feet[k] + in * 26.0f + kUp * 215.0f, 11, 0.8f);
            }
        }
    }
    void gate() {
        const Spot g = spot(length() - kPalisadeIn, 0.0f, 0.0f);
        for (const float side : {-1.0f, 1.0f}) {
            m_.box(kStone, g.at(0, 25, side * (kGateHalf + 5.0f)), g.x * 48.0f, kUp * 50.0f, g.z * 48.0f, {0, 0, 1, 0.5f}, 0.9f);
            m_.box(kWood, g.at(0, 245, side * (kGateHalf + 5.0f)), g.x * 27.0f, kUp * 250.0f, g.z * 27.0f, kBark, 0.9f);
            // A leaf: planks, its frame and a brace.
            const float z = side * 72.0f;
            m_.box(kWood, g.at(0, 172, z), g.x * 9.0f, kUp * 164.0f, g.z * 69.0f, kPlanks, 0.85f);
            for (const float y : {45.0f, 300.0f}) m_.box(kWood, g.at(-13, y, z), g.x * 8.0f, kUp * 13.0f, g.z * 69.0f, kBark, 0.95f);
            m_.log(g.at(-17, 55, side * 130.0f), g.at(-17, 290, side * 14.0f), 9, 0.9f);
        }
        m_.box(kWood, g.at(-34, 165, 0), g.x * 9.0f, kUp * 13.0f, g.z * 118.0f, kBark, 1.0f);   // the bar across
        m_.box(kWood, g.at(0, 385, 0), g.x * 20.0f, kUp * 17.0f, g.z * (kGateHalf + 60.0f), kBark, 0.95f);
        m_.box(kWood, g.at(0, 470, 0), g.x * 22.0f, kUp * 18.0f, g.z * (kGateHalf + 75.0f), kBark, 0.95f);
        roof(Spot{g.o, g.z, g.x * -1.0f}, kGateHalf + 95.0f, 135.0f, 478.0f, 610.0f, 45.0f);
    }
    void tower(float s, float off) {
        const Spot p = spot(s, off, 0.0f);
        constexpr float high = 590.0f;
        for (const float x : {-1.0f, 1.0f})
            for (const float z : {-1.0f, 1.0f}) {
                m_.log(p.at(x * 128, -30, z * 128), p.at(x * 92, high + 175.0f, z * 92), 16, 0.95f);
                m_.box(kStone, p.at(x * 126, 6, z * 126), p.x * 30.0f, kUp * 22.0f, p.z * 30.0f, {0, 0, 0.6f, 0.4f}, 0.9f);
            }
        for (int k = 0; k < 4; ++k) {   // crossed braces on every side
            const Vec x = k % 2 == 0 ? p.x : p.z, z = (k % 2 == 0 ? p.z : p.x) * (k < 2 ? 1.0f : -1.0f);
            for (const auto &[y0, y1] : {std::pair{40.0f, 290.0f}, std::pair{310.0f, 560.0f}}) {
                const float w0 = 126.0f - y0 * 0.047f, w1 = 126.0f - y1 * 0.047f;
                for (const float a : {-1.0f, 1.0f}) m_.log(p.o + x * (a * w0) + z * w0 + kUp * y0, p.o - x * (a * w1) + z * w1 + kUp * y1, 8, 0.8f);
                m_.log(p.o - x * w1 + z * w1 + kUp * y1, p.o + x * w1 + z * w1 + kUp * y1, 9, 0.9f);
            }
            // The rail round the top, of boards.
            m_.box(kWood, p.o + z * 132.0f + kUp * (high + 42.0f), x * 136.0f, kUp * 30.0f, z * 4.0f, kPlanks, 0.95f);
            m_.log(p.o - x * 138.0f + z * 134.0f + kUp * (high + 78.0f), p.o + x * 138.0f + z * 134.0f + kUp * (high + 78.0f), 8, 1.0f);
        }
        m_.box(kWood, p.at(0, high, 0), p.x * 138.0f, kUp * 9.0f, p.z * 138.0f, kPlanks, 0.85f);
        roof(p, 175.0f, 180.0f, high + 170.0f, high + 330.0f, 40.0f);
        // The ladder, on the lane's side.
        for (const float x : {-24.0f, 24.0f}) m_.log(p.at(x, -10, 178), p.at(x, high + 45.0f, 128), 6, 0.9f);
        for (int k = 1; k < 17; ++k) { const float t = static_cast<float>(k) / 17.0f; m_.log(p.at(-26, 635.0f * t - 10.0f, std::lerp(178.0f, 128.0f, t)), p.at(26, 635.0f * t - 10.0f, std::lerp(178.0f, 128.0f, t)), 4, 0.95f); }
        block(p.o, p.x * 148.0f, p.z * 148.0f, 900);
        block(p.at(0, 0, 160), p.x * 36.0f, p.z * 24.0f, 500);
    }
    // A great bow on a stand, for what comes over the palisade.
    void ballista(float s, float off, float turn) {
        const Spot p = spot(s, off, turn);
        m_.box(kStone, p.at(0, 14, 0), p.x * 92.0f, kUp * 24.0f, p.z * 70.0f, {0, 0, 1.2f, 0.4f}, 0.95f);
        m_.box(kWood, p.at(0, 44, 0), p.x * 78.0f, kUp * 8.0f, p.z * 56.0f, kPlanks, 0.95f);
        for (const float z : {-1.0f, 1.0f}) { m_.log(p.at(-44, 48, z * 40), p.at(0, 128, z * 12), 9, 0.85f); m_.log(p.at(44, 48, z * 40), p.at(0, 128, z * 12), 9, 0.85f); }
        const Vec aim = unit(p.x + kUp * 0.3f), up = unit(cross(p.z, aim)) * (dot(cross(p.z, aim), kUp) < 0.0f ? -1.0f : 1.0f), o = p.at(0, 146, 0);
        m_.box(kWood, o, aim * 128.0f, up * 13.0f, p.z * 15.0f, kPlanks, 1.0f);
        m_.box(kWood, o + aim * 92.0f + up * 6.0f, aim * 13.0f, up * 22.0f, p.z * 30.0f, kBark, 0.9f);
        const Vec nock = o - aim * 52.0f + up * 20.0f;
        for (const float z : {-1.0f, 1.0f}) {
            const Vec root = o + aim * 96.0f + up * 10.0f + p.z * (z * 26.0f), bend = root + p.z * (z * 72.0f) - aim * 14.0f, tip = bend + p.z * (z * 48.0f) - aim * 42.0f;
            m_.log(root, bend, 10, 0.95f);
            m_.log(bend, tip, 7, 1.0f);
            m_.log(tip, nock, 2, 0.6f);
        }
        m_.log(nock, o + aim * 150.0f + up * 20.0f, 5, 1.0f);   // the bolt
        block(p.o, p.x * 100.0f, p.z * 78.0f, 260);
    }

    // The height of the land as it is drawn and walked (its triangles, not the formula).
    mutable std::map<std::pair<int, int>, std::vector<std::uint32_t>> floor_near_;
    mutable std::size_t indexed_ = 0;
    float on_ground(const Vec &q) const {
        // By squares of the map, each with the triangles that reach into it: asking
        // all 5,300 each time was more than half of what the lane took to make.
        const auto square = [](float v) { return static_cast<int>(std::floor(v / 250.0f)); };
        for (; indexed_ < out_.floor.size(); ++indexed_) {
            const float *p = out_.floor[indexed_].p;
            const auto [x0, x1] = std::minmax({p[0], p[3], p[6]});
            const auto [z0, z1] = std::minmax({p[2], p[5], p[8]});
            const float more = 1.0f + 0.004f * std::max(x1 - x0, z1 - z0);
            for (int x = square(x0 - more); x <= square(x1 + more); ++x)
                for (int z = square(z0 - more); z <= square(z1 + more); ++z) floor_near_[{x, z}].push_back(static_cast<std::uint32_t>(indexed_));
        }
        const auto here = floor_near_.find({square(q.x), square(q.z)});
        if (here == floor_near_.end()) return q.y;
        float y = -1e9f;
        for (const std::uint32_t k : here->second) {
            const float *p = out_.floor[k].p, d = (p[5] - p[8]) * (p[0] - p[6]) + (p[6] - p[3]) * (p[2] - p[8]);
            if (std::fabs(d) < 1.0f) continue;
            const float u = ((p[5] - p[8]) * (q.x - p[6]) + (p[6] - p[3]) * (q.z - p[8])) / d, w = ((p[8] - p[2]) * (q.x - p[6]) + (p[0] - p[6]) * (q.z - p[8])) / d;
            if (u >= -1e-3f && w >= -1e-3f && u + w <= 1.002f) y = std::max(y, u * p[1] + w * p[4] + (1.0f - u - w) * p[7]);
        }
        return y < -1e8f ? q.y : y;
    }

    // ---- What is not grass ----
    // The owner, 2026-12-22: "different ground for hotspring areas ... It's
    // kinda weird that the ground near the hotspring is just grass". The
    // village's own dirt, laid over the land and run out into the grass:
    // wet and grey round the springs, damp by the stream, dry where people tread.
    struct Soil { float light, blue, red; };
    static constexpr Soil kWet{0.56f, 0.1f, 0.0f}, kDamp{0.6f, 0.0f, 0.0f}, kWorn{0.88f, 0.0f, 0.0f};
    static Corner soiled(const Vec &p, const Soil &c, float light = 1.0f) { return {p, p.x / 260.0f, p.z / 260.0f, c.light * light, c.blue, c.red}; }
    // at(t, r) is a place at an angle and so far out; solid from in to full, gone at out.
    template <class F> void soil(const F &at, int n, float in, float full, float out, const Soil &c) {
        const float lift = 3.0f + 0.35f * static_cast<float>(sheets_++ % 9);   // two that meet are not at one height
        const auto on = [&](int k, float r) { Vec p = at(6.2831853f * static_cast<float>(k % n) / static_cast<float>(n), r); p.y = on_ground(p) + lift; return p; };
        const int m = in > 0.0f ? 2 : 3;
        for (int k = 0; k < n; ++k) {
            if (on_steps(at(6.2831853f * static_cast<float>(k) / static_cast<float>(n), full)) || on_steps(at(6.2831853f * static_cast<float>((k + 1) % n) / static_cast<float>(n), full)) ||
                on_steps(at(6.2831853f * static_cast<float>(k) / static_cast<float>(n), out)) || on_steps(at(6.2831853f * static_cast<float>((k + 1) % n) / static_cast<float>(n), out))) continue;
            const float v0 = static_cast<float>(k) * 0.4f, v1 = static_cast<float>(k + 1) * 0.4f;
            m_.quad(kDirtEdge, {on(k, out), 0.02f, v0, c.light, c.blue, c.red}, {on(k + 1, out), 0.02f, v1, c.light, c.blue, c.red}, {on(k + 1, full), 0.6f, v1, c.light, c.blue, c.red}, {on(k, full), 0.6f, v0, c.light, c.blue, c.red});
            for (int j = 0; j < m; ++j) {
                const float a = std::lerp(full, in, static_cast<float>(j) / static_cast<float>(m)), b = std::lerp(full, in, static_cast<float>(j + 1) / static_cast<float>(m));
                m_.quad(kDirt, soiled(on(k, a), c), soiled(on(k + 1, a), c), soiled(on(k + 1, b), c), soiled(on(k, b), c));
            }
        }
    }
    void trodden(float s, float off, float along, float across, const Soil &c, float to = -1e9f) {   // no farther south than to
        soil([&](float t, float r) { const float w = r * (1.0f + 0.07f * std::sin(3.0f * t + s) + 0.05f * std::sin(5.0f * t)); return place(s + along * w * std::cos(t), std::max(to, off + across * w * std::sin(t))); }, 18, 0.0f, 0.66f, 1.0f, c);
    }
    // A flat stone set in the ground.
    void flag(const Vec &c, float size, int seed) {
        constexpr int n = 6;
        const float turn = 6.28f * hash(seed + 1), shade_of = 0.74f + 0.2f * hash(seed + 2);
        const auto at = [&](int k, float up) {
            const float t = turn + 6.2831853f * static_cast<float>(k % n) / n, r = size * (0.78f + 0.4f * hash(seed + 10 + k % n));
            return c + Vec{std::cos(t) * r, up, std::sin(t) * r * 0.8f};
        };
        const auto top = [&](const Vec &p) { return Corner{p, (p.x - c.x) / 260.0f + 0.3f, (p.z - c.z) / 260.0f + 0.25f, shade_of, 0.03f, 0.0f}; };
        for (int k = 0; k < n; ++k) {
            m_.quad(kStone, top(c + kUp * 9.0f), top(at(k, 9.0f)), top(at(k + 1, 9.0f)), top(at(k + 1, 9.0f)));
            m_.quad(kStone, {at(k, -8.0f), 0.1f, 0.3f, 0.45f}, {at(k + 1, -8.0f), 0.25f, 0.3f, 0.45f}, {at(k + 1, 9.0f), 0.25f, 0.2f, 0.6f}, {at(k, 9.0f), 0.1f, 0.2f, 0.6f});
        }
    }
    void grounds() {
        for (const Pool &q : kPools) {
            const float wide = 95.0f / q.across;
            soil([&](float t, float r) { const auto [s, o] = bath_edge(q, t, r); return place(s, std::min(o, -395.0f)); }, 32, 0.94f, 1.0f + wide, 1.0f + 1.75f * wide, kWet);
            const int n = q.along > 280.0f ? 26 : 20;
            for (int k = 0; k < n; ++k) {   // flat stones to walk round it on
                const int seed = static_cast<int>(q.s) + 7000 + k * 19;
                const float t = 6.2831853f * (static_cast<float>(k) + 0.5f * hash(seed)) / static_cast<float>(n);
                const auto [s, o] = bath_edge(q, t, 1.0f + wide * (0.62f + 0.42f * hash(seed + 3)));
                if (o < 40.0f - south(s) || on_steps(place(s, o), 30.0f)) continue;
                Vec p = place(s, o);
                p.y = on_ground(p);
                flag(p, 24.0f + 13.0f * hash(seed + 4), seed);
            }
        }
        trodden(kFootBathAt, kFootBathOff, 270.0f, 125.0f, kWet, -312.0f);
        trodden(kHeadAt, -330.0f, 125.0f, 170.0f, kWorn);   // to the great steps, and from their foot
        soil([&](float t, float r) { return way(kTierLong * kGreat + 135.0f + 120.0f * r * std::cos(t), -20.0f + 270.0f * r * std::sin(t), 0); }, 18, 0.0f, 0.66f, 1.0f, kWet);
        for (const Cascade &q : kCascades) {
            trodden(q.s, kTierFront[0] - 40.0f, 190.0f, 135.0f, kWet);
            for (int k = 0; k < 7; ++k) {
                const int seed = static_cast<int>(q.s) + 8000 + k * 23;
                const float s = q.s + (k < 3 ? -1.0f : 1.0f) * (52.0f + 62.0f * hash(seed)), o = kTierFront[0] - 28.0f - 88.0f * hash(seed + 3);
                Vec p = place(s, o);
                p.y = on_ground(p);
                flag(p, 22.0f + 11.0f * hash(seed + 4), seed);
            }
        }
        trodden(kSmithyAt, kSmithyOff - 120.0f, 230.0f, 160.0f, kWorn);
        for (const Stall &q : kStalls) trodden(q.s, q.off - 45.0f, 185.0f, 125.0f, kWorn);
        for (const Stair &q : kStairs) {
            const float s = (rows()[static_cast<std::size_t>(stair_rows(q).first)].s + rows()[static_cast<std::size_t>(stair_rows(q).second)].s) * 0.5f;
            trodden(s, stair_foot(q, s) - 118.0f, 62.5f * static_cast<float>(q.cells) + 45.0f, 112.0f, kWorn);
        }
        for (const House &h : kHouses) {   // from each door to its street
            if (h.low()) continue;
            const float panel = 2.0f * h.half_length / (h.half_length > 320.0f ? 3.0f : 2.0f);
            const float s = h.s - h.half_length + panel * (static_cast<float>(h.door) + 0.5f), front = h.off - h.half_width - h.porch;
            const int on = street(h.s, h.off);
            const float way_by = on == 2 ? top_brink(s) + 270.0f : on == 1 ? brink(s) + 270.0f : kPathHalf;
            trodden(s, (front + way_by) * 0.5f, 100.0f, std::max(90.0f, (front - way_by) * 0.5f + 60.0f), kWorn);
        }
        for (int k = 0; k < 2; ++k) {   // the stream's banks
            const std::vector<Vec> line = stream_line(k);
            const auto bank = [&](std::size_t j, float out) {
                const Vec d = unit(line[std::min(j + 1u, line.size() - 1u)] - line[j == 0u ? 0u : j - 1u]);
                Vec p = place(line[j].x - d.z * out, line[j].z + d.x * out);
                p.y = std::max(on_ground(p), stream_y(line[j].x, line[j].z) - 2.0f) + 2.4f + 0.3f * static_cast<float>(k);
                return p;
            };
            for (std::size_t j = 0; j + 1u < line.size(); ++j) {
                const float o = (line[j].z + line[j + 1u].z) * 0.5f;
                if (std::fabs(o) < kPathHalf - 25.0f || on_steps(bank(j + 1u, 0.0f)) || on_steps(bank(j + 1u, -kStreamHalf - 74.0f)) || on_steps(bank(j + 1u, kStreamHalf + 74.0f))) continue;
                const float v0 = 0.45f * static_cast<float>(j), v1 = v0 + 0.45f;
                for (const float side : {-1.0f, 1.0f}) {
                    const float in = side * (kStreamHalf - 8.0f), full = side * (kStreamHalf + 32.0f), out = side * (kStreamHalf + 74.0f);
                    m_.quad(kDirt, soiled(bank(j, in), kDamp, 0.85f), soiled(bank(j + 1u, in), kDamp, 0.85f), soiled(bank(j + 1u, full), kDamp), soiled(bank(j, full), kDamp));
                    m_.quad(kDirtEdge, {bank(j, out), 0.02f, v0, kDamp.light}, {bank(j + 1u, out), 0.02f, v1, kDamp.light}, {bank(j + 1u, full), 0.6f, v1, kDamp.light}, {bank(j, full), 0.6f, v0, kDamp.light});
                }
            }
        }
    }
    int sheets_ = 0;

    // ---- The work yard ----
    void yard() {
        constexpr int n = 28;
        const auto at = [&](int k, float r) {
            const float t = 6.2831853f * static_cast<float>(k % n) / n, wide = r * (1.0f + 0.06f * std::sin(3.0f * t) + 0.05f * std::sin(5.0f * t + 1.0f));
            Vec p = place(kYardAt + 1.25f * wide * std::cos(t), kYardOff + wide * std::sin(t));
            p.y = on_ground(p) + 4.0f;
            return p;
        };
        constexpr float kInner = kYardAcross - 130.0f;
        for (int k = 0; k < n; ++k) {
            const float v0 = static_cast<float>(k) * 0.4f, v1 = static_cast<float>(k + 1) * 0.4f;
            m_.quad(kDirtEdge, {at(k, kYardAcross), 0.02f, v0, 0.92f}, {at(k + 1, kYardAcross), 0.02f, v1, 0.92f}, {at(k + 1, kInner), 0.6f, v1, 0.92f}, {at(k, kInner), 0.6f, v0, 0.92f});
            for (const auto &[a, b] : {std::pair{kInner, kInner * 0.5f}, std::pair{kInner * 0.5f, 0.0f}})
                m_.quad(kDirt, planar(at(k, a), 260, 0.92f), planar(at(k + 1, a), 260, 0.92f), planar(at(k + 1, b), 260, 0.92f), planar(at(k, b), 260, 0.92f));
        }
        // The way in from the lane.
        const auto way = [&](float s, float o) { Vec p = place(s, o); p.y = on_ground(p) + 3.0f; return p; };
        for (int k = 0; k < 4; ++k) {
            const float s0 = kYardAt - 160.0f + 80.0f * static_cast<float>(k), s1 = s0 + 80.0f;
            m_.quad(kDirt, planar(way(s0, -105), 260, 0.92f), planar(way(s1, -105), 260, 0.92f), planar(way(s1, -260), 260, 0.92f), planar(way(s0, -260), 260, 0.92f));
        }
        for (const float side : {-1.0f, 1.0f})   // its edges run out into the grass, wider at the lane
            for (int k = 0; k < 2; ++k) {
                const float o0 = -105.0f - 85.0f * static_cast<float>(k), o1 = o0 - 85.0f, w0 = 130.0f - 35.0f * static_cast<float>(k), w1 = w0 - 35.0f, in = kYardAt + side * 160.0f;
                m_.quad(kDirtEdge, {way(in, o0), 0.6f, 0.4f * static_cast<float>(k), 0.92f}, {way(in + side * w0, o0), 0.02f, 0.4f * static_cast<float>(k), 0.92f},
                        {way(in + side * w1, o1), 0.02f, 0.4f * static_cast<float>(k + 1), 0.92f}, {way(in, o1), 0.6f, 0.4f * static_cast<float>(k + 1), 0.92f});
            }
        // Woodpile, sled, ore bins.
        woodpile(kYardAt - 300.0f, kYardOff - 160.0f, 25.0f, 5, 230.0f);
        sled(spot(kYardAt + 40.0f, kYardOff - 270.0f, -12.0f));
        ore_bin(kYardAt + 180.0f, kYardOff - 60.0f, 12.0f);
        ore_bin(kYardAt + 150.0f, kYardOff - 200.0f, -8.0f);
    }

    struct Spot { Vec o, x, z; Vec at(float a, float y, float b) const { return o + x * a + z * b + kUp * y; } };
    // The stalls down the great steps, each on its landing, facing the way.
    static Spot way_stall(int tier) { return {way(kTierLong * static_cast<float>(tier) + kWayStallU, kWayStallV, great_level(tier)), kAlongWay * -1.0f, kOpenWay}; }
    // A place with its own directions: x along the lane, z towards it (south), turned.
    Spot spot(float s, float off, float turn) const {
        const Row r = row_at(s);
        const float t = turn * 3.14159265f / 180.0f;
        Vec o = place(s, off);
        o.y = on_ground(o);
        return {o, r.along * std::cos(t) + r.north * std::sin(t), r.north * -std::cos(t) + r.along * std::sin(t)};
    }
    void woodpile(float s, float off, float turn, int across, float width) { woodpile(spot(s, off, turn), across, width); }
    void woodpile(const Spot &p, int across, float width) {
        constexpr float r = 15.0f;
        for (int row = 0; row < across; ++row)
            for (int k = 0; k + row < across + 1; ++k) {
                const float x = (static_cast<float>(k) - static_cast<float>(across - row) * 0.5f) * 2.0f * r, y = r + static_cast<float>(row) * 1.75f * r, j = 14.0f * hash(row * 17 + k);
                m_.log(p.at(-width * 0.5f + j, y, x), p.at(width * 0.5f + j, y, x), r, 0.85f + 0.15f * hash(row * 5 + k * 3));
            }
        for (const float e : {-1.0f, 1.0f})
            for (const float side : {-1.0f, 1.0f}) {
                const float z = side * (static_cast<float>(across) * r + r + 9.0f);
                m_.box(kWood, p.at(e * width * 0.32f, 48, z), p.x * 6.0f, kUp * 60.0f, p.z * 6.0f, kBark, 0.8f);
            }
        block(p.o, p.x * (width * 0.5f + 14.0f), p.z * (static_cast<float>(across) * r + 30.0f), 160);
    }
    void sled(const Spot &p) {
        for (const float side : {-1.0f, 1.0f}) {
            m_.box(kWood, p.at(0, 8, side * 42), p.x * 120.0f, kUp * 7.0f, p.z * 6.0f, kBark, 0.85f);
            m_.log(p.at(118, 8, side * 42), p.at(155, 42, side * 42), 7, 0.85f);
            for (const float x : {-80.0f, 0.0f, 80.0f}) m_.box(kWood, p.at(x, 24, side * 42), p.x * 6.0f, kUp * 12.0f, p.z * 5.0f, kBark, 0.8f);
        }
        for (int k = -3; k <= 3; ++k) m_.box(kWood, p.at(static_cast<float>(k) * 32.0f, 38, 0), p.x * 14.0f, kUp * 3.0f, p.z * 54.0f, kPlanks, 0.95f);
        m_.log(p.at(155, 42, -46), p.at(155, 42, 46), 6, 0.8f);
        // A load under a cover.
        m_.box(kCloth, p.at(-25, 62, 0), p.x * 62.0f, kUp * 22.0f, p.z * 40.0f, kSheet, 1.0f);
        block(p.o, p.x * 160.0f, p.z * 62.0f, 130);
    }
    void ore_bin(float s, float off, float turn) {
        const Spot p = spot(s, off, turn);
        for (const float side : {-1.0f, 1.0f}) {
            m_.box(kWood, p.at(0, 38, side * 46), p.x * 60.0f, kUp * 38.0f, p.z * 4.0f, kPlanks, 0.9f);
            m_.box(kWood, p.at(side * 60, 38, 0), p.x * 4.0f, kUp * 38.0f, p.z * 50.0f, kPlanks, 0.85f);
        }
        // The cover, higher in the middle.
        for (const float a : {-1.0f, 1.0f}) {
            m_.face(kCloth, p.at(a * 70, 62, -56), p.at(a * 70, 62, 56), p.at(0, 98, 50), p.at(0, 98, -50), kSheet, 0.75f, 1.0f);
            m_.quad(kCloth, {p.at(-70, 62, a * 56), 0.45f, 0.33f, 0.7f}, {p.at(70, 62, a * 56), 0.85f, 0.33f, 0.7f}, {p.at(0, 98, a * 50), 0.64f, 0.18f, 0.95f}, {p.at(0, 98, a * 50), 0.64f, 0.18f, 0.95f});
        }
        block(p.o, p.x * 72.0f, p.z * 58.0f, 150);
    }

    // ---- Houses ----
    // How high a roof is, from its ridge (0) to the tip of its eaves (1): the
    // hunter's house's, as a part of the height between the two.
    static constexpr std::pair<float, float> kCurve[] = {{0.0f, 1.0f}, {0.11f, 0.985f}, {0.22f, 0.70f}, {0.33f, 0.50f}, {0.48f, 0.33f}, {0.73f, 0.15f}, {1.0f, 0.0f}};
    static float curve(float a) {
        a = std::fabs(a);
        for (std::size_t k = 1; k < std::size(kCurve); ++k)
            if (a <= kCurve[k].first) return std::lerp(kCurve[k - 1u].second, kCurve[k].second, (a - kCurve[k - 1u].first) / (kCurve[k].first - kCurve[k - 1u].first));
        return 0.0f;
    }
    // A roof over p's x axis: half its length and width with the overhang,
    // its eaves' and ridge's heights, and how far the ridge runs out further.
    void roof(const Spot &p, float half_length, float half_width, float eaves, float ridge, float run_out, float back = 1.0f) {
        constexpr int n = 8;
        const auto at = [&](int i, float a) {
            const float t = static_cast<float>(i) / n * 2.0f - 1.0f, top = 1.0f - std::fabs(a);
            const float x = t < 0.0f ? t * back : t;
            const float lift = std::pow(std::fabs(t), 3.0f) * (0.17f * (ridge - eaves) * (0.35f + 0.65f * top));
            return p.at(x * (half_length + run_out * top), eaves + (ridge - eaves) * curve(a) + lift, a * half_width);
        };
        const float board = std::min(42.0f, (ridge - eaves) * 0.14f);
        // One light for each row of a side, shared at the rows' edges: lit cell by
        // cell, the lifted ends had pale squares on them.
        std::array<std::array<float, std::size(kCurve)>, 2> lit{};
        for (const std::size_t way : {std::size_t{0}, std::size_t{1}}) {
            const float side = way == 0u ? -1.0f : 1.0f;
            std::array<float, std::size(kCurve) - 1u> row{};
            for (std::size_t k = 0; k < row.size(); ++k)
                row[k] = std::min(1.0f, shade(at(n / 2, side * kCurve[k].first), at(n / 2 + 1, side * kCurve[k].first), at(n / 2, side * kCurve[k + 1u].first)) + 0.05f) * (k == 1u || k == 2u ? 0.92f : 1.0f);
            for (std::size_t k = 0; k < lit[way].size(); ++k)
                lit[way][k] = k == 0u ? row[0] : k == row.size() ? row[k - 1u] : 0.5f * (row[k - 1u] + row[k]);
        }
        for (int i = 0; i < n; ++i) {
            const float u0 = std::lerp(kRoofSnow.u0, kRoofSnow.u1, static_cast<float>(i) / n), u1 = std::lerp(kRoofSnow.u0, kRoofSnow.u1, static_cast<float>(i + 1) / n);
            for (const float side : {-1.0f, 1.0f}) {
                for (std::size_t k = 0; k + 1u < std::size(kCurve); ++k) {
                    const float a0 = kCurve[k].first, a1 = kCurve[k + 1u].first, v0 = std::lerp(kRoofSnow.v0, kRoofSnow.v1, a0), v1 = std::lerp(kRoofSnow.v0, kRoofSnow.v1, a1);
                    const Vec a = at(i, side * a0), b = at(i + 1, side * a0), c = at(i + 1, side * a1), d = at(i, side * a1);
                    const float l0 = lit[side < 0.0f ? 0u : 1u][k], l1 = lit[side < 0.0f ? 0u : 1u][k + 1u];
                    m_.quad(kRoof, {a, u0, v0, l0}, {b, u1, v0, l0}, {c, u1, v1, l1}, {d, u0, v1, l1});
                }
                // The eaves' edge, and the boards under them back to the wall.
                const Vec a = at(i, side), b = at(i + 1, side), drop = kUp * board, in = p.z * (-side * half_width * 0.2f);
                m_.quad(kRoof, {a, u0, kEaves.v0, 1}, {b, u1, kEaves.v0, 1}, {b - drop, u1, kEaves.v1, 0.85f}, {a - drop, u0, kEaves.v1, 0.85f});
                m_.face(kWood, a - drop, b - drop, b - drop + in, a - drop + in, kPlanks, 0.4f, 0.25f);
            }
        }
        for (const int end : {0, n})
            for (const float side : {-1.0f, 1.0f})
                for (std::size_t k = 0; k + 1u < std::size(kCurve); ++k) {
                    const Vec a = at(end, side * kCurve[k].first), b = at(end, side * kCurve[k + 1u].first), drop = kUp * board;
                    const float v0 = kCurve[k].first * 0.7f, v1 = kCurve[k + 1u].first * 0.7f;
                    m_.quad(kRoof, {a, kRake.u0, v0, 1}, {b, kRake.u0, v1, 1}, {b - drop, kRake.u1, v1, 0.8f}, {a - drop, kRake.u1, v0, 0.8f});
                    // Under the overhang, back to the gable.
                    float back_to = 0.0f;
                    for (int i = end, step = end == 0 ? 1 : -1; i != n / 2 && back_to < run_out + 90.0f; i += step) {
                        const Vec a0 = at(i, side * kCurve[k].first), b0 = at(i, side * kCurve[k + 1u].first), a1 = at(i + step, side * kCurve[k].first), b1 = at(i + step, side * kCurve[k + 1u].first);
                        m_.face(kWood, a0 - drop, b0 - drop, b1 - drop, a1 - drop, kPlanks, 0.35f, 0.3f);
                        back_to += std::sqrt(dot(a1 - a0, a1 - a0));
                    }
                }
    }
    // A wall of panels between two corners, w: how far out its trim stands.
    void panels(const Vec &a, const Vec &b, float high, int count, unsigned windows, int door, const Vec &out, float size = 1.0f) {   // size: of the door
        const Vec step = (b - a) * (1.0f / static_cast<float>(count)), up = kUp * high;
        for (int k = 0; k < count; ++k) {
            const Vec p = a + step * static_cast<float>(k), q = p + step;
            // The arched window's panel, or plain plaster between its beams.
            const bool window = (windows >> k & 1u) != 0u;
            const Rect r = window ? Rect{0.0f, 0.0f, 0.62f, 0.94f} : Rect{0.55f, 0.0f, 1.0f, 0.94f};
            m_.face(kPlaster, p, q, q + up, p + up, r, 0.95f, 0.5f);
            if (k == door) {
                const Vec mid = (p + q) * 0.5f + out * 6.0f, half = unit(step) * (58.0f * size), tall = kUp * (200.0f * size);
                m_.face(kWood, mid - half, mid + half, mid + half + tall, mid - half + tall, kDoor, 0.95f, 0.75f);
                for (const float side : {-1.0f, 1.0f}) m_.box(kWood, mid + half * (side * 1.12f) + tall * 0.51f, unit(step) * 8.0f, tall * 0.51f, out * 8.0f, kBark, 0.8f);
                m_.box(kWood, mid + tall + kUp * 8.0f, half * 1.25f, kUp * 9.0f, out * 9.0f, kBark, 0.8f);
            }
        }
    }
    void house(const House &h) {
        const Spot p = stand_of(h);
        const bool small = h.kind == House::kFelyne;
        const float L = h.half_length, W = h.half_width, over = small ? 46.0f : 80.0f;
        // The stone foot, down into the ground.
        m_.box(kStone, p.at(0, -25, 0), p.x * (L + 14.0f), kUp * 45.0f, p.z * (W + 14.0f), {0, 0, 4, 0.5f}, 0.85f);
        const Vec c[4] = {p.at(-L, 0, W), p.at(L, 0, W), p.at(L, 0, -W), p.at(-L, 0, -W)};
        const int along = h.half_length > 320.0f ? 3 : 2;
        const float storey = h.kind == House::kGuest ? h.eaves * 0.5f : h.eaves;
        for (int floor_at = 0; static_cast<float>(floor_at) * storey < h.eaves - 1.0f; ++floor_at) {
            const Vec up = kUp * (storey * static_cast<float>(floor_at));
            const unsigned windows = floor_at == 0 ? h.windows : 0b101u;
            panels(c[0] + up, c[1] + up, storey, along, windows, floor_at == 0 ? h.door : 1, p.z, small ? 0.62f : h.porch > 0.0f && h.eaves < 290.0f ? 0.92f : 1.0f);
            if (h.kind == House::kBunk) panels(c[0] + up, c[1] + up, storey, along, windows, along - 1 - h.door, p.z);
            panels(c[2] + up, c[3] + up, storey, along, h.windows >> 1, -1, p.z * -1.0f);
            panels(c[1] + up, c[2] + up, storey, 2, h.lean_to == 1 ? 0u : 1u, -1, p.x);
            panels(c[3] + up, c[0] + up, storey, 2, h.lean_to == -1 ? 0u : 2u, -1, p.x * -1.0f);
            if (floor_at == 0) continue;   // the beam between two floors
            for (const float e : {-1.0f, 1.0f}) {
                m_.box(kWood, p.at(0, up.y, e * (W + 3.0f)), p.x * (L + 6.0f), kUp * 11.0f, p.z * 8.0f, kBark, 0.8f);
                m_.box(kWood, p.at(e * (L + 3.0f), up.y, 0), p.x * 8.0f, kUp * 11.0f, p.z * W, kBark, 0.8f);
            }
        }
        for (const Vec &k : c) m_.box(kWood, k + kUp * (h.eaves * 0.5f), p.x * 13.0f, kUp * (h.eaves * 0.5f), p.z * 13.0f, kBark, 0.8f);
        // The gables: plaster up to under the roof, a post and a beam on it.
        const float wide = W + over;
        for (const float e : {-1.0f, 1.0f}) {
            constexpr int n = 10;
            const auto under = [&](float z) { return std::max(h.eaves, h.eaves + (h.ridge - h.eaves) * curve(z / wide) - 6.0f); };
            for (int k = 0; k < n; ++k) {
                const float z0 = std::lerp(-W, W, static_cast<float>(k) / n), z1 = std::lerp(-W, W, static_cast<float>(k + 1) / n);
                const auto corner = [&](float z, float y) { return Corner{p.at(e * L, y, z), std::lerp(kPlainWall.u0, kPlainWall.u1, (z + W) / (2.0f * W)), kPlainWall.v1 - (y - h.eaves) / 700.0f, 0.62f}; };
                m_.quad(kPlaster, corner(z0, h.eaves - 2.0f), corner(z1, h.eaves - 2.0f), corner(z1, under(z1)), corner(z0, under(z0)));
            }
            m_.box(kWood, p.at(e * (L + 4.0f), h.eaves, 0), p.x * 9.0f, kUp * 11.0f, p.z * W, kBark, 0.75f);
            m_.box(kWood, p.at(e * (L + 4.0f), (h.eaves + h.ridge) * 0.5f - 12.0f, 0), p.x * 8.0f, kUp * ((h.ridge - h.eaves) * 0.5f - 12.0f), p.z * 11.0f, kBark, 0.75f);
        }
        roof(p, L + (h.kind == House::kCottage ? 60.0f : over), wide, h.eaves, h.ridge, small ? 34.0f : 70.0f);   // (the first cottage has a stair at one end and the basins at the other)
        float front = W;
        if (h.kind == House::kBunk) bunk_front(p, h);
        if (h.kind == House::kGuest) guest_front(p, h);
        if (h.porch > 0.0f) {
            // The covered entry: a small roof across the big one, on two posts.
            // Its roof goes on back into the house: no wider than there is house beside
            // the door (it came out through the gable, a plank with nothing under it).
            const float width = 2.0f * L / static_cast<float>(along), door_at = -L + width * (static_cast<float>(h.door) + 0.5f), deep = h.porch;
            const float half = std::clamp(L - std::fabs(door_at) - 4.0f, 115.0f, 150.0f), x = std::clamp(door_at, half + 4.0f - L, L - half - 4.0f), post = std::min(105.0f, half - 25.0f);
            const Spot q{p.at(x, 0, W + deep * 0.5f - 60.0f), p.z, p.x * -1.0f};
            roof(q, deep * 0.5f + 85.0f, half, h.eaves - 95.0f, h.eaves + 75.0f, 25.0f);
            for (const float side : {-1.0f, 1.0f}) {
                const Vec foot = p.at(x + side * post, 0, W + deep - 12.0f);
                m_.box(kWood, foot + kUp * ((h.eaves - 112.0f) * 0.5f), p.x * 11.0f, kUp * ((h.eaves - 112.0f) * 0.5f + 8.0f), p.z * 11.0f, kBark, 0.95f);
                m_.box(kWood, p.at(x + side * post, h.eaves - 108.0f, W + deep * 0.5f), p.x * 9.0f, kUp * 10.0f, p.z * (deep * 0.5f), kBark, 0.8f);
                if (h.walked) block(foot, p.x * 14.0f, p.z * 14.0f, 260);
            }
            // The gable over the entry.
            // Under the roof's own curve: a straight one came out through the snow.
            constexpr int kStrips = 10;
            const auto entry = [&](float z, bool top) {
                const float foot_at = h.eaves - 100.0f, y = top ? std::max(foot_at, h.eaves - 95.0f + 170.0f * curve(z / half) - 12.0f) : foot_at;
                return Corner{p.at(x + z, y, W + deep - 8.0f), 0.6f + 0.32f * (z + post) / (2.0f * post), 0.62f - 0.22f * (y - foot_at) / 160.0f, 0.7f - 0.1f * (y - foot_at) / 160.0f};
            };
            for (int k = 0; k < kStrips; ++k) {
                const float z0 = std::lerp(-post, post, static_cast<float>(k) / kStrips), z1 = std::lerp(-post, post, static_cast<float>(k + 1) / kStrips);
                m_.quad(kPlaster, entry(z0, false), entry(z1, false), entry(z1, true), entry(z0, true));
            }
            m_.box(kWood, p.at(x, h.eaves - 104.0f, W + deep - 6.0f), p.x * (post + 11.0f), kUp * 11.0f, p.z * 9.0f, kBark, 0.85f);
            for (int k = 0; k < 4; ++k) m_.box(kWood, p.at(x, 10, W + deep * (0.12f + 0.25f * static_cast<float>(k))), p.x * (post + 7.0f), kUp * 9.0f, p.z * (deep * 0.12f), kPlanks, 0.9f);
        }
        if (h.lean_to != 0) {
            // A low roof against one end, on posts, open at the front.
            const float e = static_cast<float>(h.lean_to), out = L + 230.0f, high = h.eaves - 40.0f, low = h.eaves - 135.0f, z = W * 0.86f;
            const auto top = [&](float x, float zz) { return p.at(e * x, std::lerp(high, low, (x - L) / 230.0f), zz); };
            for (int k = 0; k < 3; ++k) {
                const float x0 = L + 85.0f * static_cast<float>(k), x1 = x0 + 85.0f, v0 = 0.05f + 0.2f * static_cast<float>(k), v1 = v0 + 0.2f;
                m_.quad(kRoof, {top(x0, -z - 40), 0.3f, v0, 1}, {top(x0, z + 40), 0.95f, v0, 1}, {top(x1, z + 40), 0.95f, v1, 0.97f}, {top(x1, -z - 40), 0.3f, v1, 0.97f});
            }
            const Vec drop = kUp * 30.0f;
            const Vec a = top(L + 255.0f, -z - 40), b = top(L + 255.0f, z + 40), i0 = top(L, -z - 40), i1 = top(L, z + 40);
            m_.face(kRoof, a - drop, b - drop, b, a, {kEaves.u0, kEaves.v0, kEaves.u1, kEaves.v1}, 0.85f, 1.0f);
            m_.face(kRoof, i0 - drop, a - drop, a, i0, {kEaves.u0, kEaves.v0, kEaves.u1, kEaves.v1}, 0.8f, 0.95f);
            m_.face(kRoof, i1 - drop, b - drop, b, i1, {kEaves.u0, kEaves.v0, kEaves.u1, kEaves.v1}, 0.8f, 0.95f);
            m_.face(kWood, a - drop, b - drop, i1 - drop, i0 - drop, kPlanks, 0.4f, 0.3f);
            for (const float side : {-1.0f, 1.0f}) m_.box(kWood, p.at(e * out, low * 0.5f - 12.0f, side * z), p.x * 11.0f, kUp * (low * 0.5f - 12.0f), p.z * 11.0f, kBark, 0.9f);
            // Its back wall, and what is kept there.
            m_.face(kWood, p.at(e * L, 0, -z), p.at(e * out, 0, -z), p.at(e * out, low - 20.0f, -z), p.at(e * L, high - 30.0f, -z), kPlanks, 0.75f, 0.45f);
            const Vec mid = p.at(e * (L + 115.0f), 0, 0);
            if (h.walked) block(mid, p.x * 125.0f, p.z * (z + 10.0f), 320);
        }
        if (h.walked) block(p.o, p.x * (L + 16.0f), p.z * (front + 16.0f), 700);
    }
    // ---- The hollow under the lane ----
    // A house's place and its own directions: x along its front, z out of it.
    Spot stand_of(const House &h) const { return h.hollow ? low_spot(h.s, h.off, h.turn) : spot(h.s, h.off, h.turn); }
    Spot low_spot(float x, float z, float turn) const {   // turn 0 looks south, 90 east
        const float t = turn * 3.14159265f / 180.0f;
        Vec o = in_hollow(x, z);
        o.y = on_ground(o);
        return {o, {std::cos(t), 0, -std::sin(t)}, {std::sin(t), 0, std::cos(t)}};
    }
    // The game's own camera looks from the south-east, 266 east of the hunter
    // and 378 south, over everything here: what comes in its way fades.
    void veil(const Spot &p, float half_x, float half_z, float high) { m_.screen(p.at(-half_x, 0, 0), p.at(half_x, 0, 0), p.o.y + high, half_z); }
    void hollow_land() {
        constexpr int kAcross = 17;
        // Rows from north to south: the step between the terraces has two of its own.
        std::vector<float> at;
        std::size_t step = 0;
        for (int k = 0; k <= 16; ++k) at.push_back(std::lerp(kHollowNorth, kHollowStep, static_cast<float>(k) / 16.0f));
        step = at.size() - 1u;
        for (int k = 0; k <= 19; ++k) at.push_back(std::lerp(kHollowStep + kBatter, kHollowSouth, static_cast<float>(k) / 19.0f));
        const auto node = [&](std::size_t j, int i) {
            const auto [west, east] = hollow_sides(at[j]);
            float x = std::lerp(west, east, static_cast<float>(i) / kAcross);
            // Two of the lines run along the gully's east bank.
            if (i == 8 || i == 9) x = std::lerp(x, i == 8 ? kGullyEast : kGullyEast + 50.0f, smooth(12560.0f, 12100.0f, at[j]));
            const float bend = (hollow_step(x) - kHollowStep) * smooth(600.0f, 70.0f, std::fabs(at[j] - kHollowStep));
            Vec p = in_hollow(x, at[j] + bend);
            if (j == step || j == step + 1u) p.y = hollow_only(x, hollow_step(x) + (j == step ? 0.0f : kBatter));
            return p;
        };
        for (std::size_t j = 0; j + 1u < at.size(); ++j)
            for (int i = 0; i < kAcross; ++i) {
                const Vec a = node(j + 1u, i), b = node(j + 1u, i + 1), e = node(j, i + 1), d = node(j, i);   // a, b the south side
                if (j == step) { retaining(a, b, e, d, a.x, b.x); continue; }
                floor(a, b, e, d);
                const float l = shade(a, b, d);
                if (const auto [least, most] = std::minmax({a.y, b.y, e.y, d.y}); most - least > 110.0f || most < kGullyFloor + 60.0f) {   // the gully: its banks, the rock's picture down the slope, and its floor
                    const bool bank = most - least > 110.0f;
                    const Vec n = unit(cross(b - a, d - a));
                    const auto v = [&](const Vec &p) { return bank ? Corner{p, along_face(p, n) / 420.0f, p.y > least + 110.0f ? 0.06f : 0.5f, p.y > least + 110.0f ? 0.86f : 0.6f} : Corner{p, p.x / 420.0f, std::lround((p.z - kHollowNorth) / 115.0f) % 2 == 0 ? 0.36f : 0.63f, 0.56f + 0.16f * hash(static_cast<int>(p.x * 0.3f + p.z))}; };
                    m_.quad(kRock, v(a), v(b), v(e), v(d));
                    continue;
                }
                m_.quad(kGrass, planar(a, 300.0f, l), planar(b, 300.0f, l), planar(e, 300.0f, l), planar(d, 300.0f, l));
            }
        std::vector<std::pair<Vec, Vec>> rim;
        const std::size_t last = at.size() - 1u;
        for (int i = 0; i < kAcross; ++i) rim.emplace_back(node(last, i), unit(Vec{0.35f * (static_cast<float>(i) / kAcross - 0.5f), 0, 1}));
        for (std::size_t j = last + 1u; j-- > 1u;) rim.emplace_back(node(j, kAcross), Vec{1, 0, 0});
        for (int i = kAcross; i > 0; --i) rim.emplace_back(node(0, i), Vec{0, 0, -1});
        for (std::size_t j = 0; j < last; ++j) rim.emplace_back(node(j, 0), unit(Vec{-1, 0, at[j] > kHollowSouth - 550.0f ? 0.5f : 0.0f}));
        rock_rim(rim);
    }
    // One flight, from its head's two corners straight south to z, with a rail
    // and a stone side to each hand.
    void flight(const Vec &west, const Vec &east, float to, float level) {
        const Vec a{west.x, level, to}, b{east.x, level, to};
        steps(a, b, east, west);
        for (const auto &[top, low, l] : {std::tuple{west, a, 0.7f}, std::tuple{east, b, 0.84f}}) {
            std::vector<Vec> posts;
            for (int k = 0; k <= 4; ++k) posts.push_back(low + (top - low) * (static_cast<float>(k) / 4.0f));
            post_rail(posts);
            constexpr int m = 5;
            for (int k = 0; k < m; ++k) {
                const float t0 = static_cast<float>(k) / m, t1 = static_cast<float>(k + 1) / m;
                const Vec p0 = low + (top - low) * t0, p1 = low + (top - low) * t1, g0{p0.x, level - 25.0f, p0.z}, g1{p1.x, level - 25.0f, p1.z};
                const auto v = [](const Vec &g, const Vec &p) { return std::max(0.02f, 0.98f - (p.y - g.y) / 260.0f * 0.6f); };
                m_.quad(kStone, {g0, 1.9f * t0, 0.98f, l * 0.85f}, {g1, 1.9f * t1, 0.98f, l * 0.85f}, {p1 + kUp * 9.0f, 1.9f * t1, v(g1, p1), l}, {p0 + kUp * 9.0f, 1.9f * t0, v(g0, p0), l});
            }
            m_.log(low + kUp * 6.0f, top + kUp * 6.0f, 10, 0.95f);
            wall(low, top);
        }
    }
    // A trodden way through the grass, along these places.
    void low_path(const std::vector<std::array<float, 2>> &line, float half) {
        std::vector<Vec> mid;
        for (std::size_t k = 0; k + 1u < line.size(); ++k) {   // a curve through them
            const auto &a = line[k == 0u ? 0u : k - 1u], &b = line[k], &c = line[k + 1u], &d = line[std::min(k + 2u, line.size() - 1u)];
            const int n = std::max(2, static_cast<int>(std::hypot(c[0] - b[0], c[1] - b[1]) / 55.0f));
            for (int j = 0; j < n + (k + 2u == line.size() ? 1 : 0); ++j) {
                const float t = static_cast<float>(j) / static_cast<float>(n);
                const auto mix = [&](std::size_t i) { return 0.5f * (2.0f * b[i] + (c[i] - a[i]) * t + (2.0f * a[i] - 5.0f * b[i] + 4.0f * c[i] - d[i]) * t * t + (3.0f * b[i] - a[i] - 3.0f * c[i] + d[i]) * t * t * t); };
                mid.push_back({mix(0), 0, mix(1)});
            }
        }
        float run = 0.0f;
        constexpr int kStrips = 5;
        for (std::size_t k = 0; k + 1u < mid.size(); ++k) {
            const auto edge = [&](std::size_t j, int i) {
                const Vec d = unit(mid[std::min(j + 1u, mid.size() - 1u)] - mid[j == 0u ? 0u : j - 1u]);
                const float w = half * (1.0f + 0.1f * std::sin(static_cast<float>(j) * 0.7f)) * (2.0f * static_cast<float>(i) / kStrips - 1.0f);
                Vec p = mid[j] + Vec{d.z, 0, -d.x} * w;
                p.y = on_ground(in_hollow(p.x, p.z)) + 4.0f;
                return p;
            };
            const float next = run + std::hypot(mid[k + 1u].x - mid[k].x, mid[k + 1u].z - mid[k].z) / 300.0f;
            for (int i = 0; i < kStrips; ++i) {
                const float v0 = static_cast<float>(i) / kStrips, v1 = static_cast<float>(i + 1) / kStrips;
                m_.quad(kPath, {edge(k, i), run, v0, 0.93f}, {edge(k + 1u, i), next, v0, 0.93f}, {edge(k + 1u, i + 1), next, v1, 0.93f}, {edge(k, i + 1), run, v1, 0.93f});
            }
            run = next;
        }
    }
    void low_soil(float x, float z, float along, float across, const Soil &c) {
        soil([&](float t, float r) { const float w = r * (1.0f + 0.07f * std::sin(3.0f * t + x) + 0.05f * std::sin(5.0f * t)); return in_hollow(x + along * w * std::cos(t), z + across * w * std::sin(t)); }, 18, 0.0f, 0.6f, 1.0f, c);
    }
    void hollow() {
        // The way down from the lane, and on to the lower terrace.
        const Vec west = on_land({kDownX - kDownHalf, 0, kDownHead}), east = on_land({kDownX + kDownHalf, 0, kDownHead});
        if (std::getenv("PSPRECOMP_MHFU_LOG_POS") != nullptr)
            for (const float x : {west.x, kDownX, east.x}) { const float s = lane_at_x(x); const Vec p = place(s, -walk_south(s)); std::fprintf(stderr, "[lane] the hollow's stair: edge at s %.0f is %.0f,%.0f,%.0f; its head %.0f\n", s, p.x, p.y, p.z, west.y); }
        const float mid = kDownX;
        flight(west, east, kDownFoot, on_ground(in_hollow(mid, kDownFoot + 30.0f)) + 2.0f);
        for (const float z : {11245.0f, 11360.0f})
            soil([&](float a, float r) { const float w = r * (1.0f + 0.07f * std::sin(3.0f * a + z)); return on_land({kDownX + 150.0f * w * std::cos(a), 0, std::min(kDownHead, z + 125.0f * w * std::sin(a))}); }, 18, 0.0f, 0.66f, 1.0f, kWorn);
        const auto brow = [&](float x) { return on_land(in_hollow(x, hollow_step(x) - 1.0f)); };
        flight(brow(kDown2X - kDown2Half), brow(kDown2X + kDown2Half), kDown2Foot, on_ground(in_hollow(kDown2X, kDown2Foot + 30.0f)) + 2.0f);
        low_path({{mid, kDownFoot - 20.0f}, {mid - 60.0f, 12330}, {mid - 130.0f, 12700}, {kDown2X + 20.0f, 13060}, {kDown2X, kHollowStep - 15.0f}}, 115.0f);
        low_path({{kDown2X, kDown2Foot - 20.0f}, {kDown2X + 20.0f, 13960}, {kDown2X + 40.0f, 14330}}, 115.0f);
        low_path({{kWell.x + 20.0f, 14740}, {13800, 14980}, {13800, 15200}}, 90.0f);
        low_soil(kWell.x, kWell.z, 330.0f, 270.0f, kWorn);
        low_soil(13610, 12560, 150.0f, 340.0f, kWorn);   // before the bunkhouse
        low_soil(13870, 14160, 150.0f, 230.0f, kWorn);    // and the guesthouse
        // The rail on the wall between the two, and along the open sides.
        for (const auto &[from, to] : {std::pair{12990.0f, kDown2X - kDown2Half}, std::pair{kDown2X + kDown2Half, 14560.0f}}) {
            const int n = std::max(1, static_cast<int>(std::lround((to - from) / 170.0f)));
            std::vector<Vec> posts;
            for (int k = 0; k <= n; ++k) { const float x = std::lerp(from, to, static_cast<float>(k) / static_cast<float>(n)); posts.push_back(on_land(in_hollow(x, hollow_step(x) - 14.0f))); }
            post_rail(posts);
            for (int k = 0; k < n; ++k)
                for (const float in : {-20.0f, kBatter + 12.0f}) {
                    const float x0 = std::lerp(from, to, static_cast<float>(k) / static_cast<float>(n)), x1 = std::lerp(from, to, static_cast<float>(k + 1) / static_cast<float>(n));
                    wall(in_hollow(x0, hollow_step(x0) + in), in_hollow(x1, hollow_step(x1) + in));
                }
        }
        // Where one can walk: to the rail on the open sides, and to the rock under the lane.
        std::vector<Vec> edge;
        for (float z = kGullyRim + 18.0f; z < kHollowSouth - 150.0f; z += 190.0f) edge.push_back({hollow_sides(z).first + 62.0f, 0, z});
        const std::size_t corner = edge.size();
        const float south = kHollowSouth - 80.0f;
        for (int k = 0; k <= 5; ++k) edge.push_back({std::lerp(hollow_sides(south).first + 80.0f, hollow_sides(south).second - 60.0f, static_cast<float>(k) / 5.0f), 0, south});
        const std::size_t open = edge.size() + 1u;
        for (const auto &[x, z] : {std::pair{14400.0f, 15130.0f}, {14500.0f, 14900.0f}, {14480.0f, 14640.0f}, {14430.0f, 14360.0f}, {14425.0f, 14000.0f}, {14460.0f, 13500.0f}, {14530.0f, 13060.0f}, {14530.0f, 12560.0f}, {14470.0f, 12180.0f}, {14380.0f, 11960.0f}, {14180.0f, 11850.0f},
                                   {kDownX + kDownHalf, 11800.0f}, {kDownX - kDownHalf, kGullyRim + 12.0f}, {13450.0f, kGullyRim + 18.0f}}) edge.push_back({x, 0, z});
        for (Vec &p : edge) p = on_land(in_hollow(p.x, p.z));
        for (std::size_t k = 0; k < edge.size(); ++k)
            if (const Vec &a = edge[k], &b = edge[(k + 1u) % edge.size()]; !(a.x == kDownX + kDownHalf && b.x == kDownX - kDownHalf)) wall(a, b);   // the stair's own sides close it there
        std::vector<Vec> posts;
        for (std::size_t k = 0; k < open; ++k) if (k != corner) posts.push_back(on_land(in_hollow(edge[k].x - (k < corner ? 14.0f : 0.0f), edge[k].z + (k >= corner ? 14.0f : 0.0f))));
        // (in two pieces at the step, which it cannot follow)
        const auto over = std::find_if(posts.begin(), posts.end(), [](const Vec &p) { return p.z > hollow_step(p.x); });
        post_rail({posts.begin(), over});
        post_rail({over, posts.end()});
        std::vector<Vec> rim;   // along the gully, to the stair
        for (int k = 0; k <= 5; ++k) rim.push_back(on_land(in_hollow(std::lerp(hollow_sides(kGullyRim).first + 48.0f, kDownX - kDownHalf, static_cast<float>(k) / 5.0f), kGullyRim)));
        post_rail(rim);
        // Fallen rock on the gully's floor, low enough for the crates, and at its foot.
        for (const auto &[x, z, wide, high] : {std::array{13130.0f, 11905.0f, 62.0f, 80.0f}, {13335.0f, 11780.0f, 34.0f, 34.0f}, {13500.0f, 11930.0f, 46.0f, 60.0f}, {13620.0f, 11760.0f, 30.0f, 30.0f}, {13765.0f, 11935.0f, 40.0f, 56.0f}, {13260.0f, 11600.0f, 54.0f, 62.0f}, {13560.0f, 11580.0f, 40.0f, 50.0f}})
            rock(in_hollow(x, z) + kUp * (high * 0.1f), wide, high, static_cast<int>(x) + 5, false);

        veil(low_spot(kWell.x, kWell.z, 20.0f), 90.0f, 80.0f, 280.0f);
        well(low_spot(kWell.x, kWell.z, 20.0f));
        m_.seen(0);
        // Beside the homes: wood, washing, a bench, and a sled.
        woodpile(low_spot(13290, 14260, 0.0f), 4, 200.0f);
        woodpile(low_spot(14400, 13170, 0.0f), 4, 170.0f);
        washing(low_spot(14060, 14830, 24.0f));
        sled(low_spot(13480, 13120, 6.0f));
        veil(low_spot(13800, 15260, 0.0f), 200.0f, 90.0f, 240.0f);
        seat_with_parasol(low_spot(13800, 15260, 0.0f));
        m_.seen(0);
        for (const auto &[x, z, turn] : {std::array{13590.0f, 14330.0f, 60.0f}, std::array{14090.0f, 12330.0f, -90.0f}}) {
            const Spot p = low_spot(x, z, turn);
            m_.box(kWood, p.at(0, 34, 0), p.x * 74.0f, kUp * 4.0f, p.z * 22.0f, kPlanks, 0.95f);
            for (const float a : {-54.0f, 54.0f}) m_.box(kWood, p.at(a, 14, 0), p.x * 7.0f, kUp * 17.0f, p.z * 18.0f, kBark, 0.8f);
            block(p.o, p.x * 76.0f, p.z * 24.0f, 110);
        }
        // Lanterns on posts, where the ways turn.
        for (const auto &[x, z] : {std::pair{mid - 146.0f, kDownFoot + 30.0f}, {13630.0f, 13120.0f}, {13990.0f, 14400.0f}, {13680.0f, 14860.0f}}) {
            const Spot p = low_spot(x, z, 0.0f);
            m_.log(p.at(0, -15, 0), p.at(0, 226, 0), 7, 0.95f);
            m_.log(p.at(-4, 214, 0), p.at(42, 214, 0), 4, 0.9f);
            lantern(p.at(34, 188, 0));
            block(p.o, p.x * 12.0f, p.z * 12.0f, 230);
        }
        blot_light_ = 0.84f;
        for (const auto &[x, z, size] : {std::array{13120.0f, 13080.0f, 280.0f}, {13640.0f, 12720.0f, 250.0f}, {14180.0f, 12260.0f, 230.0f}, {13140.0f, 14240.0f, 300.0f}, {14330.0f, 15010.0f, 270.0f}, {13560.0f, 15130.0f, 330.0f}, {13530.0f, 13470.0f, 260.0f}, {14130.0f, 13140.0f, 200.0f}, {14300.0f, 14450.0f, 220.0f}})
            blot(size, static_cast<int>(x + z), [&, x = x, z = z](float a, float b) { return in_hollow(x + a, z + b); });
        blot_light_ = 1.0f;
    }
    Vec on_land(Vec p) const { p.y = on_ground(p); return p; }
    // A well: a ring of stones, a little roof on two posts, the bucket on its rope.
    void well(const Spot &p) {
        constexpr int n = 10;
        const auto ring = [&](int k, float r, float y) { const float t = 6.2831853f * static_cast<float>(k % n) / n; return p.at(r * std::cos(t), y, r * std::sin(t)); };
        for (int k = 0; k < n; ++k) {
            const float u = 0.21f * static_cast<float>(k), l = 0.74f + 0.2f * hash(k + 700);
            m_.quad(kStone, {ring(k, 64, -15), u, 0.45f, l * 0.85f}, {ring(k + 1, 64, -15), u + 0.21f, 0.45f, l * 0.85f}, {ring(k + 1, 60, 62), u + 0.21f, 0.1f, l}, {ring(k, 60, 62), u, 0.1f, l});
            m_.quad(kStone, {ring(k, 60, 62), u, 0.1f, 1.0f}, {ring(k + 1, 60, 62), u + 0.21f, 0.1f, 1.0f}, {ring(k + 1, 44, 62), u + 0.18f, 0.03f, 0.95f}, {ring(k, 44, 62), u + 0.03f, 0.03f, 0.95f});
            m_.quad(kStone, {ring(k, 44, 62), u, 0.1f, 0.6f}, {ring(k + 1, 44, 62), u + 0.15f, 0.1f, 0.6f}, {ring(k + 1, 44, 24), u + 0.15f, 0.25f, 0.35f}, {ring(k, 44, 24), u, 0.25f, 0.35f});
            tinted(ring(k, 44, 26), ring(k + 1, 44, 26), p.at(0, 26, 0), p.at(0, 26, 0), {0.16f, -0.05f, 0.12f});
        }
        for (const float e : {-1.0f, 1.0f}) m_.box(kWood, p.at(e * 68, 100, 0), p.x * 7.0f, kUp * 112.0f, p.z * 7.0f, kBark, 0.95f);
        m_.log(p.at(-84, 158, 0), p.at(84, 158, 0), 8, 0.95f);
        m_.log(p.at(6, 158, 6), p.at(6, 92, 6), 1.8f, 0.6f);
        m_.log(p.at(6, 72, 6), p.at(6, 96, 6), 13, 1.0f);
        roof(p, 92.0f, 74.0f, 204.0f, 268.0f, 14.0f);
        m_.log(p.at(98, 0, 34), p.at(98, 26, 34), 16, 0.95f);   // one to carry
        block(p.o, p.x * 74.0f, p.z * 66.0f, 280);
    }
    // Sheets on a line.
    void washing(const Spot &p) {
        for (const float e : {-1.0f, 1.0f}) {
            m_.log(p.at(e * 135, -12, 0), p.at(e * 135, 186, 0), 7, 0.95f);
            m_.log(p.at(e * 135, 178, -26), p.at(e * 135, 178, 26), 4, 0.9f);
        }
        const auto line = [&](float x) { return 176.0f - 13.0f * (1.0f - x * x / (135.0f * 135.0f)); };
        for (int k = 0; k < 6; ++k) { const float a = -135.0f + 45.0f * static_cast<float>(k); m_.log(p.at(a, line(a), 0), p.at(a + 45, line(a + 45), 0), 1.6f, 0.6f); }
        const Tint paints[] = {{0.96f, 0.0f, 0.0f}, {0.45f, 0.06f, 0.2f}, {0.86f, 0.06f, -0.16f}, {0.5f, 0.24f, 0.02f}};
        float x = -118.0f;
        for (int k = 0; k < 4; ++k) {
            const float wide = 46.0f + 10.0f * hash(k + 40), low = 62.0f + 26.0f * hash(k + 44), blown = 9.0f + 6.0f * hash(k + 48);
            tinted(p.at(x, low, blown), p.at(x + wide, low + 4.0f, blown), p.at(x + wide, line(x + wide), 0), p.at(x, line(x), 0), paints[k], 0.82f);
            x += wide + 9.0f;
        }
        block(p.o, p.x * 140.0f, p.z * 14.0f, 190);
    }
    // What tells a Felyne's home: a pair of ears on the roof, a cloth over the
    // little door, and fish drying by the wall.
    void felyne_things(const Spot &p, const House &h) {
        for (const float e : {-1.0f, 1.0f}) {
            const float x = e * h.half_length * 0.5f, y = h.ridge - 12.0f;
            for (const float z : {-9.0f, 9.0f}) {
                m_.quad(kRoof, {p.at(x - 40, y, z), 0.3f, 0.3f, 0.9f}, {p.at(x + 40, y, z), 0.6f, 0.3f, 0.9f}, {p.at(x + e * 14.0f, y + 78, 0), 0.45f, 0.05f, 1}, {p.at(x + e * 14.0f, y + 78, 0), 0.45f, 0.05f, 1});
                tinted(p.at(x - 21, y + 12, z * 1.1f), p.at(x + 21, y + 12, z * 1.1f), p.at(x + e * 9.0f, y + 56, z * 0.42f), p.at(x + e * 9.0f, y + 56, z * 0.42f), {0.72f, 0.2f, 0.02f});
            }
            for (const float a : {-40.0f, 40.0f}) m_.quad(kRoof, {p.at(x + a, y, -9), 0.3f, 0.3f, 0.75f}, {p.at(x + a, y, 9), 0.34f, 0.3f, 0.75f}, {p.at(x + e * 14.0f, y + 78, 0), 0.32f, 0.05f, 0.95f}, {p.at(x + e * 14.0f, y + 78, 0), 0.32f, 0.05f, 0.95f});
        }
        const float width = h.half_length, door = -h.half_length + width * (static_cast<float>(h.door) + 0.5f);
        noren(p.at(door, 134, h.half_width + 12.0f), p.x, 36, 40, 3, h.door == 0 ? Tint{0.2f, 0.5f, -0.02f} : Tint{0.2f, -0.06f, 0.22f});
        // The rack, by the end away from the door.
        const float e = h.door == 0 ? 1.0f : -1.0f;
        const Vec r = p.at(e * (h.half_length + 74.0f), 0, h.half_width * 0.3f);
        for (const float a : {-1.0f, 1.0f}) m_.log(r + p.z * (a * 46.0f) - kUp * 12.0f, r + p.z * (a * 46.0f) + kUp * 112.0f, 5, 0.95f);
        m_.log(r + p.z * -54.0f + kUp * 104.0f, r + p.z * 54.0f + kUp * 104.0f, 4, 0.95f);
        for (int k = 0; k < 5; ++k) {   // each hung by its tail
            const Vec t = r + p.z * (-34.0f + 17.0f * static_cast<float>(k)) + kUp * 101.0f;
            const float long_ = 34.0f + 8.0f * hash(k + 60);
            const Tint fish = k % 2 == 0 ? Tint{0.55f, 0.02f, 0.08f} : Tint{0.62f, 0.12f, -0.1f};
            tinted(t - kUp * long_, t - kUp * (long_ * 0.6f) + p.z * 6.0f, t - kUp * (long_ * 0.2f), t - kUp * (long_ * 0.6f) - p.z * 6.0f, fish, 0.85f);
            tinted(t - kUp * (long_ * 0.22f), t - kUp * (long_ * 0.22f), t + p.z * 5.0f, t - p.z * 5.0f, fish);
        }
        block(r, p.x * 12.0f, p.z * 54.0f, 120);
    }
    // A chimney of stone through the roof.
    void chimney(const Spot &p, float x, float z, float from, float top) {
        m_.box(kStone, p.at(x, (from + top) * 0.5f, z), p.x * 25.0f, kUp * ((top - from) * 0.5f), p.z * 23.0f, {0, 0, 1.6f, 0.4f}, 0.9f);
        m_.box(kStone, p.at(x, top, z), p.x * 31.0f, kUp * 7.0f, p.z * 29.0f, {0, 0, 1.2f, 0.6f}, 1.0f);
    }
    // The bunkhouse: a covered porch all along its front, a second door, for it
    // is two rooms, a rack for the guests' weapons, and hides drying at its end.
    void bunk_front(const Spot &p, const House &h) {
        const float L = h.half_length, W = h.half_width, deep = 130.0f, high = h.eaves - 44.0f, low = h.eaves - 108.0f;
        for (int k = 0; k < 4; ++k) m_.box(kWood, p.at(0, 3, W + deep * (0.12f + 0.25f * static_cast<float>(k))), p.x * L, kUp * 7.0f, p.z * (deep * 0.12f), kPlanks, 0.9f);
        const auto top = [&](float x, float t) { return p.at(x, std::lerp(high, low, t), W + (deep + 34.0f) * t); };
        const Vec drop = kUp * 24.0f;
        constexpr int n = 5;
        for (int k = 0; k < n; ++k) {
            const float x0 = std::lerp(-L - 26.0f, L + 26.0f, static_cast<float>(k) / n), x1 = std::lerp(-L - 26.0f, L + 26.0f, static_cast<float>(k + 1) / n), u0 = kRoofSnow.u0 + 0.144f * static_cast<float>(k), u1 = u0 + 0.144f;
            for (const auto &[t0, t1] : {std::pair{0.0f, 0.5f}, std::pair{0.5f, 1.0f}}) m_.quad(kRoof, {top(x0, t0), u0, 0.1f + 0.4f * t0, 1}, {top(x1, t0), u1, 0.1f + 0.4f * t0, 1}, {top(x1, t1), u1, 0.1f + 0.4f * t1, 0.97f}, {top(x0, t1), u0, 0.1f + 0.4f * t1, 0.97f});
            m_.face(kRoof, top(x0, 1) - drop, top(x1, 1) - drop, top(x1, 1), top(x0, 1), kEaves, 0.85f, 1.0f);
            m_.face(kWood, top(x0, 1) - drop, top(x1, 1) - drop, top(x1, 0) - drop, top(x0, 0) - drop, kPlanks, 0.4f, 0.3f);
        }
        for (const float e : {-1.0f, 1.0f}) m_.face(kRoof, top(e * (L + 26.0f), 0) - drop, top(e * (L + 26.0f), 1) - drop, top(e * (L + 26.0f), 1), top(e * (L + 26.0f), 0), kEaves, 0.8f, 0.95f);
        for (int k = 0; k < 5; ++k) {
            const float x = std::lerp(-L + 12.0f, L - 12.0f, static_cast<float>(k) / 4.0f);
            m_.box(kWood, p.at(x, (low - 10.0f) * 0.5f, W + deep), p.x * 9.0f, kUp * ((low - 10.0f) * 0.5f), p.z * 9.0f, kBark, 0.95f);
            block(p.at(x, 0, W + deep), p.x * 12.0f, p.z * 12.0f, 260);
        }
        m_.box(kWood, p.at(0, low - 16.0f, W + deep), p.x * L, kUp * 9.0f, p.z * 8.0f, kBark, 0.85f);
        // The rack, under the window between the doors.
        const Tint steel{0.62f, -0.02f, 0.05f}, bone{0.86f, 0.05f, -0.12f}, iron{0.3f, 0.0f, 0.04f};
        const Vec r = p.at(0, 10, W + 26.0f);
        for (const float y : {22.0f, 96.0f}) m_.box(kWood, r + kUp * y, p.x * 84.0f, kUp * 4.0f, p.z * 7.0f, kBark, 0.95f);
        for (const float a : {-82.0f, 82.0f}) m_.box(kWood, r + p.x * a + kUp * 54.0f, p.x * 5.0f, kUp * 56.0f, p.z * 9.0f, kBark, 0.9f);
        for (int k = 0; k < 5; ++k) {
            const Vec b = r + p.x * (-60.0f + 30.0f * static_cast<float>(k)) + p.z * 11.0f;
            const float wide = k % 2 == 0 ? 10.0f : 5.5f, tall = 128.0f + 26.0f * hash(k + 91);
            m_.box(kWood, b + kUp * 14.0f, p.x * 3.0f, kUp * 16.0f, p.z * 3.0f, kBark, 0.75f);
            tinted(b - p.x * (wide + 5.0f) + kUp * 30.0f, b + p.x * (wide + 5.0f) + kUp * 30.0f, b + p.x * (wide + 5.0f) + kUp * 36.0f, b - p.x * (wide + 5.0f) + kUp * 36.0f, iron, 0.9f);
            tinted(b - p.x * wide + kUp * 36.0f, b + p.x * wide + kUp * 36.0f, b + p.x * wide + kUp * (tall - 16.0f), b - p.x * wide + kUp * (tall - 16.0f), k == 2 ? bone : steel, 0.8f);
            tinted(b - p.x * wide + kUp * (tall - 16.0f), b + p.x * wide + kUp * (tall - 16.0f), b + p.x * (wide * 0.3f) + kUp * tall, b + p.x * (wide * 0.3f) + kUp * tall, k == 2 ? bone : steel);
        }
        block(r, p.x * 90.0f, p.z * 20.0f, 140);
        // Its sign: two blades crossed on a cloth.
        const Tint cloth{0.22f, 0.4f, -0.04f}, white{0.95f, 0.0f, -0.04f};
        const auto sign = [&](float x, float y, float out) { return p.at(x, low - 70.0f + y, W + deep + 13.0f + out); };
        tinted(sign(-40, -26, 0), sign(40, -26, 0), sign(40, 44, 0), sign(-40, 44, 0), cloth, 0.85f);
        tinted(sign(40, -26, -1), sign(-40, -26, -1), sign(-40, 44, -1), sign(40, 44, -1), cloth, 0.7f);
        for (const float e : {-1.0f, 1.0f}) {
            tinted(sign(-e * 24.0f - 3.0f, -16, 1.5f), sign(-e * 24.0f + 3.0f, -16, 1.5f), sign(e * 22.0f + 3.0f, 34, 1.5f), sign(e * 22.0f - 3.0f, 34, 1.5f), white);
            tinted(sign(-e * 20.0f - 8.0f, -3, 1.6f), sign(-e * 14.0f + 2.0f, -12, 1.6f), sign(-e * 14.0f + 4.0f, -8, 1.6f), sign(-e * 20.0f - 6.0f, 1, 1.6f), white);
        }
        for (const float e : {-1.0f, 1.0f}) lantern(p.at(e * L * 0.5f, low - 46.0f, W + deep + 4.0f));
        chimney(p, 0.0f, -W * 0.42f, h.eaves, h.ridge + 70.0f);
        // Hides on a line under the lean-to.
        if (h.lean_to != 0) {
            const float e = static_cast<float>(h.lean_to);
            m_.log(p.at(e * (L + 120.0f), 172, -W * 0.7f), p.at(e * (L + 120.0f), 172, W * 0.7f), 4, 0.9f);
            for (int k = 0; k < 3; ++k) {
                const float z = -88.0f + 84.0f * static_cast<float>(k), foot_at = 66.0f + 16.0f * hash(k + 31);
                m_.face(kCloth, p.at(e * (L + 122.0f), foot_at, z - 30), p.at(e * (L + 122.0f), foot_at, z + 30), p.at(e * (L + 121.0f), 170, z + 30), p.at(e * (L + 121.0f), 170, z - 30), kHide, 0.8f, 0.7f);
            }
        }
    }
    // The guesthouse: a gallery along its upper floor, lanterns under it, and
    // the hot spring's cloth over the door.
    void guest_front(const Spot &p, const House &h) {
        const float L = h.half_length, W = h.half_width, deep = 104.0f, up = h.eaves * 0.5f;
        m_.box(kWood, p.at(0, up - 4.0f, W + deep * 0.5f), p.x * L, kUp * 8.0f, p.z * (deep * 0.5f), kPlanks, 0.9f);
        for (int k = 0; k < 5; ++k) {
            const float x = std::lerp(-L + 11.0f, L - 11.0f, static_cast<float>(k) / 4.0f);
            m_.box(kWood, p.at(x, (h.eaves - 44.0f) * 0.5f, W + deep - 8.0f), p.x * 9.0f, kUp * ((h.eaves - 44.0f) * 0.5f), p.z * 9.0f, kBark, 0.95f);
            block(p.at(x, 0, W + deep - 8.0f), p.x * 12.0f, p.z * 12.0f, 500);
            if (k < 4) lantern(p.at(x + (L - 11.0f) * 0.25f, up - 40.0f, W + deep - 8.0f));
        }
        for (const float y : {34.0f, 66.0f}) {
            m_.log(p.at(-L, up + y, W + deep - 8.0f), p.at(L, up + y, W + deep - 8.0f), y > 50.0f ? 6.0f : 4.0f, 0.95f);
            for (const float e : {-1.0f, 1.0f}) m_.log(p.at(e * (L - 4.0f), up + y, W), p.at(e * (L - 4.0f), up + y, W + deep - 8.0f), y > 50.0f ? 6.0f : 4.0f, 0.9f);
        }
        const Tint paints[] = {{0.24f, 0.52f, -0.02f}, {0.95f, 0.0f, -0.04f}, {0.22f, -0.05f, 0.3f}};
        for (int k = 0; k < 3; ++k) {   // bedding aired over the rail
            const float x = -L * 0.62f + 128.0f * static_cast<float>(k);
            tinted(p.at(x - 34, up + 14, W + deep + 2.0f), p.at(x + 34, up + 14, W + deep + 2.0f), p.at(x + 34, up + 73, W + deep - 1.0f), p.at(x - 34, up + 73, W + deep - 1.0f), paints[k], 0.82f);
        }
        const float x = -L + 2.0f * L / 3.0f * (static_cast<float>(h.door) + 0.5f);
        noren(p.at(x, 212, W + 15.0f), p.x, 66, 62, 3, {0.2f, 0.5f, -0.02f});
        bath_mark(p.at(x, 184, W + 18.0f), p.x, 27);
        m_.box(kStone, p.at(x, 0, W + 44.0f), p.x * 70.0f, kUp * 7.0f, p.z * 30.0f, {0, 0, 0.6f, 0.25f}, 0.95f);
        chimney(p, L * 0.55f, -W * 0.4f, h.eaves, h.ridge + 40.0f);
    }
    // What the two first homes have beside them.
    void belongings() {
        // The family's wood, stacked under the eaves at the west end.
        const House &f = kHouses[0], &k = kHouses[1];
        woodpile(f.s - f.half_length - 70.0f, f.off - 10.0f, f.turn + 90.0f, 6, 260.0f);
        // The hunters' gear bench by the wall, and the drying rail towards the yard.
        gear_bench(spot(k.s - 10.0f, k.off - k.half_width - 50.0f, k.turn));
        drying_rail(spot(2390.0f, -700.0f, 12.0f));   // on the yard's far side
    }
    void gear_bench(const Spot &b) {
        m_.box(kWood, b.at(0, 52, 0), b.x * 95.0f, kUp * 5.0f, b.z * 26.0f, kPlanks, 1.0f);
        for (const float x : {-78.0f, 78.0f}) m_.box(kWood, b.at(x, 24, 0), b.x * 7.0f, kUp * 24.0f, b.z * 22.0f, kBark, 0.8f);
        m_.box(kCloth, b.at(-40, 64, 0), b.x * 26.0f, kUp * 8.0f, b.z * 15.0f, kSheet, 0.95f);
        m_.log(b.at(10, 62, -8), b.at(78, 62, 6), 5, 0.7f);
        block(b.o, b.x * 100.0f, b.z * 30.0f, 140);
    }
    void drying_rail(const Spot &d) {
        for (const float x : {-120.0f, 120.0f}) {
            m_.log(d.at(x, -10, 0), d.at(x, 165, 0), 8, 0.9f);
            m_.log(d.at(x, 0, 45), d.at(x, 130, 0), 6, 0.8f);
        }
        m_.log(d.at(-140, 160, 0), d.at(140, 160, 0), 7, 0.95f);
        int n = 0;
        for (const float x : {-75.0f, 0.0f, 72.0f}) {
            const float low = 62.0f + 12.0f * static_cast<float>(n++ % 2);
            m_.face(kCloth, d.at(x - 30, low, 5), d.at(x + 30, low, 5), d.at(x + 30, 158, 2), d.at(x - 30, 158, 2), kHide, 0.95f, 0.85f);
        }
        block(d.o, d.x * 135.0f, d.z * 24.0f, 200);
    }
    // ---- The top street ----
    // A place by a house, by the house's own directions.
    Spot beside(const Spot &p, float x, float z, float turn) const {
        const float t = turn * 3.14159265f / 180.0f;
        return {on_land(p.at(x, 0, z)), p.x * std::cos(t) - p.z * std::sin(t), p.x * std::sin(t) + p.z * std::cos(t)};
    }
    void bench(const Spot &p) {
        m_.box(kWood, p.at(0, 34, 0), p.x * 74.0f, kUp * 4.0f, p.z * 22.0f, kPlanks, 0.95f);
        for (const float a : {-54.0f, 54.0f}) m_.box(kWood, p.at(a, 14, 0), p.x * 7.0f, kUp * 17.0f, p.z * 18.0f, kBark, 0.8f);
        block(p.o, p.x * 76.0f, p.z * 24.0f, 110);
    }
    void lamp(const Spot &p) {
        m_.log(p.at(0, -15, 0), p.at(0, 226, 0), 7, 0.95f);
        m_.log(p.at(-4, 214, 0), p.at(42, 214, 0), 4, 0.9f);
        lantern(p.at(34, 188, 0));
        block(p.o, p.x * 12.0f, p.z * 12.0f, 230);
    }
    void snowball(const Vec &c, float r) {
        constexpr int nu = 9, nv = 6;
        const auto at = [&](int i, int j) {
            const float u = 6.2831853f * static_cast<float>(i) / nu, v = 3.14159265f * static_cast<float>(j) / nv;
            const Vec n{std::sin(v) * std::cos(u), std::cos(v), std::sin(v) * std::sin(u)};
            return Corner{c + Vec{n.x * r, n.y * r * 0.92f, n.z * r}, 0.1f + 0.03f * static_cast<float>(i), 0.1f + 0.03f * static_cast<float>(j), 0.78f + 0.22f * std::max(0.0f, dot(n, unit({0.35f, 0.85f, 0.4f}))), 0.04f * (1.0f - n.y)};
        };
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) m_.quad(kSnow, at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    }
    void snowman(const Spot &p) {
        snowball(p.at(0, 28, 0), 40.0f);
        snowball(p.at(0, 82, 0), 28.0f);
        snowball(p.at(0, 122, 0), 19.0f);
        for (const float x : {-7.0f, 7.0f}) m_.box(kWood, p.at(x, 127, 17), p.x * 2.4f, kUp * 2.4f, p.z * 2.0f, kBark, 0.12f);
        for (const float y : {72.0f, 84.0f, 95.0f}) m_.box(kWood, p.at(0, y, 27), p.x * 2.6f, kUp * 2.6f, p.z * 2.0f, kBark, 0.12f);
        const Tint carrot{0.9f, 0.25f, -0.4f};
        for (const float a : {-3.0f, 3.0f}) tinted(p.at(a, 118, 17), p.at(-a, 122, 17), p.at(0, 119, 38), p.at(0, 119, 38), carrot);
        for (const float e : {-1.0f, 1.0f}) {
            m_.log(p.at(e * 24, 88, 2), p.at(e * 62, 112, 8), 2.4f, 0.8f);
            m_.log(p.at(e * 52, 106, 7), p.at(e * 60, 96, 12), 1.8f, 0.8f);
        }
        m_.box(kWood, p.at(0, 140, 0), p.x * 21.0f, kUp * 2.0f, p.z * 21.0f, kPlanks, 0.7f);   // its hat, a bucket's lid and the bucket
        m_.box(kWood, p.at(0, 153, 0), p.x * 13.0f, kUp * 13.0f, p.z * 13.0f, kPlanks, 0.8f);
        block(p.o, p.x * 32.0f, p.z * 32.0f, 170);
    }
    void top_street() {
        const Spot family = stand_of(kHouses[19]), other = stand_of(kHouses[8]), cottage = stand_of(kHouses[20]), east = stand_of(kHouses[21]);
        woodpile(beside(family, -372.0f, -20.0f, 90.0f), 6, 260.0f);
        woodpile(beside(other, 345.0f, -30.0f, 90.0f), 5, 240.0f);
        washing(beside(other, -470.0f, 60.0f, 8.0f));
        gear_bench(beside(cottage, kLaneCottageGear[0], 245.0f, 0.0f));
        drying_rail(beside(cottage, -390.0f, 20.0f, 84.0f));
        gear_bench(beside(east, kLaneCottageGear[1], 240.0f, 0.0f));
        snowman(low_spot(15850.0f, 9210.0f, -24.0f));
        sled(low_spot(16010.0f, 8720.0f, 14.0f));
        bench(spot(kLaneTopSeat, top_brink(kLaneTopSeat) + 66.0f, 0.0f));
        for (const auto &[s, in] : {std::pair{1000.0f, 330.0f}, {2480.0f, 330.0f}, {4040.0f, 45.0f}, {5480.0f, 330.0f}}) lamp(spot(s, top_brink(s) + in, 0.0f));
        // Snow over the path's edges, whose grass looked mown out of the white.
        int seed = 4100;
        blot_light_ = 0.98f;
        for (const float in : {50.0f, 290.0f})
            for (float s = 1040.0f; s < length() - 230.0f; s += 125.0f, ++seed) {
                const float o = top_brink(s) + in + 26.0f * hash(seed) - 13.0f;
                blot(150.0f + 60.0f * hash(seed + 700), seed, [&](float a, float b) { return place(s + a, o + b); }, [&](float a, float b) { const float d = o + b - top_brink(s + a); return d < 34.0f || d > 306.0f; });
            }
        // And round the trodden ground before each door.
        for (const House &h : kHouses) {
            if (h.hollow || street(h.s, h.off) != 2) continue;
            const float panel = 2.0f * h.half_length / (h.half_length > 320.0f ? 3.0f : 2.0f), s = h.s - h.half_length + panel * (static_cast<float>(h.door) + 0.5f);
            const float front = h.off - h.half_width - h.porch, way_by = top_brink(s) + 270.0f, off = (front + way_by) * 0.5f, across = std::max(90.0f, (front - way_by) * 0.5f + 60.0f);
            for (int k = 0; k < 12; ++k, ++seed) {
                const float t = 6.2831853f * (static_cast<float>(k) + 0.4f * hash(seed)) / 12.0f, a = s + 100.0f * std::cos(t), o = off + across * std::sin(t);
                if (o < top_brink(a) + 235.0f || o > front - 30.0f) continue;
                blot(95.0f + 40.0f * hash(seed + 700), seed, [&](float x, float y) { return place(a + x, o + y); }, [&](float x, float y) { return std::hypot((a + x - s) / 100.0f, (o + y - off) / across) > 1.16f; });
            }
        }
        blot_light_ = 1.0f;
    }

    // ---- The hot spring ----
    // Its water and steam are the game's own, of the pool below the village
    // (spring_groups): here is what stands round it.
    void tinted(const Vec &a, const Vec &b, const Vec &c, const Vec &d, const Tint &t, float low = 1.0f) {
        m_.quad(kSnow, {a, 0.1f, 0.4f, t.light * low, t.blue * low, t.red * low}, {b, 0.4f, 0.4f, t.light * low, t.blue * low, t.red * low}, {c, 0.4f, 0.1f, t.light, t.blue, t.red}, {d, 0.1f, 0.1f, t.light, t.blue, t.red});
    }
    void rock(const Vec &c, float wide, float high, int seed, bool snow) {
        constexpr int around = 7, rings = 4;
        const auto at = [&](int ring, int k) {
            const float t = 6.2831853f * (static_cast<float>(k % around) + 0.4f * hash(seed)) / around, up = static_cast<float>(ring) / rings;
            const float bulge = std::sqrt(std::max(0.0f, 1.0f - up * up * 0.98f)) * (0.82f + 0.36f * hash(seed + ring * 31 + (k % around) * 7));
            return c + Vec{std::cos(t) * wide * bulge * (0.8f + 0.4f * hash(seed + 3)), high * (up - 0.25f) * (0.9f + 0.2f * hash(seed + ring * 13 + (k % around) * 5)), std::sin(t) * wide * bulge};
        };
        const Vec top = c + kUp * (high * 0.8f);
        for (int ring = 0; ring < rings; ++ring)
            for (int k = 0; k < around; ++k) {
                const Vec a = at(ring, k), b = at(ring, k + 1), e = ring + 1 == rings ? top : at(ring + 1, k + 1), d = ring + 1 == rings ? top : at(ring + 1, k);
                const Vec n = unit(cross(b - a, e - a)), out = unit((a + b) * 0.5f - c);
                const float l = std::clamp(0.55f + 0.42f * dot(dot(n, out) < 0.0f ? n * -1.0f : n, unit({0.35f, 0.85f, 0.4f})), 0.25f, 1.0f);
                if (snow && ring + 1 >= rings - 1 + (hash(seed + k) > 0.4f ? 0 : 1)) { m_.quad(kSnow, planar(a, 260, l), planar(b, 260, l), planar(e, 260, 1.0f), planar(d, 260, 1.0f)); continue; }
                const float u0 = std::lerp(kBoulderPart.u0, kBoulderPart.u1, static_cast<float>(k) / around), u1 = std::lerp(kBoulderPart.u0, kBoulderPart.u1, static_cast<float>(k + 1) / around);
                const float v0 = std::lerp(kBoulderPart.v1, kBoulderPart.v0, static_cast<float>(ring) / rings), v1 = std::lerp(kBoulderPart.v1, kBoulderPart.v0, static_cast<float>(ring + 1) / rings);
                m_.quad(kBoulder, {a, u0, v0, l}, {b, u1, v0, l}, {e, u1, v1, l}, {d, u0, v1, l});
            }
    }
    // A woven screen from a to b.
    void screen(const Vec &a, const Vec &b, float high) {
        const float run = std::hypot(b.x - a.x, b.z - a.z);
        const int n = std::max(1, static_cast<int>(std::lround(run / 115.0f)));
        const auto at = [&](int k) { Vec p = a + (b - a) * (static_cast<float>(k) / static_cast<float>(n)); p.y = on_ground(p); return p; };
        for (int k = 0; k <= n; ++k) m_.log(at(k) - kUp * 10.0f, at(k) + kUp * (high + 16.0f), 7, 0.9f);
        for (int k = 0; k < n; ++k) {
            const Vec p = at(k), q = at(k + 1);
            m_.face(kCloth, p + kUp * 8.0f, q + kUp * 8.0f, q + kUp * high, p + kUp * high, kWoven, 0.8f, 1.0f);
            for (const float y : {10.0f, high}) m_.log(p + kUp * y, q + kUp * y, 5, 0.95f);
        }
        wall(at(0), at(n));
    }
    // A paper lantern on a post, or hung.
    void lantern(const Vec &c) {
        const Tint glow{0.86f, 0.14f, -0.42f};
        const Vec x{10, 0, 0}, z{0, 0, 10}, y = kUp * 15.0f;
        for (const auto &[a, b] : {std::pair{x, z}, std::pair{z, x * -1.0f}, std::pair{x * -1.0f, z * -1.0f}, std::pair{z * -1.0f, x}}) tinted(c + a - b - y, c + a + b - y, c + a + b + y, c + a - b + y, glow, 0.92f);
        for (const float e : {-1.0f, 1.0f}) m_.box(kWood, c + y * (e * 1.1f), Vec{12, 0, 0}, kUp * 2.5f, Vec{0, 0, 12}, kBark, 0.7f);
    }
    // The mark of a hot spring on a cloth: a bowl, and three lines of steam.
    void bath_mark(const Vec &c, const Vec &x, float size) {
        const Tint white{1.0f, 0.0f, 0.0f};
        const auto at = [&](float a, float b) { return c + x * (a * size) + kUp * (b * size); };
        constexpr int n = 9;
        const auto bowl = [&](int k, float r) { const float t = (155.0f + 230.0f * static_cast<float>(k) / n) * 0.0174533f; return at(0.62f * r * std::cos(t), -0.2f + 0.42f * r * std::sin(t)); };
        for (int k = 0; k < n; ++k) tinted(bowl(k, 1.0f), bowl(k + 1, 1.0f), bowl(k + 1, 0.76f), bowl(k, 0.76f), white);
        for (const float a : {-0.24f, 0.0f, 0.24f}) {
            const auto line = [&](int k, float side) { const float h = static_cast<float>(k) / 6.0f; return at(a + side * 0.05f + 0.06f * std::sin(h * 6.28f), -0.18f + h * (a == 0.0f ? 0.86f : 0.7f)); };
            for (int k = 0; k < 6; ++k) tinted(line(k, -1), line(k, 1), line(k + 1, 1), line(k + 1, -1), white);
        }
    }
    // Strips of cloth over a door or under a beam.
    void noren(const Vec &c, const Vec &x, float half, float high, int strips, const Tint &t) {
        const float w = 2.0f * half / static_cast<float>(strips);
        for (int k = 0; k < strips; ++k) {
            const Vec a = c + x * (-half + w * static_cast<float>(k) + 2.0f), b = c + x * (-half + w * static_cast<float>(k + 1) - 2.0f);
            tinted(a - kUp * (high + 5.0f * hash(k + 11)), b - kUp * (high + 5.0f * hash(k + 12)), b, a, t, 0.85f);
        }
    }
    void bath() {
        // The way in: boards from the lane, under an arch with the bath's cloth.
        for (float o = -164.0f; o > -225.0f; o -= 17.6f) {
            const Spot p = spot(kHeadAt, o, 0);
            m_.box(kWood, p.at(0, 9, 0), p.x * (82.0f + 8.0f * hash(static_cast<int>(-o))), kUp * 4.0f, p.z * 7.9f, kPlanks, 0.85f + 0.12f * hash(static_cast<int>(-o) + 5));
        }
        const Spot g = spot(kHeadAt, -265.0f, 0);
        for (const float e : {-1.0f, 1.0f}) {
            m_.log(g.at(e * 118, -20, 0), g.at(e * 112, 318, 0), 12, 0.95f);
            m_.box(kStone, g.at(e * 118, 4, 0), g.x * 24.0f, kUp * 12.0f, g.z * 24.0f, {0, 0, 0.4f, 0.2f}, 0.95f);
            block(g.at(e * 118, 0, 0), g.x * 18.0f, g.z * 18.0f, 320);
            m_.log(g.at(e * 112, 268, 0), g.at(e * 168, 268, 0), 5, 0.9f);
            lantern(g.at(e * 160, 240, 0));
        }
        m_.log(g.at(-160, 318, 0), g.at(160, 318, 0), 13, 1.0f);
        m_.log(g.at(-118, 282, 0), g.at(118, 282, 0), 8, 0.9f);
        const Tint navy{0.2f, -0.06f, 0.22f}, red{0.2f, 0.5f, -0.02f};
        for (const float e : {-1.0f, 1.0f}) {
            noren(g.at(0, 280, e * 9.0f), g.x, 106, 98, 3, navy);
            bath_mark(g.at(0, 236, e * 11.0f), g.x * e, 44);
        }
        for (const Pool &q : kPools) pool(q);
        great_steps();
        spring_fence();
        // Steps of flat stones down to the shelf, between the two upper pools.
        for (int k = -12; k < 9; ++k) {
            const Spot p = spot(4900.0f - 40.0f * static_cast<float>(std::max(k, 0)) + 6.0f * std::sin(static_cast<float>(k) * 1.9f), -850.0f - 33.0f * static_cast<float>(k), 9.0f * std::sin(static_cast<float>(k) * 2.3f));
            m_.box(kStone, p.at(0, -1, 0), p.x * (34.0f + 9.0f * hash(k + 320)), kUp * 6.0f, p.z * 14.0f, {0, 0, 0.45f, 0.2f}, 0.95f);
        }
        foot_bath();
        // Red cloths on benches, and a paper parasol, to sit by the view.
        for (const auto &[s, o] : {std::pair{kLaneSeats[0].at, kLaneSeats[0].off}, std::pair{kLaneSeats[1].at, kLaneSeats[1].off}}) seat_with_parasol(spot(s, o, 0));
        // Buckets and a bench by the way in.
        for (const auto &[s, o, size] : {std::array{-225.0f, -452.0f, 1.0f}, std::array{-262.0f, -462.0f, 0.85f}, std::array{215.0f, -412.0f, 0.95f}}) {
            const Spot p = spot(kBathAt + s, o, 0);
            m_.log(p.at(0, 0, 0), p.at(0, 27.0f * size, 0), 17.0f * size, 1.0f);
        }
        const Spot b = spot(kBathAt + 350.0f, -398.0f, 0);   // against the screen: one walks by it
        m_.box(kWood, b.at(0, 40, 0), b.x * 85.0f, kUp * 5.0f, b.z * 22.0f, kPlanks, 1.0f);
        for (const float x : {-65.0f, 65.0f}) m_.box(kWood, b.at(x, 18, 0), b.x * 7.0f, kUp * 18.0f, b.z * 18.0f, kBark, 0.8f);
        for (int k = 0; k < 3; ++k) m_.box(kSnow, b.at(-40.0f + 24.0f * static_cast<float>(k), 50, 0), b.x * 10.0f, kUp * 5.0f, b.z * 14.0f, {0.1f, 0.1f, 0.3f, 0.3f}, 0.95f);   // towels
        block(b.o, b.x * 90.0f, b.z * 26.0f, 120);
        // The bathhouse's cloth, and a lantern by its door.
        const House &h = kHouses[kBathhouse];
        const Spot d = spot(h.s, h.off, h.turn);
        noren(d.at(-h.half_length * 0.5f, 212, h.half_width + 16.0f), d.x, 52, 74, 3, red);
        m_.log(d.at(-h.half_length * 0.5f - 62.0f, 214, h.half_width + 14.0f), d.at(-h.half_length * 0.5f + 62.0f, 214, h.half_width + 14.0f), 4, 0.9f);
        bath_mark(d.at(-h.half_length * 0.5f, 172, h.half_width + 18.0f), d.x, 34);
        lantern(d.at(8, 196, h.half_width + 26.0f));
    }
    void pool(const Pool &q) {
        // Rocks round it, but where one steps in, on the side towards the road.
        const int n = q.along > 280.0f ? 30 : 25;
        const int seed = static_cast<int>(q.s);
        const auto stepping_in = [](float t) { return std::fabs(t - 1.5707963f) < 0.36f; };
        const auto edge = [&](float t, float out) { const auto [s, o] = bath_edge(q, t, out); Vec p = place(s, o); p.y = bath_rim(q); return p; };
        for (int k = 0; k < n; ++k) {
            const float t = 6.2831853f * (static_cast<float>(k) + 0.35f * hash(k + 40)) / static_cast<float>(n);
            if (stepping_in(t)) continue;
            const float big = hash(k + 60 + seed);
            rock(edge(t, 1.06f + 0.05f * hash(k + 70)), 40.0f + 22.0f * big, 34.0f + 52.0f * big * big, seed + k * 17, k % 4 == 1);
        }
        constexpr int m = 24;
        for (int k = 0; k < m; ++k) {
            const float t0 = 6.2831853f * static_cast<float>(k) / m, t1 = 6.2831853f * static_cast<float>(k + 1) / m;
            if (stepping_in((t0 + t1) * 0.5f)) continue;
            wall(edge(t0, 1.0f), edge(t1, 1.0f), -100.0f, 260.0f);
        }
        for (const float side : {-0.5f, 0.5f}) {   // stones to step in by
            const Spot p = spot(q.s + side * 0.3f * q.along, q.off + q.across * 0.98f, 0);
            m_.box(kStone, Vec{p.o.x, bath_water(q) - 10.0f, p.o.z}, p.x * 42.0f, kUp * 13.0f, p.z * 26.0f, {0, 0, 0.5f, 0.3f}, 0.95f);
        }
        // A spout that feeds it, from the rocks at the east end.
        const Vec from = edge(0.12f, 1.16f) + kUp * 96.0f, to = edge(0.12f, 0.86f) + kUp * 74.0f;
        m_.log(from, to, 9, 1.0f);
        m_.log(edge(0.12f, 1.1f) - kUp * 10.0f, edge(0.12f, 1.1f) + kUp * 92.0f, 9, 0.85f);
        rock(edge(0.12f, 1.22f), 62, 120, seed + 42, true);
    }
    // A stone trough by the road, to rest one's feet in.
    void foot_bath() {
        const Spot p = spot(kFootBathAt, kFootBathOff, 0);
        const float l = kFootBathLong, w = kFootBathWide, h = kFootBathHigh;
        for (const float e : {-1.0f, 1.0f}) {
            m_.box(kStone, p.at(0, h * 0.5f - 10.0f, e * (w + 9.0f)), p.x * (l + 18.0f), kUp * (h * 0.5f + 10.0f), p.z * 9.0f, {0, 0, 2.2f, 0.4f}, 0.92f);
            m_.box(kStone, p.at(e * (l + 9.0f), h * 0.5f - 10.0f, 0), p.x * 9.0f, kUp * (h * 0.5f + 10.0f), p.z * w, {0, 0, 0.5f, 0.4f}, 0.92f);
        }
        for (const float e : {-1.0f, 1.0f}) m_.box(kWood, p.at(0, h + 3.0f, e * (w + 14.0f)), p.x * (l + 16.0f), kUp * 3.0f, p.z * 17.0f, kPlanks, 1.0f);   // to sit on
        block(p.o, p.x * (l + 20.0f), p.z * (w + 20.0f), 200);
    }
    // A block of stone over the land, between two places along the lane and two off it.
    void slab(float s0, float s1, float o0, float o1, float y0, float y1, float light = 0.95f) {
        const auto at = [&](float s, float o, float y) { Vec p = place(s, o); p.y = y; return p; };
        const auto side = [&](float sa, float oa, float sb, float ob, float l) {
            const int n = std::max(1, static_cast<int>(std::lround((y1 - y0) / 130.0f)));
            const float run = std::hypot(at(sb, ob, 0).x - at(sa, oa, 0).x, at(sb, ob, 0).z - at(sa, oa, 0).z) / 260.0f, u = (sa + oa) / 260.0f;
            for (int k = 0; k < n; ++k) {
                const float a = std::lerp(y0, y1, static_cast<float>(k) / static_cast<float>(n)), b = std::lerp(y0, y1, static_cast<float>(k + 1) / static_cast<float>(n)), v = 0.02f + std::min(0.48f, (b - a) / 270.0f);
                m_.quad(kStone, {at(sa, oa, a), u, v, l * light * 0.94f}, {at(sb, ob, a), u + run, v, l * light * 0.94f}, {at(sb, ob, b), u + run, 0.02f, l * light}, {at(sa, oa, b), u, 0.02f, l * light});
            }
        };
        side(s0, o0, s1, o0, 0.92f);
        side(s1, o1, s0, o1, 0.7f);
        side(s1, o0, s1, o1, 0.84f);
        side(s0, o1, s0, o0, 0.76f);
        const float u = s0 / 260.0f, v = 0.12f;
        m_.quad(kStone, {at(s0, o0, y1), u, v + (o1 - o0) / 260.0f, light}, {at(s1, o0, y1), u + (s1 - s0) / 260.0f, v + (o1 - o0) / 260.0f, light}, {at(s1, o1, y1), u + (s1 - s0) / 260.0f, v, light}, {at(s0, o1, y1), u, v, light});
    }
    void cascade(const Cascade &q) {
        const float s0 = q.s - q.half, s1 = q.s + q.half, thick = 16.0f;
        for (int k = 0; k < kTiers; ++k) {
            const float o0 = kTierFront[k], o1 = kTierFront[k + 1], y = tier_rim(q, k), low = place(q.s, o0).y - 40.0f;
            // Its front, lower where the water goes over; its two sides.
            slab(s0, q.s - 32.0f, o0, o0 + thick, low, y);
            slab(q.s + 32.0f, s1, o0, o0 + thick, low, y);
            slab(q.s - 32.0f, q.s + 32.0f, o0, o0 + thick, low, y - 12.0f, 0.9f);
            slab(s0, s0 + thick, o0 + thick, o1, low, y);
            slab(s1 - thick, s1, o0 + thick, o1, low, y);
            // What one sits on in it.
            const auto in = [&](float s, float o) { Vec p = place(s, o); p.y = y - basin_deep(k); return p; };
            if (k > 0) floor(in(s0, o0), in(s1, o0), in(s1, o1), in(s0, o1));
            // Rough stones on its corners.
            const int seed = static_cast<int>(q.s) + k * 23;
            for (const float e : {-1.0f, 1.0f}) {
                Vec p = place(q.s + e * (q.half - 16.0f), o0 + 14.0f);
                p.y = y - 6.0f;
                rock(p, 25.0f + 9.0f * hash(seed + static_cast<int>(e)), 30.0f + 22.0f * hash(seed + 5 + static_cast<int>(e)), seed + static_cast<int>(e) * 3, (k + (e > 0.0f ? 1 : 0)) % 3 == 0);
            }
        }
        // To sit on along the lowest one's front: the feet in warm water.
        const Spot p = spot(q.s, kTierFront[0] + 8.0f, 0);
        for (const float e : {-1.0f, 1.0f}) m_.box(kWood, Vec{p.o.x, tier_rim(q, 0) + 3.0f, p.o.z} + p.x * (e * 57.0f), p.x * 27.0f, kUp * 3.0f, p.z * 15.0f, kPlanks, 1.0f);
        // Where it comes out of the hill: a trunk through the terrace's wall, among rocks.
        Vec from = place(q.s, kTierFront[kTiers] + 70.0f), to = place(q.s, kTierFront[kTiers] - 26.0f);
        from.y = tier_rim(q, kTiers - 1) + 46.0f;
        to.y = from.y - 12.0f;
        m_.log(from, to, 13, 1.0f);
        for (int k = 0; k < 4; ++k) {
            Vec r = place(q.s - 72.0f + 48.0f * static_cast<float>(k), brink(q.s) + 26.0f);
            r.y = on_ground(r);
            rock(r, 30.0f + 14.0f * hash(k + 910), 52.0f + 34.0f * hash(k + 920), 930 + k * 7 + static_cast<int>(q.s), k % 2 == 0);
        }
        // Not to be climbed.
        const Vec c[4] = {place(s0, kTierFront[0] - 4.0f), place(s1, kTierFront[0] - 4.0f), place(s1, brink(s1)), place(s0, brink(s0))};
        for (std::size_t k = 0; k < 4u; ++k) wall(c[k], c[(k + 1u) % 4u]);
    }
    void stream() {
        // Stones along both sides, but not on the road or where one crosses.
        const auto open = [](float s, float o) {
            if (std::fabs(o) < kPathHalf + 8.0f) return true;
            return o < 0.0f && (std::fabs(s - kYardAt) < 95.0f || (std::fabs(s - kHeadAt) < 100.0f && o > -260.0f));
        };
        for (int k = 0; k < 2; ++k) {
            const std::vector<Vec> line = stream_line(k);
            int n = 0;
            for (std::size_t j = 0; j + 1u < line.size(); ++j) {
                const Vec a = line[j], d = line[j + 1u] - a;
                const float run = std::max(1.0f, std::hypot(d.x, d.z));
                for (const float side : {-1.0f, 1.0f})
                    for (const float t : {0.2f, 0.7f}) {
                        const int seed = 1300 + k * 400 + n++;
                        const float out = side * (kStreamHalf + 7.0f + 7.0f * hash(seed)), s = a.x + d.x * t - d.z / run * out, o = a.z + d.z * t + d.x / run * out;
                        if (open(s, o) || o > kTierFront[0] - 26.0f || on_steps(place(s, o), 20.0f)) continue;
                        Vec p = place(s, o);
                        p.y = on_ground(p);
                        rock(p, 13.0f + 9.0f * hash(seed + 9), 15.0f + 13.0f * hash(seed + 11), seed, seed % 9 == 0);
                    }
            }
            // The road over it.
            for (float e = -52.0f; e <= 52.1f; e += 17.3f) {
                const Spot p = spot(kCascades[k].s + e, 0, 0);
                m_.box(kWood, p.at(0, 9, 0), p.x * 7.9f, kUp * 4.0f, p.z * (kPathHalf + 14.0f + 6.0f * hash(static_cast<int>(e) + 60)), kPlanks, 0.85f + 0.13f * hash(static_cast<int>(e) + 90));
            }
        }
        for (float o = kStreamOff - 44.0f; o <= kStreamOff + 44.1f; o += 17.6f) {   // and the way to the yard
            const Spot p = spot(kYardAt, o, 0);
            m_.box(kWood, p.at(0, 9, 0), p.x * (84.0f + 6.0f * hash(static_cast<int>(-o))), kUp * 4.0f, p.z * 7.9f, kPlanks, 0.85f + 0.13f * hash(static_cast<int>(-o) + 9));
        }
    }
    void seat_with_parasol(const Spot &p) {
        m_.box(kWood, p.at(0, 30, 0), p.x * 88.0f, kUp * 4.0f, p.z * 34.0f, kPlanks, 0.9f);
        for (const float x : {-70.0f, 70.0f}) m_.box(kWood, p.at(x, 12, 0), p.x * 6.0f, kUp * 15.0f, p.z * 28.0f, kBark, 0.8f);
        const Tint red{0.24f, 0.52f, -0.02f};
        tinted(p.at(-84, 38, 35.5f), p.at(84, 38, 35.5f), p.at(84, 38, -35.5f), p.at(-84, 38, -35.5f), red);
        for (const float z : {-35.5f, 35.5f}) tinted(p.at(-84, 14, z), p.at(84, 14, z), p.at(84, 38, z), p.at(-84, 38, z), red, 0.8f);
        const Vec foot_at = p.at(118, 0, -30), tip = foot_at + kUp * 232.0f;
        m_.log(foot_at - kUp * 12.0f, tip, 5, 0.8f);
        constexpr int ribs = 12;
        for (int k = 0; k < ribs; ++k) {
            const auto rib = [&](int i) { const float t = 6.2831853f * static_cast<float>(i) / ribs; return tip - kUp * 42.0f + Vec{std::cos(t) * 112.0f, 0, std::sin(t) * 112.0f}; };
            const float l = 0.86f + 0.14f * static_cast<float>(k % 2);
            tinted(rib(k), rib(k + 1), tip, tip, red, l);
        }
        block(p.o, p.x * 92.0f, p.z * 38.0f, 120);
        block(foot_at, Vec{9, 0, 0}, Vec{0, 0, 9}, 230);
    }
    // The great steps themselves: landings, terraces, flights, pools, and what holds them.
    static Corner paved(const Vec &p, float l) { const auto [u, v] = on_way(p); return {p, u / 260.0f + 1.0f, v / 260.0f + 3.0f, l}; }
    static Corner gravel(const Vec &p, float l) { const auto [u, v] = on_way(p); return {p, u / 260.0f, v / 260.0f, 0.74f * l, 0.05f, 0.0f}; }
    void great_steps() {
        const auto stone_floor = [&](float u0, float u1, float v0, float v1, float y, int seed) {
            const int n = std::max(1, static_cast<int>(std::lround((u1 - u0) / 90.0f))), m = std::max(1, static_cast<int>(std::lround((v1 - v0) / 90.0f)));
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < m; ++j) {
                    const auto at = [&](int a, int b) { return way(std::lerp(u0, u1, static_cast<float>(a) / static_cast<float>(n)), std::lerp(v0, v1, static_cast<float>(b) / static_cast<float>(m)), y); };
                    const float l = 0.86f + 0.12f * hash(seed + i * 7 + j * 31);
                    m_.quad(kStone, paved(at(i, j), l), paved(at(i + 1, j), l), paved(at(i + 1, j + 1), l), paved(at(i, j + 1), l));
                }
            floor(way(u0, v0, y), way(u1, v0, y), way(u1, v1, y), way(u0, v1, y));
        };
        const auto face = [&](float ua, float va, float ub, float vb, float y, float low, float l) {   // a stone side under an edge
            const int n = std::max(1, static_cast<int>(std::lround(std::hypot(ub - ua, vb - va) / 180.0f)));
            // The stones as big as the paving's, and on from piece to piece.
            const float v = (y - low) / 260.0f, start = (ua + va) / 260.0f, run = (ub + vb - ua - va) / 260.0f;
            for (int k = 0; k < n; ++k) {
                const float a = static_cast<float>(k) / static_cast<float>(n), b = static_cast<float>(k + 1) / static_cast<float>(n), t0 = start + run * a, t1 = start + run * b;
                const auto at = [&](float t, float h) { return way(std::lerp(ua, ub, t), std::lerp(va, vb, t), h); };
                m_.quad(kStone, {at(a, low), t0, v + 0.02f, l * 0.85f}, {at(b, low), t1, v + 0.02f, l * 0.85f}, {at(b, y), t1, 0.02f, l}, {at(a, y), t0, 0.02f, l});
            }
        };
        const auto rail_on = [&](const Vec &a, const Vec &b) {
            const int n = std::max(1, static_cast<int>(std::lround(std::hypot(b.x - a.x, b.z - a.z) / 145.0f)));
            for (int k = 0; k <= n; ++k) m_.box(kWood, a + (b - a) * (static_cast<float>(k) / static_cast<float>(n)) + kUp * 34.0f, Vec{6, 0, 0}, kUp * 42.0f, Vec{0, 0, 6}, kBark, 0.9f);
            for (const float y : {36.0f, 68.0f}) m_.log(a + kUp * y, b + kUp * y, 5, 0.95f);
            wall(a, b, -150.0f, 260.0f);
        };
        const auto lamp = [&](float u, float v, float y, float to) {   // a lantern on a post
            const Vec foot_at = way(u, v, y);
            m_.log(foot_at - kUp * 10.0f, foot_at + kUp * 168.0f, 6, 0.9f);
            m_.log(foot_at + kUp * 160.0f, foot_at + kUp * 160.0f + kAlongWay * to, 4, 0.9f);
            lantern(foot_at + kUp * 132.0f + kAlongWay * (to * 0.93f));
        };
        for (int k = 0; k < kGreat; ++k) {
            const float u = kTierLong * static_cast<float>(k), y = great_level(k), next = great_level(k + 1), end = u + kLanding, last = u + kTierLong, low = next - 70.0f;
            stone_floor(u, end, -kWayHalf, kWayHalf, y, k * 100);
            stone_floor(u, end, kPadOut, -kWayHalf, y, k * 100 + 50);
            steps(way(last, -kWayHalf, next), way(last, kWayHalf, next), way(end, kWayHalf, y), way(end, -kWayHalf, y), 9);
            // The stall's side: its wall and its rail.
            face(end, kPadOut, end, -kWayHalf, y, low, 0.8f);
            face(u, kPadOut, end, kPadOut, y, low, 0.92f);
            if (k > 0) face(u, kPadOut, u, -kWayHalf, y, low, 0.75f);
            rail_on(way(end - 6.0f, kPadOut + 6.0f, y), way(end - 6.0f, -kWayHalf - 6.0f, y));
            rail_on(way(u + 6.0f, kPadOut + 6.0f, y), way(end - 6.0f, kPadOut + 6.0f, y));
            if (k > 0) rail_on(way(u + 6.0f, kPadOut + 6.0f, y), way(u + 6.0f, -kWayHalf - 6.0f, y));
            // The flight's two sides: a rail down with it, and the terrace's along it.
            const float side = (last - end) / 260.0f, deep = (y - low) / 260.0f;
            m_.quad(kStone, {way(end, -kWayHalf, low), 0.1f, 0.02f + deep, 0.7f}, {way(last, -kWayHalf, low), 0.1f + side, 0.02f + deep, 0.7f}, {way(last, -kWayHalf, next + 7.0f), 0.1f + side, 0.02f + (y - next) / 260.0f, 0.88f}, {way(end, -kWayHalf, y + 7.0f), 0.1f, 0.02f, 0.88f});
            rail_on(way(end, -kWayHalf, y), way(last, -kWayHalf, next));
            face(end, kWayHalf, last, kWayHalf, y, low, 0.85f);
            rail_on(way(end, kWayHalf + 6.0f, y), way(last - 6.0f, kWayHalf + 6.0f, y));
            // The terrace: its down side, its outer one, and the first one's upper.
            face(last, kWayHalf, last, kTerraceOut, y, low, 0.88f);
            face(u, kTerraceOut, last, kTerraceOut, y, low, 0.95f);
            rail_on(way(last - 6.0f, kWayHalf + 6.0f, y), way(last - 6.0f, kTerraceOut - 6.0f, y));
            rail_on(way(u + 6.0f, kTerraceOut - 6.0f, y), way(last - 6.0f, kTerraceOut - 6.0f, y));
            if (k == 0) {
                face(u, kWayHalf, u, kTerraceOut, y, low, 0.85f);
            }
            terrace(k, y);
            lamp(end - 22.0f, kWayHalf + 24.0f, y, -30.0f);
            lamp(end - 24.0f, -kWayHalf - 26.0f, y, -30.0f);
            lamp(last - 34.0f, kTerraceOut - 40.0f, y, -30.0f);
            lamp(u + 40.0f, kTerraceOut - 40.0f, y, 30.0f);
            great_pool(k, y);
            // The water's way: into this pool, and out of it over the edge.
            const float rim_u = kGreatHalfU * 1.0f;
            if (k == 0) runnel(0.0f, kGreatU - 0.86f * rim_u, kStreamIn, y);
            else runnel(u, u + kGreatU - rim_u, kGreatV, y);
            runnel(u + kGreatU + rim_u, last, kGreatV, y);
            // A bench by the stall, to eat what one bought, and a table by it.
            const Spot b = way_bench(k);
            m_.box(kWood, b.at(0, 30, 0), b.x * 80.0f, kUp * 4.0f, b.z * 22.0f, kPlanks, 1.0f);
            for (const float x : {-62.0f, 62.0f}) m_.box(kWood, b.at(x, 12, 0), b.x * 6.0f, kUp * 15.0f, b.z * 18.0f, kBark, 0.8f);
            block(b.o, b.x * 84.0f, b.z * 24.0f, 120);
        }
        // Where the last of it soaks away, among rocks.
        for (int k = 0; k < 9; ++k) {
            const float t = 6.2831853f * static_cast<float>(k) / 9.0f;
            Vec p = way(kTierLong * kGreat + 62.0f + 78.0f * std::cos(t), kGreatV + 92.0f * std::sin(t), 0);
            if (std::cos(t) < -0.6f) continue;
            p.y = on_ground(p);
            rock(p, 26.0f + 14.0f * hash(k + 5200), 26.0f + 26.0f * hash(k + 5210), 5220 + k, k % 4 == 1);
        }
    }
    // Two low rows of stone the water runs between.
    void runnel(float u0, float u1, float v, float y) {
        for (const float e : {-1.0f, 1.0f}) {
            const int n = std::max(1, static_cast<int>(std::lround((u1 - u0) / 40.0f)));
            for (int k = 0; k < n; ++k) {
                const float a = std::lerp(u0, u1, (static_cast<float>(k) + 0.5f) / static_cast<float>(n));
                m_.box(kStone, way(a, v + e * (kRunnelHalf + 8.0f), y + 1.0f), kAlongWay * ((u1 - u0) / static_cast<float>(n) * 0.47f), kUp * (8.0f + 3.0f * hash(k + static_cast<int>(u0))), kOpenWay * 9.0f, {0.1f * static_cast<float>(k % 5), 0.1f, 0.2f, 0.15f}, 0.9f);
            }
        }
    }
    static Spot way_bench(int tier) { return {way(kTierLong * static_cast<float>(tier) + kLanding - 45.0f, -330.0f, great_level(tier)), kOpenWay * -1.0f, kAlongWay * -1.0f}; }
    // The ground round a pool, out to the terrace's edges: stone by the water, gravel past it.
    void terrace(int k, float y) {
        const float u0 = kTierLong * static_cast<float>(k), u1 = u0 + kTierLong, cu = u0 + kGreatU;
        std::vector<float> turns;
        for (int j = 0; j < 36; ++j) turns.push_back(6.2831853f * static_cast<float>(j) / 36.0f);
        for (const float u : {u0, u1}) for (const float v : {kWayHalf, kTerraceOut}) {
            const float t = std::atan2((v - kGreatV) / kGreatHalfV, (u - cu) / kGreatHalfU);
            turns.push_back(t < 0.0f ? t + 6.2831853f : t);
        }
        std::sort(turns.begin(), turns.end());
        const auto edge = [&](float t) {   // straight out from the middle to the side
            const float a = kGreatHalfU * std::cos(t), b = kGreatHalfV * std::sin(t);
            const float ra = std::fabs(a) < 1e-3f ? 1e9f : ((a > 0.0f ? u1 : u0) - cu) / a, rb = std::fabs(b) < 1e-3f ? 1e9f : ((b > 0.0f ? kTerraceOut : kWayHalf) - kGreatV) / b, r = std::min(ra, rb);
            return way(cu + a * r, kGreatV + b * r, y);
        };
        for (std::size_t j = 0; j < turns.size(); ++j) {
            const float t0 = turns[j], t1 = turns[(j + 1u) % turns.size()];
            const Vec a = great_edge(k, t0, 1.0f, y), b = great_edge(k, t1, 1.0f, y), d = edge(t0), c = edge(t1);
            const Vec e = a + (d - a) * 0.42f, f = b + (c - b) * 0.42f;
            const float l = 0.88f + 0.08f * hash(static_cast<int>(j) + k * 61);
            m_.quad(kStone, paved(a, l), paved(b, l), paved(f, l), paved(e, l));
            m_.quad(kDirt, gravel(e, l), gravel(f, l), gravel(c, l), gravel(d, l));
            floor(a, b, c, d);
        }
    }
    void great_pool(int k, float y) {
        constexpr int n = 36;
        const auto t_of = [](int j) { return 6.2831853f * static_cast<float>(j % n) / n; };
        const float mid_u = kTierLong * static_cast<float>(k) + kGreatU, in_v = k == 0 ? kStreamIn : kGreatV;
        // Where one steps in, from the landing; where the water comes in, and where it goes out.
        const auto way_in = [&](const Vec &p) { const auto [u, v] = on_way(p); return v < kGreatV - 0.8f * kGreatHalfV && std::fabs(u - mid_u + 12.0f) < 92.0f; };
        const auto wet = [&](const Vec &p) { const auto [u, v] = on_way(p); return std::fabs(v - (u < mid_u ? in_v : kGreatV)) < 66.0f && std::fabs(u - mid_u) > 0.6f * kGreatHalfU; };
        for (int j = 0; j < n; ++j) {
            const float t0 = t_of(j), t1 = 6.2831853f * static_cast<float>(j + 1) / n;
            const Vec a = great_edge(k, t0, 1.0f, y), b = great_edge(k, t1, 1.0f, y), m = (a + b) * 0.5f;
            const float top = wet(m) ? y + 0.6f : y + 7.0f;
            const auto e = [&](float t, float out, float h) { return great_edge(k, t, out, h); };
            const float u0 = 0.4f * static_cast<float>(j), u1 = u0 + 0.22f, l = 0.74f + 0.2f * std::max(0.0f, std::sin(t0) * 0.7f + std::cos(t0) * 0.4f);
            m_.quad(kStone, {e(t0, 1.07f, y - 2.0f), u0, 0.06f, l * 0.8f}, {e(t1, 1.07f, y - 2.0f), u1, 0.06f, l * 0.8f}, {e(t1, 1.07f, top), u1, 0.02f, l}, {e(t0, 1.07f, top), u0, 0.02f, l});
            m_.quad(kStone, {e(t0, 1.07f, top), u0, 0.12f, 0.98f}, {e(t1, 1.07f, top), u1, 0.12f, 0.98f}, {e(t1, 0.94f, top), u1, 0.02f, 0.95f}, {e(t0, 0.94f, top), u0, 0.02f, 0.95f});
            m_.quad(kStone, {e(t0, 0.94f, top), u0, 0.02f, 0.7f}, {e(t1, 0.94f, top), u1, 0.02f, 0.7f}, {e(t1, 0.94f, y - 60.0f), u1, 0.2f, 0.5f}, {e(t0, 0.94f, y - 60.0f), u0, 0.2f, 0.5f});
            floor(e(t0, 1.0f, y), e(t1, 1.0f, y), e(t1, 0.7f, y - kGreatDeep), e(t0, 0.7f, y - kGreatDeep));
            if (!way_in(m)) wall(a, b, -120.0f, 260.0f);
            for (const auto &[ra, rb, ya, yb] : {std::array{0.96f, 0.7f, y - 40.0f, y - kGreatDeep + 12.0f}, std::array{0.7f, 0.0f, y - kGreatDeep + 12.0f, y - kGreatDeep + 12.0f}}) {
                const auto bed = [&](float t, float r, float h) { const Vec p = e(t, r, h); return Corner{p, p.x / 260.0f, p.z / 260.0f, 0.62f, 0.02f, 0.0f}; };
                m_.quad(kStone, bed(t0, ra, ya), bed(t1, ra, ya), bed(t1, rb, yb), bed(t0, rb, yb));
            }
            if (j * 2 < n) floor(e(t0, 0.7f, y - kGreatDeep), e(t1, 0.7f, y - kGreatDeep), e(t_of(n - j - 1), 0.7f, y - kGreatDeep), e(t_of(n - j), 0.7f, y - kGreatDeep));
            if (way_in(m) || wet(m)) continue;
            const int seed = 4000 + k * 97 + j * 13;
            if (hash(seed + 1) < 0.3f) continue;
            const float big = hash(seed);
            rock((e(t0, 1.0f, y) + e(t1, 1.0f, y)) * 0.5f, 24.0f + 17.0f * big, 22.0f + 38.0f * big * big, seed, j % 7 == 3);
        }
    }
    // A stall: a counter with wares under a striped cloth.
    void stall(const Stall &q) { stall(spot(q.s, q.off, q.turn), q.kind, q.other); }
    void stall(const Spot &p, int kind, bool other = false) {
        const Tint cloths[] = {{0.26f, 0.42f, -0.02f}, {0.28f, -0.06f, 0.2f}, {0.62f, 0.2f, -0.32f}, {0.42f, -0.16f, -0.12f}, {0.5f, 0.0f, 0.3f}, {0.2f, 0.26f, 0.14f}}, white{0.9f, 0.02f, -0.08f}, &colour = cloths[other ? 5 : kind];
        for (const float x : {-1.0f, 1.0f}) {
            m_.log(p.at(x * 98, -15, 46), p.at(x * 98, 222, 46), 7, 0.95f);
            m_.log(p.at(x * 98, -15, -86), p.at(x * 98, 262, -86), 7, 0.85f);
            m_.log(p.at(x * 98, 264, -90), p.at(x * 98, 200, 92), 5, 0.9f);
        }
        constexpr int stripes = 9;
        for (int k = 0; k < stripes; ++k) {
            const float x0 = -109.0f + 218.0f * static_cast<float>(k) / stripes, x1 = x0 + 218.0f / stripes;
            const Tint &t = k % 2 == 0 ? colour : white;
            tinted(p.at(x0, 214, 98), p.at(x1, 214, 98), p.at(x1, 284, -98), p.at(x0, 284, -98), t, 0.94f);
            tinted(p.at(x0, 194, 99), p.at(x1, 194, 99), p.at(x1, 214, 98), p.at(x0, 214, 98), t, 0.86f);
        }
        m_.box(kWood, p.at(0, 38, 12), p.x * 96.0f, kUp * 38.0f, p.z * 30.0f, kPlanks, 0.92f);
        m_.box(kWood, p.at(0, 78, 12), p.x * 100.0f, kUp * 4.0f, p.z * 38.0f, kPlanks, 1.0f);
        m_.face(kWood, p.at(-98, 20, -88), p.at(98, 20, -88), p.at(98, 170, -88), p.at(-98, 170, -88), kPlanks, 0.6f, 0.75f);
        if (kind == 4) {   // cold milk, for after the bath
            const Tint lids[] = {{0.3f, 0.5f, -0.05f}, {0.35f, -0.1f, 0.4f}, {0.85f, 0.1f, -0.5f}};
            for (int k = 0; k < 18; ++k) {
                const Vec o = p.at(-80.0f + 20.0f * static_cast<float>(k % 9), k < 9 ? 82.0f : 94.0f, k < 9 ? 32.0f : 6.0f);
                for (const auto &[a, b] : {std::pair{p.z, p.x}, std::pair{p.x, p.z * -1.0f}, std::pair{p.x * -1.0f, p.z}}) {
                    tinted(o + a * 6.0f - b * 6.0f, o + a * 6.0f + b * 6.0f, o + a * 6.0f + b * 6.0f + kUp * 17.0f, o + a * 6.0f - b * 6.0f + kUp * 17.0f, white, 0.95f);
                    tinted(o + a * 6.0f - b * 6.0f + kUp * 17.0f, o + a * 6.0f + b * 6.0f + kUp * 17.0f, o + a * 3.5f + b * 3.5f + kUp * 25.0f, o + a * 3.5f - b * 3.5f + kUp * 25.0f, lids[(k / 3) % 3], 0.95f);
                }
                tinted(o - p.x * 3.5f + p.z * 3.5f + kUp * 25.0f, o + p.x * 3.5f + p.z * 3.5f + kUp * 25.0f, o + p.x * 3.5f - p.z * 3.5f + kUp * 25.0f, o - p.x * 3.5f - p.z * 3.5f + kUp * 25.0f, lids[(k / 3) % 3]);
            }
            m_.box(kWood, p.at(0, 88, 6), p.x * 92.0f, kUp * 6.0f, p.z * 12.0f, kPlanks, 0.9f);
            bath_mark(p.at(0, 206, 103), p.x, 13);
        } else if (kind == 3) {   // hot spring eggs, in baskets, at a price
            const Tint shell{0.92f, 0.03f, -0.12f}, brown{0.72f, 0.12f, -0.16f};
            for (int k = 0; k < 4; ++k) {
                const float x = -72.0f + 48.0f * static_cast<float>(k);
                m_.box(kWood, p.at(x, 88, 14), p.x * 21.0f, kUp * 7.0f, p.z * 24.0f, kPlanks, 0.75f);
                for (int e = 0; e < 11; ++e) {
                    const Vec o = p.at(x - 13.0f + 13.0f * static_cast<float>(e % 3) + (e > 8 ? 6.0f : 0.0f), e > 8 ? 104.0f : 96.0f, 30.0f - 16.0f * static_cast<float>(e > 8 ? e - 8 : e / 3));
                    const Tint &t = k % 2 == 0 ? shell : brown;
                    for (int j = 0; j < 5; ++j) {
                        const auto ring = [&](int i) { const float w = 6.2831853f * static_cast<float>(i) / 5.0f; return o + Vec{std::cos(w) * 6.2f, 0, std::sin(w) * 6.2f}; };
                        tinted(ring(j), ring(j + 1), o + kUp * 10.0f, o + kUp * 10.0f, t, 0.88f + 0.12f * static_cast<float>(j % 2));
                    }
                }
            }
            bath_mark(p.at(0, 206, 103), p.x, 13);
        } else if (kind != 1) {   // trays of food, tipped towards who buys
            const Rect wares[] = {kOranges, kApples, kCabbages, kPeppers};
            for (int k = 0; k < 4; ++k) {
                const float x = -72.0f + 48.0f * static_cast<float>(k), y0 = 90.0f, y1 = 112.0f;
                m_.face(kGoods, p.at(x - 21, y0, 42), p.at(x + 21, y0, 42), p.at(x + 21, y1, -12), p.at(x - 21, y1, -12), wares[(k + kind) % 4], 1.0f, 0.95f);
                m_.box(kWood, p.at(x, 84, 15), p.x * 23.0f, kUp * 6.0f, p.z * 30.0f, kPlanks, 0.8f);
                m_.face(kWood, p.at(x - 23, 84, -14), p.at(x + 23, 84, -14), p.at(x + 23, 116, -14), p.at(x - 23, 116, -14), kPlanks, 0.6f, 0.8f);
                for (const float e : {-23.0f, 23.0f}) m_.quad(kWood, {p.at(x + e, 84, 45), 0.55f, 0.1f, 0.8f}, {p.at(x + e, 84, -14), 0.7f, 0.1f, 0.8f}, {p.at(x + e, 116, -14), 0.7f, 0.02f, 0.9f}, {p.at(x + e, 94, 45), 0.55f, 0.05f, 0.9f});
            }
        } else {   // keepsakes: small cloths, and little figures in rows
            const Tint paints[] = {{0.25f, 0.55f, -0.05f}, {0.85f, 0.1f, -0.5f}, {0.3f, -0.1f, 0.4f}, {0.42f, -0.18f, -0.12f}, {0.95f, 0.0f, 0.0f}};
            if (other)   // three piles of folded cloth, and the figures behind
                for (int k = 0; k < 9; ++k) {
                    const Vec o = p.at(-60.0f + 60.0f * static_cast<float>(k / 3), 82.0f + 7.0f * static_cast<float>(k % 3), 32.0f), x = p.x * (23.0f - static_cast<float>(k % 3)), z = p.z * 14.0f;
                    const Tint &t = paints[(k * 2 + k / 3) % 5];
                    tinted(o - x + z + kUp * 7.0f, o + x + z + kUp * 7.0f, o + x - z + kUp * 7.0f, o - x - z + kUp * 7.0f, t);
                    for (const auto &[a, b] : {std::pair{z, x}, std::pair{x, z * -1.0f}, std::pair{x * -1.0f, z}}) tinted(o + a - b, o + a + b, o + a + b + kUp * 7.0f, o + a - b + kUp * 7.0f, t, 0.72f);
                }
            for (int k = other ? 7 : 0; k < 14; ++k) {
                const float x = -78.0f + 26.0f * static_cast<float>(k % 7), z = k < 7 ? 30.0f : 2.0f, y = k < 7 ? 82.0f : 92.0f;
                const Tint &t = paints[(k * 3 + k / 7) % 5];
                const Vec o = p.at(x, y, z);
                for (const auto &[a, b] : {std::pair{p.z, p.x}, std::pair{p.x, p.z * -1.0f}, std::pair{p.x * -1.0f, p.z}}) {   // a body and a head
                    tinted(o + a * 8.0f - b * 8.0f, o + a * 8.0f + b * 8.0f, o + a * 6.0f + b * 6.0f + kUp * 15.0f, o + a * 6.0f - b * 6.0f + kUp * 15.0f, t, 0.8f);
                    tinted(o + a * 7.0f - b * 7.0f + kUp * 15.0f, o + a * 7.0f + b * 7.0f + kUp * 15.0f, o + a * 6.0f + b * 6.0f + kUp * 27.0f, o + a * 6.0f - b * 6.0f + kUp * 27.0f, white, 0.85f);
                }
                tinted(o - p.x * 6.0f + p.z * 6.0f + kUp * 27.0f, o + p.x * 6.0f + p.z * 6.0f + kUp * 27.0f, o + p.x * 6.0f - p.z * 6.0f + kUp * 27.0f, o - p.x * 6.0f - p.z * 6.0f + kUp * 27.0f, white);
            }
            m_.box(kWood, p.at(0, 86, 2), p.x * 90.0f, kUp * 6.0f, p.z * 12.0f, kPlanks, 0.9f);
            for (int k = 0; k < 5; ++k) {   // hung along the back
                const float x = -72.0f + 36.0f * static_cast<float>(k);
                tinted(p.at(x - 15, 112, -84), p.at(x + 15, 112, -84), p.at(x + 15, 164, -84), p.at(x - 15, 164, -84), paints[(k * 2 + 1) % 5], 0.85f);
            }
        }
        m_.box(kWood, p.at(44, 31, -55), p.x * 21.0f, kUp * 3.5f, p.z * 19.0f, kPlanks, 1.0f);   // the keeper's stool
        for (const float a : {-15.0f, 15.0f}) for (const float b : {-13.0f, 13.0f}) m_.box(kWood, p.at(44 + a, 13, -55 + b), p.x * 3.0f, kUp * 16.0f, p.z * 3.0f, kBark, 0.8f);
        lantern(p.at(-88, 176, 100));
        lantern(p.at(88, 176, 100));
        block(p.at(0, 0, -20), p.x * 108.0f, p.z * 74.0f, 280);
    }
    // The smithy: a roof on posts, open to the lane, with the forge under its
    // chimney at the back, the anvil where the smith stands, and work on the wall.
    void smithy() {
        const Spot p = spot(kSmithyAt, kSmithyOff, 0.0f);
        constexpr float L = kSmithyLong, W = kSmithyWide, eaves = 238.0f, ridge = 410.0f, wide = W + 62.0f;
        const Tint steel{0.62f, -0.02f, 0.05f}, iron{0.25f, 0.0f, 0.04f}, dark{0.13f, 0.02f, 0.0f}, ember{0.55f, 0.4f, -0.5f}, hot{0.72f, 0.28f, -0.55f}, cloth{0.24f, -0.06f, 0.18f}, white{0.95f, 0.0f, -0.04f};
        const auto solid = [&](const Vec &c, const Vec &x, const Vec &y, const Vec &z, const Tint &t) {
            for (const auto &[a, b, l] : {std::tuple{x, z, 0.8f}, std::tuple{x * -1.0f, z * -1.0f, 0.7f}, std::tuple{z, x * -1.0f, 0.9f}, std::tuple{z * -1.0f, x, 0.7f}})
                tinted(c + a - b - y, c + a + b - y, c + a + b + y, c + a - b + y, t, l);
            tinted(c + y - x - z, c + y + x - z, c + y + x + z, c + y - x + z, t);
        };
        m_.box(kStone, p.at(0, -16, 0), p.x * (L + 14.0f), kUp * 30.0f, p.z * (W + 14.0f), {0, 0, 4, 0.5f}, 0.9f);
        for (const float a : {-1.0f, 1.0f}) {
            for (const float b : {-1.0f, 1.0f}) m_.box(kWood, p.at(a * L, eaves * 0.5f, b * W), p.x * 11.0f, kUp * (eaves * 0.5f), p.z * 11.0f, kBark, 0.95f);
            m_.box(kWood, p.at(0, eaves - 6.0f, a * W), p.x * (L + 20.0f), kUp * 10.0f, p.z * 9.0f, kBark, 0.85f);
            m_.box(kWood, p.at(a * L, eaves - 6.0f, 0), p.x * 9.0f, kUp * 10.0f, p.z * W, kBark, 0.8f);
        }
        // Boards at the back and the west end, low ones at the east; and the gables.
        for (const float out : {-2.0f, 2.0f}) {
            m_.face(kWood, p.at(-L, 0, -W + out), p.at(L, 0, -W + out), p.at(L, eaves, -W + out), p.at(-L, eaves, -W + out), kPlanks, 0.6f, 0.75f);
            m_.face(kWood, p.at(-L + out, 0, -W), p.at(-L + out, 0, W), p.at(-L + out, eaves, W), p.at(-L + out, eaves, -W), kPlanks, 0.6f, 0.8f);
            m_.face(kWood, p.at(L + out, 0, -W), p.at(L + out, 0, W), p.at(L + out, 84, W), p.at(L + out, 84, -W), kPlanks, 0.65f, 0.85f);
        }
        m_.box(kWood, p.at(L, 88, 0), p.x * 8.0f, kUp * 5.0f, p.z * W, kBark, 0.95f);
        for (const float e : {-1.0f, 1.0f}) {
            constexpr int n = 10;
            const auto under = [&](float z) { return std::max(eaves, eaves + (ridge - eaves) * curve(z / wide) - 6.0f); };
            for (int k = 0; k < n; ++k) {
                const float z0 = std::lerp(-W, W, static_cast<float>(k) / n), z1 = std::lerp(-W, W, static_cast<float>(k + 1) / n);
                const auto corner = [&](float z, float y) { return Corner{p.at(e * L, y, z), std::lerp(kPlanks.u0, kPlanks.u1, (z + W) / (2.0f * W)), kPlanks.v1 - (y - eaves) / 600.0f, 0.62f}; };
                m_.quad(kWood, corner(z0, eaves - 2.0f), corner(z1, eaves - 2.0f), corner(z1, under(z1)), corner(z0, under(z0)));
            }
            m_.box(kWood, p.at(e * (L + 4.0f), (eaves + ridge) * 0.5f - 10.0f, 0), p.x * 8.0f, kUp * ((ridge - eaves) * 0.5f - 10.0f), p.z * 9.0f, kBark, 0.8f);
        }
        roof(p, L + 55.0f, wide, eaves, ridge, 35.0f);

        // The forge: a stone hearth, embers, a hood, and the chimney through the roof.
        constexpr Rect stones{0, 0, 1.2f, 0.6f};
        const Vec f = p.at(kForgeX, 0, kForgeZ);
        m_.box(kStone, f + kUp * 33.0f, p.x * 50.0f, kUp * 33.0f, p.z * 50.0f, stones, 0.85f);
        for (const float e : {-1.0f, 1.0f}) m_.box(kStone, f + p.x * (e * 43.0f) + kUp * 84.0f, p.x * 8.0f, kUp * 20.0f, p.z * 48.0f, stones, 0.8f);
        tinted(f + p.x * -36.0f + p.z * -46.0f + kUp * 66.0f, f + p.x * 36.0f + p.z * -46.0f + kUp * 66.0f, f + p.x * 36.0f + p.z * -46.0f + kUp * 132.0f, f + p.x * -36.0f + p.z * -46.0f + kUp * 132.0f, {0.3f, 0.26f, -0.24f});
        tinted(f + p.x * -36.0f + p.z * -46.0f + kUp * 67.0f, f + p.x * 36.0f + p.z * -46.0f + kUp * 67.0f, f + p.x * 36.0f + p.z * 44.0f + kUp * 67.0f, f + p.x * -36.0f + p.z * 44.0f + kUp * 67.0f, {0.34f, 0.34f, -0.32f});
        for (int k = 0; k < 24; ++k) {   // coals, the hot ones in the middle
            const float x = -28.0f + 11.0f * static_cast<float>(k % 6) + 5.0f * hash(k + 11), z = -34.0f + 19.0f * static_cast<float>(k / 6) + 6.0f * hash(k + 47), r = 7.0f + 3.0f * hash(k + 5);
            const Vec o = f + p.x * x + p.z * z + kUp * 66.0f;
            const Tint &t = std::hypot(x, z) > 32.0f ? dark : hash(k + 80) > 0.45f ? hot : ember;
            for (int j = 0; j < 4; ++j) {
                const auto ring = [&](int i) { const float w = 1.5708f * static_cast<float>(i) + hash(k); return o + Vec{std::cos(w) * r, 0, std::sin(w) * r}; };
                tinted(ring(j), ring(j + 1), o + kUp * (r * 1.2f), o + kUp * (r * 1.2f), t, 0.8f);
            }
        }
        const auto ring = [&](float half_x, float half_z, float y, int k) {
            const float x = k == 0 || k == 3 ? -half_x : half_x, z = k < 2 ? half_z : -half_z;
            return f + p.x * x + p.z * z + kUp * y;
        };
        for (int k = 0; k < 4; ++k)
            m_.face(kStone, ring(54, 52, 134, k), ring(54, 52, 134, (k + 1) % 4), ring(27, 25, 212, (k + 1) % 4), ring(27, 25, 212, k), stones, k == 0 ? 0.9f : 0.7f, 0.75f);
        m_.box(kStone, f + kUp * 134.0f, p.x * 56.0f, kUp * 5.0f, p.z * 54.0f, stones, 0.95f);
        m_.box(kStone, f + kUp * ((212.0f + kChimneyHigh) * 0.5f), p.x * 27.0f, kUp * ((kChimneyHigh - 212.0f) * 0.5f), p.z * 25.0f, {0, 0, 2.4f, 0.4f}, 0.9f);
        m_.box(kStone, f + kUp * kChimneyHigh, p.x * 33.0f, kUp * 7.0f, p.z * 31.0f, stones, 1.0f);
        // Its bellows, on a stand.
        for (const float y : {58.0f, 82.0f}) m_.box(kWood, p.at(-14, y, -74), p.x * 24.0f, kUp * 2.5f, p.z * 17.0f, kPlanks, 0.95f);
        m_.box(kCloth, p.at(-14, 70, -74), p.x * 21.0f, kUp * 10.0f, p.z * 14.0f, kHide, 0.8f);
        for (const float x : {-32.0f, 4.0f}) m_.box(kWood, p.at(x, 28, -74), p.x * 3.5f, kUp * 28.0f, p.z * 13.0f, kBark, 0.8f);

        // The anvil on its block, a hot blade on it and the hammer beside.
        const Vec v = p.at(-26, 4, kSmithyFront);
        m_.log(v, v + kUp * 36.0f, 22, 0.95f);
        solid(v + kUp * 41.0f, p.x * 17.0f, kUp * 5.0f, p.z * 11.0f, iron);
        solid(v + kUp * 50.0f, p.x * 9.0f, kUp * 5.0f, p.z * 7.0f, iron);
        solid(v + kUp * 60.0f, p.x * 22.0f, kUp * 6.0f, p.z * 10.0f, iron);
        const Vec horn = v + p.x * 46.0f + kUp * 65.0f;
        for (const float z : {-1.0f, 1.0f}) tinted(v + p.x * 22.0f + p.z * (z * 10.0f) + kUp * 54.0f, horn, horn, v + p.x * 22.0f + p.z * (z * 10.0f) + kUp * 66.0f, iron, 0.8f);
        tinted(v + p.x * 22.0f - p.z * 10.0f + kUp * 66.0f, v + p.x * 22.0f + p.z * 10.0f + kUp * 66.0f, horn, horn, iron);
        solid(v + p.x * -12.0f + kUp * 67.5f, p.x * 24.0f, kUp * 1.5f, p.z * 4.0f, hot);
        // Water to cool it in.
        const Vec t = p.at(94, 4, -72);
        for (const float e : {-1.0f, 1.0f}) {
            m_.box(kWood, t + p.z * (e * 27.0f) + kUp * 24.0f, p.x * 44.0f, kUp * 24.0f, p.z * 4.0f, kPlanks, 0.9f);
            m_.box(kWood, t + p.x * (e * 42.0f) + kUp * 24.0f, p.x * 4.0f, kUp * 24.0f, p.z * 27.0f, kPlanks, 0.85f);
        }
        tinted(t - p.x * 38.0f - p.z * 23.0f + kUp * 38.0f, t + p.x * 38.0f - p.z * 23.0f + kUp * 38.0f, t + p.x * 38.0f + p.z * 23.0f + kUp * 38.0f, t - p.x * 38.0f + p.z * 23.0f + kUp * 38.0f, {0.2f, -0.04f, 0.1f});
        // Work on the wall: blades between two rails, with their grips down.
        for (const float y : {112.0f, 176.0f}) m_.box(kWood, p.at(66, y, -W + 9.0f), p.x * 74.0f, kUp * 4.0f, p.z * 5.0f, kBark, 0.95f);
        for (int k = 0; k < 6; ++k) {
            const float x = 6.0f + 24.0f * static_cast<float>(k), half = k % 3 == 1 ? 8.0f : 5.0f, top = 186.0f + 14.0f * hash(k + 21), low = 108.0f;
            const auto at = [&](float a, float y) { return p.at(x + a, y, -W + 17.0f); };
            tinted(at(-half, low), at(half, low), at(half, top), at(-half, top), steel, 0.8f);
            tinted(at(-half, top), at(half, top), at(0, top + 14.0f), at(0, top + 14.0f), steel);
            tinted(at(-half - 5.0f, low - 5.0f), at(half + 5.0f, low - 5.0f), at(half + 5.0f, low), at(-half - 5.0f, low), {0.55f, 0.16f, -0.24f}, 0.9f);
            m_.box(kWood, at(0, low - 17.0f), p.x * 3.0f, kUp * 12.0f, p.z * 3.0f, kBark, 0.7f);
        }
        // A bench with tools, and a crate of ore.
        m_.box(kWood, p.at(104, 62, 78), p.x * 36.0f, kUp * 4.0f, p.z * 26.0f, kPlanks, 1.0f);
        for (const float a : {-1.0f, 1.0f}) m_.box(kWood, p.at(104 + a * 30, 31, 78), p.x * 4.0f, kUp * 29.0f, p.z * 22.0f, kBark, 0.85f);
        for (int k = 0; k < 2; ++k) {
            const Vec o = p.at(88 + 26.0f * static_cast<float>(k), 69, 76);
            m_.box(kWood, o, p.x * 2.5f, kUp * 2.5f, p.z * 17.0f, kBark, 0.9f);
            solid(o - p.z * 15.0f, p.x * 9.0f, kUp * 5.0f, p.z * 5.0f, iron);
        }
        m_.box(kWood, p.at(112, 16, 14), p.x * 28.0f, kUp * 14.0f, p.z * 24.0f, kPlanks, 0.85f);
        for (int k = 0; k < 5; ++k) rock(p.at(96 + 16.0f * static_cast<float>(k % 3), 30, 4 + 18.0f * static_cast<float>(k / 3)), 10, 14, k + 300, false);
        // The smith's stool, as at the stalls.
        const Vec q = p.at(44, 0, kSmithyFront - 55.0f);
        m_.box(kWood, q + kUp * 31.0f, p.x * 21.0f, kUp * 3.5f, p.z * 19.0f, kPlanks, 1.0f);
        for (const float a : {-15.0f, 15.0f}) for (const float b : {-13.0f, 13.0f}) m_.box(kWood, q + p.x * a + p.z * b + kUp * 13.0f, p.x * 3.0f, kUp * 16.0f, p.z * 3.0f, kBark, 0.8f);
        // Its sign: a cloth under the eaves with a hammer on it.
        const auto sign = [&](float x, float y, float out) { return p.at(x + 103.0f, y, W + 13.0f + out); };
        tinted(sign(-34, 170, 0), sign(34, 170, 0), sign(34, 226, 0), sign(-34, 226, 0), cloth, 0.85f);
        tinted(sign(34, 170, -1), sign(-34, 170, -1), sign(-34, 226, -1), sign(34, 226, -1), cloth, 0.7f);
        tinted(sign(-3, 176, 1.5f), sign(3, 176, 1.5f), sign(3, 206, 1.5f), sign(-3, 206, 1.5f), white);
        tinted(sign(-16, 204, 1.5f), sign(16, 204, 1.5f), sign(16, 218, 1.5f), sign(-16, 218, 1.5f), white);
        lantern(p.at(-(L - 26.0f), 190, W + 16.0f));
        block(p.o, p.x * (L + 14.0f), p.z * (W + 6.0f), 300);
    }
    // Little flags on a line across the lane.
    void bunting(float s) {
        const Vec a = spot(s, -255, 0).o, b = spot(s, 255, 0).o;   // off the verge one walks on
        const Vec ta = a + kUp * 330.0f, tb = b + kUp * 330.0f;
        for (const auto &[foot_at, top] : {std::pair{a, ta}, std::pair{b, tb}}) { m_.log(foot_at - kUp * 15.0f, top + kUp * 8.0f, 8, 0.95f); block(foot_at, Vec{14, 0, 0}, Vec{0, 0, 14}, 320); }
        constexpr int n = 12;
        const auto line = [&](float t) { return ta + (tb - ta) * t - kUp * (160.0f * t * (1.0f - t)); };
        const Tint paints[] = {{0.25f, 0.55f, -0.05f}, {0.97f, 0.0f, 0.0f}, {0.22f, -0.04f, 0.36f}, {0.85f, 0.12f, -0.5f}};
        for (int k = 0; k < n; ++k) {
            const Vec p = line(static_cast<float>(k) / n), q = line(static_cast<float>(k + 1) / n), m = (p + q) * 0.5f - kUp * 34.0f;
            m_.log(p, q, 1.5f, 0.6f);
            const Vec i = p + (q - p) * 0.12f, j = p + (q - p) * 0.88f;
            tinted(m, m, j, i, paints[k % 4], 0.85f);
        }
    }

    // ---- Trees and grass: the village's own, stood elsewhere ----
    void growth(const Bytes &pmo) {
        const std::vector<ModelTriangle> all = model_triangles(pmo, kTree.mesh);
        struct Box { float x0, x1, z0, z1, y0, y1; };
        const auto find = [&](const Box &b) {
            std::vector<ModelTriangle> out;
            for (const ModelTriangle &t : all)
                if (std::all_of(std::begin(t.corner), std::end(t.corner), [&](const auto &c) { return c.x >= b.x0 && c.x <= b.x1 && c.z >= b.z0 && c.z <= b.z1 && c.y >= b.y0 && c.y <= b.y1; })) out.push_back(t);
            // Tufts of grass beside it are not part of it: only what touches the biggest piece.
            struct Reach { float lo[3], hi[3]; };
            std::vector<Reach> reach;
            for (const ModelTriangle &t : out) {
                Reach r{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
                for (const auto &c : t.corner) {
                    const float p[3] = {c.x, c.y, c.z};
                    for (std::size_t k = 0; k < 3u; ++k) { r.lo[k] = std::min(r.lo[k], p[k] - 1.5f); r.hi[k] = std::max(r.hi[k], p[k] + 1.5f); }
                }
                reach.push_back(r);
            }
            std::vector<int> piece(out.size(), -1);
            int biggest = -1;
            std::size_t most = 0;
            for (std::size_t first = 0; first < out.size(); ++first) {
                if (piece[first] >= 0) continue;
                std::vector<std::size_t> open{first};
                piece[first] = static_cast<int>(first);
                for (std::size_t at = 0; at < open.size(); ++at)
                    for (std::size_t j = 0; j < out.size(); ++j) {
                        const Reach &p = reach[open[at]], &q = reach[j];
                        if (piece[j] >= 0 || p.lo[0] > q.hi[0] || q.lo[0] > p.hi[0] || p.lo[1] > q.hi[1] || q.lo[1] > p.hi[1] || p.lo[2] > q.hi[2] || q.lo[2] > p.hi[2]) continue;
                        piece[j] = static_cast<int>(first);
                        open.push_back(j);
                    }
                if (open.size() > most) { most = open.size(); biggest = static_cast<int>(first); }
            }
            std::vector<ModelTriangle> whole;
            for (std::size_t k = 0; k < out.size(); ++k) if (piece[k] == biggest) whole.push_back(out[k]);
            return whole;
        };
        const auto stand_at = [&](const std::vector<ModelTriangle> &plant, const Vec &to, float size, float turn, float light) {
            float low = 1e9f;
            for (const ModelTriangle &t : plant) for (const auto &c : t.corner) low = std::min(low, c.y);
            Vec foot{};
            float n = 0;
            for (const ModelTriangle &t : plant)
                for (const auto &c : t.corner)
                    if (c.y < low + 60.0f) { foot = foot + Vec{c.x, 0, c.z}; ++n; }
            if (n == 0.0f) return;
            foot = foot * (1.0f / n);
            const float cs = std::cos(turn), sn = std::sin(turn);
            for (const ModelTriangle &t : plant) {
                Corner q[3];
                for (std::size_t k = 0; k < 3u; ++k) {
                    const auto &c = t.corner[k];
                    const float x = (c.x - foot.x) * size, z = (c.z - foot.z) * size;
                    q[k] = {{to.x + x * cs + z * sn, to.y + (c.y - low) * size, to.z - x * sn + z * cs}, c.u, c.v, light * static_cast<float>(c.colour & 15u) / 15.0f};
                }
                m_.triangle(kTree, q[0], q[1], q[2]);
            }
        };
        const auto stand = [&](const std::vector<ModelTriangle> &plant, float s, float off, float size, float turn, float sink, bool walked) {
            Vec to = place(s, off);
            to.y = on_ground(to) - sink;
            stand_at(plant, to, size, turn, 1.0f);
            if (walked) block(to, Vec{38, 0, 0}, Vec{0, 0, 38}, 400);
        };
        const std::vector<ModelTriangle> pine = find({11500, 12620, 9180, 10390, -1120, 1000}), tall = find({10255, 11245, 8240, 9030, -790, 1180});
        const std::vector<ModelTriangle> tuft = find({10225, 10360, 10490, 10680, -535, -385}), reeds = find({9130, 9285, 9725, 10090, -735, -595});
        struct Tree { float s, off, size, turn; bool tall, walked; };
        for (const Tree &t : {Tree{465, 720, 0.62f, 0.4f, false, true}, {470, 1880, 0.8f, 5.4f, true, true}, {4570, 2990, 0.75f, 1.2f, true, true},
                              {5400, 3020, 0.7f, 0.9f, false, true},
                              {430, 1330, 0.7f, 1.9f, false, true}, {240, 860, 0.6f, 3.1f, true, true}, {1700, 3130, 0.6f, 2.4f, false, true}, {900, 2940, 0.72f, 4.4f, true, true},
                              {3830, 3030, 0.55f, 5.2f, false, true}})
            stand(t.tall ? tall : pine, t.s, t.off, t.size, t.turn, 45.0f, t.walked);
        for (int k = 0; k < 34; ++k) {
            const float s = 250.0f + 148.0f * static_cast<float>(k) + 60.0f * hash(k), up = hash(k + 90) > 0.45f ? 1.0f : -1.0f;
            const float off = up > 0.0f ? 185.0f + 120.0f * hash(k + 40) : -190.0f - 60.0f * hash(k + 40);
            if (up < 0.0f && std::fabs(place(s, off).x - kDownX) < 190.0f) continue;
            if (std::fabs(s - kYardAt) < 520.0f && up < 0.0f) continue;
            if (on_stair(s, off, 130.0f) || (up > 0.0f && s < kSmithyAt + 230.0f)) continue;
            if (up < 0.0f && s > kCascades[0].s - 60.0f && s < kCascades[1].s + 60.0f) continue;   // the stream
            if (up > 0.0f && std::any_of(std::begin(kCascades), std::end(kCascades), [&](const Cascade &q) { return std::fabs(s - q.s) < q.half + 40.0f; })) continue;
            if ((up < 0.0f && (std::fabs(s - kBathAt) < 160.0f || std::fabs(s - kFootBathAt) < 260.0f)) || (up > 0.0f && std::any_of(std::begin(kStalls), std::end(kStalls), [&](const Stall &q) { return std::fabs(s - q.s) < 170.0f; }))) continue;
            if (std::any_of(std::begin(kHouses), std::end(kHouses), [&](const House &h) { return std::fabs(s - h.s) < h.half_length + 60.0f && off > h.off - h.half_width - h.porch - 40.0f; })) continue;
            stand(k % 4 == 0 ? reeds : tuft, s, off, 0.8f + 0.5f * hash(k + 7), 6.28f * hash(k + 3), 4.0f, false);
        }
        if (std::getenv("PSPRECOMP_MHFU_LOG_POS") != nullptr) std::fprintf(stderr, "[lane] %d triangles before the woods; a pine %zu, a tall one %zu\n", m_.triangles, pine.size(), tall.size());
        for (const auto &[x, z, size, turn] : {std::array{13080.0f, 14390.0f, 0.5f, 0.7f}, {14390.0f, 15060.0f, 0.55f, 2.2f}, {14470.0f, 12260.0f, 0.5f, 4.0f}, {13450.0f, 15240.0f, 0.46f, 1.5f}, {13060.0f, 13480.0f, 0.46f, 3.4f}, {14430.0f, 13400.0f, 0.42f, 5.1f}}) {
            const Vec to = on_land(in_hollow(x, z)) - kUp * 40.0f;
            stand_at(pine, to, size, turn, 1.0f);
            block(to, Vec{34, 0, 0}, Vec{0, 0, 34}, 400);
        }
        for (int k = 0; k < 34; ++k) {
            const float x = 13020.0f + 1400.0f * hash(k * 3 + 811), z = 11640.0f + 3600.0f * hash(k * 5 + 977);
            if (std::fabs(x - 13810.0f) < 260.0f || (z < 12060.0f && x < 14090.0f) || std::fabs(z - hollow_step(x)) < 70.0f || std::any_of(std::begin(kHouses), std::end(kHouses), [&](const House &h) { return h.hollow && std::hypot(x - h.s, z - h.off) < std::hypot(h.half_length, h.half_width) + 60.0f; })) continue;
            stand_at(k % 4 == 0 ? reeds : tuft, on_land(in_hollow(x, z)) - kUp * 4.0f, 0.8f + 0.5f * hash(k + 7), 6.28f * hash(k + 3), 1.0f);
        }
        woods([&](const Vec &to, float high, float turn, bool other) { stand_at(other ? tall : pine, to, high / 2000.0f, turn, 0.95f); });
    }

    // ---- The country round it ----
    // The village's own backdrop is only to the north: a valley 15800 deep and
    // a range of mountains 21000 to 45000 away. East, south and west the lane's
    // camera looked out at bare sky, and a floor of one texture (the owner,
    // 2026-12-22: "make the background look natural and not obviously just a
    // map"). The valley goes on all round here, down from the shelf under the
    // village (y -2750), and copies of the village's range close it. All of it
    // stays out of the village's own views to the north.
    static constexpr float kFloor = -15900.0f;
    static float away(float x, float z) {   // from the village and the lane
        const Vec a{9500, 0, 9800}, b{18000, 0, 11300}, d = b - a;
        const float k = std::clamp(((x - a.x) * d.x + (z - a.z) * d.z) / dot(d, d), 0.0f, 1.0f);
        return std::hypot(x - a.x - d.x * k, z - a.z - d.z * k);
    }
    // The model holds nothing past x 58921, and the range reaches 77000 away:
    // what is farther than 24000 is drawn in towards the lane, and made smaller
    // by as much, so that from there it looks the same size and in its place.
    static Vec drawn_in(const Vec &p) {
        const Vec eye{14500, 300, 10500};
        const float d = std::hypot(p.x - eye.x, p.z - eye.z);
        if (d <= 24000.0f) return p;
        return eye + (p - eye) * ((24000.0f + 20000.0f * (1.0f - std::exp((24000.0f - d) / 20000.0f))) / d);
    }
    // The game's own sky, as the village sees it, goes from bearing 278 over (with
    // its glow) north to 88. Its views have nothing before it, and stay as they are.
    void far_piece(const Material &m, const Corner &a, const Corner &b, const Corner &c, const Corner &d) {
        const auto draw = [&] { if (dot(c.p - d.p, c.p - d.p) > 0.0f) m_.quad(m, a, b, c, d); else m_.triangle(m, a, b, c); };
        bool own_sky = false;
        for (const Corner *q : {&a, &b, &c, &d}) {
            const float w = std::atan2(q->p.x - 10500.0f, 10000.0f - q->p.z) * 57.29578f;
            own_sky |= (w > -85.0f && w < 88.0f) || by_village(q->p.x, q->p.z);
        }
        if (!own_sky) { draw(); return; }
        m_.seen(Maker::kRound);
        draw();
        m_.seen(0);
    }
    // How far along a steep face a place is: by whichever of eight directions the
    // face runs nearest to. (By x or z alone, a slanting one was drawn out into bands.)
    static float along_face(const Vec &p, const Vec &normal) {
        const float x = std::fabs(normal.z), z = std::fabs(normal.x), half = (normal.x * normal.z > 0.0f ? p.x - p.z : p.x + p.z) * 0.7071068f;
        return x > 2.4142f * z ? p.x : z > 2.4142f * x ? p.z : half;
    }
    // The village's own surroundings: its views keep what the game shows there.
    static constexpr float kApronX = 6600.0f, kApronZ = 5400.0f, kApronStep = 175.0f;
    static constexpr int kApronAcross = 41, kApronDown = 52;
    static bool by_village(float x, float z) { return x < kApronX + kApronStep * kApronAcross && z < kApronZ + kApronStep * kApronDown && x > kApronX - 1.0f && z > kApronZ - 1.0f; }
    static float country(float x, float z) {
        const float y = wild(x, z);
        // Not up through the hollow's floor, and a wooded slope down from it, not a pillar's drop.
        const float most = hollow_y(x, std::clamp(z, kHollowNorth, kHollowSouth)) - 190.0f + 0.7f * std::max(0.0f, hollow_out(x, z) - 330.0f);
        const float land = std::max(ground_ != nullptr ? by_the_village(x, z, y) : y, kHollowLow - 330.0f - 0.62f * hollow_out(x, z) + 45.0f * std::sin(x / 210.0f + z / 330.0f));
        return std::min(most, land);
    }
    static float wild(float x, float z) {
        const float d = away(x, z), down = smooth(1500.0f, 15500.0f, d);
        const float rough = std::min(1.0f, 0.12f + d / 7000.0f) * (1.0f - 0.55f * smooth(14000.0f, 19000.0f, d));
        // Far out it rises again: a ridge behind the range's copies, so that no
        // sky shows between them or under their cut ends.
        const float ridge = smooth(36000.0f, 62000.0f, d), bearing = std::atan2(x - 13350.0f, 11400.0f - z);
        const float peaks = 1300.0f * std::sin(bearing * 9.0f + 2.0f * std::sin(bearing * 4.0f)) + 900.0f * std::sin(bearing * 23.0f + d / 5200.0f);
        // Up to the lane's own rock: a hillside to stand on, not a pillar.
        const Vec c{14700, 0, 11500}, e{18700, 0, 11450}, g = e - c;
        const float k = std::clamp(((x - c.x) * g.x + (z - c.z) * g.z) / dot(g, g), 0.0f, 1.0f), near = std::hypot(x - c.x - g.x * k, z - c.z - g.z * k);
        const float hill = 2150.0f * smooth(4700.0f, 1000.0f, near);
        // Foothills between the lane and the mountains (the owner: "slopes and
        // hills would also help for the background"): where, how high, how wide.
        struct Hill { float x, z, high, wide; };
        static constexpr Hill hills[] = {{16700, 18000, 4600, 2500}, {21800, 16300, 5300, 2800}, {25300, 11600, 5600, 3000}, {12300, 19300, 4700, 2900}, {23000, 5600, 4600, 2500},
                                         {29500, 19500, 9000, 4300}, {18500, 26000, 9500, 4700}, {6500, 24500, 8800, 4600}, {33500, 9500, 9500, 4800}, {-3500, 19500, 8200, 4400}};
        float foothills = 0.0f;
        for (const Hill &h : hills) {
            const float a = (x - h.x) / h.wide, b = (z - h.z) / h.wide, folds = 1.0f + 0.16f * std::sin(x / 900.0f + 2.0f * std::sin(z / 1700.0f)) + 0.1f * std::sin(z / 520.0f - x / 1100.0f);
            foothills += h.high * folds * std::exp(-a * a - b * b);
        }
        const float y = -2650.0f + hill + foothills + (kFloor + 2650.0f) * down + ridge * (9500.0f + peaks) +
                        rough * (620.0f * std::sin(x / 1900.0f + z / 4100.0f) + 520.0f * std::sin(z / 1600.0f - x / 2700.0f) + 260.0f * std::sin(x / 640.0f + 1.0f) * std::sin(z / 760.0f));
        // Under the hot springs' ledge and shelf, which reach out to 1,700: not
        // up through them (it buried the lower pools), but down to a slope below.
        static const Vec shelf = place(4300.0f, -900.0f);
        return y - std::max(0.0f, y - (shelf.y - 330.0f)) * std::max(smooth(2700.0f, 1250.0f, std::hypot(x - shelf.x, z - shelf.z)), smooth(3000.0f, 1700.0f, std::hypot(x - 16200.0f, z - 13900.0f)));
    }
    // A tall fir for the woods: the game's own half of one, three times. The
    // texture has it in two pieces, the lower 45 of 100 and the tip (the lower
    // one alone, drawn to the top, was a tree of streaks with a square end).
    void fir(const Vec &foot_at, float high, float turn, float light) {
        for (int k = 0; k < 3; ++k) {
            const float t = turn + 2.0943951f * static_cast<float>(k), l = light * (k == 0 ? 1.0f : k == 1 ? 0.92f : 0.84f);
            const Vec out = Vec{std::cos(t), 0, std::sin(t)} * (high * 0.25f);
            const auto at = [&](float up, float wide, float u, float v, float lit) { return Corner{foot_at + out * wide + kUp * (up * high), u, v, l * lit}; };
            far_piece(kTree, at(0.0f, 0.0f, 0.495f, 0.925f, 0.6f), at(0.0f, 1.0f, 0.25f, 0.925f, 0.6f), at(0.45f, 0.91f, 0.28f, 0.515f, 0.85f), at(0.45f, 0.0f, 0.495f, 0.515f, 0.85f));
            const Corner tip = at(1.0f, 0.0f, 0.247f, 0.515f, 1.0f);   // (just inside the pieces' edges: right on them the clear texels beside them drew a line of sky down the tree)
            far_piece(kTree, at(0.45f, 0.0f, 0.247f, 0.995f, 0.85f), at(0.45f, 0.91f, 0.03f, 0.995f, 0.85f), tip, tip);
        }
    }
    // Woods on the slopes under the land (the owner: "sudden cliff and nothing
    // below. Maybe add a bunch of tall trees"): close by they stay low enough to
    // look out over, but for one in six; clearings between them, thinner far out.
    template <class Stand> void woods(const Stand &pine_at) {
        const auto over_land = [&](const Vec &q) {
            for (const Vec &d : {Vec{0, 0, 0}, Vec{170, 0, 0}, Vec{-170, 0, 0}, Vec{0, 0, 170}, Vec{0, 0, -170}}) {
                Vec p = q + d;
                p.y = 5e8f;
                if (on_ground(p) < 1e8f) return true;
            }
            return false;
        };
        int k = 0;
        // (hash alone leaves bare patches: its values for numbers in a row are alike.)
        const auto pick = [&k](int n) { return hash(static_cast<int>((static_cast<std::uint32_t>(k) * 2654435761u) >> 9) ^ (n * 40503)); };
        for (float x = 7000.0f; x < 29500.0f; x += 235.0f)
            for (float z = 3500.0f; z < 22500.0f; z += 235.0f) {
                ++k;
                const Vec at{x + 200.0f * pick(0) - 100.0f, 0, z + 200.0f * pick(1) - 100.0f};
                if (const float out = hollow_out(at.x, at.z); out < 1300.0f && at.z > 11900.0f) {   // below the hollow: near enough to see their branches, and no higher than one looks over
                    if (out < 230.0f || pick(2) < 0.45f || over_land(at) || (at.x < 13000.0f && village_.covers(at.x - 190.0f, at.z)) || road_near(at.x, at.z).first < 330.0f) continue;
                    Vec foot_at = at;
                    foot_at.y = country(at.x, at.z) - 60.0f;
                    pine_at(foot_at, std::clamp(kHollowLow - 40.0f + 330.0f * pick(5) - foot_at.y, 480.0f, 1500.0f), 6.28f * pick(6), k % 2 == 0);
                    continue;
                }
                if (hollow_out(at.x, at.z) < 230.0f) continue;
                if (by_village(at.x, at.z)) { village_tree(at, pick(2), pick(3), pick(4), pick(5), 6.28f * pick(6), k % 2 == 0, pine_at); continue; }
                if (at.x < 13550.0f && at.z < 14300.0f) continue;
                const float d = away(at.x, at.z), clearing = std::sin(at.x / 830.0f + 1.7f * std::sin(at.z / 1210.0f)) + 0.8f * std::sin(at.z / 690.0f - at.x / 1530.0f);
                if (pick(2) < 0.12f + smooth(1500.0f, 7000.0f, d) * 0.72f || clearing > 1.7f || d > 11500.0f || over_land(at)) continue;
                Vec foot_at = at;
                foot_at.y = country(at.x, at.z) - 60.0f;
                float high = 1000.0f + 650.0f * pick(3);
                const bool close = d < 3000.0f && at.z > 10800.0f;
                if (close && pick(8) > 0.6f) continue;
                const float level = row_at(std::clamp((at.x - 13450.0f) * 1.06f, 0.0f, length())).p.y;
                if (at.z > 11000.0f && d < 3100.0f && pick(4) > 0.2f) high = std::clamp(level + 40.0f + 260.0f * pick(5) - foot_at.y, 520.0f, high);
                if (close) pine_at(foot_at, high, 6.28f * pick(6), k % 2 == 0);   // near enough to see its branches
                else fir(foot_at, high, 6.28f * pick(6), (0.92f - 0.2f * smooth(1500.0f, 6500.0f, d)) * (0.8f + 0.28f * pick(9)));   // no two in a row alike
            }
    }
    void below() {
        // Rings round the bridge's end, from the bearing the village's views end at.
        // On round behind the village as well, out to where its own mountains stand.
        constexpr int nr = 39, nb = 84, round = 112;
        constexpr float from = 0.197f, to = 4.92f;   // clockwise from north
        const auto node = [&](int r, int b) {
            const float w = std::lerp(from, to, static_cast<float>(b) / nb), d = 350.0f * static_cast<float>(r) + 33.0f * static_cast<float>(r * r) + (r == 0 ? 0.0f : 60.0f * std::sin(5.0f * w + static_cast<float>(r)));
            const float x = 13350.0f + d * std::sin(w), z = 11400.0f - d * std::cos(w);
            return Vec{x, country(x, z), z};
        };
        for (int r = 0; r < nr; ++r)
            for (int b = 0; b < round; ++b) {
                if (b >= nb && r >= 18) continue;
                const Vec p[4] = {node(r, b), node(r + 1, b), node(r + 1, b + 1), node(r, b + 1)};
                if (std::all_of(std::begin(p), std::end(p), [](const Vec &q) { return by_village(q.x, q.z); })) continue;   // valley() has it
                const float d = away(p[0].x, p[0].z);
                const float tile = d < 3600.0f ? 425.0f : d < 7500.0f ? 1700.0f : 3400.0f;
                Corner c[4];
                if (const Vec n = unit(cross(p[2] - p[0], p[3] - p[1])); d < 7500.0f && std::fabs(n.y) < 0.6f) {   // too steep for grass: it was drawn out into streaks
                    for (int k = 0; k < 4; ++k) {
                        const float down = p[k].y / 290.0f, part = down - 2.0f * std::floor(down * 0.5f);
                        c[k] = {p[k], along_face(p[k], n) / 420.0f + 160.0f, 0.33f + 0.3f * (part < 1.0f ? part : 2.0f - part), 0.62f, 0.02f};
                    }
                    far_piece(kRock, c[0], c[1], c[2], c[3]);
                    continue;
                }
                for (int k = 0; k < 4; ++k) {
                    const Vec &q = p[k];
                    const Vec n = unit(cross(Vec{500, country(q.x + 500, q.z) - q.y, 0}, Vec{0, country(q.x, q.z - 500) - q.y, -500}));
                    const float l = std::clamp(0.46f + 0.5f * dot(n, unit({0.6f, 0.5f, 0.6f})), 0.36f, 1.0f);
                    // Meadow and dark woods in patches (one tile of the grass
                    // over 3400 units out there: finer, it would shimmer).
                    const float woods = std::sin(q.x / 2300.0f + 1.3f * std::sin(q.z / 3100.0f)) * std::sin(q.z / 2700.0f - q.x / 6100.0f) + 0.6f * std::sin(q.x / 1100.0f - q.z / 1300.0f);
                    const float far = smooth(5000.0f, 30000.0f, d);
                    c[k] = Corner{q, q.x / tile + 160.0f, q.z / tile + 160.0f, l * 0.8f * (0.82f + 0.2f * smooth(-0.5f, 0.6f, woods)), 0.03f + 0.2f * far};
                }
                for (Corner &q : c) q.p = drawn_in(q.p);
                if (d > 40000.0f) {   // the ridge: snow and rock, as the range has them
                    for (int k = 0; k < 4; ++k) {
                        // Round it and down it, so that the streaks run downhill (by x and z they were zigzags).
                        const float across = static_cast<float>(k == 2 || k == 3 ? b + 1 : b), out = static_cast<float>(k == 1 || k == 2 ? r + 1 : r);
                        c[k].u = across * 0.33f + 0.3f * std::sin(out * 0.35f); c[k].v = 20.0f - out * 0.28f + 0.25f * std::sin(across * 0.45f); c[k].light = 0.8f; c[k].blue = 0.2f;
                    }
                    far_piece(kMountain, c[0], c[1], c[2], c[3]);
                } else far_piece(kGrass, c[0], c[1], c[2], c[3]);
            }
    }
    // ---- Under and round the village ----
    // Its ground stops at cut edges, with sky under them (the owner's photos,
    // 2026-12-24). From each edge rock goes on down, to a valley floor that
    // follows the edges some way under them and runs out into the country.
    static constexpr float kValleyDeep = 650.0f;
    // The road past the sign ended at a cliff: on it goes, down the hill.
    static constexpr Vec kRoad[] = {{10640, 6, 12770}, {10690, -34, 13120}, {10790, -120, 13520}, {10960, -250, 13960}, {11060, -420, 14460}};
    static std::pair<float, float> road_near(float x, float z) {   // how far, and its height there
        float near = 1e9f, y = 0.0f;
        for (std::size_t k = 0; k + 1u < std::size(kRoad); ++k) {
            const Vec a = kRoad[k], d = kRoad[k + 1u] - a;
            const float t = std::clamp(((x - a.x) * d.x + (z - a.z) * d.z) / (d.x * d.x + d.z * d.z), 0.0f, 1.0f), h = std::hypot(x - a.x - d.x * t, z - a.z - d.z * t);
            if (h < near) { near = h; y = a.y + d.y * t; }
        }
        return {near, y};
    }
    // The pond under the hunter's house (the second model's, at -880): how far
    // out of its water, inside it less than 0.
    static float pond_out(float x, float z) {
        static constexpr float shore[][2] = {{7655, 10431}, {7749, 9988}, {8158, 9955}, {8444, 9871}, {8617, 9993}, {8877, 10057}, {9125, 10072}, {9534, 10141}, {9902, 10070}, {9996, 10217}, {10105, 10522}, {9552, 10682}, {9490, 11223}, {8999, 11156}, {8533, 11036}, {7980, 10736}};
        float near = 1e9f;
        bool in = false;
        for (std::size_t k = 0, j = std::size(shore) - 1u; k < std::size(shore); j = k++) {
            const float *a = shore[k], *b = shore[j], dx = b[0] - a[0], dz = b[1] - a[1];
            const float t = std::clamp(((x - a[0]) * dx + (z - a[1]) * dz) / (dx * dx + dz * dz), 0.0f, 1.0f);
            near = std::min(near, std::hypot(x - a[0] - dx * t, z - a[1] - dz * t));
            if ((a[1] > z) != (b[1] > z) && x < dx * (z - a[1]) / dz + a[0]) in = !in;
        }
        return in ? -near : near;
    }
    static float by_the_village(float x, float z, float y) {
        const auto [near, edge] = ground_->edge_near(x, z);
        if (near < 2600.0f) {
            const float rough = 60.0f * std::sin(x / 210.0f + 1.3f * std::sin(z / 330.0f)) + 45.0f * std::sin(z / 170.0f - x / 390.0f);
            y = std::lerp(edge - kValleyDeep + rough * smooth(0.0f, 400.0f, near), y, smooth(250.0f, 2600.0f, near));
        }
        // Wooded hills beyond the pond, where the village's own hillsides leave a gap.
        struct Hill { float x, z, high, wide; };
        static constexpr Hill hills[] = {{8850, 12500, 1500, 620}, {7150, 12250, 1700, 720}, {8050, 13300, 1250, 800}, {6500, 7000, 900, 900}};
        for (const Hill &h : hills) {
            const float a = (x - h.x) / h.wide, b = (z - h.z) / h.wide;
            y += h.high * (1.0f + 0.12f * std::sin(x / 260.0f + z / 410.0f)) * std::exp(-a * a - b * b);
        }
        if (const float out = pond_out(x, z); out < 700.0f) y = out < 0.0f ? std::min(y, -900.0f + out) : std::lerp(-868.0f + 0.12f * out, y, smooth(60.0f, 700.0f, out));
        if (const auto [far, road] = road_near(x, z); far < 900.0f) y = std::lerp(road - 14.0f, y, smooth(230.0f, 900.0f, far));
        // Never up through the ground that is there.
        for (const float d : {0.0f, 90.0f})
            for (const auto &[i, j] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}})
                if (const float low = ground_->lowest(x + i * d, z + j * d); low < 1e8f) y = std::min(y, low - 90.0f);
        return y;
    }
    // Drawn from the lane, and from the village once the camera is turned.
    // PSPRECOMP_MHFU_ROUND=0: without what stands round the game's village (to compare).
    static bool with_round() {
        static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_ROUND"); return v == nullptr || *v != '0'; }();
        return on;
    }
    template <class Draw> void round_the_village(const Draw &draw) {
        if (!with_round()) return;
        m_.seen(Maker::kRound);
        draw();
        m_.seen(0);
    }
    float apron(int i, int j) const { return apron_[static_cast<std::size_t>(j * (kApronAcross + 1) + i)]; }
    float apron_y(float x, float z) const {
        const float a = std::clamp((x - kApronX) / kApronStep, 0.0f, kApronAcross - 0.001f), b = std::clamp((z - kApronZ) / kApronStep, 0.0f, kApronDown - 0.001f);
        const int i = static_cast<int>(a), j = static_cast<int>(b);
        const float u = a - static_cast<float>(i), v = b - static_cast<float>(j), p = apron(i, j), q = apron(i + 1, j), r = apron(i + 1, j + 1), s = apron(i, j + 1);
        return u >= v ? p + u * (q - p) + v * (r - q) : p + v * (s - p) + u * (r - s);
    }
    static Vec outward(const VillageGround::Point &p, float out, float y) { return {p.x + p.out_x * out, y, p.z + p.out_z * out}; }
    // Rock from an edge down to the floor.
    void skirt(const std::vector<VillageGround::Point> &line, float light = 0.8f) {
        struct Row { float out, down, v, light; };
        static constexpr Row rows[] = {{-3, 0, 0.02f, 1.0f}, {24, 110, 0.32f, 0.86f}, {58, 270, 0.62f, 0.72f}, {62, 390, 0.46f, 0.64f}, {100, 550, 0.33f, 0.56f}, {112, 720, 0.5f, 0.48f}, {150, 900, 0.64f, 0.42f}, {180, 1300, 0.36f, 0.34f}};
        float run = 0.0f;
        for (std::size_t k = 0; k + 1u < line.size(); ++k) {
            const auto &a = line[k], &b = line[k + 1u];
            const float next = run + std::hypot(b.x - a.x, b.y - a.y, b.z - a.z) / 406.0f;
            const auto at = [&](const VillageGround::Point &p, const Row &r, float along) {
                const float wave = r.down == 0.0f ? 0.0f : 20.0f * std::sin(p.x / 71.0f + r.down * 0.013f) + 16.0f * std::sin(p.z / 53.0f - r.down * 0.021f);
                return Corner{outward(p, r.out + wave, p.y - r.down), along, r.v, light * r.light * (0.92f + 0.08f * std::sin(along * 7.0f))};
            };
            for (std::size_t r = 0; r + 1u < std::size(rows); ++r) {
                if (rows[r].down > a.y - country(a.x + 150.0f * a.out_x, a.z + 150.0f * a.out_z) + 260.0f) break;   // under the floor
                m_.quad(kRock, at(a, rows[r], run), at(b, rows[r], next), at(b, rows[r + 1u], next), at(a, rows[r + 1u], run));
            }
            run = next;
        }
    }
    void boulder(const Vec &c, float size, int seed, float light = 0.85f) {
        constexpr int round = 8, up = 5;
        const float tall = 0.8f + 0.35f * hash(seed * 3 + 1), turn = 6.28f * hash(seed + 8);
        const auto at = [&](int i, int j) {   // a dented ball, a third of it in the ground
            const float t = turn + 6.2831853f * static_cast<float>(i % round) / round, h = -0.6f + 2.17f * static_cast<float>(j) / up;
            const float k = j == up ? 0.95f : 0.8f + 0.36f * hash(seed * 131 + (i % round) * 977 + j * 4001);
            const Vec n{std::cos(t) * std::cos(h), std::sin(h), std::sin(t) * std::cos(h)};
            return Corner{c + Vec{n.x * k, n.y * k * tall, n.z * k} * size, static_cast<float>(i) / round * std::max(0.5f, size / 90.0f), 0.46f - 0.42f * static_cast<float>(j) / up, light * std::clamp(0.56f + 0.44f * dot(n, unit({0.35f, 0.85f, 0.4f})), 0.3f, 1.0f)};
        };
        for (int j = 0; j < up; ++j)
            for (int i = 0; i < round; ++i) m_.quad(kRock, at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    }
    void valley() {
        apron_.resize(static_cast<std::size_t>((kApronAcross + 1) * (kApronDown + 1)));
        std::vector<char> on(apron_.size());
        for (int j = 0; j <= kApronDown; ++j)
            for (int i = 0; i <= kApronAcross; ++i) {
                const float x = kApronX + kApronStep * static_cast<float>(i), z = kApronZ + kApronStep * static_cast<float>(j);
                apron_[static_cast<std::size_t>(j * (kApronAcross + 1) + i)] = country(x, z);
                on[static_cast<std::size_t>(j * (kApronAcross + 1) + i)] = village_.covers(x, z) ? 1 : 0;
            }
        // Boulders and snow lie where the hash says, and never on the pond or the road.
        struct Lying { Vec at; float size; int seed; };
        std::vector<Lying> stones, snow;
        for (int k = 0; k < 420; ++k) {
            const float x = kApronX + 300.0f + 6500.0f * hash(k * 5 + 9001), z = kApronZ + 300.0f + 8500.0f * hash(k * 7 + 12011);
            const float near = village_.edge_near(x, z).first;
            if (near < 60.0f || near > 1700.0f || pond_out(x, z) < 90.0f || road_near(x, z).first < 330.0f) continue;
            if (k % 3 == 0) {   // (not on a slope)
                const float size = 320.0f + 420.0f * hash(k + 77), h = size * 0.5f, y[4] = {apron_y(x - h, z - h), apron_y(x + h, z - h), apron_y(x - h, z + h), apron_y(x + h, z + h)};
                if (*std::max_element(y, y + 4) - *std::min_element(y, y + 4) < size * 0.4f) snow.push_back({{x, 0, z}, size, k});
            }
            else stones.push_back({{x, apron_y(x, z), z}, 45.0f + 110.0f * hash(k + 55) * hash(k + 56), k});
        }
        round_the_village([&] {
            for (int j = 0; j < kApronDown; ++j)
                for (int i = 0; i < kApronAcross; ++i) {
                    const auto n = static_cast<std::size_t>(j * (kApronAcross + 1) + i), w = static_cast<std::size_t>(kApronAcross + 1);
                    if (on[n] && on[n + 1u] && on[n + w] && on[n + w + 1u]) continue;
                    const auto corner = [&](int a, int b) {
                        const Vec p{kApronX + kApronStep * static_cast<float>(i + a), apron(i + a, j + b), kApronZ + kApronStep * static_cast<float>(j + b)};
                        const auto y = [&](int c, int d) { return apron(std::clamp(i + a + c, 0, kApronAcross), std::clamp(j + b + d, 0, kApronDown)); };
                        const Vec up = unit({y(-1, 0) - y(1, 0), 2.0f * kApronStep, y(0, -1) - y(0, 1)});
                        const float woods = std::sin(p.x / 370.0f + 1.3f * std::sin(p.z / 510.0f)) * std::sin(p.z / 430.0f - p.x / 990.0f);
                        return std::pair{Corner{p, p.x / 425.0f, p.z / 425.0f, std::clamp(0.4f + 0.42f * dot(up, unit({0.5f, 0.7f, 0.5f})), 0.3f, 1.0f) * (0.9f + 0.1f * woods), 0.02f}, up.y};
                    };
                    const std::pair<Corner, float> q[4] = {corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1)};
                    const bool steep = (q[0].second + q[1].second + q[2].second + q[3].second) * 0.25f < 0.62f;
                    Corner c[4];
                    for (std::size_t k = 0; k < 4u; ++k) {
                        c[k] = q[k].first;
                        if (steep) {   // along the slope and down it, the bare rock in the texture's middle (its moss made level stripes)
                            const float down = c[k].p.y / 290.0f, part = down - 2.0f * std::floor(down * 0.5f);
                            c[k].u = along_face(c[k].p, cross(q[2].first.p - q[0].first.p, q[3].first.p - q[1].first.p)) / 420.0f;
                            c[k].v = 0.33f + 0.3f * (part < 1.0f ? part : 2.0f - part);
                        }
                    }
                    m_.quad(steep ? kRock : kGrass, c[0], c[1], c[2], c[3]);
                }
            for (const auto &line : village_.edges()) skirt(line);
            for (const Lying &s : stones) boulder(s.at, s.size, s.seed);
            for (const Lying &s : snow) {
                constexpr int n = 5;
                const Rect &blot = s.seed % 2 == 0 ? kBlot : kChipped;
                const auto corner = [&](int i, int j) {
                    const float u = static_cast<float>(i) / n, v = static_cast<float>(j) / n, x = s.at.x + (u - 0.5f) * s.size, z = s.at.z + (v - 0.5f) * s.size;
                    return Corner{{x, apron_y(x, z) + 9.0f, z}, std::lerp(blot.u0, blot.u1, u), std::lerp(blot.v0, blot.v1, v), 0.95f};
                };
                for (int i = 0; i < n; ++i)
                    for (int j = 0; j < n; ++j) if (s.seed % 2 == 0 || !chip(i, j)) m_.quad(kSnowPatch, corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1));
            }
        });
    }
    // One of the woods' trees, if there is room for it here: below the edges
    // its top stays about as high as they are, but for one in five.
    template <class Stand> void village_tree(const Vec &at, float thin, float size, float peak, float more, float turn, bool other, const Stand &pine_at) {
        const auto [near, edge] = village_.edge_near(at.x, at.z);
        if (thin < 0.1f + 0.45f * smooth(1200.0f, 4500.0f, near) || pond_out(at.x, at.z) < 120.0f || road_near(at.x, at.z).first < 330.0f) return;
        for (const auto &[i, j] : {std::pair{0.0f, 0.0f}, {-190.0f, 0.0f}, {190.0f, 0.0f}, {0.0f, -190.0f}, {0.0f, 190.0f}})
            if (village_.covers(at.x + i, at.z + j)) return;
        if (at.x > 10650.0f && at.x < 12050.0f && at.z > 7950.0f && at.z < 9500.0f) return;   // spur()
        Vec foot_at = at;
        foot_at.y = country(at.x, at.z) - 50.0f;
        float high = 900.0f + 700.0f * size;
        if (near < 1500.0f) high = std::clamp(edge + (peak < 0.2f ? 700.0f : -60.0f + 240.0f * more) - foot_at.y, 480.0f, high);
        // Under the bridge.
        if (at.x > 12400.0f && std::fabs(at.z - 11055.0f) < 330.0f) { high = std::min(high, -330.0f - foot_at.y); if (high < 300.0f) return; }
        round_the_village([&] {
            if (near < 420.0f && peak < 0.75f) pine_at(foot_at, high, turn, other);
            else fir(foot_at, high, turn, 0.9f);
        });
    }
    // The ground north of the two shops stopped under them: a spur of rock,
    // with snow on it, from the campfire to the smithy's back.
    static constexpr Vec kSpurOut[] = {{10410, -796, 7755}, {10620, -793, 7780}, {10745, -792, 7990}, {10850, -790, 8200}, {10985, -782, 8420}, {11180, -755, 8600}, {11400, -716, 8760}, {11620, -700, 8930}, {11820, -700, 9110}, {11930, -722, 9280}, {11950, -770, 9430}};
    static constexpr Vec kSpurIn[] = {{10420, -802, 7850}, {10430, -802, 8060}, {10620, -800, 8120}, {10640, -802, 8260}, {10700, -802, 8480}, {10780, -800, 8660}, {10990, -774, 8850}, {11390, -704, 9010}, {11390, -704, 9200}, {11420, -712, 9430}, {11860, -744, 9430}};
    void spur() {
        round_the_village([&] {
            // Over the old snow's rolled green edge and a little way on to it.
            constexpr int along = 4, across = 9;
            const auto at = [&](std::size_t k, int i, int j) {
                const float s = static_cast<float>(i) / along, t = static_cast<float>(j) / across;
                const Vec out = kSpurOut[k] + (kSpurOut[k + 1u] - kSpurOut[k]) * s, in = kSpurIn[k] + (kSpurIn[k + 1u] - kSpurIn[k]) * s;
                Vec p = out + (in + unit(Vec{in.x - out.x, 0, in.z - out.z}) * 150.0f - out) * t;
                p.y += 5.0f * std::sin(3.14159f * t);
                if (const float y = village_.under(p.x, p.z, p.y + 90.0f); j > 0 && y > p.y - 60.0f) p.y = std::max(p.y, y + (j == across ? -5.0f : 9.0f));
                return Corner{p, p.x / 260.0f, p.z / 260.0f, 0.94f + 0.04f * std::sin(p.x / 90.0f + p.z / 130.0f)};
            };
            for (std::size_t k = 0; k + 1u < std::size(kSpurOut); ++k)
                for (int i = 0; i < along; ++i)
                    for (int j = 0; j < across; ++j) m_.quad(kSnow, at(k, i, j), at(k, i + 1, j), at(k, i + 1, j + 1), at(k, i, j + 1));
            std::vector<VillageGround::Point> line;
            for (std::size_t k = 0; k < std::size(kSpurOut); ++k) {
                const Vec d = kSpurOut[std::min(k + 1u, std::size(kSpurOut) - 1u)] - kSpurOut[k == 0u ? 0u : k - 1u], o = unit({d.z, 0, -d.x});
                line.push_back({kSpurOut[k].x, kSpurOut[k].y, kSpurOut[k].z, o.x, o.z});
            }
            skirt(line, 0.85f);
            // Snow against the two shops' laid stone (footing() in mhfu_house_backs.cpp).
            struct Shop { Vec at, r; float gable, west, east; };
            for (const Shop &h : {Shop{{10922, 0, 8549}, {0.143f, 0, -0.990f}, -300, -206, 262}, Shop{{11722, 0, 9078}, {0.461f, 0, -0.887f}, -289, -256, 262}}) {
                const Vec a{-h.r.z, 0, h.r.x};
                const auto place = [&](float s, float w) { return h.at + h.r * s + a * w; };
                snow_against(place(h.gable, h.west - 10.0f), place(h.gable, h.east), h.r);
                snow_against(place(h.gable + 10.0f, h.west), place(-560.0f, h.west), a * -1.0f);
            }
        });
    }
    // A drift along a wall's foot, from `a` to `b`.
    void snow_against(const Vec &a, const Vec &b, const Vec &out) {
        constexpr int n = 10;
        static constexpr float lift[] = {46, 30, 12, -7}, away[] = {-3, 28, 64, 114};
        const auto ground = [&](const Vec &p) {
            float y = -760.0f, best = 1e9f;
            for (std::size_t k = 0; k < std::size(kSpurIn); ++k)
                for (const Vec &q : {kSpurIn[k], kSpurOut[k]})
                    if (const float d = std::hypot(q.x - p.x, q.z - p.z); d < best) { best = d; y = q.y; }
            const float own = village_.under(p.x, p.z, -680.0f);
            return own > -860.0f ? own : y + 5.0f;
        };
        const auto at = [&](int i, int j) {
            const float t = static_cast<float>(i) / n, end = std::min(1.0f, 5.0f * std::min(t, 1.0f - t) + 0.35f), wave = 0.75f + 0.35f * std::sin(a.x + 9.0f * t);
            Vec p = a + (b - a) * t + out * (away[j] * (j < 2 ? 1.0f : wave));
            p.y = std::min(ground(p) + lift[j] * end * (j == 3 ? 1.0f : wave), -700.0f);
            return Corner{p, p.x / 260.0f, p.z / 260.0f, 0.97f - 0.05f * static_cast<float>(j == 1)};
        };
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < 3; ++j) m_.quad(kSnow, at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    }
    // Rails where the ground stops (the owner, 2026-12-24: "how about adding
    // guard rails on edges? Unsafe smh"), as the village's own are: posts and
    // one board. Always there; nobody reached these edges before either.
    void guard_rail(std::vector<Vec> way) {
        std::vector<Vec> posts;
        for (std::size_t k = 0; k + 1u < way.size(); ++k) {
            const Vec d = way[k + 1u] - way[k];
            const int n = std::max(1, static_cast<int>(std::lround(std::hypot(d.x, d.z) / 185.0f)));
            for (int j = k == 0u ? 0 : 1; j <= n; ++j) posts.push_back(way[k] + d * (static_cast<float>(j) / static_cast<float>(n)));
        }
        for (Vec &p : posts)
            if (const float y = village_.under(p.x, p.z, p.y + 60.0f); y > p.y - 60.0f) p.y = std::max(p.y - 8.0f, y);
        for (std::size_t k = 0; k < posts.size(); ++k) {
            const Vec d = unit(posts[std::min(k + 1u, posts.size() - 1u)] - posts[k == 0u ? 0u : k - 1u]), flat = unit({d.x, 0, d.z}), side = cross(kUp, flat);
            const float lean = 5.0f * hash(static_cast<int>(posts[k].x) + 3) - 2.5f;
            m_.box(kWood, posts[k] + kUp * 30.0f, flat * 8.0f, kUp * 56.0f + side * lean, side * 8.0f, kBark, 0.75f);
            if (k + 1u == posts.size()) break;
            const Vec a = posts[k] + kUp * (58.0f + 5.0f * hash(static_cast<int>(k) + 11)) - side * 10.0f, b = posts[k + 1u] + kUp * (58.0f + 5.0f * hash(static_cast<int>(k) + 23)) - side * 10.0f;
            m_.box(kWood, (a + b) * 0.5f, (b - a) * 0.53f, kUp * 12.0f, side * 3.5f, kPlanks, 0.8f);
        }
    }
    void guard_rails() {
        std::vector<Vec> north{{9930, -786, 7830}, {10080, -786, 7780}, {10250, -790, 7810}, {10420, -790, 7800}};
        for (std::size_t k = 1; k + 1u < std::size(kSpurOut); ++k) north.push_back(kSpurOut[k] + unit(kSpurIn[k] - kSpurOut[k]) * 42.0f);
        guard_rail(north);
        guard_rail({{10880, 34, 12765}, {11100, 30, 12765}, {11330, 34, 12765}, {11485, 34, 12765}, {11560, 8, 12598}, {11770, 4, 12545}});
        // The ledge to the bridge, both sides, just outside where one can walk.
        guard_rail({{12040, -60, 11480}, {12052, -60, 11365}, {12128, -80, 11248}, {12330, -100, 11215}, {12540, -120, 11192}, {12660, -130, 11170}});
        guard_rail({{12090, -80, 10893}, {12330, -100, 10893}, {12540, -120, 10896}, {12660, -130, 10940}});
        // What was still open (2026-12-29: "we need more guard rails"), as found by
        // profiles/mhfu/tools/open_edges.js: each just outside where one can walk.
        guard_rail({{12090, -80, 10893}, {11950, -92, 10935}, {11830, -97, 10955}, {11700, -107, 10985}, {11600, -110, 11025}, {11535, -135, 11040}});   // the mound over the road
        guard_rail({{12040, -60, 11480}, {12070, -68, 11600}, {12104, -60, 11690}, {12134, -52, 11770}, {12164, -46, 11850}, {12196, -44, 11935}, {12226, -46, 12012}});   // the lift's pit
        guard_rail({{11715, -29, 11995}, {11870, -35, 11995}, {12030, -38, 11995}, {12052, -36, 12186}, {12200, -40, 12180}, {12320, -76, 12172}, {12420, -101, 12170}, {12585, -103, 12166}, {12588, -106, 12060}});   // its plank walk
        guard_rail({{9786, -695, 10203}, {9784, -700, 10374}, {10090, -699, 10382}});   // the landing over the pond
        guard_rail({{10200, -630, 10388}, {10193, -580, 10475}, {10184, -552, 10550}});  // the way up to the houses
        guard_rail({{9640, -704, 10034}, {9492, -704, 10005}});   // between two of the village's own by the pond
        guard_rail({{18635, -183, 11872}, {18790, -180, 11893}});   // the lane's end, between the pools' fence and the palisade
    }
    void road_on() {
        round_the_village([&] {
            constexpr int n = 5;
            constexpr float half = 215.0f;
            std::vector<Vec> line;
            for (std::size_t k = 0; k + 1u < std::size(kRoad); ++k)
                for (int j = 0; j < 4; ++j) line.push_back(kRoad[k] + (kRoad[k + 1u] - kRoad[k]) * (static_cast<float>(j) / 4.0f));
            line.push_back(kRoad[std::size(kRoad) - 1u]);
            float run = 0.0f;
            for (std::size_t k = 0; k + 1u < line.size(); ++k) {
                const auto across_at = [&](std::size_t q) { const Vec d = line[std::min(q + 1u, line.size() - 1u)] - line[q == 0u ? 0u : q - 1u]; return unit({d.z, 0, -d.x}); };
                const float next = run + std::hypot(line[k + 1u].x - line[k].x, line[k + 1u].z - line[k].z) / 300.0f;
                const auto at = [&](std::size_t q, int i, float along) {
                    const float t = static_cast<float>(i) / n * 2.0f - 1.0f;
                    return Corner{line[q] + across_at(q) * (t * half * (0.94f + 0.06f * std::sin(along * 4.0f + t))) - kUp * (std::fabs(t) > 0.9f ? 16.0f : 0.0f), along, (t + 1.0f) * 0.5f, 0.85f};
                };
                for (int i = 0; i < n; ++i) m_.quad(kPath, at(k, i, run), at(k + 1u, i, next), at(k + 1u, i + 1, next), at(k, i + 1, run));
                run = next;
            }
        });
    }
    // The lift's outer posts stopped in the air: down to the ground, on stones.
    void lift_posts() {
        struct Post { float x0, x1, z0, z1, low; };
        static constexpr Post posts[] = {{12173, 12229, 11901, 11960, -330}, {12736, 12785, 11617, 11669, -417}, {12173, 12229, 11591, 11662, -342}, {12524, 12590, 11305, 11364, -490}, {12902, 12952, 11617, 11669, -414}, {12918, 12952, 11934, 11976, -414}, {12751, 12785, 11934, 11976, -417},
                                         {11814, 11844, 11946, 11988, -194}, {11931, 11965, 11927, 11965, -203}, {12281, 12324, 12064, 12099, -327}, {12529, 12558, 12080, 12118, -413}, {12540, 12573, 11917, 11960, -387}, {12398, 12429, 12080, 12125, -354}, {12109, 12152, 12052, 12097, -270}};
        round_the_village([&] {
            for (const Post &p : posts) {
                const float x = (p.x0 + p.x1) * 0.5f, z = (p.z0 + p.z1) * 0.5f, ground = std::max(village_.under(x, z, p.low + 30.0f), apron_y(x, z));
                if (ground > p.low + 4.0f) continue;
                const float top = p.low + 6.0f, foot = ground - 30.0f;
                // (They lean a little: the measures are of the whole post, half as wide again as it is.)
                m_.box(kWood, {x, (top + foot) * 0.5f, z}, Vec{(p.x1 - p.x0) * 0.28f, 0, 0}, kUp * ((top - foot) * 0.5f), Vec{0, 0, (p.z1 - p.z0) * 0.28f}, kPlanks, 0.7f);
                boulder({x, ground - 6.0f, z}, 46.0f, static_cast<int>(x), 0.8f);
            }
        });
    }
    void range(const Bytes &pmo) {
        const std::vector<ModelTriangle> own = model_triangles(pmo, kMountain.mesh);
        // Turned about the lane (degrees clockwise). The range runs from 61
        // degrees west of north to 24 east, where it is cut off sheer: every
        // other copy is mirrored, so that cut ends stand behind one another.
        struct Copy { float turn, size; bool mirrored; float haze; };
        for (const Copy &c : {Copy{44.0f, 1.0f, true, 0.0f}, {150.0f, 0.95f, false, 0.0f}, {193.0f, 1.0f, true, 0.0f}, {270.0f, 0.93f, false, 0.0f},
                              // and farther ones behind, paler
                              {112.0f, 1.45f, false, 0.45f}, {172.0f, 1.5f, true, 0.45f}, {228.0f, 1.45f, false, 0.45f}}) {
            const float w = c.turn * 3.14159265f / 180.0f, cs = std::cos(w), sn = std::sin(w);
            for (const ModelTriangle &t : own) {
                Corner q[3];
                for (int k = 0; k < 3; ++k) {
                    const auto &p = t.corner[c.mirrored ? 2 - k : k];
                    const float x = (p.x - 14500.0f) * (c.mirrored ? -1.0f : 1.0f) * c.size, z = (p.z - 10500.0f) * c.size;
                    const float red = std::lerp(static_cast<float>(p.colour & 15u) / 15.0f, 0.82f, c.haze), blue = std::lerp(static_cast<float>((p.colour >> 8) & 15u) / 15.0f, 1.0f, c.haze);
                    // The farther ones keep their feet on the same valley floor.
                    const float y = c.haze > 0.0f ? kFloor + (p.y - kFloor) * 1.25f : p.y;
                    q[k] = {drawn_in({14500.0f + x * cs - z * sn, y, 10500.0f + x * sn + z * cs}), p.u, p.v, red, blue - red};
                }
                far_piece(t.material == kMountain.number ? kMountain : kForest, q[0], q[1], q[2], q[2]);
            }
        }
    }

    // ---- The rail along the open side, and what one can walk ----
    static float lane_at_x(float x) { float s = 0.0f; while (s < 900.0f && place(s, -walk_south(s)).x < x) s += 4.0f; return s; }   // on that side
    void rail() {
        const float from = 260.0f, to = length() - kPalisadeIn - 60.0f;
        // Both sides of the bridge's end: to the hollow's stair, and behind the smithy to the palisade.
        const auto land = [&](float s, float off) { Vec p = place(s, off); p.y = on_ground(p); return p; };
        const Vec head = rows().front().p - kUp * 5.0f, aside{0, 0, kBridgeHalf + 6.0f};
        std::vector<Vec> west{head + aside, land(22.0f, -230.0f)};
        const float gap = lane_at_x(kDownX - kDownHalf);
        for (float s = 22.0f; s < gap - 60.0f; s += 95.0f) west.push_back(land(s, -walk_south(s) - 14.0f));
        west.push_back(on_land({kDownX - kDownHalf, 0, kDownHead}));
        post_rail(west);
        std::vector<Vec> north_side{head - aside};
        const float last = north(0.0f) - 85.0f;
        for (int k = 1; k <= 4; ++k) north_side.push_back(land(14.0f, std::lerp(kBridgeHalf + 6.0f, last, static_cast<float>(k) / 4.0f)));
        post_rail(north_side);
        std::vector<Vec> posts{on_land({kDownX + kDownHalf, 0, kDownHead})};
        for (float s = from + 420.0f; s <= to; s += 210.0f) {   // from the hollow's stair on
            Vec p = place(s, -walk_south(s) - 14.0f);
            p.y = on_ground(p);
            posts.push_back(p);
        }
        for (std::size_t k = 0; k < posts.size(); ++k) {
            if (k > 0u) m_.box(kWood, posts[k] + kUp * 34.0f, Vec{7, 0, 0}, kUp * 44.0f, Vec{0, 0, 7}, kBark, 0.9f);   // (the first is the stair's)
            if (k + 1u == posts.size()) continue;
            m_.log(posts[k] + kUp * 62.0f, posts[k + 1u] + kUp * (58.0f + 8.0f * hash(static_cast<int>(k))), 7, 0.95f);
        }
    }
    // A fence of boards no one sees over, through these feet.
    void screen_fence(const std::vector<Vec> &feet, int seed) {
        constexpr float kHigh = 232.0f, kUnder = 22.0f;
        constexpr std::size_t kPieces = 3u;   // so many to one that fades
        for (std::size_t k = 0; k + 1u < feet.size(); ++k) {
            if (k % kPieces == 0u) {
                const std::size_t to = std::min(k + kPieces, feet.size() - 1u);
                float top = -1e9f;
                for (std::size_t j = k; j <= to; ++j) top = std::max(top, feet[j].y + kHigh + 12.0f);
                m_.screen(feet[k], feet[to], top);
            }
            const Vec a = feet[k], d = feet[k + 1u] - a;
            const Vec flat = unit(Vec{d.x, 0, d.z}), out = cross(kUp, flat);
            const int boards = std::max(1, static_cast<int>(std::lround(std::hypot(d.x, d.z) / 62.0f)));
            for (int j = 0; j < boards; ++j) {
                const float t = (static_cast<float>(j) + 0.5f) / static_cast<float>(boards), h = 3.0f * hash(seed + static_cast<int>(k) * 17 + j);
                m_.box(kWood, a + d * t + kUp * (0.5f * (kUnder + kHigh) - 4.0f + h), d * (0.505f / static_cast<float>(boards)), kUp * (0.5f * (kHigh - kUnder)), out * (j % 2 == 0 ? 3.0f : 2.4f), kPlanks, 0.8f + 0.16f * hash(seed + static_cast<int>(k) * 29 + j * 3));
            }
            for (const float y : {48.0f, 178.0f}) m_.box(kWood, a + d * 0.5f + kUp * y, d * 0.5f, kUp * 6.0f, out * 6.5f, kBark, 0.85f);
            m_.box(kWood, a + d * 0.5f + kUp * (kHigh + 3.0f), d * 0.503f, kUp * 4.5f, out * 15.0f, kBark, 1.0f);
            for (const Vec &p : {a, feet[k + 1u]}) {
                if (&p != &a && k + 2u < feet.size()) continue;
                m_.box(kWood, p + kUp * (0.5f * kHigh - 8.0f), flat * 8.0f, kUp * (0.5f * kHigh + 8.0f), out * 8.0f, kBark, 0.9f);
            }
            wall(a, feet[k + 1u], -60.0f, 300.0f);
        }
        m_.seen(0);
    }
    static std::vector<Vec> along_line(const Vec &a, const Vec &b) {
        const int n = std::max(1, static_cast<int>(std::lround(std::hypot(b.x - a.x, b.z - a.z) / 145.0f)));
        std::vector<Vec> out;
        for (int k = 0; k <= n; ++k) out.push_back(a + (b - a) * (static_cast<float>(k) / static_cast<float>(n)));
        return out;
    }
    // What keeps the springs from the street (the owner, 2026-12-22): from the
    // arch west to the first terrace, along its upper side and a little way
    // down its open one; and east along the wall that holds the road up.
    void spring_fence() {
        const Spot g = spot(kHeadAt, -265.0f, 0);
        const float y = great_level(0);
        const Vec corner = way(6.0f, kWayHalf + 6.0f, y);
        std::vector<Vec> west = along_line(g.at(-118, 0, 0), corner);
        for (std::size_t k = 0; k + 1u < west.size(); ++k) west[k].y = on_ground(west[k]);
        screen_fence(west, 9100);
        screen_fence(along_line(corner, way(6.0f, kTerraceOut - 6.0f, y)), 9200);
        screen_fence(along_line(corner, way(150.0f, kWayHalf + 6.0f, y)), 9300);
        std::vector<Vec> east = along_line(g.at(118, 0, 0), place(3040.0f, -bank(3040.0f) + 12.0f));
        for (Vec &p : east) p.y = on_ground(p);
        for (float s = 3180.0f; s < 5610.0f; s += 140.0f) east.push_back(place(s, -bank(s) + 12.0f));
        screen_fence(east, 9400);
    }
    void edge_walls() {
        const auto &r = rows();
        std::vector<Vec> line;
        const float end = length() - kPalisadeIn - 45.0f;   // the palisade's inner side
        // Open at the hollow's stair, whose own sides go on down from there.
        const float gap_from = lane_at_x(kDownX - kDownHalf), gap_to = lane_at_x(kDownX + kDownHalf);
        std::vector<Vec> west{r.front().p - r.front().north * kBridgeHalf, place(0.0f, -walk_south(0.0f))};
        for (const Row &q : r) if (q.s > 20.0f && q.s < gap_from - 20.0f) west.push_back(place(q.s, -walk_south(q.s)));
        west.push_back(place(gap_from, -walk_south(gap_from)));
        west.push_back(on_land({kDownX - kDownHalf, 0, kDownHead}));
        for (std::size_t k = 0; k + 1u < west.size(); ++k) wall(west[k], west[k + 1u]);
        line = {on_land({kDownX + kDownHalf, 0, kDownHead}), place(gap_to, -walk_south(gap_to))};
        for (const Row &q : r) if (q.s > gap_to + 20.0f && q.s < end) line.push_back(place(q.s, -walk_south(q.s)));
        for (float o = -walk_south(end); o < walk_north(end); o += 200.0f) line.push_back(place(end, o));
        for (std::size_t j = r.size(); j-- > 0u;) if (r[j].s < end) line.push_back(place(r[j].s, walk_north(r[j].s)));
        for (std::size_t k = 0; k + 1u < line.size(); ++k) wall(line[k], line[k + 1u]);
        // The bridge's end: closed either side of it.
        const Vec head = r.front().p;
        wall(line.back(), head + r.front().north * kBridgeHalf);
    }

    // ---- The bridge from the ledge beside the Farm Lift ----
    static constexpr float kBridgeHalf = 105.0f;
    void bridge() {
        const Vec from{12690, -90, 11055}, to = rows().front().p + kUp * -5.0f;
        const float run = to.x - from.x;
        const auto deck = [&](float x) { return from + (to - from) * ((x - from.x) / run); };
        for (float x = from.x; x < to.x + 10.0f; x += 34.0f) {
            const Vec c = deck(x) - kUp * 5.0f;
            m_.box(kWood, c, Vec{15.5f, 0, 0}, kUp * 5.0f, Vec{0, 0, kBridgeHalf + 8.0f + 8.0f * hash(static_cast<int>(x))}, kPlanks, 0.85f + 0.12f * hash(static_cast<int>(x) + 7));
        }
        for (const float side : {-1.0f, 1.0f}) {
            const Vec o{0, 0, side * (kBridgeHalf + 6.0f)};
            m_.log(from + o * 0.8f - kUp * 20.0f, to + o * 0.8f - kUp * 20.0f, 13, 0.7f);
            m_.log(from + o + kUp * 72.0f, to + o + kUp * 72.0f, 7, 1.0f);
            m_.log(from + o + kUp * 38.0f, to + o + kUp * 38.0f, 5, 0.9f);
            for (int k = 0; k <= 5; ++k) {
                const Vec p = deck(from.x + run * static_cast<float>(k) / 5.0f) + o;
                m_.box(kWood, p + kUp * 34.0f, Vec{9, 0, 0}, kUp * 52.0f, Vec{0, 0, 9}, kBark, 0.95f);
            }
            // Struts down to the rock at both ends.
            m_.log(deck(from.x + run * 0.38f) + o * 0.8f - kUp * 24.0f, deck(from.x + run * 0.12f) + o * 0.7f - kUp * 380.0f, 12, 0.6f);
            m_.log(deck(from.x + run * 0.62f) + o * 0.8f - kUp * 24.0f, deck(to.x + 40.0f) + o * 0.7f - kUp * 330.0f, 12, 0.6f);
            // The village's walls end at 12800.
            wall(Vec{12760, -90, 11055 + side * kBridgeHalf}, to + Vec{0, 0, side * kBridgeHalf});
        }
        // What it stands on: a pier of laid stone at either end, down into the rock.
        const auto pier = [&](float x0, float x1, float top, float low) {
            const float half = kBridgeHalf + 26.0f;
            const Vec k[4] = {{x0, 0, 11055 - half}, {x1, 0, 11055 - half}, {x1, 0, 11055 + half}, {x0, 0, 11055 + half}};
            for (std::size_t j = 0; j < 4u; ++j) {
                const Vec a = k[j], d = k[(j + 1u) % 4u];
                const float w = std::hypot(d.x - a.x, d.z - a.z) / 260.0f, l = j == 1u ? 0.7f : 0.62f;
                for (float y = top; y > low; y -= 220.0f) {
                    const float y1 = std::max(low, y - 220.0f), out = 1.0f + (top - y) * 0.00016f, out1 = 1.0f + (top - y1) * 0.00016f, dark = 1.0f - (top - y) * 0.0006f, dark1 = 1.0f - (top - y1) * 0.0006f;
                    const Vec c{(x0 + x1) * 0.5f, 0, 11055};
                    const auto at = [&](const Vec &q, float o, float h) { Vec r = c + (q - c) * o; r.y = h; return r; };
                    m_.quad(kStone, {at(a, out, y), 0, 0.02f, l * dark}, {at(d, out, y), w, 0.02f, l * dark}, {at(d, out1, y1), w, 0.02f + (y - y1) / 260.0f, l * dark1}, {at(a, out1, y1), 0, 0.02f + (y - y1) / 260.0f, l * dark1});
                }
            }
            m_.quad(kStone, {k[0] + kUp * top, 0, 0, 0.9f}, {k[1] + kUp * top, 0.5f, 0, 0.9f}, {k[2] + kUp * top, 0.5f, 1, 0.9f}, {k[3] + kUp * top, 0, 1, 0.9f});
            m_.box(kWood, {(x0 + x1) * 0.5f, top + 6.0f, 11055}, Vec{0, 0, half + 10.0f}, kUp * 8.0f, Vec{14, 0, 0}, kBark, 0.75f);
        };
        if (with_round()) pier(from.x - 60.0f, from.x + 95.0f, from.y - 24.0f, -760.0f);
        if (with_round()) pier(to.x - 60.0f, to.x + 70.0f, to.y - 24.0f, -760.0f);
        // Boards from the snow up on to it, and stones by the corners.
        for (int k = 0; k < 4; ++k) {
            const float x = from.x - 26.0f - 34.0f * static_cast<float>(k);
            m_.box(kWood, {x, from.y - 5.0f - 3.5f * static_cast<float>(k + 1), 11055}, Vec{15.5f, -1.6f, 0}, kUp * 5.0f, Vec{0, 0, kBridgeHalf + 4.0f + 9.0f * hash(k + 60)}, kPlanks, 0.85f + 0.1f * hash(k + 61));
        }
        for (const auto &[x, z, size] : {std::array{12640.0f, 11055.0f - 165.0f, 58.0f}, {12720.0f, 11055.0f - 172.0f, 74.0f}, {12630.0f, 11055.0f + 172.0f, 64.0f}, {12715.0f, 11055.0f + 180.0f, 80.0f}}) {
            const float y = village_.under(x, z, 20.0f);
            boulder({x, y > -1e8f ? std::max(y, -230.0f) : -190.0f, z}, size, static_cast<int>(x + z), 0.9f);
        }
        // One walks the ledge's own floor to kLaneFrom, and this from there.
        const Vec a = deck(kLaneFrom - 2.0f), half{0, 0, 230};
        floor(a - half, a + half, to + half + Vec{30, 0, 0}, to - half + Vec{30, 0, 0});
    }

    Maker m_;
    Lane &out_;
    VillageGround village_;
    static inline const VillageGround *ground_ = nullptr;   // while one is building
    std::vector<float> apron_;
};

// The pool's water and steam, as pieces of the game's own second model of the
// village (20 meshes, among them its pool: mesh 6 the water, 8 the steam, 5
// the falls), so that the game moves them as it moves its own.
constexpr Material kWater{6, 0, 33}, kSteam{8, 0, 41}, kLowSteam{8, 2, 41}, kFalls{5, 0, 32};

} // namespace

// A sheet of steam standing at a place: thin below, above and at both ends.
// Flat: one bent like an S, or turned as it rises, folds over itself from the
// side, and the fold is a hard edge. And thin: a dense one seen edge-on is a
// bright line. So many thin ones at different turns make the steam.
static void sheet(Maker &steam, const Material &m, const Vec &o, const Vec &along, const Vec &north, float turn, float half, float high, float thick) {
    const float w = turn * 0.0174533f;
    const Vec x = along * std::cos(w) + north * std::sin(w);
    constexpr int across = 4, up = 3;
    static constexpr float thin[up + 1] = {0.0f, 1.0f, 0.7f, 0.0f}, ends[across + 1] = {0.0f, 0.5f, 1.0f, 0.5f, 0.0f};
    const auto corner = [&](int i, int j) {
        const float a = static_cast<float>(i) / across, h = static_cast<float>(j) / up;
        // Wider as it rises.
        return Corner{o + x * ((a * 2.0f - 1.0f) * half * (0.75f + 0.25f * h)) + kUp * (2.0f + h * high), 0.75f * (1.0f - h), 0.02f + 0.96f * a, 1.0f, 0.0f, 0.0f, thick * thin[j] * ends[i]};
    };
    for (int i = 0; i < across; ++i)
        for (int j = 0; j < up; ++j) steam.quad(m, corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1));
}
static void sheet(Maker &steam, const Material &m, float s, float off, float y, float turn, float half, float high, float thick) {
    const Row r = row_at(s);
    Vec o = place(s, off);
    o.y = y;
    sheet(steam, m, o, r.along, r.north, turn, half, high, thick);
}

namespace {

// Hot spring water. The game's own green texture with a milky blue added to it
// (add_colour), in coats: the game draws it after the people and by its alpha,
// so what is just under the first coat shows through it, and what is deep does not.
struct Spring {
    explicit Spring(const std::vector<std::uint8_t> &second) : water(second, 6), shine(second, 6), falls(second, 5), steam(second, 8) {}
    Maker water, shine, falls, steam;

    static Corner coat(const Vec &p, float u, float v, float r, float g, float b, float alpha) { return {p, u, v, g, b - g, r - g, alpha}; }
    static Corner deep(const Vec &p) { return coat(p, p.x / 560.0f, p.z / 560.0f, 0.0f, 0.07f, 0.2f, 1.0f); }
    static Corner middle(const Vec &p) { return coat(p, -p.x / 430.0f, p.z / 430.0f, 0.07f, 0.2f, 0.33f, 0.47f); }
    static Corner top(const Vec &p, float alpha = 0.47f) { return coat(p, p.z / 350.0f, p.x / 350.0f, 0.13f, 0.33f, 0.4f, alpha); }
    // Light on it: the fall's white streaks, lying flat.
    static Corner glint(const Vec &p, float alpha = 0.27f) { return coat(p, (p.x * 0.88f + p.z * 0.48f) / 330.0f, (p.z * 0.88f - p.x * 0.48f) / 210.0f, 0.2f, 0.27f, 0.27f, alpha); }

    // A round pool: edge(angle, how far out, how far up) is a place in it.
    template <class Edge> void pool(int n, float out, const Edge &edge) {
        const auto ring = [&](Maker &m, const Material &what, float a, float up_a, float b, float up_b, const auto &corner) {
            for (int k = 0; k < n; ++k) {
                const float t0 = 6.2831853f * static_cast<float>(k) / static_cast<float>(n), t1 = 6.2831853f * static_cast<float>(k + 1) / static_cast<float>(n);
                if (b == 0.0f) m.triangle(what, corner(edge(t0, a * out, up_a), a), corner(edge(t1, a * out, up_a), a), corner(edge(t0, 0.0f, up_b), b));
                else m.quad(what, corner(edge(t0, a * out, up_a), a), corner(edge(t1, a * out, up_a), a), corner(edge(t1, b * out, up_b), b), corner(edge(t0, b * out, up_b), b));
            }
        };
        const auto bed = [](const Vec &p, float) { return deep(p); };
        ring(water, kWater, 1.0f, -4.0f, 0.82f, -30.0f, bed);   // shallow at the rim
        ring(water, kWater, 0.82f, -30.0f, 0.0f, -34.0f, bed);
        ring(water, kWater, 1.0f, -14.0f, 0.0f, -14.0f, [](const Vec &p, float) { return middle(p); });
        ring(water, kWater, 1.0f, 0.0f, 0.0f, 0.0f, [](const Vec &p, float) { return top(p); });
        for (const auto &[a, b] : {std::pair{1.0f, 0.5f}, std::pair{0.5f, 0.0f}}) ring(shine, kFalls, a, 0.0f, b, 0.0f, [](const Vec &p, float r) { return glint(p, r > 0.9f ? 0.4f : 0.27f); });
    }
    // Water between four places, with its bed so far down (0: the ground shows
    // through). Its first side (a, b) or its other one can be thinner, down to nothing.
    void lie(const Vec &a, const Vec &b, const Vec &c, const Vec &d, float down = 0.0f, float first = 1.0f, float other = 1.0f) {
        const Vec under = kUp * down;
        if (down > 0.0f) water.quad(kWater, deep(a - under), deep(b - under), deep(c - under), deep(d - under));
        const float alpha = down > 0.0f ? 0.6f : 0.8f;
        water.quad(kWater, top(a, alpha * first), top(b, alpha * first), top(c, alpha * other), top(d, alpha * other));
        shine.quad(kFalls, glint(a, 0.4f * first), glint(b, 0.4f * first), glint(c, 0.4f * other), glint(d, 0.4f * other));
    }
    // Water that falls from a lip: a body with ragged, thin sides, white streaks
    // running down it, and foam and a little steam where it lands.
    void fall(const Vec &lip, const Vec &side, const Vec &out_to, float high, float half, float reach, int seed) {
        static constexpr float down[] = {0.0f, 0.12f, 0.35f, 0.6f, 0.85f, 1.0f}, across[] = {-1.0f, -0.5f, 0.5f, 1.0f};
        constexpr int rows = static_cast<int>(std::size(down)), columns = static_cast<int>(std::size(across));
        const auto at = [&](int i, int j, float wide, float before) {
            const float h = down[j], ragged = wide * (i == 0 || i == columns - 1 ? 0.65f + 0.6f * hash(seed + j * 7 + (i == 0 ? 0 : 3)) : 1.0f);
            return lip + side * (across[i] * half * ragged) + out_to * (reach * std::sqrt(h) + before) - kUp * (high * h);
        };
        const auto coat_of = [&](Maker &m, const Material &what, float wide, float before, const auto &corner) {
            for (int j = 0; j + 1 < rows; ++j)
                for (int i = 0; i + 1 < columns; ++i)
                    m.quad(what, corner(i, j, at(i, j, wide, before)), corner(i + 1, j, at(i + 1, j, wide, before)), corner(i + 1, j + 1, at(i + 1, j + 1, wide, before)), corner(i, j + 1, at(i, j + 1, wide, before)));
        };
        // It ends in the foam: cut off there, its front was a line across the water.
        const auto thin = [&](int i, int j) { return i == 0 || i == columns - 1 ? 0.0f : j == rows - 1 ? 0.2f : 1.0f; };
        coat_of(water, kWater, 1.0f, 0.0f, [&](int i, int j, const Vec &p) { return coat(p, 0.2f * across[i] + 0.3f, high / 300.0f * down[j], 0.2f, 0.33f, 0.4f, 0.8f * thin(i, j)); });
        // The texture is clear at its two ends: two coats, one's middle over the other's end.
        // Seen from above, their full first row was a bright bar across the channel.
        const auto white = [&](int i, int j) { return 0.87f * (j == 0 ? 0.4f : 1.0f) * thin(i, j); };
        coat_of(falls, kFalls, 1.1f, 1.5f, [&](int i, int j, const Vec &p) { return coat(p, 0.5f + 0.8f * across[i], 0.02f + 0.96f * down[j], 0.07f, 0.13f, 0.13f, white(i, j)); });
        coat_of(falls, kFalls, 0.9f, 3.0f, [&](int i, int j, const Vec &p) { return coat(p, 0.8f + 0.6f * across[i], 0.5f + 0.96f * down[j], 0.07f, 0.13f, 0.13f, white(i, j)); });
        const Vec foot = lip + out_to * reach - kUp * (high - 1.0f);
        constexpr int n = 9;
        for (const auto &[wide, alpha, from] : {std::tuple{2.0f, 0.87f, 0.0f}, std::tuple{1.5f, 1.0f, 0.5f}})   // one is there while the other is clear
            for (int k = 0; k < n; ++k) {
                const auto spot_at = [&](int i, float r) {
                    const float t = 6.2831853f * static_cast<float>(i % n) / n, x = std::cos(t) * r, z = std::sin(t) * r;
                    const float far = 0.85f + 0.3f * hash(seed + 40 + i % n);
                    return coat(foot + side * (x * half * wide * far) + out_to * (z * (10.0f + 0.5f * half) * wide * far), 0.5f + 0.45f * x, 0.5f + from + 0.3f * z, 0.13f, 0.2f, 0.2f, r > 0.9f ? 0.0f : alpha);
                };
                falls.triangle(kFalls, spot_at(k, 0.0f), spot_at(k, 1.0f), spot_at(k + 1, 1.0f));
            }
        if (high > 30.0f) sheet(steam, kLowSteam, foot + out_to * 8.0f, side, out_to, 38.0f, half * 1.7f, 26.0f + 0.4f * high, 0.33f);
    }
    // Steam over a pool: sheets all round the compass, and a mist on the water.
    void steam_over(const Vec &o, const Vec &x, const Vec &z, float half_x, float half_z, int seed) {
        constexpr int n = 8;
        for (int k = 0; k < n; ++k) {
            const float t = 6.2831853f * (static_cast<float>(k) + 0.5f * hash(seed + k)) / n, r = k % 3 == 0 ? 0.2f : 0.55f;
            const bool tall = k % 2 == 0;
            sheet(steam, tall ? kSteam : kLowSteam, o + x * (std::cos(t) * r * half_x) + z * (std::sin(t) * r * half_z), x, z, 71.0f * static_cast<float>(k) + 25.0f * hash(seed + 20 + k),
                  (tall ? 105.0f : 90.0f) + 30.0f * hash(seed + 40 + k), tall ? 210.0f + 90.0f * hash(seed + 60 + k) : 105.0f, tall ? 0.24f : 0.3f);
        }
        constexpr int m = 10;
        for (int k = 0; k < m; ++k) {
            const auto mist = [&](int i, float r) {
                const float t = 6.2831853f * static_cast<float>(i % m) / m, a = std::cos(t) * r, b = std::sin(t) * r;
                return Corner{o + x * (a * half_x * 0.8f) + z * (b * half_z * 0.8f) + kUp * 9.0f, 0.5f + 0.5f * a, 0.5f + 0.48f * b, 1.0f, 0.0f, 0.0f, r > 0.9f ? 0.0f : 0.33f};
            };
            steam.triangle(kLowSteam, mist(k, 0.0f), mist(k, 0.6f), mist(k + 1, 0.6f));
            steam.quad(kLowSteam, mist(k, 0.6f), mist(k, 1.0f), mist(k + 1, 1.0f), mist(k + 1, 0.6f));
        }
    }
    // The colour of a corner added to the texture's, not multiplied with it (which
    // only darkens): TFUNC before the piece, and the game's own after it.
    static void add_colour(std::vector<ExtraGroup> &groups) {
        for (ExtraGroup &g : groups)
            for (const auto &[word, what] : {std::pair{kFadeOn, 0xC9000104u}, std::pair{kFadeOff, 0xC9000100u}}) std::memcpy(g.block.data() + word * 4u, &what, 4u);
    }
    std::vector<ExtraGroup> finish() const {
        std::vector<ExtraGroup> out;
        water.finish(out);
        shine.finish(out);
        falls.finish(out);
        add_colour(out);
        steam.finish(out);
        return out;
    }
};

} // namespace

std::vector<ExtraGroup> spring_groups(const std::vector<std::uint8_t> &second) {
    Spring spring(second);
    // The smithy's smoke.
    for (const float turn : {14.0f, 74.0f, 134.0f}) sheet(spring.steam, kSteam, kSmithyAt + kForgeX, kSmithyOff - kForgeZ, place(kSmithyAt, kSmithyOff).y + kChimneyHigh - 20.0f, turn, 60.0f, 260.0f, 0.4f);
    for (const Pool &q : kPools) {
        const float y = bath_water(q);
        const auto at = [&](float t, float r, float up) { const auto [s, o] = bath_edge(q, t, r); Vec p = place(s, o); p.y = y + up; return p; };
        spring.pool(24, 1.04f, at);
        const Row row = row_at(q.s);
        const Vec middle = at(0.0f, 0.0f, 0.0f);
        const auto reach = [&](float t) { const Vec d = at(t, 1.0f, 0.0f) - middle; return std::hypot(d.x, d.z); };
        spring.steam_over(middle, row.along, row.north, reach(0.0f), reach(1.5707963f), 5000 + static_cast<int>(q.s));
        // What falls from the spout.
        const Vec lip = at(0.12f, 0.86f, 84);
        spring.fall(lip, row.north, unit(at(0.12f, 0.5f, 84) - lip), 84.0f, 10.0f, 16.0f, 5100 + static_cast<int>(q.s));
    }
    // The great pools: what runs out of one goes along its terrace, over the edge and into the next.
    for (int k = 0; k < kGreat; ++k) {
        const float level = great_level(k), y = level - 5.0f, first = kTierLong * static_cast<float>(k), mid_u = first + kGreatU, last = first + kTierLong;
        spring.pool(36, 0.95f, [&](float t, float r, float up) { return great_edge(k, t, r, y + up); });
        // A channel from u0 to u1, lost in the pool at the end that is in it.
        const auto run = [&](float u0, float u1, float v, bool in) {
            const auto part = [&](float a, float b, float at_a, float at_b) {
                spring.lie(way(a, v - kRunnelHalf, level + 3.0f), way(a, v + kRunnelHalf, level + 3.0f), way(b, v + kRunnelHalf, level + 3.0f), way(b, v - kRunnelHalf, level + 3.0f), 0.0f, at_a, at_b);
            };
            constexpr float lost = 18.0f;
            if (in) { part(u0, u1 - lost, 1.0f, 1.0f); part(u1 - lost, u1, 1.0f, 0.0f); }
            else { part(u0, u0 + lost, 0.0f, 1.0f); part(u0 + lost, u1, 1.0f, 1.0f); }
        };
        if (k == 0) run(-6.0f, kGreatU - 0.8f * kGreatHalfU, kStreamIn, true);
        else run(first, mid_u - 0.93f * kGreatHalfU, kGreatV, true);
        run(mid_u + 0.93f * kGreatHalfU, last + 3.0f, kGreatV, false);
        spring.fall(way(last + 3.0f, kGreatV, level + 3.0f), kOpenWay, kAlongWay, level - great_level(k + 1), kRunnelHalf, 17.0f, 5200 + 31 * k);
        spring.steam_over(way(mid_u, kGreatV, y), kAlongWay, kOpenWay, kGreatHalfU, kGreatHalfV, 5300 + 97 * k);
    }
    {   // and the last of it
        const Vec o = way(kTierLong * kGreat + 62.0f, kGreatV, great_level(kGreat) + 2.0f);
        const auto edge = [&](int j) { const float t = 6.2831853f * static_cast<float>(j) / 12.0f; return o + kAlongWay * (70.0f * std::cos(t)) + kOpenWay * (84.0f * std::sin(t)); };
        for (int j = 0; j < 12; j += 2) spring.lie(o, edge(j), edge(j + 1), edge(j + 2));
    }
    // The foot bath.
    {
        const Row r = row_at(kFootBathAt);
        Vec o = place(kFootBathAt, kFootBathOff);
        o.y += kFootBathHigh - 10.0f;
        const auto corner = [&](float a, float b) { return o + r.along * (a * kFootBathLong) + r.north * (b * kFootBathWide); };
        spring.lie(corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1), 20.0f);
        for (const float a : {-90.0f, 0.0f, 90.0f}) sheet(spring.steam, kLowSteam, kFootBathAt + a, kFootBathOff, o.y, a * 0.3f, 75, 95, 0.33f);
    }
    // The basins by the stairs: each one's water, what falls from it, its steam.
    for (const Cascade &q : kCascades) {
        const auto at = [&](float s, float o, float y) { Vec p = place(s, o); p.y = y; return p; };
        const Row r = row_at(q.s);
        const Vec down = unit([&] { Vec d = place(q.s, kTierFront[0]) - place(q.s, kTierFront[3]); d.y = 0; return d; }());
        for (int k = 0; k < kTiers; ++k) {
            const float y = tier_rim(q, k) - 10.0f, o0 = kTierFront[k], o1 = kTierFront[k + 1] + 2.0f, wide = q.half - 8.0f;
            spring.lie(at(q.s - wide, o0 + 8.0f, y), at(q.s + wide, o0 + 8.0f, y), at(q.s + wide, o1, y), at(q.s - wide, o1, y), 10.0f);
            spring.lie(at(q.s - 31.0f, o0 - 3.0f, y), at(q.s + 31.0f, o0 - 3.0f, y), at(q.s + 31.0f, o0 + 8.0f, y), at(q.s - 31.0f, o0 + 8.0f, y), 3.0f);   // over the edge
            const float under = k == 0 ? place(q.s, o0 - 14.0f).y + 6.0f : tier_rim(q, k - 1) - 10.0f;
            spring.fall(at(q.s, o0 - 3.0f, y), r.along, down, y - under, 28.0f, 13.0f, 5400 + static_cast<int>(q.s) + 31 * k);
            for (const float e : {-1.0f, 1.0f}) sheet(spring.steam, kLowSteam, q.s + 26.0f * e, (o0 + o1) * 0.5f, y, e * (k % 2 == 0 ? 24.0f : 52.0f), 60.0f, 115.0f, 0.33f);
        }
        const float top = tier_rim(q, kTiers - 1);
        spring.fall(at(q.s, kTierFront[kTiers] - 27.0f, top + 30.0f), r.along, down, 40.0f, 9.0f, 10.0f, 5500 + static_cast<int>(q.s));
    }
    for (int k = 0; k < 2; ++k) {
        const std::vector<Vec> line = stream_line(k);
        const auto edge = [&](std::size_t j, float side) {
            const Vec d = unit(line[std::min(j + 1u, line.size() - 1u)] - line[j == 0u ? 0u : j - 1u]);
            Vec p = place(line[j].x - d.z * side * kStreamHalf, line[j].z + d.x * side * kStreamHalf);
            p.y = stream_y(line[j].x, line[j].z) + 6.0f;
            return p;
        };
        for (std::size_t j = 0; j + 1u < line.size(); ++j) {
            spring.lie(edge(j, -1), edge(j, 1), edge(j + 1u, 1), edge(j + 1u, -1));
            if (j % 5u == 2u) sheet(spring.steam, kLowSteam, line[j].x, line[j].z, stream_y(line[j].x, line[j].z) + 6.0f, 20.0f - 9.0f * static_cast<float>(j % 4u), 80.0f, 70.0f, 0.27f);
        }
        if (k == 0)   // over the wall's edge, into the first great pool
            spring.fall(edge(line.size() - 1u, 0), row_at(kStreamEnd).along, row_at(kStreamEnd).north * -1.0f, 13.0f, 26.0f, 14.0f, 5600);
    }
    return spring.finish();
}

// A stair's middle: its foot (0) to its head (1), off the lane.
float stair_middle(int k) { const auto [a, b] = stair_rows(kStairs[k]); return (rows()[static_cast<std::size_t>(a)].s + rows()[static_cast<std::size_t>(b)].s) * 0.5f; }
LanePlace lane_stair(int k, float up) {
    const float s = stair_middle(k);
    const Vec p = place(s, std::lerp(stair_foot(kStairs[k], s) - 60.0f, stair_head(kStairs[k], s) + 170.0f, up));
    return {p.x, p.y, p.z};
}
LanePool lane_cascade(int k, int tier) { return {kCascades[k].s, tier == 0 ? kTierFront[0] : (kTierFront[tier] + kTierFront[tier + 1]) * 0.5f + 6.0f, kCascades[k].half, 0}; }
float lane_cascade_floor(int k, int tier) { return tier_rim(kCascades[k], tier) - basin_deep(tier); }
LanePlace lane_in_pool(int k, float a, float b) {
    const int tier = k - static_cast<int>(std::size(kPools));
    Vec p;
    if (tier >= 0) p = way(kTierLong * static_cast<float>(tier) + kGreatU + a * kGreatHalfU, kGreatV - b * kGreatHalfV, great_level(tier) - kGreatDeep);
    else { const Pool &q = kPools[k]; p = place(q.s + a * q.along, q.off + b * q.across); }
    return {p.x, p.y, p.z};
}
LanePlace lane_way_bench(int tier, float along) {
    const Vec p = way(kTierLong * static_cast<float>(tier) + kLanding - 45.0f, -330.0f + along, great_level(tier));
    return {p.x, p.y, p.z};
}
LanePlace lane_way(float down, float aside) {
    const int tier = std::clamp(static_cast<int>(std::floor(down / kTierLong)), 0, kGreat);
    const Vec p = way(down, aside, great_level(tier));
    return {p.x, p.y, p.z};
}
int lane_wares(int k) {
    if (k == kLaneSmithy) return 5;
    const int tier = k - static_cast<int>(std::size(kStalls));
    return tier >= 0 ? kWayWares[tier] : kStalls[static_cast<std::size_t>(k)].kind;
}
LanePlace lane_stall(int k, float out, float aside) {
    if (k == kLaneSmithy) {
        const Row r = row_at(kSmithyAt);
        Vec p = place(kSmithyAt, kSmithyOff) - r.north * (kSmithyFront + out) + r.along * aside;
        const Vec on = place(kSmithyAt + aside, kSmithyOff - kSmithyFront - out);
        p.y = out < 60.0f ? place(kSmithyAt, kSmithyOff).y + 14.0f : on.y;
        return {p.x, p.y, p.z};
    }
    const int tier = k - static_cast<int>(std::size(kStalls));
    if (tier >= 0) {
        const Vec p = way(kTierLong * static_cast<float>(tier) + kWayStallU - aside, kWayStallV + out, great_level(tier));
        return {p.x, p.y, p.z};
    }
    const Stall &q = kStalls[static_cast<std::size_t>(k)];
    const Vec p = place(q.s + aside, q.off - out);
    return {p.x, p.y, p.z};
}
bool lane_opens(const float *p) {
    for (int k = 0; k < 9; k += 3)
        if (std::fabs(p[k] - 12670.0f) > 2.0f || p[k + 2] < 10805.0f || p[k + 2] > 11307.0f) return false;
    return true;
}

LanePlace lane_place(float along, float off) {
    const Vec p = place(along, off);
    return {p.x, p.y, p.z};
}
float lane_length() { return length(); }
LanePlace lane_top(float along, float in) { return lane_place(along, top_brink(along) + in); }
LanePlace lane_hollow(float x, float z) { return {x, hollow_y(x, z), z}; }
LanePlace lane_down(float out) {   // along the stair to the hollow: 0 its head, 1 its foot
    return {kDownX, std::lerp(row_at(kDownX - 13445.0f).p.y, kHollowHigh, out), std::lerp(kDownHead, kDownFoot, out)};
}
// A house's middle and its own directions.
struct Frame { Vec o, x, z; };
static Frame frame(const House &h) {
    const float t = h.turn * 3.14159265f / 180.0f, c = std::cos(t), s = std::sin(t);
    if (h.hollow) return {in_hollow(h.s, h.off), {c, 0, -s}, {s, 0, c}};
    const Row r = row_at(h.s);
    return {place(h.s, h.off), r.along * c + r.north * s, r.north * -c + r.along * s};
}
bool lane_house_between(float ax, float ay, float az, float bx, float by, float bz) {
    // Each home as two boxes a little inside its walls and its roof.
    struct Block { Vec o, x, z; float half_x, half_z, top; };
    static const std::vector<Block> blocks = [] {
        std::vector<Block> out;
        for (const House &h : kHouses) {
            const auto [o, x, z] = frame(h);
            out.push_back({o, x, z, h.half_length - 15.0f, h.half_width - 15.0f, h.eaves - 15.0f});
            out.push_back({o, x, z, h.half_length - 15.0f, h.half_width * 0.4f, std::lerp(h.eaves, h.ridge, 0.4f)});
        }
        return out;
    }();
    const Vec a{ax, ay, az}, d = Vec{bx, by, bz} - a;
    for (const Block &b : blocks) {
        const Vec v = a - b.o;
        const float at[3] = {v.x * b.x.x + v.z * b.x.z, v.y, v.x * b.z.x + v.z * b.z.z};
        const float go[3] = {d.x * b.x.x + d.z * b.x.z, d.y, d.x * b.z.x + d.z * b.z.z};
        const float low[3] = {-b.half_x, -50.0f, -b.half_z}, high[3] = {b.half_x, b.top, b.half_z};
        float t0 = 0.0f, t1 = 1.0f;
        for (int k = 0; k < 3 && t0 <= t1; ++k) {
            if (std::fabs(go[k]) < 1e-4f) { if (at[k] < low[k] || at[k] > high[k]) t1 = -1.0f; continue; }
            const float p = (low[k] - at[k]) / go[k], q = (high[k] - at[k]) / go[k];
            t0 = std::max(t0, std::min(p, q));
            t1 = std::min(t1, std::max(p, q));
        }
        if (t0 < t1) return true;
    }
    return false;
}

LanePlace lane_front(int house, float along, float out) {
    const House &h = kHouses[house];
    const auto [o, x, z] = frame(h);
    const Vec p = o + x * along + z * (h.half_width + out);
    return {p.x, p.y, p.z};
}
LanePlace lane_door(int house, float out) {
    const House &h = kHouses[house];
    const float panel = 2.0f * h.half_length / (h.half_length > 320.0f ? 3.0f : 2.0f);
    return lane_front(house, -h.half_length + panel * (static_cast<float>(h.door) + 0.5f), out);
}

bool make_lane(const std::vector<std::uint8_t> &pmo, Lane &out) {
    out = Lane{};
    const std::uint32_t meshes = r32(pmo, 0x20u), remap = r32(pmo, 0x28u), materials = r32(pmo, 0x30u);
    for (const Material &m : {kPlaster, kRoof, kWood, kGrass, kDirt, kPath, kDirtEdge, kSnow, kSnowPatch, kRock, kCloth, kStone, kTree, kMountain, kForest}) {
        const std::uint32_t place = r16(pmo, meshes + static_cast<std::size_t>(m.mesh) * 0x18u + 0x12u) + m.number;
        const std::uint32_t index = remap != 0u ? pmo[remap + place] : place;
        if (const auto texture = static_cast<std::int32_t>(r32(pmo, materials + index * 16u + 8u)); texture != m.texture) {
            std::fprintf(stderr, "[lane] mesh %d material %u shows texture %d, not %d\n", m.mesh, m.number, texture, m.texture);
            return false;
        }
    }
    Builder b(pmo, out);
    b.build(pmo);
    return true;
}

} // namespace mhfu
