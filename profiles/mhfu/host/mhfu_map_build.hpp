#pragma once
// Building walls, beams and moved pieces for the town maps, out of the maps'
// own materials (mhfu_map_look.cpp, mhfu_canteen.cpp).

#include "mhfu_map_parts.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace mhfu::map {

struct Vertex { Vec p; float u, v; float light; };  // light 0..1, grey

// Triangles in one of a mesh's materials, one group for each plane they lie in.
class Group {
public:
    // room: the plane of the room's open side (all zero: none).
    // far: positions as floats, for pieces beyond the model's own numbers (the
    // game's s16 end at its scale). mark: when it is drawn (mhfu_map_parts.hpp).
    Group(const Bytes &pmo, int mesh, std::uint8_t material, const Plane &room = {}, bool far = false, std::uint32_t mark = kMark)
        : mesh_(mesh), material_(material), far_(far), mark_(mark), room_(room) {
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
            const Vec c = colour ? colour(w.p) : Vec{1.0f, 1.0f, 1.0f};
            const auto level = [&](float of) { return static_cast<std::uint16_t>(std::clamp(std::lround(w.light * of * 15.0f), 0l, 15l)); };
            put16(part->v, static_cast<std::uint16_t>(0xF000u | level(tint.z * c.z) << 8 | level(tint.y * c.y) << 4 | level(tint.x * c.x)));
            place(part->v, w.p);
            ++part->count;
        }
        static constexpr std::array<int, 6> front{0, 1, 2, 0, 2, 3}, back{0, 2, 1, 0, 3, 2};
        for (const int k : side >= 0.0f ? front : back) part->i.push_back(static_cast<std::uint16_t>(first + k));
    }

    // A triangle of the game's own model, moved: drawn from everywhere.
    struct Corner { Vec p; float u, v; std::uint16_t colour; };
    void triangle(const std::array<Corner, 3> &c) {
        const float du = std::floor(std::min({c[0].u, c[1].u, c[2].u}) + 1e-4f), dv = std::floor(std::min({c[0].v, c[1].v, c[2].v}) + 1e-4f);
        if (parts_.empty() || parts_.back().count > 60000u) parts_.push_back(Part{facing, {}, {}, 0});
        Part &part = parts_.back();
        for (const Corner &w : c) {
            part.i.push_back(static_cast<std::uint16_t>(part.count++));
            put16(part.v, uv(w.u - du, 0));
            put16(part.v, uv(w.v - dv, 1));
            // The light baked into it, and what the place it now stands in adds.
            std::uint16_t light = w.colour;
            if (colour) {
                const Vec here = colour(w.p);
                const auto level = [&](unsigned shift, float of) {
                    const float baked = static_cast<float>(w.colour >> shift & 15u) / 15.0f;
                    return static_cast<std::uint16_t>(std::clamp(std::lround((0.35f + 0.65f * baked) * of * 15.0f), 0l, 15l) << shift);
                };
                light = static_cast<std::uint16_t>((w.colour & 0xF000u) | level(8u, here.z) | level(4u, here.y) | level(0u, here.x));
            }
            put16(part.v, light);
            place(part.v, w.p);
        }
    }

    void finish(std::vector<ExtraGroup> &out) const {
        for (const Part &p : parts_) out.push_back(faced_group(mesh_, material_, p.v, p.i, p.plane, room_, mark_, far_));
    }

    Vec tint{1.0f, 1.0f, 1.0f};  // of the light: red, green, blue
    std::function<Vec(const Vec &)> colour;  // the light at a place, if it is not the same everywhere
    Plane facing{};              // of moved triangles: where the eye must be (all zero: anywhere)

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
    void place(Bytes &v, const Vec &p) const {
        if (!far_) {
            put16(v, position(p.x, 0));
            put16(v, position(p.y, 1));
            put16(v, position(p.z, 2));
            return;
        }
        put16(v, 0);  // floats lie on whole words
        put32(v, std::bit_cast<std::uint32_t>(p.x / scale_[0]));
        put32(v, std::bit_cast<std::uint32_t>(p.y / scale_[1]));
        put32(v, std::bit_cast<std::uint32_t>(p.z / scale_[2]));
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
    bool far_;
    std::uint32_t mark_;
    Plane room_;
    float scale_[3]{}, uv_scale_[2]{};
    std::vector<Part> parts_;
};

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

inline void wall(Group &g, const Wall &w, const Vec &inside) {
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

inline std::function<float(float)> level(float y) { return [y](float) { return y; }; }

// A flat strip of wood on a wall: a beam or a post (`grow` units wide, a
// little in front of the wall; no thickness, as its sides would show from
// the game's camera outside).
inline void beam(Group &g, const Vec &a, const Vec &b, float width, float light, const Vec &inside, bool wall_along_x, float u_size, float v_size) {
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

} // namespace mhfu::map
