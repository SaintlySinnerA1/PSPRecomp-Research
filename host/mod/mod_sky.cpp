#include "mod_sky.hpp"

#include <algorithm>
#include <cmath>

namespace vcs::mod {
namespace {

constexpr float kPi = 3.14159265358979f;

Vec3 unit(const Vec3 &v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0.0f ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0.0f, 0.0f, 1.0f};
}
Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
Vec3 direction(float azimuth, float elevation) {
    return {std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), std::sin(elevation)};
}

// Length of the path up through a layer `height` thick over a planet, from
// the ground at elevation sine `e`.
float path_length(float e, float height) {
    constexpr float kEarth = 6371e3f;
    const float c = kEarth + height;
    return std::sqrt(c * c - kEarth * kEarth * (1.0f - e * e)) - kEarth * e;
}

// Tiling value noise on a `period` lattice.
float lattice(int x, int y, int period, std::uint32_t seed) {
    x = ((x % period) + period) % period;
    y = ((y % period) + period) % period;
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}
float value_noise(float x, float y, int period, std::uint32_t seed) {
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    const float sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
    const float a = lattice(x0, y0, period, seed), b = lattice(x0 + 1, y0, period, seed);
    const float c = lattice(x0, y0 + 1, period, seed), d = lattice(x0 + 1, y0 + 1, period, seed);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

Image cloud_texture(const SkySettings &s) {
    constexpr int kSize = 256;
    std::vector<float> field(kSize * kSize);
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x) {
            float sum = 0.0f, amplitude = 0.5f;
            int period = 4;
            for (int octave = 0; octave < 6; ++octave) {
                const float scale = static_cast<float>(period) / kSize;
                sum += amplitude * value_noise(x * scale, y * scale, period, 17u + octave);
                amplitude *= 0.5f;
                period *= 2;
            }
            field[y * kSize + x] = sum;
        }
    // The threshold that leaves `cloud_cover` of the sky covered.
    std::vector<float> sorted = field;
    std::sort(sorted.begin(), sorted.end());
    const float lo = sorted.front(), hi = sorted.back();
    const float cover = std::clamp(s.cloud_cover, 0.0f, 1.0f);
    const float threshold = sorted[std::min<std::size_t>(sorted.size() - 1u, static_cast<std::size_t>((1.0f - cover) * sorted.size()))];
    const float soft = (0.22f - 0.18f * std::clamp(s.cloud_sharpness, 0.0f, 1.0f)) * (hi - lo);
    const Vec3 shade{std::min(1.0f, s.cloud_shade.x * 2.6f), std::min(1.0f, s.cloud_shade.y * 2.6f), std::min(1.0f, s.cloud_shade.z * 2.6f)};
    Image image;
    image.width = image.height = kSize;
    image.rgba.resize(kSize * kSize * 4u);
    for (int i = 0; i < kSize * kSize; ++i) {
        const float n = field[i];
        const float alpha = smoothstep(threshold - soft * 0.3f, threshold + soft, n);
        const float dense = smoothstep(threshold, threshold + 3.0f * soft, n) * 0.55f;
        const float r = 1.0f + (shade.x - 1.0f) * dense, g = 1.0f + (shade.y - 1.0f) * dense, b = 1.0f + (shade.z - 1.0f) * dense;
        image.rgba[i * 4 + 0] = static_cast<std::uint8_t>(r * 255.0f + 0.5f);
        image.rgba[i * 4 + 1] = static_cast<std::uint8_t>(g * 255.0f + 0.5f);
        image.rgba[i * 4 + 2] = static_cast<std::uint8_t>(b * 255.0f + 0.5f);
        image.rgba[i * 4 + 3] = static_cast<std::uint8_t>(alpha * 0.92f * 255.0f + 0.5f);
    }
    return image;
}

// Rings of a sphere at the given elevations (radians, ascending), `segments`
// around; vertex colours and UVs from `fill(direction, vertex)`.
template <typename Fill>
void rings(SkyMesh &mesh, const std::vector<float> &elevations, int segments, Fill fill) {
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (const float elevation : elevations)
        for (int i = 0; i <= segments; ++i) {
            const Vec3 d = direction(2.0f * kPi * static_cast<float>(i) / static_cast<float>(segments), elevation);
            DrawVertex v{d.x, d.y, d.z};
            fill(d, v);
            mesh.vertices.push_back(v);
        }
    const auto row = static_cast<std::uint32_t>(segments + 1);
    for (std::uint32_t r = 0; r + 1 < elevations.size(); ++r)
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(segments); ++i) {
            const std::uint32_t a = first + r * row + i, b = a + 1u, c = a + row, d = c + 1u;
            mesh.indices.insert(mesh.indices.end(), {a, b, d, a, d, c});
        }
}

float radians(float degrees) { return degrees * kPi / 180.0f; }

} // namespace

Vec3 sky_color(const SkySettings &s, const Vec3 &dir) {
    // Single scattering of sunlight along the view ray (Hoffman & Preetham).
    const float beta_r[3] = {5.8e-6f, 13.5e-6f, 33.1e-6f};
    constexpr float kMie = 3e-6f, kG = 0.88f, kSun = 110.0f;
    const Vec3 to_sun = unit(s.to_sun);
    const float e = std::max(dir.z, 0.0f);
    const float cosine = dot(dir, to_sun);
    const float rayleigh_path = path_length(e, 8000.0f), mie_path = path_length(e, 1200.0f);
    const float sun_e = std::max(to_sun.z, 0.0f);
    const float sun_rayleigh = path_length(sun_e, 8000.0f), sun_mie = path_length(sun_e, 1200.0f);
    const float phase_r = 3.0f / (16.0f * kPi) * (1.0f + cosine * cosine);
    const float phase_m = (1.0f - kG * kG) / (4.0f * kPi * std::pow(1.0f + kG * kG - 2.0f * kG * cosine, 1.5f));
    // The light doing the scattering: mostly white, a touch of the area's sun colour.
    const float source[3] = {0.7f + 0.3f * s.sun_color.x, 0.7f + 0.3f * s.sun_color.y, 0.7f + 0.3f * s.sun_color.z};
    float out[3];
    for (int i = 0; i < 3; ++i) {
        const float depth = beta_r[i] * rayleigh_path + kMie * mie_path;
        const float sun_light = std::exp(-(beta_r[i] * sun_rayleigh + kMie * sun_mie));
        const float scattered = (beta_r[i] * phase_r * rayleigh_path + kMie * phase_m * mie_path) / std::max(depth, 1e-9f) *
                                (1.0f - std::exp(-depth));
        out[i] = 1.0f - std::exp(-kSun * s.brightness * source[i] * sun_light * scattered);
    }
    Vec3 c{out[0], out[1], out[2]};
    if (dir.z < 0.0f) {  // below the horizon: haze, a little darker
        const float k = std::min(1.0f, -dir.z / 0.25f);
        c = {c.x * (1.0f - 0.22f * k), c.y * (1.0f - 0.22f * k), c.z * (1.0f - 0.2f * k)};
    }
    return c;
}

Sky build_sky(const SkySettings &s) {
    Sky sky;
    const Vec3 to_sun = unit(s.to_sun);
    // Dome: dense near the horizon where the colour changes fastest.
    std::vector<float> dome;
    for (const float d : {-90.0f, -40.0f, -15.0f, -6.0f, -2.0f, 0.0f, 1.0f, 2.5f, 4.5f, 7.0f, 10.0f, 14.0f, 19.0f, 25.0f, 32.0f,
                          40.0f, 49.0f, 59.0f, 70.0f, 81.0f, 90.0f})
        dome.push_back(radians(d));
    rings(sky.dome, dome, 96, [&](const Vec3 &d, DrawVertex &v) {
        const Vec3 c = sky_color(s, d);
        v.rgba = pack_rgba(c.x, c.y, c.z, 1.0f);
    });

    // Sun: a bright disc fading into a glow.
    {
        Vec3 side = unit(cross(to_sun, std::abs(to_sun.z) < 0.99f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f}));
        const Vec3 up = cross(side, to_sun);
        const Vec3 core{1.0f - (1.0f - s.sun_color.x) * 0.15f, 1.0f - (1.0f - s.sun_color.y) * 0.15f, 1.0f - (1.0f - s.sun_color.z) * 0.15f};
        const Vec3 glow{0.5f + 0.5f * s.sun_color.x, 0.5f + 0.5f * s.sun_color.y, 0.5f + 0.5f * s.sun_color.z};
        struct Ring { float degrees; Vec3 color; float alpha; };
        const Ring ring_list[] = {{0.0f, core, 1.0f}, {0.9f, core, 1.0f}, {1.3f, glow, 0.55f}, {3.0f, glow, 0.18f}, {9.0f, glow, 0.0f}};
        constexpr int kSegments = 48;
        for (const Ring &ring : ring_list) {
            const float a = radians(ring.degrees);
            const int count = ring.degrees == 0.0f ? 1 : kSegments;
            for (int i = 0; i < count; ++i) {
                const float t = 2.0f * kPi * static_cast<float>(i) / kSegments;
                const float cs = std::cos(t) * std::sin(a), sn = std::sin(t) * std::sin(a), c = std::cos(a);
                const Vec3 p{to_sun.x * c + side.x * cs + up.x * sn, to_sun.y * c + side.y * cs + up.y * sn,
                             to_sun.z * c + side.z * cs + up.z * sn};
                sky.sun.vertices.push_back({p.x, p.y, p.z, 0.0f, 0.0f, pack_rgba(ring.color.x, ring.color.y, ring.color.z, ring.alpha)});
            }
        }
        for (std::uint32_t i = 0; i < kSegments; ++i)
            sky.sun.indices.insert(sky.sun.indices.end(), {0u, 1u + i, 1u + (i + 1u) % kSegments});
        for (std::uint32_t r = 0; r + 1 < std::size(ring_list) - 1; ++r)
            for (std::uint32_t i = 0; i < kSegments; ++i) {
                const std::uint32_t a = 1u + r * kSegments + i, b = 1u + r * kSegments + (i + 1u) % kSegments;
                sky.sun.indices.insert(sky.sun.indices.end(), {a, b + kSegments, b, a, a + kSegments, b + kSegments});
            }
    }

    // Clouds: a flat layer seen from below, projected onto the dome, fading
    // out towards the horizon.
    std::vector<float> layer;
    for (const float d : {0.0f, 2.0f, 4.0f, 7.0f, 11.0f, 16.0f, 22.0f, 30.0f, 40.0f, 52.0f, 66.0f, 80.0f, 90.0f}) layer.push_back(radians(d));
    rings(sky.clouds, layer, 64, [&](const Vec3 &d, DrawVertex &v) {
        const float k = 0.45f / (d.z + 0.08f);
        v.u = d.x * k;
        v.v = d.y * k;
        const float lit = std::pow(std::max(0.0f, dot(d, to_sun)), 6.0f);
        const Vec3 haze = sky_color(s, d);
        const float far = std::pow(1.0f - d.z, 4.0f) * 0.55f;
        const float r = 0.9f + 0.1f * lit, g = 0.9f + 0.1f * lit * s.sun_color.y / std::max(s.sun_color.x, 0.01f),
                    b = 0.92f + 0.08f * lit * s.sun_color.z / std::max(s.sun_color.x, 0.01f);
        v.rgba = pack_rgba(r + (haze.x - r) * far, g + (haze.y - g) * far, b + (haze.z - b) * far, smoothstep(0.0f, 0.28f, d.z));
    });
    sky.cloud_image = cloud_texture(s);
    return sky;
}

} // namespace vcs::mod
