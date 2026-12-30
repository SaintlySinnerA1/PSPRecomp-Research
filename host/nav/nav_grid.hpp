#pragma once
// Navigation over a game's collision triangles: a layered height grid and A*.
// Game-agnostic: the game adapter supplies the triangles (collision_mesh()),
// this turns them into "where can a character stand and walk" and plans
// routes. Built for the test autopilots (walk / hunt), not for gameplay.
//
// Model: the ground plane is x/z, y is up. Floor triangles (normal.y above
// a slope limit) are rasterised into cells; a cell can hold several floor
// layers (bridges, ledges). Steep triangles are walls: they block the layers
// whose body height they cross. Layers near a wall or near a floor edge (a
// drop or the end of the mesh) are removed by the agent radius. Neighbouring
// layers connect when their heights differ by at most the step height.
// Optional ledge links join the rim of one walkable region to ground a climb
// above or a drop below it (Settings::climb / drop).
#include "game_adapter.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace host::nav {

struct Settings {
    float cell = 40.0f;          // grid cell size, game units
    float agent_radius = 60.0f;  // keep this far from walls and edges
    float agent_height = 150.0f; // a wall blocks a layer if it crosses [h + step, h + height]
    float step = 45.0f;          // max height change between neighbouring cells
    float floor_min_normal_y = 0.7f;
    float water_clearance = 25.0f;  // ground lower than water + this is not walkable
    // Ledges: from the rim of walkable ground, a route may climb onto ground
    // up to `climb` higher or drop onto ground up to `drop` lower, within
    // `ledge_reach` across. 0 turns each off.
    float climb = 0.0f;
    float drop = 0.0f;
    float ledge_reach = 240.0f;
    // A climb is refused when a wall between its ends rises more than this
    // above the top (a cliff face, not a ledge).
    float ledge_wall_margin = 150.0f;
    // Obstacle triangles block only in connected groups whose x/z extent is
    // at most this (free-standing rocks); larger groups are ignored.
    float obstacle_max_extent = 800.0f;  // 1000 closed a way up in MHFU area 1; 800 still catches the Desert rocks
};

class NavGrid {
public:
    // Rebuild from triangles. Returns false (and an empty grid) if none are floor.
    bool build(const std::vector<CollisionTriangle> &triangles, const Settings &settings = {});
    bool empty() const { return width_ == 0; }

    // A route from `from` to `to` as ground waypoints (first one is the first
    // turn after `from`, last one is `to` snapped to the grid). False if no
    // route: `to` not walkable or not connected.
    // `avoid`: circles (centre, radius) to route around, such as characters
    // in the way; they never block the start or the goal.
    struct Circle { Vec3 centre; float radius{}; };
    bool find_path(const Vec3 &from, const Vec3 &to, std::vector<Vec3> &out,
                   const std::vector<Circle> &avoid = {}) const;

    // The walkable layer nearest to (x, y, z) within `search` units; false if none.
    bool snap(const Vec3 &point, float search, Vec3 &snapped) const;
    // The same, but not on a scrap of ground cut off from the rest (less than a
    // quarter of the largest connected piece) when there is better within
    // `further` more. Exit zones often have their centre behind an unseen edge.
    bool snap_main(const Vec3 &point, float search, float further, Vec3 &snapped) const;

    std::size_t link_count() const;
    std::string describe() const;  // size, cells, layers, walkable count
    const std::string &why() const { return why_; }  // why the last find_path failed
    // Top-down picture (binary PPM): walkable layers green by height,
    // blocked layers red, nothing black. Debugging aid.
    bool write_ppm(const std::string &path, const std::vector<Vec3> &route = {}) const;

private:
    struct Layer {
        float height{};
        bool walkable{true};
    };
    struct Cell {
        std::uint32_t first{};  // into layers_
        std::uint8_t count{};
    };
    void find_regions() const;
    bool snap_to(const Vec3 &point, float search, Vec3 &snapped, bool main) const;
    int index(int cx, int cz) const { return cz * width_ + cx; }
    bool cell_of(float x, float z, int &cx, int &cz) const;
    int layer_near(int cx, int cz, float y, float tolerance) const;  // layer index or -1
    bool line_clear(int ax, int az, int alayer, int bx, int bz, int blayer, const std::vector<Circle> &avoid) const;
    bool avoided(int cx, int cz, const std::vector<Circle> &avoid) const;

    Settings settings_{};
    float min_x_{}, min_z_{};
    int width_{}, depth_{};
    std::vector<Cell> cells_;
    std::vector<Layer> layers_;
    std::vector<std::vector<std::uint32_t>> links_;  // ledge links per layer (climb / drop targets)
    mutable std::vector<std::uint8_t> main_;  // per layer: part of a large connected piece (made when first asked for)
    mutable std::string why_;
};

} // namespace host::nav
