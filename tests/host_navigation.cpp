#include "host_check.hpp"
#include "nav/nav_grid.hpp"

namespace {
using host::CollisionTriangle;
using host::Vec3;
using host::nav::NavGrid;
using host::nav::Settings;
using Kind = CollisionTriangle::Kind;
using Mesh = std::vector<CollisionTriangle>;

void floor_strip(Mesh &mesh, float left, float right, float y, Kind kind = Kind::Solid) {
    const Vec3 a{left, y, 0}, b{left, y, 200}, c{right, y, 200}, d{right, y, 0};
    mesh.push_back({{a, b, c}, {0, 1, 0}, 0, kind});
    mesh.push_back({{a, c, d}, {0, 1, 0}, 0, kind});
}

void wall(Mesh &mesh, float height, Kind kind = Kind::Solid) {
    const Vec3 a{100, 0, 0}, b{100, 0, 200}, c{100, height, 200}, d{100, height, 0};
    mesh.push_back({{a, b, c}, {-1, 0, 0}, 0, kind});
    mesh.push_back({{a, c, d}, {-1, 0, 0}, 0, kind});
}

Settings settings() {
    Settings s;
    s.cell = 10;
    s.step = 5;
    s.agent_radius = 0;
    s.agent_height = 20;
    s.ledge_reach = 60;
    s.ledge_wall_margin = 10;
    s.water_clearance = 2;
    return s;
}

constexpr Vec3 start{35, 0, 95}, goal{165, 0, 95};

void paths() {
    Mesh mesh;
    floor_strip(mesh, 0, 200, 0);
    NavGrid grid;
    auto s = settings();
    check(grid.build(mesh, s), "flat floor rejected");
    std::vector<Vec3> route;
    check(grid.find_path(start, goal, route) && route.size() == 1 &&
              route.back().x == goal.x && route.back().z == goal.z, "clear route did not simplify to goal");
    check(grid.find_path(start, goal, route, {{{95, 0, 95}, 25}}) && route.size() > 1,
          "avoidance circle did not force a turn");
    check(grid.find_path(start, goal, route, {{start, 25}, {goal, 25}}) && route.size() == 1,
          "avoidance circles trapped a route endpoint");

    Vec3 snapped;
    check(grid.snap({15, 0, 95}, 0, snapped), "inner rim missing before clearance");
    s.agent_radius = 10;
    check(grid.build(mesh, s) && !grid.snap({15, 0, 95}, 0, snapped) && grid.snap(start, 0, snapped),
          "agent clearance did not trim just the rim");
    wall(mesh, 30);
    check(grid.build(mesh, s) && !grid.find_path(start, goal, route) &&
              route.empty() && !grid.why().empty(), "solid wall allowed a route or returned stale waypoints");
}

void layers() {
    Mesh mesh;
    floor_strip(mesh, 0, 200, 0);
    floor_strip(mesh, 0, 200, 60);
    NavGrid grid;
    const auto s = settings();
    std::vector<Vec3> route;
    const Vec3 above{goal.x, 60, goal.z};
    check(grid.build(mesh, s) && !grid.find_path(start, above, route),
          "disconnected bridge joined to lower level");
    check(grid.find_path(start, goal, route) && grid.why().empty(), "lower route retained a stale error");
    floor_strip(mesh, 80, 120, 5, Kind::Water);
    check(grid.build(mesh, s) && !grid.find_path(start, goal, route), "underwater shortcut");
    check(grid.find_path({start.x, 60, start.z}, above, route) && route.back().y == 60,
          "water blocked the bridge overhead");
    check(!grid.find_path(start, {400, 0, 95}, route) && route.empty(), "off-mesh goal accepted");
}

void ledges() {
    Mesh mesh;
    floor_strip(mesh, 0, 100, 0);
    floor_strip(mesh, 100, 200, 30);
    const Vec3 upper{goal.x, 30, goal.z};
    auto s = settings();
    NavGrid grid;
    std::vector<Vec3> route;
    check(grid.build(mesh, s) && !grid.find_path(start, upper, route), "climbed with links off");
    s.drop = 30;
    check(grid.build(mesh, s) && grid.find_path(upper, start, route) &&
              !grid.find_path(start, upper, route), "drop is not one-way");
    s.drop = 0;
    s.climb = 30;
    check(grid.build(mesh, s) && grid.find_path(start, upper, route) &&
              !grid.find_path(upper, start, route), "climb is not one-way");
    Mesh cliff = mesh;
    wall(cliff, 80);
    check(grid.build(cliff, s) && !grid.find_path(start, upper, route),
          "climbed through a wall taller than the ledge");

    s.climb = 0;
    wall(mesh, 30, Kind::Climbable);
    check(grid.build(mesh, s) && grid.find_path(start, upper, route) &&
              !grid.find_path(upper, start, route), "climbable strip lost its one-way link");
    check(grid.link_count() > 0, "missing ledge link before rebuild");
    check(!grid.build({}, s) && grid.empty() && grid.link_count() == 0,
          "failed rebuild retained the previous area's ledge links");
}
// A scrap of floor cut off from the rest: an exit's centre often lies on one.
void scraps() {
    Mesh mesh;
    floor_strip(mesh, 0, 300, 0);
    floor_strip(mesh, 360, 400, 0);
    Settings s = settings();
    NavGrid grid;
    Vec3 plain, main;
    const Vec3 exit{385, 0, 95};
    check(grid.build(mesh, s) && grid.snap(exit, 20, plain) && plain.x > 360, "the nearest ground is the scrap");
    check(grid.snap_main(exit, 20, 100, main) && main.x < 300, "stayed on a scrap with the main ground near");
    check(grid.snap_main(exit, 20, 20, main) && main.x == plain.x, "no main ground near: the plain answer");
    check(grid.snap_main(start, 20, 100, main) && grid.snap(start, 20, plain) && main.x == plain.x && main.z == plain.z, "moved a point of the main ground");
    floor_strip(mesh, 400, 560, 0);
    check(grid.build(mesh, s) && grid.snap_main(exit, 20, 100, main) && main.x > 360, "a large piece counts as ground of its own");
}
} // namespace

int main() {
    scraps();
    paths();
    layers();
    ledges();
}
