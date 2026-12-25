// The village's own ground, asked questions of: where it is, and where it
// stops. It was built for a fixed camera, so its cliffs end in mid-air and its
// snow at a cut edge; the lane's builder (mhfu_lane.cpp) goes on from there.

#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace mhfu {

class VillageGround {
public:
    struct Point { float x, y, z, out_x, out_z; };   // on an edge, and the way out over the drop
    explicit VillageGround(const std::vector<std::uint8_t> &pmo);

    // The edges beside which there is nothing for 130 down, corner to corner.
    const std::vector<std::vector<Point>> &edges() const { return edges_; }
    // The highest ground at a place that is no higher than `limit`, and the lowest (-1e9, 1e9: none).
    float under(float x, float z, float limit) const;
    float lowest(float x, float z) const;
    bool covers(float x, float z) const { return lowest(x, z) < 1e8f; }
    // How far from the ground's edges (0 on the ground), and how high they are
    // about there, the near ones counting most.
    std::pair<float, float> edge_near(float x, float z) const;

private:
    struct Triangle { float p[9]; };
    template <class F> void at(float x, float z, F &&f) const;
    std::vector<Triangle> triangles_;
    std::vector<std::vector<std::uint32_t>> cells_;
    std::vector<std::vector<Point>> edges_;
};

} // namespace mhfu
