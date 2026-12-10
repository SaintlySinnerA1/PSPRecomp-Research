#pragma once
// A procedural daylight sky for imported levels: a scattering dome
// (Rayleigh + Mie single scattering, as Dragon Age's Sky.mat does in its
// shader), a soft sun disc and a cloud layer with a generated, tiling cloud
// texture. Everything is built once on the CPU around the origin of a unit
// sphere, Z up, and drawn centred on the camera.

#include "mod_render.hpp"

#include <cstdint>
#include <vector>

namespace vcs::mod {

struct SkySettings {
    Vec3 to_sun{0.0f, 0.0f, 1.0f};  // unit, Z up
    Vec3 sun_color{1.0f, 1.0f, 1.0f};
    float cloud_cover{0.3f};         // 0..1, share of the sky covered
    float cloud_sharpness{0.12f};    // 0 soft edges .. 1 hard edges
    Vec3 cloud_shade{0.15f, 0.26f, 0.3f};
    float brightness{1.0f};
};

struct SkyMesh {
    std::vector<DrawVertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct Sky {
    SkyMesh dome;    // opaque, vertex colours
    SkyMesh sun;     // blended, vertex colours
    SkyMesh clouds;  // blended, textured with cloud_image
    Image cloud_image;
};

Sky build_sky(const SkySettings &settings);
// The sky's colour looking along `direction` (unit, Z up), 0..1.
Vec3 sky_color(const SkySettings &settings, const Vec3 &direction);

} // namespace vcs::mod
