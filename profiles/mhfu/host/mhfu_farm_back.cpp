// The far side of Pokke Farm (see mhfu_map_look.cpp for how pieces are added).
//
// The farm is a small island in a lake. The game's cameras look north over it,
// and there the lake has a wooded shore, mountains and a bright sky. Behind
// them, from the steps round to the cliff, the sky's columns are painted almost
// black, and no land was built. Here the same sky is laid over the dark
// columns in the bright ones' light, and the north's own mountains and shore
// stand there once more, the other way round so that nobody sees the same view
// twice.

#include "mhfu_map_build.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace mhfu {
namespace {

using namespace map;

constexpr float kFarmX = 11700.0f, kFarmZ = 7000.0f;   // the middle of the farm's path
constexpr float kDegree = 3.14159265f / 180.0f;

float bearing(float x, float z) {  // from the farm, 0 to 360: 0 is +z, 90 is +x
    const float a = std::atan2(x - kFarmX, z - kFarmZ) / kDegree;
    return a < 0.0f ? a + 360.0f : a;
}

// The light of the bright columns at the sky's heights, as painted there.
std::uint16_t daylight(float y) {
    struct Level { float y; std::array<float, 3> c; };  // red, green, blue, of 15
    static constexpr std::array<Level, 6> levels{{{-27300, {7, 7, 8}}, {-2600, {12, 12, 14}}, {13300, {8, 9, 14}}, {23400, {7, 8, 14}}, {41700, {7, 7, 14}}, {60700, {6, 6, 15}}}};
    std::size_t k = 0;
    while (k + 2u < levels.size() && y > levels[k + 1u].y) ++k;
    const float t = std::clamp((y - levels[k].y) / (levels[k + 1u].y - levels[k].y), 0.0f, 1.0f);
    std::uint16_t c = 0xF000u;
    for (std::size_t j = 0; j < 3u; ++j)
        c = static_cast<std::uint16_t>(c | std::lround(std::lerp(levels[k].c[j], levels[k + 1u].c[j], t)) << (4u * j));
    return c;
}

// The dark columns lie between bearings 73 and 236; those two are bright.
constexpr float kSkyFrom = 73.0f, kSkyTo = 236.0f;

void farm_sky(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    Group sky(pmo, 0, 0);
    int count = 0;
    for (const ModelTriangle &t : model_triangles(pmo, 0)) {
        std::array<Group::Corner, 3> c;
        bool dark = true, below = false;
        for (std::size_t k = 0; k < 3u; ++k) {
            const auto &p = t.corner[k];
            const float b = bearing(p.x, p.z);
            const bool top = p.y > 50000.0f;   // the roof's middle belongs to every column
            // The columns are upright only about the sky's own middle: a few
            // degrees more room for the higher corners, which lie nearer.
            dark = dark && p.y > -30000.0f && (top || (b > kSkyFrom - 9.0f && b < kSkyTo + 12.0f));
            below = below || p.y < 0.0f;
            // A little nearer than the dark one, but for its ends.
            const float in = top ? 1.0f : std::clamp(std::min(b - 78.0f, 233.0f - b) / 10.0f, 0.0f, 1.0f);
            const float near = 1.0f - 0.008f * in;
            c[k] = {Vec{kFarmX + (p.x - kFarmX) * near, p.y, kFarmZ + (p.z - kFarmZ) * near}, p.u, p.v, in > 0.0f || top ? daylight(p.y) : p.colour};
        }
        if (!dark) continue;
        sky.triangle(c);
        ++count;
    }
    sky.finish(out);
    std::fprintf(stderr, "[map] the farm's sky: %d triangles in daylight\n", count);
}

// How far the copied shore has gone down into the lake at a place: 0 not at all,
// 1 all the way, behind the near mountain, which cut both its ends off upright.
constexpr float kInLake = -45.0f;   // the water is at -33
float into_lake(const Vec &p) {
    const float b = bearing(p.x, p.z), t = std::clamp(std::min((b - 118.0f) / 9.0f, (157.0f - b) / 11.0f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// The land of a mesh, mirrored and turned about the farm: what lies at a
// bearing comes to `turn` less that bearing, `scale` times as far and as high,
// which looks the same size from the farm. `shore`: the land, its picture in the
// water and its trees go down into the lake as above, and where they are all the
// way down nothing is laid.
void farm_land(const Bytes &pmo, int mesh, float turn, float scale, bool shore, bool trees, std::vector<ExtraGroup> &out) {
    const float s = std::sin(turn * kDegree) * scale, c = std::cos(turn * kDegree) * scale;
    const std::vector<ModelTriangle> all = model_triangles(pmo, mesh);
    std::array<bool, 256> done{};
    for (const ModelTriangle &first : all) {
        if (done[first.material]) continue;
        done[first.material] = true;
        Group g(pmo, mesh, first.material);
        for (const ModelTriangle &t : all) {
            if (t.material != first.material) continue;
            std::array<Group::Corner, 3> to;
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto &p = t.corner[k];
                const float x = p.x - kFarmX, z = p.z - kFarmZ;
                to[k] = {Vec{kFarmX + s * z - c * x, p.y * scale, kFarmZ + c * z + s * x}, p.u, p.v, p.colour};
            }
            if (shore) {
                const std::array<float, 3> down{into_lake(to[0].p), into_lake(to[1].p), into_lake(to[2].p)};
                if (std::min({down[0], down[1], down[2]}) > (trees ? 0.6f : 0.99f)) continue;
                for (std::size_t k = 0; k < 3u; ++k) {
                    // A tree goes with its foot: the corner over or under this one that is nearest the water.
                    const auto &p = t.corner[k];
                    float foot = p.y;
                    if (trees)
                        for (const ModelTriangle &o : all)
                            for (const auto &q : o.corner)
                                if (std::fabs(q.x - p.x) < 40.0f && std::fabs(q.z - p.z) < 40.0f && q.y * p.y > 0.0f && std::fabs(q.y) < std::fabs(foot)) foot = q.y;
                    to[k].p.y += (kInLake - foot * scale) * down[k];
                }
            }
            g.triangle(to);
        }
        g.finish(out);
    }
}

// The clouds (mesh 31 of the farm's second model): a ring of 18 columns, 20
// degrees apart, whose picture comes round every six. Columns 137 to 217 were
// left out, over the dark side; the six-column rhythm lets those of 257 to 337
// stand in for them, and the two ends take the game's own corners.
constexpr float kRingX = 10356.0f, kRingZ = 29356.0f, kGapFrom = 137.0f, kGapTo = 217.0f, kRingTurn = 240.0f;

void farm_clouds(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    const auto angle = [](float x, float z) {
        const float a = std::atan2(x - kRingX, z - kRingZ) / kDegree;
        return a < 0.0f ? a + 360.0f : a;
    };
    const std::vector<ModelTriangle> all = model_triangles(pmo, 31);
    const float s = std::sin(kRingTurn * kDegree), co = std::cos(kRingTurn * kDegree);
    for (const std::uint8_t material : {std::uint8_t{0}, std::uint8_t{1}}) {
        Group g(pmo, 31, material);
        for (const ModelTriangle &t : all) {
            if (t.material != material) continue;
            std::array<Group::Corner, 3> c;
            bool in = true;
            float low = 1e9f;
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto &p = t.corner[k];
                const float to = angle(p.x, p.z) - (360.0f - kRingTurn);
                in = in && to > kGapFrom - 3.0f && to < kGapTo + 3.0f;
                low = std::min(low, p.y);
                const float x = p.x - kRingX, z = p.z - kRingZ;
                c[k] = {Vec{kRingX + co * x + s * z, p.y, kRingZ + co * z - s * x}, p.u, p.v, p.colour};
                const float end = to < kGapFrom + 3.0f ? kGapFrom : to > kGapTo - 3.0f ? kGapTo : 0.0f;
                if (end == 0.0f) continue;
                float best = 1500.0f;
                for (const ModelTriangle &o : all)
                    for (const auto &q : o.corner)
                        if (o.material == material && std::fabs(angle(q.x, q.z) - end) < 3.0f && std::fabs(q.y - p.y) < best) {
                            best = std::fabs(q.y - p.y);
                            c[k].p = {q.x, q.y, q.z};
                            c[k].colour = q.colour;
                        }
            }
            // The upper layer's crown goes all the way round already.
            if (in && !(material == 0u && low > 32000.0f)) g.triangle(c);
        }
        g.finish(out);
    }
}

// The lake (mesh 35): the game's water lies west, north and east of the
// island. This carries it on round the south, from the edges of that water,
// in under the island's own ground.
void farm_water(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    struct At { float x, z; };
    constexpr float kLevel = -33.0f, kFar = 14000.0f;
    Group water(pmo, 35, 0);
    const auto corner = [](const At &p) {
        const float d = std::clamp((std::hypot(p.x - kFarmX, p.z - kFarmZ) - 3000.0f) / 6000.0f, 0.0f, 1.0f);
        const auto part = [d](float from, float to) { return static_cast<std::uint16_t>(std::lround(std::lerp(from, to, d))); };
        const auto colour = static_cast<std::uint16_t>(0xF000 | part(8, 6) << 8 | part(7, 5) << 4 | part(6, 4));
        return Group::Corner{Vec{p.x, kLevel, p.z}, (-0.15f * p.x - 0.33f * p.z) * 0.001f, (0.7f * p.x - 0.3f * p.z) * 0.001f, colour};
    };
    const auto put = [&](const At &a, const At &b, const At &c) {
        std::array<Group::Corner, 3> t{corner(a), corner(b), corner(c)};
        for (float Group::Corner::*of : {&Group::Corner::u, &Group::Corner::v}) {   // whole textures off: what fits the format
            const float least = std::floor(std::min({t[0].*of, t[1].*of, t[2].*of}));
            for (Group::Corner &k : t) k.*of -= least;
        }
        water.triangle(t);
    };
    // Between the game's edge, the ground and a line round the coast.
    static constexpr At west{7132, 5648}, a{8587, 6675}, b{8587, 5300}, c{9433, 7117}, d{10600, 5000}, e{11000, 6800}, f{12500, 5000}, g{12700, 6800}, h{14000, 5500}, i{13300, 8800}, j{14354, 9006}, east{14920, 8086};
    // Corners of the line below, on this side of it too: between them a thin slit let the sky through.
    static constexpr At m{9600, 5100}, n{14600, 6700};
    put(west, {7989, 6886}, a);
    put(west, a, b);
    put(b, a, c);
    put(b, c, m);
    put(m, c, d);
    put(d, c, e);
    put(d, e, f);
    put(f, e, g);
    put(f, g, h);
    put(h, g, i);
    put(h, i, j);
    put(h, j, n);
    put(n, j, east);
    put(i, {13789, 9927}, j);
    // From that line and the game's outer edge to the far shore.
    static constexpr std::array<At, 17> line{{{2293, 6478}, {4582, 6280}, {5602, 6029}, {6622, 5775}, west, b, m, d, f, h, n, east, {15280, 8476}, {15625, 8841}, {16387, 9732}, {17112, 10668}, {17719, 11533}}};
    static constexpr std::array<float, 17> towards{267, 258, 250, 241, 232, 219, 206, 192, 173, 142, 118, 98, 89, 82, 72, 62, 53};
    constexpr int kRings = 5;
    const auto at = [&](std::size_t k, int ring) {
        const float t = static_cast<float>(ring) / kRings, w = towards[k] * kDegree;
        return At{std::lerp(line[k].x, kFarmX + kFar * std::sin(w), t), std::lerp(line[k].z, kFarmZ + kFar * std::cos(w), t)};
    };
    for (std::size_t k = 0; k + 1u < line.size(); ++k)
        for (int ring = 0; ring < kRings; ++ring) {
            put(at(k, ring), at(k, ring + 1), at(k + 1u, ring + 1));
            put(at(k, ring), at(k + 1u, ring + 1), at(k + 1u, ring));
        }
    water.finish(out);
}

} // namespace

void farm_back_second(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    farm_clouds(pmo, out);
    farm_water(pmo, out);
}

void farm_back(const Bytes &pmo, std::vector<ExtraGroup> &out) {
    farm_sky(pmo, out);
    // The mountains, near enough to stand before this side's sky and clouds,
    // which are closer than the north's; and the shore with its wood.
    farm_land(pmo, 1, 150.0f, 0.52f, false, false, out);
    farm_land(pmo, 2, 150.0f, 1.0f, true, false, out);
    farm_land(pmo, 3, 150.0f, 1.0f, true, true, out);
}

} // namespace mhfu
