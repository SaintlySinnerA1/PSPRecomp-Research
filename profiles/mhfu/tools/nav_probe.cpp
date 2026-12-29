// Offline navmesh probe for MHFU: builds the shared NavGrid (host/nav) from
// the area collision in a RAM dump (PSPRECOMP_RAM_DUMP_DIR, 64 MiB from
// 0x08000000) and plans a route, so navigation can be tuned without running
// the game. The mesh is found the way the adapter finds it: *(0x09D19A94)
// points 8 bytes into the area's "HITS" block, whose +0x24 is the mesh.
//
//   clang++ -std=c++20 -O2 -I host profiles/mhfu/tools/nav_probe.cpp \
//       host/nav/nav_grid.cpp -o nav_probe.exe
//   nav_probe <dump.bin> <from x,z> <to x,z> [out.ppm] [floor_ny] [step] [climb] [drop]
//
// Prints the grid, the route or why there is none. Classification matches
// MhfuAdapter::collision_mesh (0x500 left out, 0x2 water, no group with an
// edge over 0 = bounds; BOUNDS_EDGE=<n> changes that limit to compare).
// WALLS=1 adds the steep triangles of the wall mesh (*(0x09D19A90), same
// layout); WALL_SKIP=<hex>,<hex> leaves wall triangles with those flags out.
// Walls the player does not feel are left out (UNFELT=<hex>, upper half of the
// flags; default 8004, the game adds 4000 at times; 0 = as before 2026-12-29).
#include "nav/nav_grid.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

namespace {
constexpr std::uint32_t kBase = 0x08000000u;

struct Dump {
    std::vector<std::uint8_t> bytes;
    bool has(std::uint32_t a, std::uint32_t n = 4u) const { return a >= kBase && a - kBase + n <= bytes.size(); }
    std::uint32_t u32(std::uint32_t a) const {
        std::uint32_t v = 0u;
        if (has(a)) std::memcpy(&v, &bytes[a - kBase], 4u);
        return v;
    }
    float f32(std::uint32_t a) const {
        float v = 0.0f;
        if (has(a)) std::memcpy(&v, &bytes[a - kBase], 4u);
        return v;
    }
};

bool parse_point(const char *text, float &x, float &z) { return std::sscanf(text, "%f,%f", &x, &z) == 2; }
} // namespace

int main(int argc, char **argv) {
    if (argc < 4) {
        std::cerr << "usage: nav_probe <dump.bin> <from x,z> <to x,z> [out.ppm] [floor_ny] [step] [climb] [drop]\n";
        return 2;
    }
    Dump dump;
    std::ifstream in(argv[1], std::ios::binary);
    dump.bytes.assign(std::istreambuf_iterator<char>(in), {});
    float fx, fz, tx, tz;
    if (!parse_point(argv[2], fx, fz) || !parse_point(argv[3], tx, tz)) return 2;
    const std::uint32_t hits = dump.u32(0x09D19A94u) - 8u;
    if (dump.u32(hits) != 0x53544948u) {
        std::cerr << "no HITS block (not in a quest?)\n";
        return 1;
    }
    const std::uint32_t mesh = dump.u32(hits + 0x24u);
    std::vector<host::CollisionTriangle> tris;
    // Same rule as the adapter: group-less ground (most of the mesh) keeps its
    // small triangles; BOUNDS_EDGE overrides.
    std::uint32_t grouped = 0u, considered = 0u;
    for (std::uint32_t r = mesh; r + 56u <= hits + dump.u32(hits + 4u) && dump.has(r, 56u); r += 56u) {
        const std::uint32_t fl = dump.u32(r);
        if (fl == 0x500u || fl == 0x2u) continue;
        ++considered;
        if ((fl & 0xFF0000u) != 0u) ++grouped;
    }
    const float auto_edge = grouped * 2u >= considered ? 0.0f : 3000.0f;
    // The block size (+4) ends the array; degenerate triangles inside it are skipped.
    const std::uint32_t mesh_end = hits + dump.u32(hits + 4u);
    for (std::uint32_t r = mesh; r + 56u <= mesh_end && dump.has(r, 56u); r += 56u) {
        const float nx = dump.f32(r + 40u), ny = dump.f32(r + 44u), nz = dump.f32(r + 48u);
        const float len = nx * nx + ny * ny + nz * nz;
        if (!(len > 0.98f && len < 1.02f)) continue;
        const std::uint32_t flags = dump.u32(r);
        if (flags == 0x500u) continue;
        host::CollisionTriangle t;
        for (int k = 0; k < 3; ++k) t.v[k] = {dump.f32(r + 4u + k * 12u), dump.f32(r + 8u + k * 12u), dump.f32(r + 12u + k * 12u)};
        t.normal = {nx, ny, nz};
        t.flags = flags;
        if (flags == 0x2u) t.kind = host::CollisionTriangle::Kind::Water;
        else if ((flags & 0xFF0000u) == 0u) {
            const float limit = std::getenv("BOUNDS_EDGE") ? std::strtof(std::getenv("BOUNDS_EDGE"), nullptr) : auto_edge;
            float longest = 0.0f;
            for (int a = 0; a < 3; ++a) longest = std::max(longest, std::hypot(t.v[a].x - t.v[(a + 1) % 3].x, t.v[a].z - t.v[(a + 1) % 3].z));
            if (longest > limit) t.kind = host::CollisionTriangle::Kind::Bounds;
        }
        tris.push_back(t);
    }
    // Ivy (wall flags 0xA00/0xA01, not the 0x80000000 side caps): always in, as Climbable.
    if (const std::uint32_t ivy_hits = dump.u32(0x09D19A90u) - 8u; dump.u32(ivy_hits) == 0x53544948u) {
        std::size_t ivy = 0u;
        for (std::uint32_t r = dump.u32(ivy_hits + 0x24u); r + 56u <= ivy_hits + dump.u32(ivy_hits + 4u) && dump.has(r, 56u); r += 56u) {
            const std::uint32_t fl = dump.u32(r) & 0x8000FFFFu;
            if (fl != 0xA00u && fl != 0xA01u) continue;
            host::CollisionTriangle t;
            for (int k = 0; k < 3; ++k) t.v[k] = {dump.f32(r + 4u + k * 12u), dump.f32(r + 8u + k * 12u), dump.f32(r + 12u + k * 12u)};
            t.normal = {dump.f32(r + 40u), dump.f32(r + 44u), dump.f32(r + 48u)};
            t.flags = dump.u32(r);
            t.kind = host::CollisionTriangle::Kind::Climbable;
            tris.push_back(t);
            ++ivy;
        }
        std::cerr << "ivy: " << ivy << " triangles\n";
    }
    const std::uint32_t unfelt = std::getenv("UNFELT") != nullptr ? static_cast<std::uint32_t>(std::strtoul(std::getenv("UNFELT"), nullptr, 16)) : 0x8004u;
    // Walls as Obstacles (the adapter's default; WALLS=1 adds them all as solid).
    const bool all_walls = std::getenv("WALLS") != nullptr && std::strcmp(std::getenv("WALLS"), "0") != 0;
    if (const std::uint32_t oh = dump.u32(0x09D19A90u) - 8u; !all_walls && dump.u32(oh) == 0x53544948u) {
        std::size_t added = 0u;
        for (std::uint32_t r = dump.u32(oh + 0x24u); r + 56u <= oh + dump.u32(oh + 4u) && dump.has(r, 56u); r += 56u) {
            const float ny = dump.f32(r + 44u);
            const std::uint32_t fl = dump.u32(r) & 0x8000FFFFu;
            if (ny >= 0.7f || fl == 0xA00u || fl == 0xA01u || ((dump.u32(r) >> 16u) & unfelt) != 0u) continue;
            host::CollisionTriangle t;
            for (int k = 0; k < 3; ++k) t.v[k] = {dump.f32(r + 4u + k * 12u), dump.f32(r + 8u + k * 12u), dump.f32(r + 12u + k * 12u)};
            t.normal = {dump.f32(r + 40u), ny, dump.f32(r + 48u)};
            t.flags = dump.u32(r);
            t.kind = host::CollisionTriangle::Kind::Obstacle;
            tris.push_back(t);
            ++added;
        }
        std::cerr << "obstacles: " << added << " wall triangles\n";
    }
    if (std::getenv("WALLS") != nullptr && std::strcmp(std::getenv("WALLS"), "0") != 0) {
        std::vector<std::uint32_t> skip;
        if (const char *s = std::getenv("WALL_SKIP"))
            for (const char *q = s; *q != 0;) {
                char *end = nullptr;
                skip.push_back(static_cast<std::uint32_t>(std::strtoul(q, &end, 16)));
                q = *end == ',' ? end + 1 : end;
                if (end == q && *q != 0) break;
            }
        const std::uint32_t wall_hits = dump.u32(0x09D19A90u) - 8u;
        std::size_t added = 0u;
        if (dump.u32(wall_hits) == 0x53544948u)
            for (std::uint32_t r = dump.u32(wall_hits + 0x24u); r + 56u <= wall_hits + dump.u32(wall_hits + 4u) && dump.has(r, 56u); r += 56u) {
                const float nx = dump.f32(r + 40u), ny = dump.f32(r + 44u), nz = dump.f32(r + 48u);
                const float len = nx * nx + ny * ny + nz * nz;
                if (!(len > 0.98f && len < 1.02f)) continue;
                const std::uint32_t flags = dump.u32(r);
                if (ny >= 0.7f || ((flags >> 16u) & unfelt) != 0u || std::find(skip.begin(), skip.end(), flags) != skip.end()) continue;
                host::CollisionTriangle t;
                for (int k = 0; k < 3; ++k) t.v[k] = {dump.f32(r + 4u + k * 12u), dump.f32(r + 8u + k * 12u), dump.f32(r + 12u + k * 12u)};
                t.normal = {nx, ny, nz};
                t.flags = flags;
                tris.push_back(t);
                ++added;
            }
        std::cerr << "walls: " << added << " triangles added\n";
    }
    host::nav::Settings settings;
    if (argc > 5) settings.floor_min_normal_y = std::strtof(argv[5], nullptr);
    if (argc > 6) settings.step = std::strtof(argv[6], nullptr);
    if (argc > 7) settings.climb = std::strtof(argv[7], nullptr);
    if (argc > 8) settings.drop = std::strtof(argv[8], nullptr);
    settings.agent_radius = 40.0f;  // the MHFU adapter's value
    if (const char *r = std::getenv("AGENT_RADIUS")) settings.agent_radius = std::strtof(r, nullptr);
    if (const char *e = std::getenv("OBSTACLE_EXTENT")) settings.obstacle_max_extent = std::strtof(e, nullptr);
    host::nav::NavGrid grid;
    grid.build(tris, settings);
    std::cout << "mesh 0x" << std::hex << mesh << std::dec << ", " << tris.size() << " triangles; grid " << grid.describe() << "\n";
    // y: the walkable ground nearest the given x,z (search the column).
    const auto ground = [&](float x, float z, host::Vec3 &out) {
        for (float y : {0.0f, 500.0f, -500.0f, 1000.0f, 1500.0f, 2000.0f, 3000.0f})
            if (grid.snap({x, y, z}, 400.0f, out)) return true;
        return false;
    };
    host::Vec3 from, to;
    if (!ground(fx, fz, from)) std::cout << "no ground near the start\n";
    if (!ground(tx, tz, to)) std::cout << "no ground near the goal\n";
    std::vector<host::Vec3> route;
    if (grid.find_path(from, to, route)) {
        std::cout << "route, " << route.size() << " turns:";
        for (const auto &p : route) std::cout << ' ' << static_cast<int>(p.x) << ',' << static_cast<int>(p.y) << ',' << static_cast<int>(p.z);
        std::cout << "\n";
    } else {
        std::cout << "no route: " << grid.why() << "\n";
        // Where along the straight line does reachability stop?
        std::vector<host::Vec3> probe_route;
        for (int i = 1; i <= 100; ++i) {
            const float x = fx + (tx - fx) * i / 100.0f, z = fz + (tz - fz) * i / 100.0f;
            host::Vec3 p;
            const bool ground_here = ground(x, z, p);
            const bool ok = ground_here && grid.find_path(from, p, probe_route);
            std::cout << "  " << static_cast<int>(x) << ',' << static_cast<int>(z) << ": "
                      << (ground_here ? "y " + std::to_string(static_cast<int>(p.y)) : std::string("no ground"))
                      << (ok ? " reachable" : " -") << "\n";
        }
    }
    if (argc > 4) grid.write_ppm(argv[4], route);
    return 0;
}
