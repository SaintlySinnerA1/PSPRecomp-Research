// The lower lane: land, houses, a work yard and the bridge to them (see the
// header). The houses follow the hunter's house: its roof's curve, its eaves
// 345 over the floor and its ridge 710, the ridge's raised ends, the timbered
// plaster and the snow with its wooden edge.

#include "mhfu_lane.hpp"

#include "mhfu_map_parts.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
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
    kDirtEdge{9, 6, 23}, kSnow{9, 2, 28}, kSnowPatch{1, 1, 26}, kTree{3, 0, 14}, kRock{9, 8, 25}, kCloth{14, 1, 13}, kStone{14, 6, 31}, kMountain{8, 0, 17}, kForest{8, 1, 16};
constexpr int kDrawnIn = 14;  // the mesh the pieces hang on: the last one the village shows

// A part of a texture.
struct Rect { float u0, v0, u1, v1; };
constexpr Rect kPlanks{0.51f, 0.0f, 0.83f, 0.39f}, kBark{0.0f, 0.62f, 0.86f, 0.94f}, kDoor{0.0f, 0.0f, 0.255f, 0.48f},
    kEaves{0.27f, 0.78f, 0.99f, 0.98f}, kRake{0.0f, 0.0f, 0.2f, 0.75f}, kRoofSnow{0.27f, 0.02f, 0.99f, 0.68f},
    kPlainWall{0.58f, 0.34f, 0.93f, 0.66f}, kSheet{0.42f, 0.11f, 0.86f, 0.33f}, kHide{0.76f, 0.52f, 0.98f, 0.98f};

struct Corner { Vec p; float u, v, light, blue = 0.0f; };

class Maker {
public:
    explicit Maker(const Bytes &pmo) {
        for (std::size_t k = 0; k < 3u; ++k) scale_[k] = rf(pmo, 0x10u + 4u * k);
        for (std::size_t k = 0; k < 2u; ++k) uv_scale_[k] = rf(pmo, r32(pmo, 0x20u) + kDrawnIn * 0x18u + 4u * k);
    }
    void quad(const Material &m, const Corner &a, const Corner &b, const Corner &c, const Corner &d) {
        const float du = std::floor(std::min({a.u, b.u, c.u, d.u}) + 1e-3f), dv = std::floor(std::min({a.v, b.v, c.v, d.v}) + 1e-3f);
        Part *part = &parts_[{m.mesh, m.number, seen_}].emplace_front_if_full();
        const auto base = static_cast<std::uint16_t>(part->vertices.size() / 12u);
        for (const Corner &q : {a, b, c, d}) {
            const auto uv = [](float v, float s) { return static_cast<std::uint16_t>(std::clamp(std::lround(v / s * 32768.0f), 0l, 65535l)); };
            const auto level = static_cast<std::uint16_t>(std::clamp(std::lround(q.light * 15.0f), 0l, 15l));
            put16(part->vertices, uv(q.u - du, uv_scale_[0]));
            put16(part->vertices, uv(q.v - dv, uv_scale_[1]));
            const auto cold = static_cast<std::uint16_t>(std::clamp(std::lround((q.light + q.blue) * 15.0f), 0l, 15l));
            put16(part->vertices, static_cast<std::uint16_t>(0xF000u | cold << 8 | level << 4 | level));
            const float p[3] = {q.p.x, q.p.y, q.p.z};
            for (std::size_t k = 0; k < 3u; ++k)
                put16(part->vertices, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(std::lround(p[k] / scale_[k] * 32768.0f), -32768l, 32767l))));
        }
        for (const int k : {0, 1, 2, 0, 2, 3}) part->indexes.push_back(static_cast<std::uint16_t>(base + k));
        triangles += 2;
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
        for (const auto &[key, list] : parts_)
            for (const Part &p : list.parts) {
                const auto &[mesh, material, seen] = key;
                const Plane side = seen == kFromLane ? Plane{1, 0, 0, kLaneSide} : seen == kFromVillage ? Plane{-1, 0, 0, -kLaneSide} : Plane{};
                out.push_back(faced_group(kDrawnIn, material, p.vertices, p.indexes, side, {}, seen == 0 ? 0u : seen == kFromLane ? kMark : kMarkTurned));
                out.back().material_mesh = mesh;
            }
    }
    // What is made from here on is drawn: always (0), only while the eye is on
    // the lane's side, or from the village's side only while the player has
    // turned the camera from the game's own view.
    static constexpr int kFromLane = 1, kFromVillage = 2;
    static constexpr float kLaneSide = 13300.0f;
    void seen(int how) { seen_ = how; }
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
    std::map<std::tuple<int, std::uint8_t, int>, Parts> parts_;
    int seen_ = 0;
};

// ---- The lay of the land ----
// The lane's middle, from the bridge's end eastwards, and its height there.
struct Row { Vec p, along, north; float s; };
constexpr float kRowEvery = 125.0f;
const std::vector<Row> &rows() {
    static const std::vector<Row> list = [] {
        static constexpr Vec knots[] = {{13450, -95, 11055}, {13950, -130, 11080}, {14550, -190, 11350}, {15150, -240, 11780}, {15800, -255, 11980},
                                        {16500, -245, 11830}, {17150, -215, 11560}, {17800, -190, 11450}, {18350, -180, 11520}};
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
// How far the land reaches either side, and how far one can walk.
float ends(float s) { return smooth(-250.0f, 700.0f, s) * smooth(length() + 250.0f, length() - 700.0f, s); }
float south(float s) { return 260.0f + 170.0f * ends(s) + 480.0f * smooth(750.0f, 350.0f, std::fabs(s - kYardAt)) + 40.0f * std::sin(s / 310.0f); }
float north(float s) { return 420.0f + 1500.0f * ends(s) + 70.0f * std::sin(s / 420.0f); }
float walk_south(float s) { return south(s) - 90.0f; }
float walk_north(float s) { return std::min(north(s) - 170.0f, 930.0f); }

// ---- What stands on it ----
// A house: where (along, off the lane), turned from facing the lane, its half
// length and width of wall, heights over its floor, and what is built on.
struct House {
    float s, off, turn, half_length, half_width, eaves, ridge;
    int door;          // which panel of the front has it
    unsigned windows;  // one bit a panel of the front
    float porch;       // the covered entry's depth (0: none)
    int lean_to;       // -1, 1: at that end; 0: none
    bool walked;       // the hunter can come up to it
};
constexpr House kHouses[] = {
    // The first block: a family home, and the hunters' cottage by the yard.
    {1180, 600, 4, 330, 225, 330, 650, 1, 0b0100, 190, 0, true},
    {2720, 560, -10, 250, 195, 285, 540, 0, 0b0010, 0, 1, true},
    // More homes along the lane.
    {4010, 600, 8, 270, 205, 315, 600, 0, 0b0010, 160, 0, true},
    {4830, 520, -8, 260, 200, 300, 570, 1, 0b0001, 0, 0, true},
    // Up the hill behind them.
    {560, 1330, 14, 270, 205, 315, 600, 1, 0b0001, 0, 0, false},
    {1880, 1480, -6, 300, 215, 325, 630, 0, 0b0010, 0, 0, false},
    {3480, 1470, 10, 290, 210, 320, 620, 1, 0b0001, 0, -1, false},
    {4420, 1420, -8, 280, 205, 315, 600, 0, 0b0010, 150, 0, false},
};

float ground_only(float s, float off) {
    const float lane = row_at(s).p.y, edge = std::fabs(off);
    float y = lane - 5.0f;
    y += smooth(830.0f, 1190.0f, off) * 260.0f * ends(s);                                  // the hill
    y -= smooth(220.0f, 520.0f, -off) * 25.0f * smooth(500.0f, 900.0f, std::fabs(s - kYardAt));  // falls away to the south
    y += smooth(kPathHalf, 420.0f, edge) * smooth(600.0f, 900.0f, std::fabs(s - kYardAt) + (off > 0.0f ? 600.0f : 0.0f)) * (12.0f * std::sin(s / 170.0f + off / 260.0f) + 8.0f * std::sin(off / 130.0f - s / 330.0f));
    return y;
}
// Level under the houses.
float ground_at(float s, float off) {
    float y = ground_only(s, off);
    for (const House &h : kHouses) {
        const float ds = std::max(0.0f, std::fabs(s - h.s) - h.half_length), da = std::max(0.0f, std::fabs(off - h.off) - h.half_width);
        y = std::lerp(ground_only(h.s, h.off), y, smooth(40.0f, 230.0f, std::hypot(ds, da)));
    }
    return y;
}
Vec place(float s, float off) {
    const Row r = row_at(s);
    Vec p = r.p + r.north * off;
    p.y = ground_at(s, off);
    return p;
}

class Builder {
public:
    Builder(const Bytes &pmo, Lane &out) : m_(pmo), out_(out) {}

    void build(const Bytes &pmo) {
        land();
        yard();
        for (const House &h : kHouses) house(h);
        belongings();
        growth(pmo);
        rail();
        bridge();
        edge_walls();
        below();
        range(pmo);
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
    static float snow_line(float s) { return 1230.0f + 90.0f * std::sin(s / 240.0f) + 50.0f * std::sin(s / 97.0f); }
    static Corner planar(const Vec &p, float period, float light) { return {p, p.x / period, p.z / period, light}; }

    void land() {
        const auto &rs = rows();
        const auto offsets = [](float s) {
            const float a = south(s), b = north(s);
            std::vector<float> o{-a};
            for (const float k : {0.66f, 0.33f}) o.push_back(-kPathHalf - (a - kPathHalf) * k);
            o.push_back(-kPathHalf);
            o.push_back(kPathHalf);
            for (int k = 1; k <= 14; ++k) o.push_back(kPathHalf + (b - kPathHalf) * static_cast<float>(k) / 14.0f);
            return o;
        };
        constexpr std::size_t kPathColumn = 3;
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
                floor(a, b, e, d);
                const float l = shade(a, b, d);
                if (c == kPathColumn) {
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
        for (std::size_t j = at.size(); j-- > 0u;) rim.emplace_back(at[j].back(), rs[j].north);
        for (std::size_t c = columns - 1u; c-- > 1u;) rim.emplace_back(at.front()[c], rs.front().along * -1.0f);
        struct Ring { float out, down, v, light; };
        static constexpr Ring rings[] = {{0, 0, 0.02f, 0.85f}, {45, 150, 0.45f, 0.7f}, {70, 420, 0.98f, 0.5f}, {60, 420, 0.3f, 0.5f}, {110, 900, 0.75f, 0.32f}, {60, 1700, 0.35f, 0.16f}, {0, 2700, 0.7f, 0.05f}};
        float run = 0.0f;
        for (std::size_t k = 0; k < rim.size(); ++k) {
            const auto &[p, outward] = rim[k];
            const auto &[q, outward2] = rim[(k + 1u) % rim.size()];
            const float next = run + std::hypot(q.x - p.x, q.z - p.z) / 420.0f;
            const auto point = [&](const Vec &e, const Vec &o, const Ring &r, float along) {
                const float wave = r.out == 0.0f ? 0.0f : 45.0f * std::sin(along * 5.0f + r.down * 0.004f) + 25.0f * std::sin(along * 11.0f);
                return Corner{e + o * (r.out + wave) - kUp * r.down, along, r.v, r.light * (0.9f + 0.1f * std::sin(along * 7.0f))};
            };
            const float close = k + 1u == rim.size() ? 0.0f : next;
            for (std::size_t r = 0; r + 1u < std::size(rings); ++r) {
                if (r == 2u) continue;  // the texture starts again
                Corner a = point(p, outward, rings[r], run), b = point(q, outward2, rings[r], close), c = point(q, outward2, rings[r + 1u], close), d = point(p, outward, rings[r + 1u], run);
                b.u = c.u = next;
                m_.quad(kRock, a, b, c, d);
            }
            run = next;
        }
        // Where the hill's snow begins: blots over the edge, so that it is no line.
        for (int k = 0; k < 40; ++k) {
            const float s = length() * (static_cast<float>(k) + 0.5f) / 40.0f, o = snow_line(s) + 60.0f * hash(k + 500) - 30.0f, size = 330.0f + 130.0f * hash(k + 600);
            if (o + size * 0.5f < north(s) && s > size * 0.5f && s < length() - size * 0.5f) patch(s, o, size);
        }
        // Snow lying about.
        for (int k = 0; k < 46; ++k) {
            const float s = 200.0f + (length() - 400.0f) * (static_cast<float>(k) + hash(k + 200)) / 46.0f;
            const float o = std::lerp(-walk_south(s) + 90.0f, 880.0f, hash(k + 300)), size = 210.0f + 230.0f * hash(k + 400);
            // Off the trodden lane and the yard.
            if (std::fabs(o) < kPathHalf + size * 0.42f || std::hypot((s - kYardAt) / 1.25f, o - kYardOff) < kYardAcross + size * 0.3f) continue;
            patch(s, o, size);
        }
    }
    // A sheet over the ground, a little above it.
    void patch(float s, float off, float size) {
        constexpr int n = 5;
        // One of the four blots on the texture, the big ones.
        const bool second = hash(static_cast<int>(s + off)) > 0.5f;
        const Rect blot = second ? Rect{0.51f, 0.02f, 0.99f, 0.46f} : Rect{0.01f, 0.5f, 0.49f, 0.98f};
        const auto corner = [&](int i, int j) {
            const float u = static_cast<float>(i) / n, v = static_cast<float>(j) / n;
            Vec p = place(s + (u - 0.5f) * size, off + (v - 0.5f) * size);
            p.y = on_ground(p) + 5.0f;
            return Corner{p, std::lerp(blot.u0, blot.u1, u), std::lerp(blot.v0, blot.v1, v), 1.0f};
        };
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) m_.quad(kSnowPatch, corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1));
    }
    // The height of the land as it is drawn and walked (its triangles, not the formula).
    float on_ground(const Vec &q) const {
        float y = -1e9f;
        for (const HitsTriangle &t : out_.floor) {
            const float *p = t.p, d = (p[5] - p[8]) * (p[0] - p[6]) + (p[6] - p[3]) * (p[2] - p[8]);
            if (std::fabs(d) < 1.0f) continue;
            const float u = ((p[5] - p[8]) * (q.x - p[6]) + (p[6] - p[3]) * (q.z - p[8])) / d, w = ((p[8] - p[2]) * (q.x - p[6]) + (p[0] - p[6]) * (q.z - p[8])) / d;
            if (u >= -1e-3f && w >= -1e-3f && u + w <= 1.002f) y = std::max(y, u * p[1] + w * p[4] + (1.0f - u - w) * p[7]);
        }
        return y < -1e8f ? q.y : y;
    }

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
        sled(kYardAt + 40.0f, kYardOff - 270.0f, -12.0f);
        ore_bin(kYardAt + 330.0f, kYardOff - 60.0f, 12.0f);
        ore_bin(kYardAt + 300.0f, kYardOff - 200.0f, -8.0f);
    }

    struct Spot { Vec o, x, z; Vec at(float a, float y, float b) const { return o + x * a + z * b + kUp * y; } };
    // A place with its own directions: x along the lane, z towards it (south), turned.
    Spot spot(float s, float off, float turn) const {
        const Row r = row_at(s);
        const float t = turn * 3.14159265f / 180.0f;
        Vec o = place(s, off);
        o.y = on_ground(o);
        return {o, r.along * std::cos(t) + r.north * std::sin(t), r.north * -std::cos(t) + r.along * std::sin(t)};
    }
    void woodpile(float s, float off, float turn, int across, float width) {
        const Spot p = spot(s, off, turn);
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
    void sled(float s, float off, float turn) {
        const Spot p = spot(s, off, turn);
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
        for (int i = 0; i < n; ++i) {
            const float u0 = std::lerp(kRoofSnow.u0, kRoofSnow.u1, static_cast<float>(i) / n), u1 = std::lerp(kRoofSnow.u0, kRoofSnow.u1, static_cast<float>(i + 1) / n);
            for (const float side : {-1.0f, 1.0f}) {
                for (std::size_t k = 0; k + 1u < std::size(kCurve); ++k) {
                    const float a0 = kCurve[k].first, a1 = kCurve[k + 1u].first, v0 = std::lerp(kRoofSnow.v0, kRoofSnow.v1, a0), v1 = std::lerp(kRoofSnow.v0, kRoofSnow.v1, a1);
                    const Vec a = at(i, side * a0), b = at(i + 1, side * a0), c = at(i + 1, side * a1), d = at(i, side * a1);
                    const float l = std::min(1.0f, shade(a, b, d) + 0.05f) * (k == 1u || k == 2u ? 0.92f : 1.0f);
                    m_.quad(kRoof, {a, u0, v0, l}, {b, u1, v0, l}, {c, u1, v1, l}, {d, u0, v1, l});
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
    void panels(const Vec &a, const Vec &b, float high, int count, unsigned windows, int door, const Vec &out) {
        const Vec step = (b - a) * (1.0f / static_cast<float>(count)), up = kUp * high;
        for (int k = 0; k < count; ++k) {
            const Vec p = a + step * static_cast<float>(k), q = p + step;
            // The arched window's panel, or plain plaster between its beams.
            const bool window = (windows >> k & 1u) != 0u;
            const Rect r = window ? Rect{0.0f, 0.0f, 0.62f, 0.94f} : Rect{0.55f, 0.0f, 1.0f, 0.94f};
            m_.face(kPlaster, p, q, q + up, p + up, r, 0.95f, 0.5f);
            if (k == door) {
                const Vec mid = (p + q) * 0.5f + out * 6.0f, half = unit(step) * 58.0f;
                m_.face(kWood, mid - half, mid + half, mid + half + kUp * 200.0f, mid - half + kUp * 200.0f, kDoor, 0.95f, 0.75f);
                for (const float side : {-1.0f, 1.0f}) m_.box(kWood, mid + half * (side * 1.12f) + kUp * 102.0f, unit(step) * 8.0f, kUp * 102.0f, out * 8.0f, kBark, 0.8f);
                m_.box(kWood, mid + kUp * 208.0f, half * 1.25f, kUp * 9.0f, out * 9.0f, kBark, 0.8f);
            }
        }
    }
    void house(const House &h) {
        const Spot p = spot(h.s, h.off, h.turn);
        const float L = h.half_length, W = h.half_width, over = 80.0f;
        // The stone foot, down into the ground.
        m_.box(kStone, p.at(0, -25, 0), p.x * (L + 14.0f), kUp * 45.0f, p.z * (W + 14.0f), {0, 0, 4, 0.5f}, 0.85f);
        const Vec c[4] = {p.at(-L, 0, W), p.at(L, 0, W), p.at(L, 0, -W), p.at(-L, 0, -W)};
        const int along = h.half_length > 320.0f ? 3 : 2;
        panels(c[0], c[1], h.eaves, along, h.windows, h.door, p.z);
        panels(c[2], c[3], h.eaves, along, h.windows >> 1, -1, p.z * -1.0f);
        panels(c[1], c[2], h.eaves, 2, h.lean_to == 1 ? 0u : 1u, -1, p.x);
        panels(c[3], c[0], h.eaves, 2, h.lean_to == -1 ? 0u : 2u, -1, p.x * -1.0f);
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
        roof(p, L + over, wide, h.eaves, h.ridge, 70.0f);
        float front = W;
        if (h.porch > 0.0f) {
            // The covered entry: a small roof across the big one, on two posts.
            const float width = 2.0f * L / static_cast<float>(along), x = -L + width * (static_cast<float>(h.door) + 0.5f), deep = h.porch;
            const Spot q{p.at(x, 0, W + deep * 0.5f - 60.0f), p.z, p.x * -1.0f};
            roof(q, deep * 0.5f + 85.0f, 150.0f, h.eaves - 95.0f, h.eaves + 75.0f, 25.0f);
            for (const float side : {-1.0f, 1.0f}) {
                const Vec foot = p.at(x + side * 105.0f, 0, W + deep - 12.0f);
                m_.box(kWood, foot + kUp * ((h.eaves - 112.0f) * 0.5f), p.x * 11.0f, kUp * ((h.eaves - 112.0f) * 0.5f + 8.0f), p.z * 11.0f, kBark, 0.95f);
                m_.box(kWood, p.at(x + side * 105.0f, h.eaves - 108.0f, W + deep * 0.5f), p.x * 9.0f, kUp * 10.0f, p.z * (deep * 0.5f), kBark, 0.8f);
                if (h.walked) block(foot, p.x * 14.0f, p.z * 14.0f, 260);
            }
            // The gable over the entry.
            m_.quad(kPlaster, {p.at(x - 105, h.eaves - 100, W + deep - 8), 0.6f, 0.62f, 0.7f}, {p.at(x + 105, h.eaves - 100, W + deep - 8), 0.92f, 0.62f, 0.7f}, {p.at(x + 22, h.eaves + 60, W + deep - 8), 0.78f, 0.4f, 0.6f}, {p.at(x - 22, h.eaves + 60, W + deep - 8), 0.74f, 0.4f, 0.6f});
            m_.box(kWood, p.at(x, h.eaves - 104.0f, W + deep - 6.0f), p.x * 116.0f, kUp * 11.0f, p.z * 9.0f, kBark, 0.85f);
            for (int k = 0; k < 4; ++k) m_.box(kWood, p.at(x, 10, W + deep * (0.12f + 0.25f * static_cast<float>(k))), p.x * 112.0f, kUp * 9.0f, p.z * (deep * 0.12f), kPlanks, 0.9f);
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
    // What the two first homes have beside them.
    void belongings() {
        // The family's wood, stacked under the eaves at the west end.
        const House &f = kHouses[0], &k = kHouses[1];
        woodpile(f.s - f.half_length - 70.0f, f.off - 10.0f, f.turn + 90.0f, 6, 260.0f);
        // The hunters' gear bench by the wall, and the drying rail towards the yard.
        const Spot b = spot(k.s + 120.0f, k.off - k.half_width - 62.0f, k.turn);
        m_.box(kWood, b.at(0, 52, 0), b.x * 95.0f, kUp * 5.0f, b.z * 26.0f, kPlanks, 1.0f);
        for (const float x : {-78.0f, 78.0f}) m_.box(kWood, b.at(x, 24, 0), b.x * 7.0f, kUp * 24.0f, b.z * 22.0f, kBark, 0.8f);
        m_.box(kCloth, b.at(-40, 64, 0), b.x * 26.0f, kUp * 8.0f, b.z * 15.0f, kSheet, 0.95f);
        m_.log(b.at(10, 62, -8), b.at(78, 62, 6), 5, 0.7f);
        block(b.o, b.x * 100.0f, b.z * 30.0f, 140);
        const Spot d = spot(k.s - 400.0f, k.off - k.half_width - 60.0f, k.turn + 18.0f);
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
                m_.quad(kTree, q[0], q[1], q[2], q[2]);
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
        for (const Tree &t : {Tree{330, 640, 0.62f, 0.4f, false, false}, {1180, 1290, 0.7f, 2.0f, false, false}, {2480, 1180, 0.75f, 3.6f, false, false}, {2950, 1500, 0.8f, 1.2f, true, false},
                              {3420, 760, 0.6f, 5.0f, false, true}, {3950, 1330, 0.72f, 0.9f, false, false}, {5000, 1230, 0.7f, 2.7f, false, false}, {1980, 760, 0.62f, 4.1f, false, true}, {1300, 1720, 0.8f, 5.4f, true, false}})
            stand(t.tall ? tall : pine, t.s, t.off, t.size, t.turn, 45.0f, t.walked);
        for (int k = 0; k < 34; ++k) {
            const float s = 250.0f + 148.0f * static_cast<float>(k) + 60.0f * hash(k), up = hash(k + 90) > 0.45f ? 1.0f : -1.0f;
            const float off = up > 0.0f ? 185.0f + 120.0f * hash(k + 40) : -190.0f - 60.0f * hash(k + 40);
            if (std::fabs(s - kYardAt) < 520.0f && up < 0.0f) continue;
            if (std::any_of(std::begin(kHouses), std::end(kHouses), [&](const House &h) { return std::fabs(s - h.s) < h.half_length + 60.0f && off > h.off - h.half_width - h.porch - 40.0f; })) continue;
            stand(k % 4 == 0 ? reeds : tuft, s, off, 0.8f + 0.5f * hash(k + 7), 6.28f * hash(k + 3), 4.0f, false);
        }
        // Woods on the hillside below, south and east of the lane, in clumps.
        for (int k = 0; k < 64; ++k) {
            const float along = -900.0f + 6600.0f * hash(k / 4 + 700) + 520.0f * hash(k + 800), out = 420.0f + 2300.0f * hash(k / 4 + 900) + 480.0f * hash(k + 1000);
            const Row at = row_at(along);
            Vec to = along > length() ? at.p + at.along * (along - length() + 420.0f) + at.north * (1300.0f - out) : at.p - at.north * (south(along) + out) + at.along * std::min(0.0f, along);
            if (to.x < 13500.0f) continue;
            to.y = country(to.x, to.z) - 110.0f;
            stand_at(k % 3 == 0 ? tall : pine, to, 0.55f + 0.35f * hash(k + 1100), 6.28f * hash(k + 1200), 0.85f);
        }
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
        bool own_sky = false;
        for (const Corner *q : {&a, &b, &c, &d}) {
            const float w = std::atan2(q->p.x - 10500.0f, 10000.0f - q->p.z) * 57.29578f;
            own_sky |= w > -85.0f && w < 88.0f;
        }
        if (!own_sky) { m_.quad(m, a, b, c, d); return; }
        for (const int how : {Maker::kFromLane, Maker::kFromVillage}) { m_.seen(how); m_.quad(m, a, b, c, d); }
        m_.seen(0);
    }
    static float country(float x, float z) {
        const float d = away(x, z), down = smooth(1500.0f, 15500.0f, d);
        const float rough = std::min(1.0f, 0.12f + d / 7000.0f) * (1.0f - 0.55f * smooth(14000.0f, 19000.0f, d));
        // Far out it rises again: a ridge behind the range's copies, so that no
        // sky shows between them or under their cut ends.
        const float ridge = smooth(36000.0f, 62000.0f, d), bearing = std::atan2(x - 13350.0f, 11400.0f - z);
        const float peaks = 1300.0f * std::sin(bearing * 9.0f + 2.0f * std::sin(bearing * 4.0f)) + 900.0f * std::sin(bearing * 23.0f + d / 5200.0f);
        // Up to the lane's own rock: a hillside to stand on, not a pillar.
        const Vec c{14700, 0, 11500}, e{18000, 0, 11300}, g = e - c;
        const float k = std::clamp(((x - c.x) * g.x + (z - c.z) * g.z) / dot(g, g), 0.0f, 1.0f), near = std::hypot(x - c.x - g.x * k, z - c.z - g.z * k);
        const float hill = 1950.0f * smooth(3600.0f, 900.0f, near);
        return -2650.0f + hill + (kFloor + 2650.0f) * down + ridge * (9500.0f + peaks) +
               rough * (620.0f * std::sin(x / 1900.0f + z / 4100.0f) + 520.0f * std::sin(z / 1600.0f - x / 2700.0f) + 260.0f * std::sin(x / 640.0f + 1.0f) * std::sin(z / 760.0f));
    }
    void below() {
        // Rings round the bridge's end, from the bearing the village's views end at.
        constexpr int nr = 39, nb = 84;
        constexpr float from = 0.197f, to = 4.92f;   // clockwise from north
        const auto node = [&](int r, int b) {
            const float w = std::lerp(from, to, static_cast<float>(b) / nb), d = 350.0f * static_cast<float>(r) + 33.0f * static_cast<float>(r * r) + (r == 0 ? 0.0f : 60.0f * std::sin(5.0f * w + static_cast<float>(r)));
            const float x = 13350.0f + d * std::sin(w), z = 11400.0f - d * std::cos(w);
            return Vec{x, country(x, z), z};
        };
        for (int r = 0; r < nr; ++r)
            for (int b = 0; b < nb; ++b) {
                const Vec p[4] = {node(r, b), node(r + 1, b), node(r + 1, b + 1), node(r, b + 1)};
                const float d = away(p[0].x, p[0].z);
                const float tile = d < 3600.0f ? 425.0f : d < 7500.0f ? 1700.0f : 3400.0f;
                Corner c[4];
                for (int k = 0; k < 4; ++k) {
                    const Vec &q = p[k];
                    const Vec n = unit(cross(Vec{500, country(q.x + 500, q.z) - q.y, 0}, Vec{0, country(q.x, q.z - 500) - q.y, -500}));
                    const float l = std::clamp(0.46f + 0.5f * dot(n, unit({0.6f, 0.5f, 0.6f})), 0.36f, 1.0f);
                    // Meadow and dark woods in patches (one tile of the grass
                    // over 3400 units out there: finer, it would shimmer).
                    const float woods = std::sin(q.x / 2300.0f + 1.3f * std::sin(q.z / 3100.0f)) * std::sin(q.z / 2700.0f - q.x / 6100.0f) + 0.6f * std::sin(q.x / 1100.0f - q.z / 1300.0f);
                    const float far = smooth(5000.0f, 30000.0f, d);
                    c[k] = Corner{q, q.x / tile + 160.0f, q.z / tile + 160.0f, l * std::lerp(0.62f, 0.8f, far) * (0.82f + 0.2f * smooth(-0.5f, 0.6f, woods)), 0.03f + 0.2f * far};
                }
                for (Corner &q : c) q.p = drawn_in(q.p);
                if (d > 40000.0f) {   // the ridge: snow and rock, as the range has them
                    for (int k = 0; k < 4; ++k) {
                        const float across = static_cast<float>(k == 2 || k == 3 ? b + 1 : b), out = static_cast<float>(k == 1 || k == 2 ? r + 1 : r);
                        c[k].u = p[k].x / 9000.0f + 9.0f + 0.3f * std::sin(across * 0.7f); c[k].v = p[k].z / 9000.0f + 9.0f + 0.3f * std::sin(out * 1.9f + across); c[k].light = 0.8f; c[k].blue = 0.2f;
                    }
                    far_piece(kMountain, c[0], c[1], c[2], c[3]);
                } else far_piece(kGrass, c[0], c[1], c[2], c[3]);
            }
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
    void rail() {
        const float from = 260.0f, to = length() - 200.0f;
        std::vector<Vec> posts;
        for (float s = from; s <= to; s += 210.0f) {
            Vec p = place(s, -walk_south(s) - 14.0f);
            p.y = on_ground(p);
            posts.push_back(p);
        }
        for (std::size_t k = 0; k < posts.size(); ++k) {
            m_.box(kWood, posts[k] + kUp * 34.0f, Vec{7, 0, 0}, kUp * 44.0f, Vec{0, 0, 7}, kBark, 0.9f);
            if (k + 1u == posts.size() || k % 7u == 5u) continue;  // a gap here and there
            m_.log(posts[k] + kUp * 62.0f, posts[k + 1u] + kUp * (58.0f + 8.0f * hash(static_cast<int>(k))), 7, 0.95f);
        }
    }
    void edge_walls() {
        const auto &r = rows();
        std::vector<Vec> line;
        for (const Row &q : r) line.push_back(place(q.s, -walk_south(q.s)));
        for (std::size_t j = r.size(); j-- > 0u;) line.push_back(place(r[j].s, walk_north(r[j].s)));
        for (std::size_t k = 0; k + 1u < line.size(); ++k) wall(line[k], line[k + 1u]);
        // The bridge's end: closed either side of it.
        const Vec head = r.front().p;
        wall(line.back(), head + r.front().north * kBridgeHalf);
        wall(line.front(), head - r.front().north * kBridgeHalf);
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
        // One walks the ledge's own floor to kLaneFrom, and this from there.
        const Vec a = deck(kLaneFrom - 2.0f), half{0, 0, 230};
        floor(a - half, a + half, to + half + Vec{30, 0, 0}, to - half + Vec{30, 0, 0});
    }

    Maker m_;
    Lane &out_;
};

} // namespace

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
LanePlace lane_door(int house, float out) {
    const House &h = kHouses[house];
    const Row r = row_at(h.s);
    const float t = h.turn * 3.14159265f / 180.0f, panel = 2.0f * h.half_length / (h.half_length > 320.0f ? 3.0f : 2.0f);
    const Vec x = r.along * std::cos(t) + r.north * std::sin(t), z = r.north * -std::cos(t) + r.along * std::sin(t);
    const Vec p = place(h.s, h.off) + x * (-h.half_length + panel * (static_cast<float>(h.door) + 0.5f)) + z * (h.half_width + out);
    return {p.x, p.y, p.z};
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
