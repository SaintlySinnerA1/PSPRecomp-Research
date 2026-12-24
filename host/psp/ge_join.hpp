#pragma once
// A run of indexed triangle lists and strips as one triangle list: the same
// triangles, corners and order as drawn one by one (ge_renderer.cpp,
// render_ge_joined; test: tests/ge_join.cpp).
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vcs {

// The corners that one PRIM (type << 16 | count; 3 a list, 4 a strip) adds.
[[nodiscard]] constexpr std::uint32_t ge_join_corners(std::uint32_t primitive_data) noexcept {
    const std::uint32_t count = primitive_data & 0xFFFFu;
    return ((primitive_data >> 16u) & 7u) == 3u ? count / 3u * 3u : count > 2u ? (count - 2u) * 3u : 0u;
}

// indices: the run's whole index stream, PRIM after PRIM.
inline void ge_join_expand(std::span<const std::uint32_t> indices, std::span<const std::uint32_t> primitives,
                    std::vector<std::uint32_t> &corners) {
    corners.clear();
    std::size_t at = 0u;
    for (const std::uint32_t data : primitives) {
        const std::size_t count = data & 0xFFFFu;
        const std::uint32_t *const p = indices.data() + at;
        at += count;
        if (((data >> 16u) & 7u) == 3u) {
            corners.insert(corners.end(), p, p + count / 3u * 3u);
            continue;
        }
        for (std::size_t i = 0u; i + 2u < count; ++i) {
            const std::size_t odd = i & 1u;   // every other triangle of a strip turns the other way
            corners.push_back(p[i + odd]);
            corners.push_back(p[i + 1u - odd]);
            corners.push_back(p[i + 2u]);
        }
    }
}

}  // namespace vcs
