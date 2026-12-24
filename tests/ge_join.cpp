// Runs of strips and lists joined into one list (host/psp/ge_join.hpp) give the
// triangles that the single draws give, in their order.
#include "host_check.hpp"
#include "ge_join.hpp"

#include <array>
#include <random>

namespace {
using Triangle = std::array<std::uint32_t, 3>;
// One draw alone, as render_ge_primitive builds it.
void single(std::uint32_t primitive, std::uint32_t count, const std::uint32_t *p, std::vector<Triangle> &out) {
    if (primitive == 3u) {
        for (std::uint32_t i = 0; i + 2u < count; i += 3u) out.push_back({p[i], p[i + 1u], p[i + 2u]});
        return;
    }
    for (std::uint32_t i = 0; i + 2u < count; ++i) {
        if (i % 2u == 0u) out.push_back({p[i], p[i + 1u], p[i + 2u]});
        else out.push_back({p[i + 1u], p[i], p[i + 2u]});
    }
}
}  // namespace

int main() {
    std::vector<std::uint32_t> corners;
    const std::uint32_t strip[] = {10, 11, 12, 13, 20, 21, 22}, two[] = {4u << 16u | 4u, 4u << 16u | 3u};
    vcs::ge_join_expand(strip, two, corners);
    check(corners == std::vector<std::uint32_t>{10, 11, 12, 12, 11, 13, 20, 21, 22}, "the second strip begins afresh, the right way round");

    std::mt19937 rng(7);
    bool same = true, counted = true;
    for (int round = 0; round < 20000; ++round) {
        std::vector<std::uint32_t> indices, run;
        std::vector<Triangle> want;
        const int draws = 1 + static_cast<int>(rng() % 12u);
        std::uint32_t total = 0u;
        for (int d = 0; d < draws; ++d) {
            const std::uint32_t primitive = 3u + rng() % 2u, count = rng() % 14u;   // empty and too short ones too
            const std::size_t at = indices.size();
            for (std::uint32_t i = 0; i < count; ++i) indices.push_back(rng() % 300u);
            indices.push_back(0u);   // so that the pointer below is never past the end
            single(primitive, count, indices.data() + at, want);
            indices.pop_back();
            run.push_back(primitive << 16u | count);
            total += vcs::ge_join_corners(run.back());
        }
        vcs::ge_join_expand(indices, run, corners);
        counted = counted && corners.size() == total && total == want.size() * 3u;
        for (std::size_t t = 0; counted && t < want.size(); ++t)
            for (std::size_t k = 0; k < 3u; ++k) same = same && corners[t * 3u + k] == want[t][k];
    }
    check(counted, "as many corners as counted beforehand");
    check(same, "20000 random runs: the single draws' triangles, in order");
    return 0;
}
