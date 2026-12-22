#pragma once
// New ground round Pokke Village (LEARNINGS 2026-12-19, "A bigger Pokke"):
// a height field generated from the village's own floor, drawn by the game
// with the village's own ground textures, and walkable.

#include <cstdint>
#include <vector>

namespace mhfu {

// The area the new ground may cover, in game units, and its quad size.
struct GroundSpec {
    bool on = false;
    float x0 = 1500.0f, z0 = 6000.0f, x1 = 19500.0f, z1 = 19500.0f;
    float step = 125.0f;
};

// The area's edges: hills kHillWidth wide at the east, west and south edges,
// a cliff kCliffTop deep at the north edge. The hunter walks to the hills'
// foot (kHillFoot in) and the cliff's top; the rest is scenery.
constexpr float kHillWidth = 3000.0f, kHillFoot = 2300.0f, kCliffTop = 900.0f;

// One triangle for a HITS block: surface flags and three corners. The
// block builder works out the normal from the winding (cross(v1 - v0,
// v2 - v0), as the game's own triangles are wound).
// A wall of the village seen from above (its footprint).
struct WallSegment {
    float ax, az, bx, bz;
};

struct HitsTriangle {
    std::uint32_t flags;
    float p[9];
};

// A group to add to a mesh of the village PMO: a GE stream that starts
// with ORIGIN (so its addresses are relative to itself), its vertices and
// its indexes, in one block.
struct ExtraGroup {
    int mesh;
    std::uint8_t material;  // offset from the mesh's first material
    std::vector<std::uint8_t> block;
    std::uint32_t vertices_at, indices_at;
    int material_mesh = -1;  // the mesh whose material it is, where that is not the mesh it is added to
};

struct Ground {
    std::vector<ExtraGroup> groups;
    std::vector<HitsTriangle> floor;  // walkable new ground
    std::vector<HitsTriangle> walls;  // round the outer edge
    // Quads of new walkable ground ("open"), for opening the village's
    // edge walls that have open ground behind them.
    float x0 = 0, z0 = 0, step = 1;
    int nx = 0, nz = 0;
    std::vector<std::uint8_t> open;
    std::vector<float> heights;  // at the quads' corners, (nx + 1) x (nz + 1)
    int drawn = 0, patched = 0;
    int merged = 0;  // of the quads drawn, big ones standing for a block of small ones
    bool is_open(float x, float z) const;
    // The new ground's height at x, z where it is walkable.
    bool height(float x, float z, float &y) const;
};

// A floor triangle of the skirt (see mhfu_ground.cpp); left out of the floor
// block when there is new ground.
bool is_skirt(const float *corners);

// pmo: the village PMO's bytes. floor: the village's floor HITS block as
// loaded (absolute pointers) and its guest address. walls: the village's
// walls from above. False when the inputs
// are not what this expects (the log says why).
bool make_ground(const GroundSpec &spec, const std::vector<std::uint8_t> &pmo, const std::vector<std::uint8_t> &floor,
                 std::uint32_t floor_at, const std::vector<WallSegment> &walls, Ground &out);

} // namespace mhfu
