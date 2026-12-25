// Stage editing: copies of the village's own buildings, drawn by the game
// (LEARNINGS 2026-12-19, "A bigger Pokke").
//
// The village stage's scenery is one PMO model (DATA.BIN 0x16F2, part 0;
// 22 meshes). The stage overlay keeps a model record whose first word,
// 0x09D639E0, points at it, and the game draws it every frame by looping
// over the mesh count in the PMO header (0x08861694 -> 0x0886171C), so the
// file is read live, never compiled into something else. Each mesh is a
// list of groups, and each group is one GE stream that starts with ORIGIN,
// so its vertex and index addresses are relative to the stream itself: a
// group's bytes can be copied anywhere and still draw.
//
// A copy is made by building a bigger PMO in mod memory: the original
// bytes, then the copied streams with their positions moved, then a new
// group table in which the copied mesh owns the extra groups, then a new
// mesh header table. Meshes are not added, because the game keeps a
// per-mesh table sized at load (the model record's +0xC, 8 bytes a mesh);
// groups and materials are only read from the file.
//
// The record's +4 is where the game copied the PMO's mesh data at load:
// VRAM (0x0414E000 in the village). The draw (0x0886171C) emits BASE and
// CALL to +4 plus a group's stream offset, so the copied streams are only
// reached when +4 points at the new file's mesh data instead (the GE reads
// lists from RAM just as well). Both words go back on a console reset.
//
// PSPRECOMP_MHFU_VILLAGE_BUILD="mesh@dx,dz[,dy[,turn]];..." places copies:
// a mesh index, a move in game units, a height (left out or "g": keep the
// original's height above the floor) and a turn in degrees about the mesh's
// own centre. The village's wall block is rebuilt too: the copied piece's
// own wall triangles, plus a closed box of walls round its footprint (the
// game's walls face one way only). Collision layout further down.

#include "mhfu_stage_edit.hpp"
#include "mhfu_ground.hpp"
#include "mhfu_lane.hpp"
#include "mhfu_map_look.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_overlays.hpp"
#include "mod_render.hpp"
#include "display_window.hpp"
#include "ge_gpu_backend.hpp"

#include "lua/console_lua.hpp"
#include "mod/mod_hooks.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <array>
#include <chrono>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kStageModel = 0x09D639E0u;  // the village model record: +0 the PMO
constexpr std::uint32_t kPmoMagic = 0x006F6D70u;     // "pmo\0"
constexpr std::uint32_t kPmoVersion = 0x00302E31u;   // "1.0\0" (Freedom Unite)
constexpr std::uint32_t kVillagePmoSize = 0x45BE0u;
constexpr std::uint16_t kVillageMeshes = 22u;
constexpr std::uint32_t kMeshHeaderSize = 0x18u, kGroupSize = 0x10u;
// Quiet while the in-game editor rebuilds (ten times a second): one line a rebuild.
bool g_quiet = false;

struct Copy {
    int mesh;
    float dx, dy, dz, turn;  // turn in degrees
    bool ground;             // dy from the floor: keep the copy as high above the ground as the original
};

std::vector<Copy> parse_copies() {
    std::vector<Copy> out;
    const char *env = std::getenv("PSPRECOMP_MHFU_VILLAGE_BUILD");
    if (env == nullptr) return out;
    std::string s(env);
    std::size_t at = 0;
    while (at < s.size()) {
        std::size_t end = s.find(';', at);
        if (end == std::string::npos) end = s.size();
        const std::string item = s.substr(at, end - at);
        at = end + 1;
        // mesh@dx,dz[,dy[,turn]]; dy left out or "g" follows the ground.
        Copy c{-1, 0.0f, 0.0f, 0.0f, 0.0f, true};
        const std::size_t sign = item.find('@');
        if (sign == std::string::npos) continue;
        c.mesh = std::atoi(item.substr(0, sign).c_str());
        std::vector<std::string> v;
        for (std::size_t p = sign + 1;;) {
            const std::size_t q = item.find(',', p);
            v.push_back(item.substr(p, q == std::string::npos ? std::string::npos : q - p));
            if (q == std::string::npos) break;
            p = q + 1;
        }
        if (c.mesh < 0 || v.size() < 2) continue;
        c.dx = std::strtof(v[0].c_str(), nullptr);
        c.dz = std::strtof(v[1].c_str(), nullptr);
        if (v.size() > 2 && !v[2].empty() && v[2] != "g") {
            c.dy = std::strtof(v[2].c_str(), nullptr);
            c.ground = false;
        }
        if (v.size() > 3) c.turn = std::strtof(v[3].c_str(), nullptr);
        out.push_back(c);
    }
    return out;
}

std::uint32_t rd32(const std::vector<std::uint8_t> &b, std::size_t at) {
    std::uint32_t v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
std::uint16_t rd16(const std::vector<std::uint8_t> &b, std::size_t at) {
    std::uint16_t v;
    std::memcpy(&v, b.data() + at, 2);
    return v;
}
void wr32(std::vector<std::uint8_t> &b, std::size_t at, std::uint32_t v) { std::memcpy(b.data() + at, &v, 4); }
void wr16(std::vector<std::uint8_t> &b, std::size_t at, std::uint16_t v) { std::memcpy(b.data() + at, &v, 2); }
float rdf(const std::vector<std::uint8_t> &b, std::size_t at) {
    float v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
void pad16(std::vector<std::uint8_t> &b) { b.resize((b.size() + 15u) & ~std::size_t{15}); }

// Where a vertex's position sits for a GE vertex type (the GE packs each
// component at its own alignment; the stride is a multiple of the largest).
struct VertexFormat {
    std::uint32_t stride = 0, position = 0;
    int index_size = 0;  // 0 none, else bytes
    bool ok = false;
};
VertexFormat vertex_format(std::uint32_t vtype) {
    static const std::uint32_t size[4] = {0, 1, 2, 4};
    const std::uint32_t uv = vtype & 3u, colour = (vtype >> 2) & 7u, normal = (vtype >> 5) & 3u, pos = (vtype >> 7) & 3u,
                        weight = (vtype >> 9) & 3u, index = (vtype >> 11) & 3u, weights = ((vtype >> 14) & 7u) + 1u,
                        morph = (vtype >> 18) & 7u;
    VertexFormat f;
    if (pos != 2u || morph != 0u || (vtype >> 23) & 1u) return f;  // only s16 positions, no morphs, not through mode
    std::uint32_t o = 0, align = 1;
    auto place = [&](std::uint32_t n) {
        o = (o + n - 1u) & ~(n - 1u);
        align = std::max(align, n);
    };
    if (weight != 0u) { place(size[weight]); o += size[weight] * weights; }
    if (uv != 0u) { place(size[uv]); o += size[uv] * 2u; }
    if (colour != 0u) {
        const std::uint32_t c = colour == 7u ? 4u : 2u;
        place(c);
        o += c;
    }
    if (normal != 0u) { place(size[normal]); o += size[normal] * 3u; }
    place(2u);
    f.position = o;
    o += 6u;
    f.stride = (o + align - 1u) & ~(align - 1u);
    f.index_size = static_cast<int>(size[index]);
    f.ok = true;
    return f;
}

// Every vertex (offset in the block) the GE stream at `block` draws from.
// False on anything this reader does not expect.
bool stream_vertices(const std::vector<std::uint8_t> &b, std::size_t block, std::size_t end, std::vector<std::uint32_t> &out,
                     VertexFormat &format) {
    if (rd32(b, block) != 0x14000000u) return false;  // ORIGIN first
    std::size_t p = block;
    std::uint32_t vaddr = 0, iaddr = 0, vtype = 0;
    bool have_v = false;
    while (p + 4u <= end) {
        const std::uint32_t w = rd32(b, p);
        p += 4u;
        const std::uint32_t cmd = w >> 24, arg = w & 0xFFFFFFu;
        switch (cmd) {
        case 0x00: case 0x10: case 0x14: case 0x9B: break;  // NOP, BASE, ORIGIN, FACE
        case 0x13: if (arg != 0u) return false; break;      // OFFSET 0 (the reset before RET)
        case 0x01: vaddr = arg; have_v = true; break;
        case 0x02: iaddr = arg; break;
        case 0x12: vtype = arg; format = vertex_format(vtype); if (!format.ok) return false; break;
        case 0x04: {
            if (!have_v || !format.ok) return false;
            const std::uint32_t count = arg & 0xFFFFu;
            for (std::uint32_t k = 0; k < count; ++k) {
                std::uint32_t index = k;
                if (format.index_size == 1) index = b[block + iaddr + k];
                else if (format.index_size == 2) index = rd16(b, block + iaddr + k * 2u);
                else if (format.index_size == 4) index = rd32(b, block + iaddr + k * 4u);
                const std::uint32_t at = vaddr + index * format.stride;
                if (block + at + format.position + 6u > end) return false;
                out.push_back(at);
            }
            if (format.index_size != 0) iaddr += count * static_cast<std::uint32_t>(format.index_size);
            else vaddr += count * format.stride;
            break;
        }
        case 0x0B: return true;  // RET
        default:
            if (cmd >= 0x15u && cmd <= 0xFFu && cmd != 0x08u && cmd != 0x09u && cmd != 0x0Au) break;  // render state
            return false;  // jumps and calls are not expected in a scenery stream
        }
    }
    return false;
}

// Where a copy went: the source mesh's footprint and the move that was made.
struct Placement {
    float lo[2], hi[2];            // the source mesh's x/z box
    float foot_lo[2], foot_hi[2];  // its footprint: the box of its lowest 250 units
    float base, top;               // its lowest and highest y
    float cx, cz, cs, sn, dx, dy, dz;
    int index = -1;  // the copy's place in the layout
    int mesh = -1;
    void apply(float &x, float &y, float &z) const {
        const float rx = x - cx, rz = z - cz;
        x = cx + dx + rx * cs + rz * sn;
        z = cz + dz - rx * sn + rz * cs;
        y += dy;
    }
};

struct Built {
    std::vector<Placement> placements;
    std::vector<std::uint8_t> bytes;
    int copies = 0, generated = 0, hidden = 0;
    std::uint32_t vertices = 0;
    bool changed() const { return copies != 0 || generated != 0 || hidden != 0; }
};

// The floor's height at x, z (the highest floor there), for ground-following copies.
using GroundFn = std::function<bool(float x, float z, float &y)>;

Built build(const std::vector<std::uint8_t> &src, const std::vector<Copy> &copies, const GroundFn &ground,
            const std::vector<ExtraGroup> &generated, const std::vector<int> &hidden) {
    Built out;
    const std::uint16_t meshes = rd16(src, 0x1C);
    const std::uint32_t mesh_hdr = rd32(src, 0x20), group_hdr = rd32(src, 0x24), mesh_data = rd32(src, 0x34);
    const float scale[3] = {rdf(src, 0x10), rdf(src, 0x14), rdf(src, 0x18)};
    std::uint32_t groups = 0;
    for (std::uint16_t m = 0; m < meshes; ++m) {
        const std::size_t h = mesh_hdr + m * kMeshHeaderSize;
        groups = std::max<std::uint32_t>(groups, rd16(src, h + 0x16) + static_cast<std::uint32_t>(rd16(src, h + 0x14)));
    }
    // Each group's stream runs to the next stream (or the end of the file).
    std::vector<std::uint32_t> starts;
    for (std::uint32_t g = 0; g < groups; ++g) starts.push_back(rd32(src, group_hdr + g * kGroupSize + 4u));
    std::vector<std::uint32_t> sorted = starts;
    std::sort(sorted.begin(), sorted.end());
    auto stream_end = [&](std::uint32_t start) {
        const auto it = std::upper_bound(sorted.begin(), sorted.end(), start);
        return it == sorted.end() ? static_cast<std::uint32_t>(src.size()) - mesh_data : *it;
    };

    std::vector<std::uint8_t> b = src;
    pad16(b);
    // Copied streams first (their offsets go in the group table).
    struct NewGroup { int mesh; std::vector<std::uint8_t> record; };
    std::vector<NewGroup> extra;
    for (const Copy &c : copies) {
        if (c.mesh < 0 || c.mesh >= meshes) continue;
        const std::size_t h = mesh_hdr + static_cast<std::uint32_t>(c.mesh) * kMeshHeaderSize;
        const std::uint32_t first = rd16(src, h + 0x16), count = rd16(src, h + 0x14);
        // Pass 1: copy the streams, find their vertices, and the mesh's centre.
        struct Piece { std::size_t at; std::vector<std::uint32_t> verts; VertexFormat format; std::uint32_t group; };
        std::vector<Piece> pieces;
        const std::size_t rollback = b.size();
        bool ok = true;
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        std::vector<float> points;  // x y z of every source vertex
        for (std::uint32_t g = first; g < first + count && ok; ++g) {
            const std::uint32_t start = starts[g], end = stream_end(start);
            pad16(b);
            Piece piece{b.size(), {}, {}, g};
            b.insert(b.end(), src.begin() + mesh_data + start, src.begin() + mesh_data + end);
            ok = stream_vertices(b, piece.at, b.size(), piece.verts, piece.format);
            std::sort(piece.verts.begin(), piece.verts.end());
            piece.verts.erase(std::unique(piece.verts.begin(), piece.verts.end()), piece.verts.end());
            for (const std::uint32_t v : piece.verts) {
                const std::size_t a = piece.at + v + piece.format.position;
                const float x = static_cast<std::int16_t>(rd16(b, a)) / 32768.0f * scale[0];
                const float y = static_cast<std::int16_t>(rd16(b, a + 2u)) / 32768.0f * scale[1];
                const float z = static_cast<std::int16_t>(rd16(b, a + 4u)) / 32768.0f * scale[2];
                points.insert(points.end(), {x, y, z});
                lo[0] = std::min(lo[0], x); hi[0] = std::max(hi[0], x);
                lo[1] = std::min(lo[1], z); hi[1] = std::max(hi[1], z);
            }
            pieces.push_back(std::move(piece));
        }
        float base = 1e30f, top = -1e30f;
        for (std::size_t i = 1; i < points.size(); i += 3) { base = std::min(base, points[i]); top = std::max(top, points[i]); }
        float foot_lo[2] = {1e30f, 1e30f}, foot_hi[2] = {-1e30f, -1e30f};
        for (std::size_t i = 0; i + 2 < points.size(); i += 3) {
            if (points[i + 1] > base + 250.0f) continue;
            foot_lo[0] = std::min(foot_lo[0], points[i]); foot_hi[0] = std::max(foot_hi[0], points[i]);
            foot_lo[1] = std::min(foot_lo[1], points[i + 2]); foot_hi[1] = std::max(foot_hi[1], points[i + 2]);
        }
        // Pass 2: move and turn every position (about the centre), in range or not at all.
        const float cx = (lo[0] + hi[0]) * 0.5f, cz = (lo[1] + hi[1]) * 0.5f;
        const float turn = c.turn * 3.14159265f / 180.0f, cs = std::cos(turn), sn = std::sin(turn);
        float dy = c.dy;
        if (c.ground && foot_lo[0] < foot_hi[0]) {
            // The floor under the footprint (centre and corners, inset), here and there.
            float was = -1e30f, now = -1e30f;
            Placement probe{{0, 0}, {0, 0}, {0, 0}, {0, 0}, 0, 0, cx, cz, cs, sn, c.dx, 0.0f, c.dz};
            for (int k = 0; k < 5; ++k) {
                const float fx = k == 0 ? 0.5f : (k == 1 || k == 4 ? 0.15f : 0.85f), fz = k == 0 ? 0.5f : (k <= 2 ? 0.15f : 0.85f);
                float x = foot_lo[0] + (foot_hi[0] - foot_lo[0]) * fx, z = foot_lo[1] + (foot_hi[1] - foot_lo[1]) * fz, y = 0.0f, h;
                if (ground(x, z, h)) was = std::max(was, h);
                probe.apply(x, y, z);
                if (ground(x, z, h)) now = std::max(now, h);
            }
            if (was > -1e29f && now > -1e29f) dy = now - was;
            if (!g_quiet) std::fprintf(stderr, "[stage] copy of mesh %d at %.0f,%.0f: ground %.0f -> %.0f, dy %.0f\n", c.mesh, cx + c.dx, cz + c.dz, was, now, dy);
        }
        std::uint32_t moved = 0;
        for (Piece &piece : pieces) {
            if (!ok) break;
            for (const std::uint32_t v : piece.verts) {
                const std::size_t a = piece.at + v + piece.format.position;
                const float x = static_cast<std::int16_t>(rd16(b, a)) / 32768.0f * scale[0] - cx;
                const float y = static_cast<std::int16_t>(rd16(b, a + 2u)) / 32768.0f * scale[1];
                const float z = static_cast<std::int16_t>(rd16(b, a + 4u)) / 32768.0f * scale[2] - cz;
                const float w[3] = {cx + c.dx + x * cs + z * sn, y + dy, cz + c.dz - x * sn + z * cs};
                for (int k = 0; k < 3; ++k) {
                    const float q = std::round(w[k] / scale[k] * 32768.0f);
                    if (q < -32768.0f || q > 32767.0f) { ok = false; break; }
                    wr16(b, a + 2u * k, static_cast<std::uint16_t>(static_cast<std::int16_t>(q)));
                }
                ++moved;
            }
        }
        if (!ok) {
            std::fprintf(stderr, "[stage] copy of mesh %d skipped (an unexpected stream or out of range)\n", c.mesh);
            b.resize(rollback);
            continue;
        }
        for (const Piece &piece : pieces) {
            std::vector<std::uint8_t> rec(src.begin() + group_hdr + piece.group * kGroupSize,
                                          src.begin() + group_hdr + (piece.group + 1u) * kGroupSize);
            const std::uint32_t old_start = starts[piece.group], new_start = static_cast<std::uint32_t>(piece.at) - mesh_data;
            std::uint32_t f;
            for (int k = 1; k < 4; ++k) {  // stream, vertex and index offsets move together
                std::memcpy(&f, rec.data() + 4 * k, 4);
                f = f - old_start + new_start;
                std::memcpy(rec.data() + 4 * k, &f, 4);
            }
            extra.push_back({c.mesh, std::move(rec)});
        }
        out.placements.push_back({{lo[0], lo[1]}, {hi[0], hi[1]}, {foot_lo[0], foot_lo[1]}, {foot_hi[0], foot_hi[1]}, base, top,
                                  cx, cz, cs, sn, c.dx, dy, c.dz, static_cast<int>(&c - copies.data()), c.mesh});
        out.vertices += moved;
        ++out.copies;
    }
    // A group names its material by a signed byte from its mesh's first place
    // in the material list (0x08861950), so it can have another mesh's.
    const auto material_of = [&](const ExtraGroup &g) {
        if (g.material_mesh < 0 || g.material_mesh >= meshes) return g.material;
        const auto first = [&](int m) { return static_cast<int>(rd16(src, mesh_hdr + static_cast<std::size_t>(m) * kMeshHeaderSize + 0x12)); };
        return static_cast<std::uint8_t>(static_cast<std::int8_t>(first(g.material_mesh) + g.material - first(g.mesh)));
    };
    // Generated groups (new ground): their blocks as they are.
    for (const ExtraGroup &g : generated) {
        if (g.mesh < 0 || g.mesh >= meshes) continue;
        pad16(b);
        const std::uint32_t start = static_cast<std::uint32_t>(b.size()) - mesh_data;
        b.insert(b.end(), g.block.begin(), g.block.end());
        std::vector<std::uint8_t> rec(kGroupSize, 0);
        rec[0] = material_of(g);
        const std::uint32_t offs[3] = {start, start + g.vertices_at, start + g.indices_at};
        std::memcpy(rec.data() + 4, offs, 12);
        extra.push_back({g.mesh, std::move(rec)});
        ++out.generated;
    }
    auto is_hidden = [&hidden](int m) { return std::find(hidden.begin(), hidden.end(), m) != hidden.end(); };
    for (std::uint16_t m = 0; m < meshes; ++m) out.hidden += is_hidden(m) ? 1 : 0;
    if (!out.changed()) return out;

    // The group table, mesh by mesh, each mesh's copies after its own groups.
    pad16(b);
    const std::uint32_t new_group_hdr = static_cast<std::uint32_t>(b.size());
    std::vector<std::uint16_t> sub_count(meshes), sub_first(meshes);
    std::uint32_t written = 0;
    for (std::uint16_t m = 0; m < meshes; ++m) {
        const std::size_t h = mesh_hdr + m * kMeshHeaderSize;
        const std::uint32_t first = rd16(src, h + 0x16), count = rd16(src, h + 0x14);
        sub_first[m] = static_cast<std::uint16_t>(written);
        // A hidden mesh keeps only its copies (and generated groups).
        if (!is_hidden(m)) {
            b.insert(b.end(), src.begin() + group_hdr + first * kGroupSize, src.begin() + group_hdr + (first + count) * kGroupSize);
            written += count;
        }
        for (const NewGroup &g : extra) {
            if (g.mesh != m) continue;
            b.insert(b.end(), g.record.begin(), g.record.end());
            ++written;
        }
        sub_count[m] = static_cast<std::uint16_t>(written - sub_first[m]);
    }
    pad16(b);
    const std::uint32_t new_mesh_hdr = static_cast<std::uint32_t>(b.size());
    b.insert(b.end(), src.begin() + mesh_hdr, src.begin() + mesh_hdr + meshes * kMeshHeaderSize);
    for (std::uint16_t m = 0; m < meshes; ++m) {
        wr16(b, new_mesh_hdr + m * kMeshHeaderSize + 0x14, sub_count[m]);
        wr16(b, new_mesh_hdr + m * kMeshHeaderSize + 0x16, sub_first[m]);
    }
    pad16(b);
    wr32(b, 0x08, static_cast<std::uint32_t>(b.size()));
    wr32(b, 0x20, new_mesh_hdr);
    wr32(b, 0x24, new_group_hdr);
    out.bytes = std::move(b);
    return out;
}

// ---- Collision ----
// A HITS block (pointers absolute once loaded): +0 "HITS", +4 size, +8/+0xC
// the cell size in x and z (501), +0x10/+0x14 the cells across (40 x 40),
// +0x18/+0x1C the origin (0, 0), +0x20 the cell table (cx * 40 + cz, each a
// list of triangle pointers ending in 0xFFFFFFFF), +0x24 the triangles (56
// bytes: u32 surface flags, three corners, the unit normal, d = -(n . v0)).
// *(0x09D19A90) is the area's wall block + 8, *(0x09D19A94) its floor + 8.
constexpr std::uint32_t kWallPointer = 0x09D19A90u, kFloorPointer = 0x09D19A94u;
constexpr std::uint32_t kHitsMagic = 0x53544948u;  // "HITS"
constexpr std::uint32_t kTriangleSize = 56u;

// What to change in a block.
struct HitsEdit {
    // Copies: the original's triangles under each copied piece, moved the
    // same way, and a closed box of walls round its footprint (walls only;
    // the game's own walls face one way only, so copied ones leave a copy
    // open at the back).
    const std::vector<Placement> *copies = nullptr;
    const std::vector<HitsTriangle> *extra = nullptr;
    // An original triangle (corners, normal) to leave out.
    std::function<bool(const float *corners, const float *normal)> drop;
    // At least this many cells across in x and z (0: the block's own). The
    // cells keep their size, so the block reaches further in +x and +z
    // (the game has no origin offset: nothing below 0). The walls and the
    // floor must get the same counts: the game clamps both blocks' cell
    // ranges by the walls' counts (0x09C3B5C0).
    std::uint32_t cols = 0, rows = 0;
    // Originals are cut off at this x (0: not): what lies before it stays as
    // it was, in the same plane.
    float cut_x = 0.0f;
};
// The game keeps cell numbers in bytes (0x09C3B5C0 stores them with sb).
constexpr std::uint32_t kMaxCellsAcross = 255u;
// How far the new ground may reach (x1, z1). The grid grows to it (cells of
// 501: 101 a side at most here); the village model's vertices are s16
// times its scale (58921 in x), so 50000 leaves room.
constexpr float kGroundMax = 50000.0f;

// The block (its bytes as loaded at address h) rebuilt for address at.
// Empty when nothing changes or the block is not what this expects.
std::vector<std::uint8_t> rebuild_hits(const std::vector<std::uint8_t> &src, std::uint32_t h, const HitsEdit &edit,
                                       std::uint32_t at, std::uint32_t &added, std::uint32_t &dropped) {
    added = dropped = 0;
    std::vector<std::uint8_t> out;
    const std::uint32_t size = static_cast<std::uint32_t>(src.size());
    if (size < 0x28u || rd32(src, 0) != kHitsMagic) return out;
    const std::uint32_t cell_x = rd32(src, 8), cell_z = rd32(src, 0xC);
    std::uint32_t cols = rd32(src, 0x10), rows = rd32(src, 0x14);
    if (cell_x == 0u || cell_z == 0u || cols == 0u || rows == 0u || cols * rows > 4096u || rd32(src, 0x18) != 0u ||
        rd32(src, 0x1C) != 0u || rd32(src, 0x20) != h + 0x28u)
        return out;
    const std::uint32_t tris = rd32(src, 0x24), cells = cols * rows;
    if (tris < h + 0x28u + cells * 4u || tris >= h + size) return out;
    std::vector<std::vector<std::uint32_t>> lists(cells);
    std::uint32_t count = 0;
    for (std::uint32_t c = 0; c < cells; ++c) {
        std::uint32_t p = rd32(src, 0x28 + c * 4u);
        for (int guard = 0; guard < 100000; ++guard, p += 4u) {
            if (p < h || p + 4u > h + size) return std::vector<std::uint8_t>{};
            const std::uint32_t v = rd32(src, p - h);
            if (v == 0xFFFFFFFFu) break;
            if (v < tris || (v - tris) % kTriangleSize != 0u || v + kTriangleSize > h + size) return std::vector<std::uint8_t>{};
            lists[c].push_back((v - tris) / kTriangleSize);
            count = std::max(count, (v - tris) / kTriangleSize + 1u);
        }
    }
    // A bigger grid: the same cells, more of them. A cell's list moves to
    // its place in the new table (cx * rows + cz, rows being the z count).
    const std::uint32_t old_rows = rows;
    const bool grown = edit.cols > cols || edit.rows > rows;
    if (grown) {
        const std::uint32_t new_cols = std::max(cols, edit.cols), new_rows = std::max(rows, edit.rows);
        if (new_cols > kMaxCellsAcross || new_rows > kMaxCellsAcross) return std::vector<std::uint8_t>{};
        std::vector<std::vector<std::uint32_t>> moved(static_cast<std::size_t>(new_cols) * new_rows);
        for (std::uint32_t c = 0; c < cells; ++c) moved[(c / old_rows) * new_rows + c % old_rows] = std::move(lists[c]);
        lists = std::move(moved);
        cols = new_cols;
        rows = new_rows;
    }
    const std::uint32_t all_cells = cols * rows;
    std::vector<std::uint8_t> triangles(src.begin() + (tris - h), src.begin() + (tris - h) + count * kTriangleSize);
    // Originals left out, or cut.
    std::vector<std::uint32_t> cut;
    if (edit.drop || edit.cut_x > 0.0f) {
        std::vector<std::uint8_t> gone(count, 0);
        for (std::uint32_t i = 0; i < count; ++i) {
            float f[12];
            std::memcpy(f, triangles.data() + i * kTriangleSize + 4u, sizeof f);
            if (edit.drop && edit.drop(f, f + 9)) { gone[i] = 1; ++dropped; }
            else if (edit.cut_x > 0.0f && std::max({f[0], f[3], f[6]}) > edit.cut_x) { gone[i] = 1; ++dropped; cut.push_back(i); }
        }
        if (dropped != 0u)
            for (auto &l : lists) l.erase(std::remove_if(l.begin(), l.end(), [&](std::uint32_t i) { return gone[i] != 0; }), l.end());
    }
    auto file = [&](std::uint32_t index, const float *f) {
        const float lo[2] = {std::min({f[0], f[3], f[6]}), std::min({f[2], f[5], f[8]})};
        const float hi[2] = {std::max({f[0], f[3], f[6]}), std::max({f[2], f[5], f[8]})};
        const int c0 = std::max(0, static_cast<int>(std::floor(lo[0] / cell_x))), c1 = std::min<int>(cols - 1, static_cast<int>(std::floor(hi[0] / cell_x)));
        const int r0 = std::max(0, static_cast<int>(std::floor(lo[1] / cell_z))), r1 = std::min<int>(rows - 1, static_cast<int>(std::floor(hi[1] / cell_z)));
        for (int cx = c0; cx <= c1; ++cx)
            for (int cz = r0; cz <= r1; ++cz) lists[static_cast<std::uint32_t>(cx) * rows + static_cast<std::uint32_t>(cz)].push_back(index);
    };
    // A triangle from corners; its normal from the winding.
    auto add = [&](std::uint32_t flags, const float *p) {
        const float e1[3] = {p[3] - p[0], p[4] - p[1], p[5] - p[2]}, e2[3] = {p[6] - p[0], p[7] - p[1], p[8] - p[2]};
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(len > 0.0f)) return;
        for (float &v : n) v /= len;
        const float f[13] = {p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], n[0], n[1], n[2],
                             -(n[0] * p[0] + n[1] * p[1] + n[2] * p[2])};
        const std::size_t o = triangles.size();
        triangles.resize(o + kTriangleSize);
        std::memcpy(triangles.data() + o, &flags, 4);
        std::memcpy(triangles.data() + o + 4u, f, sizeof f);
        file(static_cast<std::uint32_t>(o / kTriangleSize), f);
        ++added;
    };
    for (const std::uint32_t i : cut) {
        float f[9];
        std::uint32_t flags;
        std::memcpy(&flags, triangles.data() + i * kTriangleSize, 4);
        std::memcpy(f, triangles.data() + i * kTriangleSize + 4u, sizeof f);
        std::vector<std::array<float, 3>> part;  // the corners before the cut, and where the edges cross it
        for (int k = 0; k < 9; k += 3) {
            const float *a = f + k, *b = f + (k + 3) % 9;
            if (a[0] <= edit.cut_x) part.push_back({a[0], a[1], a[2]});
            if ((a[0] <= edit.cut_x) != (b[0] <= edit.cut_x)) {
                const float t = (edit.cut_x - a[0]) / (b[0] - a[0]);
                part.push_back({edit.cut_x, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t});
            }
        }
        for (std::size_t k = 1; k + 1u < part.size(); ++k) {
            const float t[9] = {part[0][0], part[0][1], part[0][2], part[k][0], part[k][1], part[k][2], part[k + 1u][0], part[k + 1u][1], part[k + 1u][2]};
            add(flags, t);
        }
    }
    if (edit.copies != nullptr) {
        for (const Placement &pl : *edit.copies) {
            constexpr float kMargin = 60.0f;
            for (std::uint32_t i = 0; i < count; ++i) {
                float f[12];
                std::memcpy(f, triangles.data() + i * kTriangleSize + 4u, sizeof f);
                bool inside = true;
                for (int k = 0; k < 9 && inside; k += 3)
                    inside = f[k] >= pl.lo[0] - kMargin && f[k] <= pl.hi[0] + kMargin && f[k + 2] >= pl.lo[1] - kMargin &&
                             f[k + 2] <= pl.hi[1] + kMargin;
                if (!inside) continue;
                for (int k = 0; k < 9; k += 3) pl.apply(f[k], f[k + 1], f[k + 2]);
                std::uint32_t flags;
                std::memcpy(&flags, triangles.data() + i * kTriangleSize, 4);
                add(flags, f);  // same winding, so the same side faces out
            }
            if (!(pl.foot_lo[0] < pl.foot_hi[0]) || !(pl.foot_lo[1] < pl.foot_hi[1])) continue;
            float corner[4][3] = {{pl.foot_lo[0], 0, pl.foot_lo[1]}, {pl.foot_hi[0], 0, pl.foot_lo[1]},
                                  {pl.foot_hi[0], 0, pl.foot_hi[1]}, {pl.foot_lo[0], 0, pl.foot_hi[1]}};
            for (auto &c : corner) pl.apply(c[0], c[1], c[2]);
            const float y0 = pl.base + pl.dy - 300.0f, y1 = pl.top + pl.dy;
            for (int s = 0; s < 4; ++s) {
                const float *a = corner[s], *b = corner[(s + 1) % 4];
                const float q[4][9] = {{a[0], y0, a[2], b[0], y0, b[2], a[0], y1, a[2]}, {b[0], y0, b[2], b[0], y1, b[2], a[0], y1, a[2]},
                                       {a[0], y0, a[2], a[0], y1, a[2], b[0], y0, b[2]}, {b[0], y0, b[2], a[0], y1, a[2], b[0], y1, b[2]}};
                for (const auto &t : q) add(0u, t);  // one face, then the other
            }
        }
    }
    if (edit.extra != nullptr)
        for (const HitsTriangle &t : *edit.extra) add(t.flags, t.p);
    if (added == 0u && dropped == 0u && !grown) return out;
    // Header | cell table | lists | triangles (the game's own order: the
    // block's size then ends the triangle array exactly, as the adapter's
    // navmesh reader expects).
    std::uint32_t list_words = 0;
    for (const auto &l : lists) list_words += static_cast<std::uint32_t>(l.size()) + 1u;
    const std::uint32_t lists_at = 0x28u + all_cells * 4u;
    const std::uint32_t tri_at = (lists_at + list_words * 4u + 15u) & ~15u;
    out.assign(src.begin(), src.begin() + 0x28);
    out.resize(tri_at);
    wr32(out, 0x10, cols);
    wr32(out, 0x14, rows);
    std::uint32_t w = lists_at;
    for (std::uint32_t c = 0; c < all_cells; ++c) {
        wr32(out, 0x28u + c * 4u, at + w);
        for (const std::uint32_t i : lists[c]) { wr32(out, w, at + tri_at + i * kTriangleSize); w += 4u; }
        wr32(out, w, 0xFFFFFFFFu);
        w += 4u;
    }
    out.insert(out.end(), triangles.begin(), triangles.end());
    wr32(out, 4, static_cast<std::uint32_t>(out.size()));
    wr32(out, 0x20, at + 0x28u);
    wr32(out, 0x24, at + tri_at);
    return out;
}

// The highest floor triangle (not steeper than the game's 0.35 slope limit)
// over x, z in the block at h.
bool floor_height(GuestMemory &m, std::uint32_t h, float x, float z, float &y) {
    const std::uint32_t cell_x = m.load32(h + 8u), cell_z = m.load32(h + 0xCu), cols = m.load32(h + 0x10u), rows = m.load32(h + 0x14u);
    if (cell_x == 0u || cell_z == 0u || x < 0.0f || z < 0.0f) return false;
    const std::uint32_t cx = static_cast<std::uint32_t>(x) / cell_x, cz = static_cast<std::uint32_t>(z) / cell_z;
    if (cx >= cols || cz >= rows) return false;
    bool found = false;
    std::uint32_t p = m.load32(m.load32(h + 0x20u) + (cx * rows + cz) * 4u);
    for (int guard = 0; guard < 10000; ++guard, p += 4u) {
        const std::uint32_t t = m.load32(p);
        if (t == 0xFFFFFFFFu) break;
        float f[13];
        for (int k = 0; k < 13; ++k) f[k] = std::bit_cast<float>(m.load32(t + 4u + 4u * k));
        if (f[10] < 0.35f) continue;
        const float d0 = (f[3] - f[0]) * (z - f[2]) - (f[5] - f[2]) * (x - f[0]);
        const float d1 = (f[6] - f[3]) * (z - f[5]) - (f[8] - f[5]) * (x - f[3]);
        const float d2 = (f[0] - f[6]) * (z - f[8]) - (f[2] - f[8]) * (x - f[6]);
        if ((d0 < 0 || d1 < 0 || d2 < 0) && (d0 > 0 || d1 > 0 || d2 > 0)) continue;
        const float hy = -(f[9] * x + f[11] * z + f[12]) / f[10];
        if (!found || hy > y) y = hy;
        found = true;
    }
    return found;
}

// PSPRECOMP_MHFU_VILLAGE_GROUND: "1" (the default area) or "x0,z0,x1,z1[,step]".
GroundSpec parse_ground() {
    GroundSpec g;
    const char *env = std::getenv("PSPRECOMP_MHFU_VILLAGE_GROUND");
    if (env == nullptr || *env == '\0' || std::string(env) == "0") return g;
    g.on = true;
    float v[5];
    const int n = std::sscanf(env, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
    if (n >= 4) { g.x0 = v[0]; g.z0 = v[1]; g.x1 = v[2]; g.z1 = v[3]; }
    if (n >= 5) g.step = v[4];
    return g;
}

// ---- Layout ----
// What to change in the village: copies of its pieces and new ground. From
// the switches (PSPRECOMP_MHFU_VILLAGE_BUILD, PSPRECOMP_MHFU_VILLAGE_GROUND)
// or from a layout file (PSPRECOMP_MHFU_VILLAGE_LAYOUT), which is read again
// whenever it is saved, while the game runs.
struct Layout {
    std::vector<Copy> copies;
    std::vector<int> hidden;       // village meshes not drawn (their copies still are)
    GroundSpec ground;
    bool lane = false;             // the lower lane (mhfu_lane.cpp)
    bool empty() const { return copies.empty() && hidden.empty() && !ground.on && !lane; }
};

// A layout file, one change a line ('#' starts a comment):
//   ground [x0 z0 x1 z1 [step]]      new ground over that area (default area if left out)
//   copy MESH DX DZ [DY|g [TURN]]    a copy of village mesh MESH moved by DX, DZ
//                                    (DY up, or g: set on the ground), turned TURN degrees
//   lane                             the lower lane, over a bridge from the ledge
//                                    beside the Farm Lift (not together with ground)
//   hide MESH                        village mesh MESH not drawn (copies of it still are;
//                                    its walls and floor stay)
// See profiles/mhfu/layouts/README.md.
bool parse_layout(std::istream &in, Layout &out, std::string &error) {
    out = Layout{};
    std::string line;
    int number = 0;
    auto number_from = [](const std::string &word, float &v) {
        char *end = nullptr;
        v = std::strtof(word.c_str(), &end);
        return end != word.c_str() && *end == '\0';
    };
    while (std::getline(in, line)) {
        ++number;
        if (const std::size_t hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        std::istringstream words(line);
        std::vector<std::string> w;
        for (std::string word; words >> word;) w.push_back(word);
        if (w.empty()) continue;
        auto fail = [&](const char *why) {
            error = "line " + std::to_string(number) + ": " + why;
            return false;
        };
        if (w[0] == "ground") {
            GroundSpec g;
            g.on = true;
            float v[5];
            const std::size_t n = w.size() - 1;
            if (n != 0 && n != 4 && n != 5) return fail("ground takes no numbers, or x0 z0 x1 z1 [step]");
            for (std::size_t k = 0; k < n; ++k)
                if (!number_from(w[k + 1], v[k])) return fail("ground: not a number");
            if (n >= 4) { g.x0 = v[0]; g.z0 = v[1]; g.x1 = v[2]; g.z1 = v[3]; }
            if (n == 5) g.step = v[4];
            if (!(g.x0 < g.x1 && g.z0 < g.z1)) return fail("ground: x0 must be below x1 and z0 below z1");
            if (g.x0 < 0.0f || g.z0 < 0.0f || g.x1 > kGroundMax || g.z1 > kGroundMax)
                return fail("ground: the area must lie within 0..50000 on both axes");
            out.ground = g;
        } else if (w[0] == "copy") {
            if (w.size() < 4 || w.size() > 6) return fail("copy MESH DX DZ [DY|g [TURN]]");
            Copy c{-1, 0.0f, 0.0f, 0.0f, 0.0f, true};
            float mesh = 0;
            if (!number_from(w[1], mesh) || !number_from(w[2], c.dx) || !number_from(w[3], c.dz)) return fail("copy: not a number");
            c.mesh = static_cast<int>(mesh);
            if (c.mesh < 0 || c.mesh >= kVillageMeshes || static_cast<float>(c.mesh) != mesh) return fail("copy: the village has meshes 0..21");
            if (w.size() > 4 && w[4] != "g") {
                if (!number_from(w[4], c.dy)) return fail("copy: DY is a number or g");
                c.ground = false;
            }
            if (w.size() > 5 && !number_from(w[5], c.turn)) return fail("copy: TURN is a number");
            out.copies.push_back(c);
        } else if (w[0] == "hide") {
            float mesh = 0;
            if (w.size() != 2 || !number_from(w[1], mesh)) return fail("hide MESH");
            const int k = static_cast<int>(mesh);
            if (k < 0 || k >= kVillageMeshes || static_cast<float>(k) != mesh) return fail("hide: the village has meshes 0..21");
            out.hidden.push_back(k);
        } else if (w[0] == "lane") {
            if (w.size() != 1) return fail("lane takes no numbers");
            out.lane = true;
        } else {
            return fail("unknown word (ground, lane, copy, hide)");
        }
        if (out.lane && out.ground.on) return fail("lane and ground cannot be used together");
    }
    return true;
}

Layout layout_from_switches() {
    Layout l;
    l.copies = parse_copies();
    l.ground = parse_ground();
    const char *lane = std::getenv("PSPRECOMP_MHFU_VILLAGE_LANE");
    l.lane = lane != nullptr && lane[0] == '1' && !l.ground.on;
    return l;
}

// The layout file, read again when its time changes (checked twice a second).
struct LayoutFile {
    std::string path;
    std::filesystem::file_time_type seen{};
    bool have = false;
    unsigned tick = 0;
    // True when a new layout was read into out.
    bool poll(Layout &out) {
        if (path.empty() || tick++ % 30u != 0u) return false;
        std::error_code ec;
        const auto when = std::filesystem::last_write_time(path, ec);
        if (ec || (have && when == seen)) return false;
        seen = when;
        have = true;
        std::ifstream in(path);
        if (!in) return false;
        Layout next;
        std::string error;
        if (!parse_layout(in, next, error)) {
            std::fprintf(stderr, "[stage] layout %s not used: %s\n", path.c_str(), error.c_str());
            return false;
        }
        std::fprintf(stderr, "[stage] layout %s: %zu copies, %zu hidden, %s%s\n", path.c_str(), next.copies.size(), next.hidden.size(),
                     next.ground.on ? "new ground" : "no new ground", next.lane ? ", the lower lane" : "");
        out = std::move(next);
        return true;
    }
};

psprecomp::Runtime *g_rt = nullptr;
// Pointer values: the game's and ours (model: the PMO; walls and floor: block + 8).
std::uint32_t g_original = 0, g_original_data = 0, g_ours = 0, g_failed_for = 0;
std::uint32_t g_wall_original = 0, g_wall_ours = 0, g_floor_original = 0, g_floor_ours = 0;
// Blocks of ours the game may still be drawing from: freed a few vblanks
// after the game was pointed elsewhere (its display lists CALL into them).
std::vector<std::pair<std::uint32_t, unsigned>> g_free_later;
unsigned g_vblank = 0;
unsigned g_model_generation = 0;  // counts the changes to the stage record's model (stage_edit_model_generation)
constexpr unsigned kFreeAfter = 8u;

void free_later(std::uint32_t block) {
    if (block != 0u) g_free_later.emplace_back(block, g_vblank + kFreeAfter);
}

bool village_pmo(GuestMemory &m, std::uint32_t p) {
    if (p < 0x08800000u || p >= 0x0A000000u || (p & 3u) != 0u) return false;
    return m.load32(p) == kPmoMagic && m.load32(p + 4u) == kPmoVersion && m.load32(p + 8u) == kVillagePmoSize &&
           m.load16(p + 0x1Cu) == kVillageMeshes;
}

// A block of the village's (same DATA.BIN pack as the model), or 0.
std::uint32_t village_block(GuestMemory &m, std::uint32_t pointer, std::uint32_t pmo) {
    const std::uint32_t h = m.load32(pointer) - 8u;
    if (h < pmo || h >= pmo + 0x100000u || m.load32(h) != kHitsMagic) return 0u;
    const std::uint32_t size = m.load32(h + 4u);
    return size >= 0x28u && size <= 0x200000u ? h : 0u;
}


// Rebuilds the block (the game's own, at h) with the edit and points the
// game at the result; the previous one of ours is freed later. With
// nothing to change the game gets its own block back.
void swap_block(psprecomp::Runtime &rt, std::uint32_t pointer, std::uint32_t h, const HitsEdit &edit, std::uint32_t &original,
                std::uint32_t &ours, const char *what) {
    GuestMemory &m = rt.memory();
    std::vector<std::uint8_t> src(m.load32(h + 4u));
    m.copy_out(h, src);
    std::uint32_t added = 0, dropped = 0;
    const std::size_t size = rebuild_hits(src, h, edit, 0u, added, dropped).size();
    const std::uint32_t at = size == 0u ? 0u : vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(size));
    if (size != 0u && at == 0u) std::fprintf(stderr, "[stage] no mod memory for the village %s (%zu bytes)\n", what, size);
    if (ours != 0u) free_later(ours - 8u);
    if (at == 0u) {
        m.store32(pointer, h + 8u);
        ours = 0;
        return;
    }
    m.copy_in(at, rebuild_hits(src, h, edit, at, added, dropped));
    original = h + 8u;
    ours = at + 8u;
    m.store32(pointer, ours);
    if (!g_quiet)
        std::fprintf(stderr, "[stage] village %s at 0x%08X: %u triangles added, %u left out, %u x %u cells, %zu bytes (was 0x%08X)\n",
                     what, at, added, dropped, m.load32(at + 0x10u), m.load32(at + 0x14u), size, h);
}

// The zone as the game had it, to put back when the ground changes.
std::uint32_t g_zone = 0;
constexpr int kZoneWords = 16;  // corners' x, z; base point; up; depth
std::uint32_t g_zone_original[kZoneWords];

void restore_camera_zone(GuestMemory &m) {
    if (g_zone == 0u) return;
    for (int k = 0; k < kZoneWords; ++k) m.store32(g_zone + 4u * k, g_zone_original[k]);
}

// The village's camera zones (pack part 4; the pack starts 0x40 before the
// PMO, a u32 count then offset/size pairs). The camera follows the hunter
// only inside a zone; outside them it falls back to a fixed view of the
// plaza (eye 11088, 138, 12611). A zone record has 0.7f at +0x10 and at
// +0x14 a pointer to its area: four corners, their x values then their z
// values (the main zone: x 4820..13796, z 5568..14310; run pk2 against pk1,
// 2026-12-19). The main zone is the one round the plaza; it is grown to
// cover the new ground, corners kept in the game's order (SW, NE, NW, SE).
// After the corners (+0x20) comes a height band: a base point whose y
// (+0x24) is the bottom, an up vector (+0x30: 0, 1, 0) and a depth (+0x3C).
// The hunter must be inside it too: the main zone's is -1729 up 3080, to y
// 1351, and on the rim hills the camera let go between hunter y 1346 and 1441
// (run rimdump, 2026-12-20). It is stretched over the new ground's heights.
bool widen_camera_zone(GuestMemory &m, std::uint32_t pmo, const GroundSpec &g, const Ground &ground) {
    const std::uint32_t pack = pmo - 0x40u;
    if (m.load32(pack) < 5u || m.load32(pack + 4u) != 0x40u) return false;
    const std::uint32_t part = pack + m.load32(pack + 4u + 8u * 4u), size = m.load32(pack + 8u + 8u * 4u);
    if (size == 0u || size > 0x10000u) return false;
    auto f = [&m](std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); };
    for (std::uint32_t o = 0; o + 0x18u <= size; o += 2u) {
        const std::uint32_t r = part + o;
        if (m.load16(r + 0x10u) != 0x3333u || m.load16(r + 0x12u) != 0x3F33u) continue;  // 0.7f, record + 0x10
        const std::uint32_t area = m.load16(r + 0x14u) | (static_cast<std::uint32_t>(m.load16(r + 0x16u)) << 16);
        if (area < part || area + 4u * kZoneWords > part + size || (area & 3u) != 0u) continue;
        float x[4], z[4];  // the zone as the game made it (it may be widened already)
        for (int k = 0; k < 4; ++k) {
            x[k] = area == g_zone ? std::bit_cast<float>(g_zone_original[k]) : f(area + 4u * k);
            z[k] = area == g_zone ? std::bit_cast<float>(g_zone_original[4 + k]) : f(area + 16u + 4u * k);
        }
        const float lx = std::min({x[0], x[1], x[2], x[3]}), hx = std::max({x[0], x[1], x[2], x[3]});
        const float lz = std::min({z[0], z[1], z[2], z[3]}), hz = std::max({z[0], z[1], z[2], z[3]});
        if (!(lx < 10300.0f && hx > 10300.0f && lz < 11150.0f && hz > 11150.0f)) continue;  // round the plaza
        if (g_zone != area) {
            g_zone = area;
            for (int k = 0; k < kZoneWords; ++k) g_zone_original[k] = m.load32(area + 4u * k);
        }
        auto orig = [](int k) { return std::bit_cast<float>(g_zone_original[k]); };
        const float nx[4] = {std::min(lx, g.x0), std::max(hx, g.x1), std::min(lx, g.x0), std::max(hx, g.x1)};
        const float nz[4] = {std::max(hz, g.z1), std::min(lz, g.z0), std::min(lz, g.z0), std::max(hz, g.z1)};
        for (int k = 0; k < 4; ++k) {
            m.store32(area + 4u * k, std::bit_cast<std::uint32_t>(nx[k]));
            m.store32(area + 16u + 4u * k, std::bit_cast<std::uint32_t>(nz[k]));
        }
        const float base = orig(9), top = base + orig(15);
        float new_base = base, new_top = top;
        if (orig(12) == 0.0f && orig(13) == 1.0f && orig(14) == 0.0f && !ground.heights.empty()) {
            const auto [lo, hi] = std::minmax_element(ground.heights.begin(), ground.heights.end());
            new_base = std::min(base, *lo - 500.0f);
            new_top = std::max(top, *hi + 1000.0f);
            m.store32(area + 0x24u, std::bit_cast<std::uint32_t>(new_base));
            m.store32(area + 0x3Cu, std::bit_cast<std::uint32_t>(new_top - new_base));
        } else {
            std::fprintf(stderr, "[stage] village camera zone: height band not as expected, left as it is\n");
        }
        if (!g_quiet)
            std::fprintf(stderr, "[stage] village camera zone at 0x%08X: x %.0f..%.0f z %.0f..%.0f y %.0f..%.0f -> x %.0f..%.0f z %.0f..%.0f y %.0f..%.0f\n",
                         area, lx, hx, lz, hz, base, top, nx[0], nx[1], nz[1], nz[0], new_base, new_top);
        return true;
    }
    std::fprintf(stderr, "[stage] village camera zone not found\n");
    return false;
}


// The village's cloud bank: the stage's second model (record 0x180 after the
// village's; DATA.BIN 0x16F2 part 2, 20 meshes). Its mesh 1 is a ring that
// turns slowly about world (6017, 0, -15508): a wall of cloud from 31047 to
// about 34000 units out, up to 5507 high. The game's own village ends just
// inside it (its far corner is about 30800 out); the new ground goes past it,
// and a hunter out there stood inside the cloud and was lost behind its depth
// (frame trace 2026-12-19: identical lists, one draw hiding him). The ring is
// widened in x and z, about its own centre, until its inner wall clears the
// ground: the PMO header's scale (and bounding radius, +0xC), which the draw
// reads every frame, and the record's copy of the scale (+0x10).
constexpr std::uint32_t kCloudModel = kStageModel + 0x180u;
constexpr std::uint32_t kCloudPmoSize = 0x7330u;
constexpr std::uint16_t kCloudMeshes = 20u;
constexpr float kCloudCentreX = 6017.0f, kCloudCentreZ = -15508.0f, kCloudInner = 31047.0f, kCloudMargin = 4000.0f;
std::uint32_t g_cloud = 0;           // the cloud PMO we widened
std::uint32_t g_cloud_original[4];   // its bounding radius and scale x, y, z (+0xC..+0x18)

bool cloud_pmo(GuestMemory &m, std::uint32_t c) {
    return c != 0u && m.load32(c) == kPmoMagic && m.load32(c + 4u) == kPmoVersion && m.load32(c + 8u) == kCloudPmoSize &&
           m.load16(c + 0x1Cu) == kCloudMeshes;
}

void restore_cloud_ring(GuestMemory &m) {
    if (g_cloud == 0u) return;
    if (m.load32(kCloudModel) == g_cloud && cloud_pmo(m, g_cloud)) {
        for (int k = 0; k < 4; ++k) m.store32(g_cloud + 0xCu + 4u * k, g_cloud_original[k]);
        for (int k = 0; k < 3; ++k) m.store32(kCloudModel + 0x10u + 4u * k, g_cloud_original[1 + k]);
    }
    g_cloud = 0;
}

bool widen_cloud_ring(GuestMemory &m, const GroundSpec &g) {
    const std::uint32_t c = m.load32(kCloudModel);
    if (!cloud_pmo(m, c)) {
        std::fprintf(stderr, "[stage] village cloud ring not found\n");
        return false;
    }
    float farthest = 0.0f;
    for (const float x : {g.x0, g.x1})
        for (const float z : {g.z0, g.z1}) farthest = std::max(farthest, std::hypot(x - kCloudCentreX, z - kCloudCentreZ));
    const float k = (farthest + kCloudMargin) / kCloudInner;
    if (k <= 1.0f) return true;
    g_cloud = c;
    for (int i = 0; i < 4; ++i) g_cloud_original[i] = m.load32(c + 0xCu + 4u * i);
    auto f = [](std::uint32_t w) { return std::bit_cast<float>(w); };
    auto w = [](float v) { return std::bit_cast<std::uint32_t>(v); };
    const std::uint32_t sx = w(f(g_cloud_original[1]) * k), sz = w(f(g_cloud_original[3]) * k);
    m.store32(c + 0xCu, w(f(g_cloud_original[0]) * k));
    m.store32(c + 0x10u, sx);
    m.store32(c + 0x18u, sz);
    m.store32(kCloudModel + 0x10u, sx);
    m.store32(kCloudModel + 0x18u, sz);
    if (!g_quiet) std::fprintf(stderr, "[stage] village cloud ring at 0x%08X widened x%.2f (ground reaches %.0f from its centre)\n", c, k, farthest);
    return true;
}

// A block of ours the game has replaced (a new stage) is freed.
void release_if_replaced(GuestMemory &m, std::uint32_t pointer, std::uint32_t &ours) {
    if (ours != 0u && m.load32(pointer) != ours) {
        vcs::mod::mod_free(ours - 8u);
        ours = 0;
    }
}

std::vector<std::array<float, 4>> mesh_boxes(const std::vector<std::uint8_t> &src);

// ---- Doors and signs ----
// The village stage's spot table (LEARNINGS 2026-12-10, 2026-12-20): 24-byte
// records, u16 type at +2 (1 door, 2 gate, 3 sign), then x, y, z, radius and
// a last word (copied as it is); a record of type 0 ends it. The
// stage overlay's header holds a pointer to it (0x09D63640 in the village)
// and the game reads the table through it every time, so a copy of a house
// gets its door by pointing that slot at a bigger table in mod memory: the
// game's records, then a moved and turned record for each copy of the mesh a
// spot belongs to. A spot belongs to the smallest mesh whose x/z box (grown
// by kSpotMargin) holds it, among meshes no wider than kSpotMesh; a hidden
// mesh's spots are left out. The talk points after the table (32-byte
// records, slot 0x09D63664) are the villagers', not the buildings': they
// are left alone.
constexpr std::uint32_t kSpotPointer = 0x09D63640u;
constexpr std::uint32_t kSpotSize = 24u;
constexpr float kSpotMargin = 150.0f, kSpotMesh = 6000.0f;
constexpr unsigned kMostSpots = 64u;

struct SpotTable {
    std::uint32_t pointer, size, position;  // the header slot, record size, offset of x
    const char *what;
    std::uint32_t original = 0, ours = 0;
    std::vector<std::uint8_t> bytes;  // ours as written
};
SpotTable g_spots{kSpotPointer, kSpotSize, 4u, "doors and signs"};
std::vector<std::array<float, 4>> g_boxes;  // the village meshes' x/z boxes (the last apply)

bool spot_end(GuestMemory &m, const SpotTable &, std::uint32_t r) { return m.load16(r + 2u) == 0u; }

// The game's own table behind the slot (ours replaced, or a new stage
// loaded over it): its records, or false when it does not look like one.
bool game_spots(GuestMemory &m, SpotTable &t, std::vector<std::uint8_t> &out) {
    const std::uint32_t now = m.load32(t.pointer);
    if (t.ours != 0u && now != t.ours) {  // a new stage: ours is not used any more
        free_later(t.ours);
        t.ours = 0;
        t.bytes.clear();
    }
    const std::uint32_t at = t.ours != 0u ? t.original : now;
    if (at < 0x09000000u || at >= 0x0A000000u || (at & 3u) != 0u) return false;
    out.clear();
    for (unsigned i = 0; i < kMostSpots; ++i) {
        const std::uint32_t r = at + i * t.size;
        if (spot_end(m, t, r)) {
            t.original = at;
            return true;
        }
        const std::size_t o = out.size();
        out.resize(o + t.size);
        for (std::uint32_t k = 0; k < t.size; k += 4u) wr32(out, o + k, m.load32(r + k));
        const float x = rdf(out, o + t.position), z = rdf(out, o + t.position + 8u);
        if (!(std::fabs(x) < 1e6f && std::fabs(z) < 1e6f)) return false;
    }
    return false;
}

// The mesh a spot belongs to, or -1.
int spot_mesh(const std::vector<std::array<float, 4>> &boxes, float x, float z) {
    int best = -1;
    float best_area = 0.0f;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto &b = boxes[i];
        const float w = b[2] - b[0], d = b[3] - b[1];
        if (w <= 0.0f || w > kSpotMesh || d > kSpotMesh) continue;
        if (x < b[0] - kSpotMargin || x > b[2] + kSpotMargin || z < b[1] - kSpotMargin || z > b[3] + kSpotMargin) continue;
        if (best < 0 || w * d < best_area) {
            best = static_cast<int>(i);
            best_area = w * d;
        }
    }
    return best;
}

// Points the slot at the game's records plus the copies' (or back at the
// game's own table when nothing is added or left out).
void apply_spots(psprecomp::Runtime &rt, SpotTable &t, const std::vector<std::array<float, 4>> &boxes,
                 const std::vector<Placement> &placed, const std::vector<int> &hidden) {
    static const bool off = [] {
        // PSPRECOMP_MHFU_VILLAGE_SPOTS=0: copies get no doors and hidden pieces keep theirs (the game's own spot table; a control).
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SPOTS");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (off) return;
    GuestMemory &m = rt.memory();
    std::vector<std::uint8_t> game;
    if (!game_spots(m, t, game)) return;
    std::vector<std::uint8_t> out;
    int added = 0, dropped = 0;
    std::string where;
    for (std::size_t o = 0; o < game.size(); o += t.size) {
        const float x = rdf(game, o + t.position), z = rdf(game, o + t.position + 8u);
        const int mesh = spot_mesh(boxes, x, z);
        if (mesh >= 0 && std::find(hidden.begin(), hidden.end(), mesh) != hidden.end()) {
            ++dropped;
        } else {
            out.insert(out.end(), game.begin() + static_cast<std::ptrdiff_t>(o), game.begin() + static_cast<std::ptrdiff_t>(o + t.size));
        }
        if (mesh < 0) continue;
        for (const Placement &pl : placed) {
            if (pl.mesh != mesh) continue;
            float nx = x, ny = rdf(game, o + t.position + 4u), nz = z;
            pl.apply(nx, ny, nz);
            const std::size_t r = out.size();
            out.insert(out.end(), game.begin() + static_cast<std::ptrdiff_t>(o), game.begin() + static_cast<std::ptrdiff_t>(o + t.size));
            wr32(out, r + t.position, std::bit_cast<std::uint32_t>(nx));
            wr32(out, r + t.position + 4u, std::bit_cast<std::uint32_t>(ny));
            wr32(out, r + t.position + 8u, std::bit_cast<std::uint32_t>(nz));
            ++added;
            char line[96];
            std::snprintf(line, sizeof line, "%smesh %d at %.0f, %.0f", where.empty() ? "" : "; ", mesh, nx, nz);
            where += line;
        }
    }
    if (added == 0 && dropped == 0) {
        if (t.ours != 0u) {
            m.store32(t.pointer, t.original);
            free_later(t.ours);
            t.ours = 0;
            t.bytes.clear();
            if (!g_quiet) std::fprintf(stderr, "[stage] %s: the game's own again\n", t.what);
        }
        return;
    }
    out.resize(out.size() + t.size, 0u);  // the end record
    if (t.ours != 0u && out == t.bytes) return;  // unchanged: the game keeps reading the same records
    const std::uint32_t at = vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(out.size()));
    if (at == 0u) {
        std::fprintf(stderr, "[stage] no mod memory for the village %s\n", t.what);
        return;
    }
    m.copy_in(at, out);
    if (t.ours != 0u) free_later(t.ours);
    t.ours = at;
    t.bytes = out;
    m.store32(t.pointer, at);
    if (!g_quiet) std::fprintf(stderr, "[stage] %s at 0x%08X: %d added (%s), %d left out with hidden meshes (game's 0x%08X)\n", t.what, at, added,
                 where.c_str(), dropped, t.original);
}

// ---- Coming back out of a copy's door ----
// The game puts the hunter back at its own door's spot (LEARNINGS
// 2026-12-20, 2026-12-22), whichever door he went in by. The copy's spot he
// last stood in is remembered through the house, and when he appears at the
// spot it was copied from he is moved as the copy was.
constexpr int kVillageArea = 139;
constexpr float kReturnNear = 60.0f;  // the game puts him on the spot itself
struct DoorUsed {
    int index = -1, mesh = -1;           // the copy's place in the layout
    float x = 0.0f, y = 0.0f, z = 0.0f;  // the game's spot it was copied from
};
DoorUsed g_door_used;
bool g_in_village = false;  // the hunter was in the village at the last look
bool g_return_ready = false;
float g_return_to[3]{}, g_return_turn = 0.0f;

// Each vblank with a layout set. placed: the copies standing now.
void follow_doors(GuestMemory &m, const StageEditView &view, const std::vector<Placement> &placed, bool village_up) {
    static const bool off = [] {
        // PSPRECOMP_MHFU_VILLAGE_DOOR_BACK=0: out of a copied house the hunter comes back at the game's own door (a control).
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_DOOR_BACK");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (off) return;
    // A quest or the title in between: he comes back some other way.
    if (std::strstr(resident_overlay(0), "lobby_task") == nullptr) {
        g_door_used = {};
        g_in_village = false;
        return;
    }
    if (!view.hunter) return;
    if (view.area != kVillageArea) {
        g_in_village = false;
        return;
    }
    if (!village_up) return;
    const float x = view.hunter_pos[0], y = view.hunter_pos[1], z = view.hunter_pos[2];
    if (!g_in_village) {
        g_in_village = true;
        const DoorUsed used = g_door_used;
        if (used.index >= 0 && std::hypot(x - used.x, z - used.z) < kReturnNear) {
            for (const Placement &pl : placed) {
                if (pl.index != used.index || pl.mesh != used.mesh) continue;
                float to[3] = {x, y, z};
                pl.apply(to[0], to[1], to[2]);
                std::memcpy(g_return_to, to, sizeof to);
                g_return_turn = std::atan2(pl.sn, pl.cs);
                g_return_ready = true;
                std::fprintf(stderr, "[stage] back out of copy %d's door: (%.0f, %.0f) -> (%.0f, %.0f)\n", used.index, x, z, to[0], to[2]);
                break;
            }
        }
        g_door_used = {};
        return;
    }
    // The copy's spot he stands in, if any (the last one before he leaves:
    // on the way out the next stage's overlay takes the table away while the
    // village's model is still up, which is no news about doors).
    if (g_spots.ours == 0u || m.load32(g_spots.pointer) != g_spots.ours) return;
    std::vector<std::uint8_t> game;
    if (!game_spots(m, g_spots, game)) return;
    g_door_used = {};
    float best = 1e30f;
    for (std::size_t o = 0; o < game.size(); o += g_spots.size) {
        const std::size_t at = o + g_spots.position;
        const float gx = rdf(game, at), gy = rdf(game, at + 4u), gz = rdf(game, at + 8u), radius = rdf(game, at + 12u);
        if (const float d = std::hypot(x - gx, z - gz); d <= radius && d < best) {  // the game's own spot is nearer
            best = d;
            g_door_used = {};
        }
        const int mesh = spot_mesh(g_boxes, gx, gz);
        if (mesh < 0) continue;
        for (const Placement &pl : placed) {
            if (pl.mesh != mesh) continue;
            float cx = gx, cy = gy, cz = gz;
            pl.apply(cx, cy, cz);
            if (const float d = std::hypot(x - cx, z - cz); d <= radius && d < best) {
                best = d;
                g_door_used = {pl.index, pl.mesh, gx, gy, gz};
            }
        }
    }
}

void restore_spots(GuestMemory &m, SpotTable &t) {
    if (t.ours != 0u && m.load32(t.pointer) == t.ours) m.store32(t.pointer, t.original);
    t.ours = 0;
    t.bytes.clear();
}

// Applies the layout to the village (the game's own model at p, floor and
// walls blocks at floor and walls), replacing what was applied before.
std::vector<Placement> g_placed;  // the last build's copies, for the editor
// The lane, made once a stage load, and whether the camera's zone reaches over
// it now: only while the hunter is past the end of the ledge, so that in the
// village it is the game's own.
Lane g_lane;
bool g_lane_up = false, g_lane_camera = false;

void lane_camera(GuestMemory &m, const StageEditView &view) {
    const bool there = g_lane_up && view.hunter && view.hunter_pos[0] > kLaneCameraFrom;
    if (there == g_lane_camera) return;
    g_lane_camera = there;
    restore_camera_zone(m);
    if (!there) return;
    // Well past the lane: the zone's south-east edge is a slant, not the box's
    // corner (with its corner at 18467, 14310 the camera let go at 16320,
    // 11870; runs lane1, lz_x, lz_z, 2026-12-22).
    constexpr float kRoom = 6500.0f;
    GroundSpec box;
    box.x0 = g_lane.lo[0];
    box.z0 = g_lane.lo[2];
    box.x1 = g_lane.hi[0] + kRoom;
    box.z1 = g_lane.hi[2] + kRoom;
    Ground heights;
    heights.heights = {g_lane.lo[1], g_lane.hi[1]};
    widen_camera_zone(m, g_original, box, heights);
}

std::uint32_t g_floor_block = 0;   // the village's own floor block (last apply)
const Ground *g_ground_now = nullptr;  // the new ground the last apply used, if any
unsigned g_last_build = 0;        // g_vblank of the last apply

void apply(psprecomp::Runtime &rt, const Layout &layout, std::uint32_t p, std::uint32_t floor, std::uint32_t walls) {
    GuestMemory &m = rt.memory();
    const auto started = std::chrono::steady_clock::now();
    g_last_build = g_vblank;
    std::vector<std::uint8_t> src(kVillagePmoSize);
    m.copy_out(p, src);
    // The new ground changes only with its area or a new stage: it is kept
    // between applies, so moving a piece in the editor rebuilds only the
    // model and the walls (about 60 ms down to 15).
    static Ground cached;
    static bool cached_ok = false;
    static GroundSpec cached_spec;
    static std::uint32_t cached_for[3] = {0u, 0u, 0u};
    static const Ground no_ground;
    const GroundSpec &spec = layout.ground;
    const bool same_ground = cached_ok && spec.on && cached_spec.x0 == spec.x0 && cached_spec.z0 == spec.z0 && cached_spec.x1 == spec.x1 &&
                             cached_spec.z1 == spec.z1 && cached_spec.step == spec.step && cached_for[0] == p && cached_for[1] == floor &&
                             cached_for[2] == walls;
    restore_camera_zone(m);
    restore_cloud_ring(m);
    if (spec.on && !same_ground) {
        cached_ok = false;
        cached = Ground{};
        std::vector<std::uint8_t> floor_bytes(m.load32(floor + 4u));
        m.copy_out(floor, floor_bytes);
        // The village's walls from above: each triangle's two corners
        // farthest apart.
        std::vector<WallSegment> segments;
        const std::uint32_t t0 = m.load32(walls + 0x24u), wall_end = walls + m.load32(walls + 4u);
        for (std::uint32_t t = t0; t + kTriangleSize <= wall_end; t += kTriangleSize) {
            float v[9];
            for (int k = 0; k < 9; ++k) v[k] = std::bit_cast<float>(m.load32(t + 4u + 4u * k));
            int a = 0, b = 1;
            float best = -1.0f;
            for (int u = 0; u < 3; ++u)
                for (int w = u + 1; w < 3; ++w) {
                    const float d = (v[u * 3] - v[w * 3]) * (v[u * 3] - v[w * 3]) + (v[u * 3 + 2] - v[w * 3 + 2]) * (v[u * 3 + 2] - v[w * 3 + 2]);
                    if (d > best) { best = d; a = u; b = w; }
                }
            if (best > 1.0f) segments.push_back({v[a * 3], v[a * 3 + 2], v[b * 3], v[b * 3 + 2]});
        }
        if (make_ground(spec, src, floor_bytes, floor, segments, cached) && !cached.groups.empty()) {
            cached_ok = true;
            cached_spec = spec;
            cached_for[0] = p;
            cached_for[1] = floor;
            cached_for[2] = walls;
            if (!g_quiet) std::fprintf(stderr, "[stage] new ground: %d quads drawn (%d of them big), %zu floor triangles (%d island quads re-laid), %zu edge walls, %zu groups\n",
                         cached.drawn, cached.merged, cached.floor.size(), cached.patched, cached.walls.size(), cached.groups.size());
        }
    }
    const bool ground_on = spec.on && cached_ok;
    const Ground &ground = ground_on ? cached : no_ground;
    if (ground_on) {
        widen_camera_zone(m, p, spec, ground);
        widen_cloud_ring(m, spec);
    }
    static std::uint32_t lane_for = 0;
    static bool lane_ok = false;
    if (layout.lane && lane_for != p) {
        const auto lane_started = std::chrono::steady_clock::now();
        lane_ok = make_lane(src, g_lane);
        lane_for = p;
        if (lane_ok) std::fprintf(stderr, "[stage] the lower lane: %d houses, %d triangles in %zu groups, %zu floor triangles, %zu walls, made in %.0f ms\n", g_lane.houses,
                                  g_lane.triangles, g_lane.groups.size(), g_lane.floor.size(), g_lane.walls.size(),
                                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lane_started).count());
    }
    g_lane_up = layout.lane && lane_ok;
    g_lane_camera = false;
    // The sky's other side and the house's open walls (mhfu_map_look.cpp).
    std::vector<ExtraGroup> groups = ground.groups;
    if (g_lane_up) groups.insert(groups.end(), g_lane.groups.begin(), g_lane.groups.end());
    for (ExtraGroup &g : map_look_groups(src)) groups.push_back(std::move(g));
    // Copies land on the new ground where there is some, else on the village floor.
    Built built = build(src, layout.copies,
                        [&m, floor, &ground](float x, float z, float &y) {
                            return ground.height(x, z, y) || floor_height(m, floor, x, z, y);
                        },
                        groups, layout.hidden);
    g_placed = built.placements;
    g_floor_block = floor;
    g_ground_now = ground_on ? &cached : nullptr;
    const std::uint32_t at = !built.changed() ? 0u : vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(built.bytes.size()));
    if (built.changed() && at == 0u)
        std::fprintf(stderr, "[stage] no mod memory for the village model (%zu bytes)\n", built.bytes.size());
    if (g_ours != 0u) free_later(g_ours);
    if (at == 0u) {  // nothing (more) to change: the game's own model
        if (g_ours != 0u) {
            m.store32(kStageModel + 4u, g_original_data);
            m.store32(kStageModel, g_original);
        }
        g_ours = 0;
        g_failed_for = p;
        ++g_model_generation;
    } else {
        m.copy_in(at, built.bytes);
        if (g_ours == 0u) {
            g_original = p;
            g_original_data = m.load32(kStageModel + 4u);
        }
        g_ours = at;
        g_failed_for = 0;
        m.store32(kStageModel + 4u, at + rd32(built.bytes, 0x34));  // the streams, now read from RAM
        m.store32(kStageModel, at);
        ++g_model_generation;
        if (!g_quiet) std::fprintf(stderr, "[stage] village model at 0x%08X: %d copies (%u vertices moved), %d new groups, %zu bytes (was 0x%08X, mesh data 0x%08X)\n",
                     at, built.copies, built.vertices, built.generated, built.bytes.size(), p, g_original_data);
    }

    // Walls: the copies' walls, the new ground's outer edge, and the
    // village's edge walls left out where new walkable ground is behind
    // (or in front of) them.
    // The collision grid reaches past the new ground's far edges (the game
    // only finds floor and walls inside it). Off with
    // PSPRECOMP_MHFU_GRID_GROW=0 (a control: past 20040 the hunter keeps one
    // height and walks through walls).
    std::uint32_t grid_cols = 0, grid_rows = 0;
    if (ground_on) {
        static const bool grow = [] {
            const char *e = std::getenv("PSPRECOMP_MHFU_GRID_GROW");
            return !(e != nullptr && e[0] == '0');
        }();
        const std::uint32_t cell_x = m.load32(floor + 8u), cell_z = m.load32(floor + 0xCu);
        if (grow && cell_x != 0u && cell_z != 0u) {
            grid_cols = static_cast<std::uint32_t>(spec.x1 / static_cast<float>(cell_x)) + 2u;
            grid_rows = static_cast<std::uint32_t>(spec.z1 / static_cast<float>(cell_z)) + 2u;
        }
    }
    HitsEdit wall_edit;
    wall_edit.cols = grid_cols;
    wall_edit.rows = grid_rows;
    wall_edit.copies = &built.placements;
    wall_edit.extra = &ground.walls;
    if (!ground.open.empty())
        wall_edit.drop = [&ground](const float *f, const float *n) {
            const float h = std::sqrt(n[0] * n[0] + n[2] * n[2]);
            if (h < 0.5f) return false;
            const float cx = (f[0] + f[3] + f[6]) / 3.0f, cz = (f[2] + f[5] + f[8]) / 3.0f;
            for (float d = 100.0f; d <= 400.0f; d += 100.0f) {
                const float ux = n[0] / h * d, uz = n[2] / h * d;
                if (ground.is_open(cx - ux, cz - uz) || ground.is_open(cx + ux, cz + uz)) return true;
            }
            return false;
        };
    if (g_lane_up) {
        wall_edit.extra = &g_lane.walls;
        wall_edit.drop = [](const float *f, const float *) { return lane_opens(f); };
    }
    swap_block(rt, kWallPointer, walls, wall_edit, g_wall_original, g_wall_ours, "walls");
    // The floor is the new ground's alone (copies stand on it, they add none).
    if (!(same_ground && g_floor_ours != 0u && m.load32(kFloorPointer) == g_floor_ours)) {
        HitsEdit floor_edit;
        floor_edit.cols = grid_cols;
        floor_edit.rows = grid_rows;
        floor_edit.extra = &ground.floor;
        if (!ground.floor.empty()) floor_edit.drop = [](const float *f, const float *) { return is_skirt(f); };
        if (g_lane_up) {
            floor_edit.extra = &g_lane.floor;
            floor_edit.cut_x = kLaneFrom;
        }
        swap_block(rt, kFloorPointer, floor, floor_edit, g_floor_original, g_floor_ours, "floor");
    }
    // Doors and signs of copied (or hidden) pieces. The meshes'
    // boxes are found once a stage load.
    static std::uint32_t boxes_for = 0;
    if (boxes_for != p) {
        g_boxes = mesh_boxes(src);
        boxes_for = p;
    }
    apply_spots(rt, g_spots, g_boxes, built.placements, layout.hidden);
    std::fprintf(stderr, "[stage] applied: %d copies, %d hidden, %s, %.0f ms\n", built.copies, built.hidden,
                 ground_on ? (same_ground ? "new ground (kept)" : "new ground") : "no new ground",
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
}

// ---- The in-game editor ----
// F6 in the village, with a layout file set (PSPRECOMP_MHFU_VILLAGE_LAYOUT;
// the file may not exist yet): the keys stop moving the hunter and edit the
// layout instead, and Enter writes it to the file. The village is rebuilt
// as pieces move, at most every kEditRebuildEvery vblanks. Moves follow the
// view as the hunter's own keys do: W is away from the camera.
LayoutFile g_file;
Layout g_layout;
StageEditView g_view;
constexpr unsigned kEditRebuildEvery = 6u;

struct Editor {
    bool on = false;
    int selected = -1;        // a copy in g_layout.copies
    bool dirty = false;       // changes not saved
    bool pending = false;     // a change not built yet
    std::array<bool, 256> was{}, edge{};
    float move_yaw = 0.0f, move_pitch = 0.0f, turn_yaw = 0.0f;  // mouse drags since the last vblank
    std::string note;
    unsigned note_until = 0;
    std::uint32_t boxes_for = 0;
    std::vector<std::array<float, 4>> boxes;  // each village mesh's x/z box: lo x, lo z, hi x, hi z
    bool pointer = false;    // the pointer is free (Ctrl): click and drag pieces
    bool dragging = false;   // a piece follows the pointer while the button is held
    float grab[2]{};         // the piece's centre from the point it was taken at
    float grab_y = 0.0f;     // the height of the flat plane it is dragged over (where it was taken)
    // Undo: the layout before each step. A step is one key press, one
    // pointer press and its drag, or a run of held-key changes with no pause
    // longer than kStepGap vblanks.
    std::vector<Layout> undo, redo;
    unsigned quiet = 1000;   // vblanks since the last change
    bool step_now = false;   // the next change starts a new step
    // The ground: B selects it; one edge at a time is moved.
    bool ground_mode = false;
    int ground_edge = 0;     // 0 east (x0), 1 west (x1), 2 north (z0), 3 south (z1)
    bool ground_wait = false;  // the ground changed: rebuild once it rests
};
Editor g_edit;
constexpr unsigned kStepGap = 20;
constexpr std::size_t kUndoSteps = 200;
constexpr float kGroundSmallest = 4000.0f;
const char *const kEdgeNames[4] = {"east edge (x0)", "west edge (x1)", "north edge (z0)", "south edge (z1)"};
const char *const kEdgeShort[4] = {"east (x0)", "west (x1)", "north (z0)", "south (z1)"};

float &edge_value(GroundSpec &g, int k) { return k == 0 ? g.x0 : k == 1 ? g.x1 : k == 2 ? g.z0 : g.z1; }

// Moves one edge of the ground, kept inside the collision grid, at least
// kGroundSmallest from the opposite edge, and not past the hunter (who would
// be left off the ground). True if it moved.
bool set_edge(GroundSpec &g, int k, float v) {
    v = std::clamp(v, 0.0f, kGroundMax);
    if (g_view.hunter) {
        constexpr float kRoom = kHillFoot + 200.0f;  // the walls at the hills' foot and the cliff's top must stay outside him
        const float hx = g_view.hunter_pos[0], hz = g_view.hunter_pos[2];
        if (hx > g.x0 && hx < g.x1 && hz > g.z0 && hz < g.z1) {
            if (k == 0) v = std::min(v, hx - kRoom);
            if (k == 1) v = std::max(v, hx + kRoom);
            if (k == 2) v = std::min(v, hz - kRoom);
            if (k == 3) v = std::max(v, hz + kRoom);
        }
    }
    if (k == 0) v = std::min(v, g.x1 - kGroundSmallest);
    if (k == 1) v = std::max(v, g.x0 + kGroundSmallest);
    if (k == 2) v = std::min(v, g.z1 - kGroundSmallest);
    if (k == 3) v = std::max(v, g.z0 + kGroundSmallest);
    float &e = edge_value(g, k);
    if (std::fabs(v - e) < 0.01f) return false;
    e = v;
    return true;
}

int nearest_edge(const GroundSpec &g, float x, float z) {
    const float d[4] = {std::fabs(x - g.x0), std::fabs(x - g.x1), std::fabs(z - g.z0), std::fabs(z - g.z1)};
    return static_cast<int>(std::min_element(d, d + 4) - d);
}

// Each mesh's x/z box from its streams (as build() finds a copy's centre).
std::vector<std::array<float, 4>> mesh_boxes(const std::vector<std::uint8_t> &src) {
    const std::uint16_t meshes = rd16(src, 0x1C);
    const std::uint32_t mesh_hdr = rd32(src, 0x20), group_hdr = rd32(src, 0x24), mesh_data = rd32(src, 0x34);
    const float scale[3] = {rdf(src, 0x10), rdf(src, 0x14), rdf(src, 0x18)};
    std::uint32_t groups = 0;
    for (std::uint16_t m = 0; m < meshes; ++m) {
        const std::size_t h = mesh_hdr + m * kMeshHeaderSize;
        groups = std::max<std::uint32_t>(groups, rd16(src, h + 0x16) + static_cast<std::uint32_t>(rd16(src, h + 0x14)));
    }
    std::vector<std::uint32_t> starts;
    for (std::uint32_t g = 0; g < groups; ++g) starts.push_back(rd32(src, group_hdr + g * kGroupSize + 4u));
    std::vector<std::uint32_t> sorted = starts;
    std::sort(sorted.begin(), sorted.end());
    std::vector<std::array<float, 4>> out(meshes, {0.0f, 0.0f, 0.0f, 0.0f});
    for (std::uint16_t m = 0; m < meshes; ++m) {
        const std::size_t h = mesh_hdr + m * kMeshHeaderSize;
        const std::uint32_t first = rd16(src, h + 0x16), count = rd16(src, h + 0x14);
        std::array<float, 4> box{1e30f, 1e30f, -1e30f, -1e30f};
        for (std::uint32_t g = first; g < first + count && g < groups; ++g) {
            const auto it = std::upper_bound(sorted.begin(), sorted.end(), starts[g]);
            const std::uint32_t end = it == sorted.end() ? static_cast<std::uint32_t>(src.size()) - mesh_data : *it;
            std::vector<std::uint32_t> verts;
            VertexFormat format;
            if (!stream_vertices(src, mesh_data + starts[g], mesh_data + end, verts, format)) continue;
            for (const std::uint32_t v : verts) {
                const std::size_t a = mesh_data + starts[g] + v + format.position;
                const float x = static_cast<std::int16_t>(rd16(src, a)) / 32768.0f * scale[0];
                const float z = static_cast<std::int16_t>(rd16(src, a + 4u)) / 32768.0f * scale[2];
                box = {std::min(box[0], x), std::min(box[1], z), std::max(box[2], x), std::max(box[3], z)};
            }
        }
        if (box[0] <= box[2]) out[m] = box;
    }
    return out;
}

bool key_down(int vk) { return modern_controls_vk_down(vk); }
bool key_pressed(int vk) { return g_edit.edge[static_cast<std::size_t>(vk)]; }

void say(const std::string &text) {
    g_edit.note = text;
    g_edit.note_until = g_vblank + 180u;
    std::fprintf(stderr, "[edit] %s\n", text.c_str());
}

// The view's forward and right on the ground (unit x/z): the game's camera,
// turned by the free camera as the hunter's keys are (mhfu_controls.cpp).
void view_axes(float f[2], float r[2]) {
    float fx = g_view.target[0] - g_view.eye[0], fz = g_view.target[2] - g_view.eye[2];
    const float l = std::hypot(fx, fz);
    if (!g_view.camera || l < 1.0f) {
        fx = -0.577f;  // the village camera's own heading
        fz = -0.817f;
    } else {
        fx /= l;
        fz /= l;
    }
    const float rx = -fz, rz = fx;  // screen right (from the village draw's view matrix)
    const float c = std::cos(g_view.view_turn), s = std::sin(g_view.view_turn);
    f[0] = c * fx - s * rx;
    f[1] = c * fz - s * rz;
    r[0] = c * rx + s * fx;
    r[1] = c * rz + s * fz;
}

const Placement *placed(int index) {
    for (const Placement &p : g_placed)
        if (p.index == index) return &p;
    return nullptr;
}

// ---- Where things are on screen (the marker, the pointer) ----
// World to clip from the village model's own draw in the last game frame
// (ge_gpu_backend_watch_model: its model_to_view columns are the model's
// scale, and the model is only that scale), so the free camera's turn and
// the widened projection are in it as drawn. Picture units: 480 x 272.
struct Screen {
    bool ok = false;
    float m[16]{};  // world to clip, column-major
    float vsx = 240.0f, vsy = -136.0f, vcx = 2048.0f, vcy = 2048.0f, ox = 1808.0f, oy = 1912.0f;
};
Screen g_screen;

bool invert4(const float *a, float *out) {
    float inv[16];
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    const double det = static_cast<double>(a[0]) * inv[0] + static_cast<double>(a[1]) * inv[4] + static_cast<double>(a[2]) * inv[8] +
                       static_cast<double>(a[3]) * inv[12];
    if (std::fabs(det) < 1e-30) return false;
    for (int i = 0; i < 16; ++i) out[i] = static_cast<float>(inv[i] / det);
    return true;
}

// Reads the village draw's place for this frame; the model drawn now is the
// one watched.
void refresh_screen(GuestMemory &m) {
    const std::uint32_t p = m.load32(kStageModel);
    const float s[3] = {std::bit_cast<float>(m.load32(p + 0x10u)), std::bit_cast<float>(m.load32(p + 0x14u)),
                        std::bit_cast<float>(m.load32(p + 0x18u))};
    vcs::ge_gpu_backend_watch_model(s[0], s[1], s[2]);
    vcs::GeGpuModelOnScreen seen;
    g_screen.ok = false;
    if (!vcs::ge_gpu_backend_watched_model(seen) || !(s[0] > 0.0f && s[1] > 0.0f && s[2] > 0.0f)) return;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) g_screen.m[c * 4 + r] = seen.model_to_clip[static_cast<std::size_t>(c * 4 + r)] / (c < 3 ? s[c] : 1.0f);
    g_screen.vsx = seen.viewport_scale_x;
    g_screen.vsy = seen.viewport_scale_y;
    g_screen.vcx = seen.viewport_center_x;
    g_screen.vcy = seen.viewport_center_y;
    g_screen.ox = seen.viewport_offset_x;
    g_screen.oy = seen.viewport_offset_y;
    g_screen.ok = g_screen.vsx != 0.0f && g_screen.vsy != 0.0f;
}

// A world point on the picture (480 x 272); false behind the camera.
bool to_picture(float x, float y, float z, float &px, float &py) {
    if (!g_screen.ok) return false;
    const float *a = g_screen.m;
    float c[4];
    for (int i = 0; i < 4; ++i) c[i] = a[i] * x + a[4 + i] * y + a[8 + i] * z + a[12 + i];
    if (c[3] <= 1.0f) return false;
    px = c[0] / c[3] * g_screen.vsx + g_screen.vcx - g_screen.ox;
    py = c[1] / c[3] * g_screen.vsy + g_screen.vcy - g_screen.oy;
    return true;
}

// The ray under a place on the picture (u, v 0..1): from the eye, unit direction.
bool picture_ray(float u, float v, float eye[3], float dir[3]) {
    float inv[16];
    if (!g_screen.ok || !invert4(g_screen.m, inv)) return false;
    const float nx = (u * 480.0f + g_screen.ox - g_screen.vcx) / g_screen.vsx;
    const float ny = (v * 272.0f + g_screen.oy - g_screen.vcy) / g_screen.vsy;
    auto apply = [&inv](float x, float y, float z, float w, float out[4]) {
        for (int i = 0; i < 4; ++i) out[i] = inv[i] * x + inv[4 + i] * y + inv[8 + i] * z + inv[12 + i] * w;
    };
    float e[4], p[4];
    apply(0.0f, 0.0f, 1.0f, 0.0f, e);  // the eye: clip x = y = w = 0
    apply(nx, ny, 0.5f, 1.0f, p);
    if (std::fabs(e[3]) < 1e-12f || std::fabs(p[3]) < 1e-12f) return false;
    float d[3];
    for (int k = 0; k < 3; ++k) {
        eye[k] = e[k] / e[3];
        d[k] = p[k] / p[3] - eye[k];
    }
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-6f) return false;
    for (int k = 0; k < 3; ++k) dir[k] = d[k] / l;
    float px, py;  // in front of the camera, not behind
    if (!to_picture(eye[0] + dir[0] * 1000.0f, eye[1] + dir[1] * 1000.0f, eye[2] + dir[2] * 1000.0f, px, py))
        for (int k = 0; k < 3; ++k) dir[k] = -dir[k];
    return true;
}

bool ground_height(GuestMemory &m, float x, float z, float &y) {
    return (g_ground_now != nullptr && g_ground_now->height(x, z, y)) || (g_floor_block != 0u && floor_height(m, g_floor_block, x, z, y));
}

// Where the ray meets the floor (the village's or the new ground), within 40000.
bool ray_ground(GuestMemory &m, const float eye[3], const float dir[3], float hit[3]) {
    float prev_t = 0.0f;
    for (float t = 30.0f; t <= 40000.0f; t += 30.0f) {
        float h;
        const float x = eye[0] + dir[0] * t, y = eye[1] + dir[1] * t, z = eye[2] + dir[2] * t;
        if (!ground_height(m, x, z, h) || y > h) {
            prev_t = t;
            continue;
        }
        float lo = prev_t, hi = t;  // above at lo, at or below at hi
        for (int i = 0; i < 12; ++i) {
            const float mid = (lo + hi) * 0.5f;
            float hm;
            if (ground_height(m, eye[0] + dir[0] * mid, eye[2] + dir[2] * mid, hm) && eye[1] + dir[1] * mid <= hm) hi = mid;
            else lo = mid;
        }
        for (int k = 0; k < 3; ++k) hit[k] = eye[k] + dir[k] * hi;
        return true;
    }
    return false;
}

// A piece as it stands now: footprint corners (x, z), its foot's height and top.
struct PieceShape {
    float corner[4][2];
    float cx, cz, radius, y0, y1;
};

bool piece_shape(int i, PieceShape &out) {
    const auto &copies = g_layout.copies;
    if (i < 0 || i >= static_cast<int>(copies.size())) return false;
    const Copy &c = copies[static_cast<std::size_t>(i)];
    const auto &box = g_edit.boxes[static_cast<std::size_t>(c.mesh)];
    const float bx = (box[0] + box[2]) * 0.5f, bz = (box[1] + box[3]) * 0.5f;
    const Placement *p = placed(i);
    if (p != nullptr && p->mesh != c.mesh) p = nullptr;
    float lo[2] = {box[0], box[1]}, hi[2] = {box[2], box[3]};
    float base = g_view.hunter_pos[1], top = base + 600.0f, dy = 0.0f;
    if (p != nullptr) {
        lo[0] = p->foot_lo[0]; lo[1] = p->foot_lo[1]; hi[0] = p->foot_hi[0]; hi[1] = p->foot_hi[1];
        base = p->base;
        top = p->top;
        dy = c.ground ? p->dy : c.dy;
    }
    const float turn = c.turn * 3.14159265f / 180.0f, cs = std::cos(turn), sn = std::sin(turn);
    auto place = [&](float x, float z, float &ox, float &oz) {
        const float rx = x - bx, rz = z - bz;
        ox = bx + c.dx + rx * cs + rz * sn;
        oz = bz + c.dz - rx * sn + rz * cs;
    };
    place(lo[0], lo[1], out.corner[0][0], out.corner[0][1]);
    place(hi[0], lo[1], out.corner[1][0], out.corner[1][1]);
    place(hi[0], hi[1], out.corner[2][0], out.corner[2][1]);
    place(lo[0], hi[1], out.corner[3][0], out.corner[3][1]);
    place((lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, out.cx, out.cz);
    out.radius = 0.5f * std::hypot(hi[0] - lo[0], hi[1] - lo[1]);
    out.y0 = base + dy;
    out.y1 = top + dy;
    return true;
}

// The nearest piece the ray passes through (its footprint's circle, between
// its foot and its top), or -1; at is how far along the ray it is met.
int ray_piece(const float eye[3], const float dir[3], float &at) {
    int best = -1;
    float best_t = 1e30f;
    for (int i = 0; i < static_cast<int>(g_layout.copies.size()); ++i) {
        PieceShape s;
        if (!piece_shape(i, s)) continue;
        const float ox = eye[0] - s.cx, oz = eye[2] - s.cz;
        const float a = dir[0] * dir[0] + dir[2] * dir[2], b = 2.0f * (ox * dir[0] + oz * dir[2]),
                    c = ox * ox + oz * oz - s.radius * s.radius;
        float t0 = 0.0f, t1 = 1e30f;
        if (a > 1e-9f) {
            const float disc = b * b - 4.0f * a * c;
            if (disc < 0.0f) continue;
            t0 = (-b - std::sqrt(disc)) / (2.0f * a);
            t1 = (-b + std::sqrt(disc)) / (2.0f * a);
        } else if (c > 0.0f) {
            continue;
        }
        if (std::fabs(dir[1]) > 1e-9f) {  // and between foot and top
            float ya = (s.y0 - eye[1]) / dir[1], yb = (s.y1 - eye[1]) / dir[1];
            if (ya > yb) std::swap(ya, yb);
            t0 = std::max(t0, ya);
            t1 = std::min(t1, yb);
        } else if (eye[1] < s.y0 || eye[1] > s.y1) {
            continue;
        }
        t0 = std::max(t0, 0.0f);
        if (t0 <= t1 && t0 < best_t) {
            best_t = t0;
            best = i;
        }
    }
    at = best_t;
    return best;
}

// In ground mode: the ground's outline, dotted, the selected edge brighter
// with an arrow at its middle. Each dot is at the higher of the floor at the
// edge and the floor 1000 units in: the north edge is the foot of a 3500
// unit cliff, and a dot down there would be drawn over the near ground.
void draw_ground_outline(GuestMemory &m) {
    using vcs::mod::hud_rect;
    using vcs::mod::pack_rgba;
    if (!g_screen.ok || !g_edit.ground_mode) return;
    const GroundSpec &g = g_layout.ground;
    const float pulse = 0.65f + 0.35f * std::sin(static_cast<float>(g_vblank) * 0.15f);
    const float ends[4][4] = {{g.x0, g.z0, g.x0, g.z1}, {g.x1, g.z0, g.x1, g.z1}, {g.x0, g.z0, g.x1, g.z0}, {g.x0, g.z1, g.x1, g.z1}};
    const float fallback = g_view.hunter ? g_view.hunter_pos[1] : 0.0f;
    const float inward[4][2] = {{1000.0f, 0.0f}, {-1000.0f, 0.0f}, {0.0f, 1000.0f}, {0.0f, -1000.0f}};
    auto height = [&](int k, float x, float z) {
        float a = -1e30f, b = -1e30f;
        const bool ha = ground_height(m, x, z, a), hb = ground_height(m, x + inward[k][0], z + inward[k][1], b);
        return ha || hb ? std::max(a, b) : fallback;
    };
    for (int k = 0; k < 4; ++k) {
        const bool chosen = k == g_edit.ground_edge;
        const float *a = ends[k];
        const float len = std::hypot(a[2] - a[0], a[3] - a[1]);
        const int dots = std::clamp(static_cast<int>(len / (chosen ? 150.0f : 300.0f)), 2, 200);
        const std::uint32_t colour = chosen ? pack_rgba(1.0f, 0.85f, 0.2f, pulse) : pack_rgba(0.6f, 0.9f, 1.0f, 0.7f);
        const float size = chosen ? 2.5f : 1.5f;
        for (int d = 0; d <= dots; ++d) {
            const float t = static_cast<float>(d) / static_cast<float>(dots);
            const float x = a[0] + (a[2] - a[0]) * t, z = a[1] + (a[3] - a[1]) * t;
            const float y = height(k, x, z);
            float px, py;
            if (to_picture(x, y + 20.0f, z, px, py) && px > -10.0f && px < 490.0f && py > -10.0f && py < 282.0f)
                hud_rect(px - size * 0.5f, py - size * 0.5f, size, size, colour);
        }
        if (chosen) {
            const float x = (a[0] + a[2]) * 0.5f, z = (a[1] + a[3]) * 0.5f;
            const float y = height(k, x, z);
            float px, py;
            if (to_picture(x, y + 400.0f, z, px, py)) {
                const float bob = 3.0f * std::sin(static_cast<float>(g_vblank) * 0.12f);
                for (int row = 0; row < 7; ++row) {
                    const float w = static_cast<float>(13 - 2 * row);
                    hud_rect(px - w * 0.5f, py - 14.0f + bob + static_cast<float>(row), w, 1.0f, pack_rgba(1.0f, 0.85f, 0.2f, 1.0f));
                }
                hud_rect(px - 1.5f, py - 24.0f + bob, 3.0f, 10.0f, pack_rgba(1.0f, 0.85f, 0.2f, 1.0f));
            }
        }
    }
}

// The marker: the selected piece's footprint, dotted, and an arrow over it;
// the other pieces' numbers.
void draw_marker() {
    using vcs::mod::hud_rect;
    using vcs::mod::hud_text;
    using vcs::mod::pack_rgba;
    if (!g_screen.ok) return;
    const int n = static_cast<int>(g_layout.copies.size());
    const float pulse = 0.65f + 0.35f * std::sin(static_cast<float>(g_vblank) * 0.15f);
    for (int i = 0; i < n; ++i) {
        PieceShape s;
        if (!piece_shape(i, s)) continue;
        const bool selected = i == g_edit.selected && !g_edit.ground_mode;
        float px, py;
        if (selected) {
            const std::uint32_t colour = pack_rgba(1.0f, 0.85f, 0.2f, pulse);
            for (int k = 0; k < 4; ++k) {  // dotted footprint
                const float *a = s.corner[k], *b = s.corner[(k + 1) % 4];
                const float len = std::hypot(b[0] - a[0], b[1] - a[1]);
                const int dots = std::clamp(static_cast<int>(len / 60.0f), 4, 80);
                for (int d = 0; d < dots; ++d) {
                    const float t = static_cast<float>(d) / static_cast<float>(dots);
                    if (to_picture(a[0] + (b[0] - a[0]) * t, s.y0 + 15.0f, a[1] + (b[1] - a[1]) * t, px, py))
                        hud_rect(px - 1.0f, py - 1.0f, 2.0f, 2.0f, colour);
                }
            }
            if (to_picture(s.cx, s.y1 + 120.0f, s.cz, px, py)) {  // the arrow, pointing down
                const float bob = 3.0f * std::sin(static_cast<float>(g_vblank) * 0.12f);
                for (int row = 0; row < 7; ++row) {
                    const float w = static_cast<float>(13 - 2 * row);
                    hud_rect(px - w * 0.5f, py - 14.0f + bob + static_cast<float>(row), w, 1.0f, pack_rgba(1.0f, 0.85f, 0.2f, 1.0f));
                }
                hud_rect(px - 1.5f, py - 24.0f + bob, 3.0f, 10.0f, pack_rgba(1.0f, 0.85f, 0.2f, 1.0f));
            }
        } else if (to_picture(s.cx, s.y1 + 60.0f, s.cz, px, py)) {
            hud_text(px, py - 8.0f, std::to_string(i + 1), 7.0f, pack_rgba(1.0f, 1.0f, 1.0f, 0.7f), 1);
        }
    }
}

// A copy's centre where it stands now.
void copy_centre(int i, float &x, float &z) {
    const Copy &c = g_layout.copies[static_cast<std::size_t>(i)];
    const auto &b = g_edit.boxes[static_cast<std::size_t>(c.mesh)];
    x = (b[0] + b[2]) * 0.5f + c.dx;
    z = (b[1] + b[3]) * 0.5f + c.dz;
}

std::string format_number(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.0f", std::round(v) == 0.0f ? 0.0f : std::round(v));
    return text;
}

std::string layout_text(const std::vector<std::string> &header) {
    std::string out;
    for (const std::string &line : header) out += line + "\n";
    if (header.empty()) out += "# Pokke Village layout (profiles/mhfu/layouts/README.md), saved by the in-game editor (F6).\n";
    const GroundSpec def;
    if (g_layout.ground.on) {
        const GroundSpec &g = g_layout.ground;
        if (g.x0 == def.x0 && g.z0 == def.z0 && g.x1 == def.x1 && g.z1 == def.z1 && g.step == def.step)
            out += "ground\n";
        else
            out += "ground " + format_number(g.x0) + " " + format_number(g.z0) + " " + format_number(g.x1) + " " + format_number(g.z1) +
                   " " + format_number(g.step) + "\n";
    }
    if (g_layout.lane) out += "lane\n";
    for (const int k : g_layout.hidden) out += "hide " + std::to_string(k) + "\n";
    for (const Copy &c : g_layout.copies) {
        out += "copy " + std::to_string(c.mesh) + " " + format_number(c.dx) + " " + format_number(c.dz);
        const float turn = std::round(c.turn);
        if (!c.ground || turn != 0.0f) out += " " + (c.ground ? std::string("g") : format_number(c.dy));
        if (turn != 0.0f) out += " " + format_number(turn);
        out += "\n";
    }
    return out;
}

// Writes the layout over the file, keeping the comment lines at its top.
bool save_layout() {
    std::vector<std::string> header;
    {
        std::ifstream in(g_file.path);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const std::size_t first = line.find_first_not_of(" \t");
            if (first != std::string::npos && line[first] != '#') break;
            header.push_back(line);
        }
        while (!header.empty() && header.back().find_first_not_of(" \t") == std::string::npos) header.pop_back();
    }
    const std::string text = layout_text(header);
    const std::string temp = g_file.path + ".saving";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return false;
    }
    std::error_code ec;
    std::filesystem::rename(temp, g_file.path, ec);
    if (ec) return false;
    g_file.seen = std::filesystem::last_write_time(g_file.path, ec);
    g_file.have = !ec;
    return true;
}

void draw_editor() {
    using vcs::mod::hud_rect;
    using vcs::mod::hud_text;
    using vcs::mod::pack_rgba;
    const Editor &e = g_edit;
    const float x = 4.0f, y = 4.0f, w = 200.0f, h = 96.5f;
    hud_rect(x, y, w, h, pack_rgba(0.03f, 0.05f, 0.08f, 0.82f));
    hud_text(x + 5.0f, y + 3.0f, e.dirty ? "Village editor  (not saved)" : "Village editor", 8.0f, pack_rgba(1.0f, 0.88f, 0.45f, 1.0f));
    if (e.pointer) hud_text(x + w - 5.0f, y + 4.0f, "pointer", 6.5f, pack_rgba(0.55f, 1.0f, 0.6f, 1.0f), 2);
    char line[160];
    const int n = static_cast<int>(g_layout.copies.size());
    if (e.ground_mode) {
        const GroundSpec &g = g_layout.ground;
        std::snprintf(line, sizeof line, "Ground, %s edge at %.0f:  x %.0f to %.0f, z %.0f to %.0f", kEdgeShort[e.ground_edge],
                      edge_value(const_cast<GroundSpec &>(g), e.ground_edge), g.x0, g.x1, g.z0, g.z1);
    } else if (e.selected >= 0 && e.selected < n) {
        const Copy &c = g_layout.copies[static_cast<std::size_t>(e.selected)];
        float cx = 0.0f, cz = 0.0f;
        copy_centre(e.selected, cx, cz);
        std::snprintf(line, sizeof line, "Piece %d of %d: mesh %d at %.0f, %.0f  turn %.0f  %s", e.selected + 1, n, c.mesh, cx, cz, c.turn,
                      c.ground ? "on the ground" : ("height " + format_number(c.dy)).c_str());
    } else {
        std::snprintf(line, sizeof line, "No piece selected (%d in the layout): N adds one", n);
    }
    hud_text(x + 5.0f, y + 14.0f, line, 6.5f, pack_rgba(1.0f, 1.0f, 1.0f, 1.0f));
    const char *help[] = {
        "WASD or left-drag  move      Q E or right-drag  turn",
        "R F  up, down      G  back on the ground     Shift  faster",
        "Tab  next piece    X  nearest piece    N  new piece",
        "[ ]  change mesh   Del  remove     H  hide/show nearest original",
        "Ctrl  pointer: click a piece, drag it, click the ground",
        "B  the ground's edges (Tab next edge)     Z  undo    Y  redo",
        "Enter  save        U  back to the saved file     F6  done",
    };
    float ty = y + 25.0f;
    for (const char *text : help) {
        hud_text(x + 5.0f, ty, text, 5.8f, pack_rgba(0.8f, 0.86f, 0.95f, 0.95f));
        ty += 8.5f;
    }
    if (!e.note.empty() && static_cast<int>(e.note_until - g_vblank) > 0)
        hud_text(x + 5.0f, ty + 1.0f, e.note, 6.5f, pack_rgba(0.55f, 1.0f, 0.6f, 1.0f));
}

void editor_vblank(GuestMemory &m, std::uint32_t pmo) {
    Editor &e = g_edit;
    for (int vk = 1; vk < 255; ++vk) {
        const bool down = key_down(vk);
        e.edge[static_cast<std::size_t>(vk)] = down && !e.was[static_cast<std::size_t>(vk)];
        e.was[static_cast<std::size_t>(vk)] = down;
    }
    if (key_pressed(VK_F6)) {
        e.on = !e.on;
        modern_controls_capture_keys(e.on);
        if (!e.on) {
            if (e.pointer) vcs::display_window_set_edit_pointer(false);
            e.pointer = e.dragging = false;
            vcs::ge_gpu_backend_watch_model(0.0f, 0.0f, 0.0f);
        }
        if (e.on) {
            if (e.selected >= static_cast<int>(g_layout.copies.size())) e.selected = -1;
            if (e.selected < 0 && !g_layout.copies.empty()) e.selected = 0;
            say("editing the village (F6 when done)");
        } else {
            say(e.dirty ? "editor closed; changes not saved (they stay until the file changes)" : "editor closed");
        }
        e.move_yaw = e.move_pitch = e.turn_yaw = 0.0f;
        return;
    }
    if (!e.on) return;
    if (e.boxes_for != pmo) {
        std::vector<std::uint8_t> src(kVillagePmoSize);
        m.copy_out(pmo, src);
        e.boxes = mesh_boxes(src);
        e.boxes_for = pmo;
    }
    refresh_screen(m);
    // PSPRECOMP_MHFU_EDIT_LOG=N: every N vblanks, where the hunter and the
    // selected piece are on the picture (480 x 272), and each pointer press's
    // ray, to check the projection against a shot.
    static const unsigned edit_log = [] { const char *v = std::getenv("PSPRECOMP_MHFU_EDIT_LOG"); return v ? static_cast<unsigned>(std::atoi(v)) : 0u; }();
    if (edit_log != 0u && g_vblank % edit_log == 0u && g_view.hunter) {
        float px = -1.0f, py = -1.0f;
        const bool seen = to_picture(g_view.hunter_pos[0], g_view.hunter_pos[1], g_view.hunter_pos[2], px, py);
        std::fprintf(stderr, "[edit] screen %d: hunter (%.0f, %.0f, %.0f) at picture %.1f, %.1f%s\n", g_screen.ok ? 1 : 0,
                     g_view.hunter_pos[0], g_view.hunter_pos[1], g_view.hunter_pos[2], px, py, seen ? "" : " (not seen)");
        PieceShape shape;
        if (piece_shape(g_edit.selected, shape)) {
            float gy = shape.y0;
            ground_height(m, shape.cx, shape.cz, gy);
            const bool piece_seen = to_picture(shape.cx, gy, shape.cz, px, py);
            std::fprintf(stderr, "[edit] piece %d centre (%.0f, %.0f, %.0f), foot %.0f, top %.0f, at picture %.1f, %.1f%s\n", g_edit.selected + 1,
                         shape.cx, gy, shape.cz, shape.y0, shape.y1, px, py, piece_seen ? "" : " (not seen)");
        }
    }
    auto &copies = g_layout.copies;
    const int n = static_cast<int>(copies.size());
    const bool shift = key_down(VK_SHIFT);
    bool changed = false;
    float f[2], r[2];
    view_axes(f, r);
    const Layout before = g_layout;

    // Undo and redo: whole steps; nothing else happens in that vblank.
    if (key_pressed('Z') || key_pressed('Y')) {
        const bool back = key_pressed('Z');
        auto &from = back ? e.undo : e.redo;
        auto &to = back ? e.redo : e.undo;
        if (from.empty()) {
            say(back ? "nothing to undo" : "nothing to redo");
        } else {
            to.push_back(g_layout);
            g_layout = std::move(from.back());
            from.pop_back();
            if (e.selected >= static_cast<int>(g_layout.copies.size())) e.selected = static_cast<int>(g_layout.copies.size()) - 1;
            if (!g_layout.ground.on) e.ground_mode = false;
            e.dragging = false;
            e.step_now = true;
            e.dirty = e.pending = true;
            e.ground_wait = false;
            say(std::string(back ? "undone" : "redone") + " (" + std::to_string(e.undo.size()) + " to undo, " +
                std::to_string(e.redo.size()) + " to redo)");
        }
        e.move_yaw = e.move_pitch = e.turn_yaw = 0.0f;
        draw_ground_outline(m);
        draw_marker();
        draw_editor();
        return;
    }
    if (key_pressed('B')) {
        if (!g_layout.ground.on) {
            g_layout.ground.on = true;  // the default area
            e.ground_mode = true;
            e.step_now = true;
            changed = true;
            say("new ground on (the default area): B again for the pieces");
        } else {
            e.ground_mode = !e.ground_mode;
            if (e.ground_mode && g_view.hunter) e.ground_edge = nearest_edge(g_layout.ground, g_view.hunter_pos[0], g_view.hunter_pos[2]);
            say(e.ground_mode ? std::string("the ground: ") + kEdgeNames[e.ground_edge] + " (Tab next edge, B back to the pieces)" : "back to the pieces");
        }
    }
    if (e.ground_mode && key_pressed(VK_TAB)) {
        e.ground_edge = (e.ground_edge + (shift ? 3 : 1)) % 4;
        say(kEdgeNames[e.ground_edge]);
    } else if (key_pressed(VK_TAB) && n > 0) e.selected = ((e.selected < 0 ? 0 : e.selected) + (shift ? n - 1 : 1)) % n;
    if (key_pressed('X') && g_view.hunter && n > 0) {
        float best = 1e30f;
        for (int i = 0; i < n; ++i) {
            float cx, cz;
            copy_centre(i, cx, cz);
            const float d = std::hypot(cx - g_view.hunter_pos[0], cz - g_view.hunter_pos[2]);
            if (d < best) { best = d; e.selected = i; }
        }
        e.ground_mode = false;
        say("piece " + std::to_string(e.selected + 1) + " (" + format_number(best) + " away)");
    }
    if (key_pressed('N')) {
        const int mesh = e.selected >= 0 && e.selected < n ? copies[static_cast<std::size_t>(e.selected)].mesh : 7;
        const auto &b = e.boxes[static_cast<std::size_t>(mesh)];
        const float cx = (b[0] + b[2]) * 0.5f, cz = (b[1] + b[3]) * 0.5f;
        const float reach = std::max(600.0f, 0.5f * std::max(b[2] - b[0], b[3] - b[1]) + 300.0f);
        float tx = cx + 600.0f, tz = cz + 600.0f;
        if (g_view.hunter) {
            tx = g_view.hunter_pos[0] + f[0] * reach;
            tz = g_view.hunter_pos[2] + f[1] * reach;
        }
        copies.push_back(Copy{mesh, tx - cx, 0.0f, tz - cz, 0.0f, true});
        e.selected = static_cast<int>(copies.size()) - 1;
        e.ground_mode = false;
        say("new piece: a copy of mesh " + std::to_string(mesh));
        e.step_now = true;
        changed = true;
    }
    if (key_pressed('H') && g_view.hunter) {
        int best = -1;
        float best_d = 1e30f, best_area = 1e30f;
        for (int k = 0; k < static_cast<int>(e.boxes.size()); ++k) {
            const auto &b = e.boxes[static_cast<std::size_t>(k)];
            if (b[0] >= b[2]) continue;
            const float hx = g_view.hunter_pos[0], hz = g_view.hunter_pos[2];
            const float dx = std::max({b[0] - hx, 0.0f, hx - b[2]}), dz = std::max({b[1] - hz, 0.0f, hz - b[3]});
            const float d = std::hypot(dx, dz), area = (b[2] - b[0]) * (b[3] - b[1]);
            if (d < best_d - 50.0f || (std::fabs(d - best_d) <= 50.0f && area < best_area)) { best = k; best_d = d; best_area = area; }
        }
        if (best >= 0) {
            auto &hidden = g_layout.hidden;
            const auto it = std::find(hidden.begin(), hidden.end(), best);
            if (it == hidden.end()) {
                hidden.push_back(best);
                say("mesh " + std::to_string(best) + " hidden (H again shows it)");
            } else {
                hidden.erase(it);
                say("mesh " + std::to_string(best) + " shown again");
            }
            e.step_now = true;
            changed = true;
        }
    }
    if (key_pressed(VK_LCONTROL) || key_pressed(VK_CONTROL)) {
        e.pointer = !e.pointer;
        e.dragging = false;
        vcs::display_window_set_edit_pointer(e.pointer);
        say(e.pointer ? (e.ground_mode ? "pointer: press the ground to bring the nearest edge there, and drag it"
                                     : "pointer: click a piece to pick it, drag it, or click the ground to bring the piece there")
                      : "pointer off: the mouse turns the camera again");
    }
    vcs::EditPointer ep;
    if (e.pointer && vcs::display_window_edit_pointer(ep)) {
        float eye[3], dir[3], hit[3];
        const bool ray = ep.inside && picture_ray(ep.u, ep.v, eye, dir);
        const bool ground = ray && ray_ground(m, eye, dir, hit);
        // Where the ray crosses the flat plane at height y (in front of the eye).
        auto on_plane = [&](float y, float out[2]) {
            if (!ray || std::fabs(dir[1]) < 1e-4f) return false;
            const float t = (y - eye[1]) / dir[1];
            if (t <= 0.0f || t > 60000.0f) return false;
            out[0] = eye[0] + dir[0] * t;
            out[1] = eye[2] + dir[2] * t;
            return true;
        };
        if (ep.presses > 0 && ray && std::getenv("PSPRECOMP_MHFU_EDIT_LOG") != nullptr) {
            float px = -1.0f, py = -1.0f, qx = -1.0f, qy = -1.0f;
            to_picture(eye[0] + dir[0] * 2000.0f, eye[1] + dir[1] * 2000.0f, eye[2] + dir[2] * 2000.0f, px, py);
            if (ground) to_picture(hit[0], hit[1], hit[2], qx, qy);
            std::fprintf(stderr, "[edit] press at picture %.1f, %.1f: eye (%.0f, %.0f, %.0f) dir (%.3f, %.3f, %.3f), ray at %.1f, %.1f; ground %d (%.0f, %.0f, %.0f) at %.1f, %.1f\n",
                         ep.u * 480.0f, ep.v * 272.0f, eye[0], eye[1], eye[2], dir[0], dir[1], dir[2], px, py, ground ? 1 : 0, hit[0], hit[1], hit[2], qx, qy);
        }
        if (ep.presses > 0 && ray) {
            float t = 0.0f;
            const int piece = ray_piece(eye, dir, t);
            PieceShape shape;
            float at[2];
            if (piece >= 0 && piece_shape(piece, shape)) {
                // The point taken follows the pointer over the flat plane through it.
                e.selected = piece;
                e.ground_mode = false;
                e.step_now = true;
                e.grab_y = eye[1] + dir[1] * t;
                e.dragging = on_plane(e.grab_y, at);
                e.grab[0] = e.dragging ? shape.cx - at[0] : 0.0f;
                e.grab[1] = e.dragging ? shape.cz - at[1] : 0.0f;
                say("piece " + std::to_string(piece + 1) + " (mesh " + std::to_string(copies[static_cast<std::size_t>(piece)].mesh) + ")");
            } else if (ground && e.ground_mode) {
                // The nearest edge comes to the point pressed, and follows the drag.
                e.ground_edge = nearest_edge(g_layout.ground, hit[0], hit[2]);
                e.step_now = true;
                if (set_edge(g_layout.ground, e.ground_edge, e.ground_edge < 2 ? hit[0] : hit[2])) changed = true;
                e.grab_y = hit[1];
                e.grab[0] = e.grab[1] = 0.0f;
                e.dragging = true;
                say(std::string(kEdgeNames[e.ground_edge]) + " to " + format_number(edge_value(g_layout.ground, e.ground_edge)));
            } else if (ground && piece_shape(e.selected, shape)) {
                e.step_now = true;
                Copy &c = copies[static_cast<std::size_t>(e.selected)];
                c.dx += hit[0] - shape.cx;  // its footprint's middle under the pointer
                c.dz += hit[2] - shape.cz;
                changed = true;
                e.grab_y = hit[1];
                e.grab[0] = e.grab[1] = 0.0f;
                e.dragging = true;
                say("piece " + std::to_string(e.selected + 1) + " to " + format_number(hit[0]) + ", " + format_number(hit[2]));
            } else {
                say(ground ? "no piece there (N adds one)" : "nothing under the pointer");
            }
        }
        float at[2];
        PieceShape now;
        if (e.ground_mode && e.dragging && ep.down && on_plane(e.grab_y, at)) {
            if (set_edge(g_layout.ground, e.ground_edge, e.ground_edge < 2 ? at[0] : at[1])) changed = true;
        } else if (!e.ground_mode && e.dragging && ep.down && on_plane(e.grab_y, at) && piece_shape(e.selected, now)) {
            const float cx = now.cx, cz = now.cz;
            const float tx = at[0] + e.grab[0], tz = at[1] + e.grab[1];
            if (std::fabs(tx - cx) > 0.5f || std::fabs(tz - cz) > 0.5f) {
                Copy &c = copies[static_cast<std::size_t>(e.selected)];
                c.dx += tx - cx;
                c.dz += tz - cz;
                changed = true;
            }
        }
        if (!ep.down && ep.presses == 0) e.dragging = false;
    }
    if (e.ground_mode) {
        const float speed = shift ? 60.0f : 15.0f;
        const float mx = (key_down('D') || key_down(VK_RIGHT) ? 1.0f : 0.0f) - (key_down('A') || key_down(VK_LEFT) ? 1.0f : 0.0f);
        const float mz = (key_down('W') || key_down(VK_UP) ? 1.0f : 0.0f) - (key_down('S') || key_down(VK_DOWN) ? 1.0f : 0.0f);
        constexpr float kUnitsPerRadian = 4000.0f;
        const float along_r = mx * speed - e.move_yaw * kUnitsPerRadian, along_f = mz * speed - e.move_pitch * kUnitsPerRadian;
        const float wx = r[0] * along_r + f[0] * along_f, wz = r[1] * along_r + f[1] * along_f;
        const float move = e.ground_edge < 2 ? wx : wz;  // the part of the move across the edge
        if (move != 0.0f && set_edge(g_layout.ground, e.ground_edge, edge_value(g_layout.ground, e.ground_edge) + move)) changed = true;
    } else if (e.selected >= 0 && e.selected < static_cast<int>(copies.size())) {
        Copy &c = copies[static_cast<std::size_t>(e.selected)];
        const int step = key_pressed(VK_OEM_6) ? 1 : key_pressed(VK_OEM_4) ? -1 : 0;
        if (step != 0) {  // another mesh in the same place
            float cx, cz;
            copy_centre(e.selected, cx, cz);
            c.mesh = (c.mesh + step + kVillageMeshes) % kVillageMeshes;
            const auto &b = e.boxes[static_cast<std::size_t>(c.mesh)];
            c.dx = cx - (b[0] + b[2]) * 0.5f;
            c.dz = cz - (b[1] + b[3]) * 0.5f;
            say("piece " + std::to_string(e.selected + 1) + " is now mesh " + std::to_string(c.mesh));
            e.step_now = true;
            changed = true;
        }
        const float speed = shift ? 60.0f : 15.0f;
        const float mx = (key_down('D') || key_down(VK_RIGHT) ? 1.0f : 0.0f) - (key_down('A') || key_down(VK_LEFT) ? 1.0f : 0.0f);
        const float mz = (key_down('W') || key_down(VK_UP) ? 1.0f : 0.0f) - (key_down('S') || key_down(VK_DOWN) ? 1.0f : 0.0f);
        // Mouse: right is the view's right, up is away (take_look: yaw rises to the left, pitch down).
        constexpr float kUnitsPerRadian = 4000.0f;
        const float drag_r = -e.move_yaw * kUnitsPerRadian, drag_f = -e.move_pitch * kUnitsPerRadian;
        const float along_r = mx * speed + drag_r, along_f = mz * speed + drag_f;
        if (along_r != 0.0f || along_f != 0.0f) {
            c.dx += r[0] * along_r + f[0] * along_f;
            c.dz += r[1] * along_r + f[1] * along_f;
            changed = true;
        }
        const float turn = ((key_down('E') ? 1.0f : 0.0f) - (key_down('Q') ? 1.0f : 0.0f)) * (shift ? 6.0f : 1.5f) -
                           e.turn_yaw * 57.2958f * 1.5f;
        if (turn != 0.0f) {
            c.turn = std::remainder(c.turn + turn, 360.0f);
            changed = true;
        }
        const float lift = ((key_down('R') ? 1.0f : 0.0f) - (key_down('F') ? 1.0f : 0.0f)) * (shift ? 40.0f : 10.0f);
        if (lift != 0.0f) {
            if (c.ground) {
                const Placement *p = placed(e.selected);
                c.dy = p != nullptr ? p->dy : 0.0f;
                c.ground = false;
            }
            c.dy += lift;
            changed = true;
        }
        if (key_pressed('G') && !c.ground) {
            c.ground = true;
            say("piece " + std::to_string(e.selected + 1) + " back on the ground");
            e.step_now = true;
            changed = true;
        }
        if (key_pressed(VK_DELETE) || key_pressed(VK_BACK)) {
            say("piece " + std::to_string(e.selected + 1) + " (mesh " + std::to_string(c.mesh) + ") removed");
            copies.erase(copies.begin() + e.selected);
            if (e.selected >= static_cast<int>(copies.size())) e.selected = static_cast<int>(copies.size()) - 1;
            e.step_now = true;
            changed = true;
        }
    }
    e.move_yaw = e.move_pitch = e.turn_yaw = 0.0f;
    if (key_pressed(VK_RETURN)) {
        if (save_layout()) {
            e.dirty = false;
            say("saved to " + g_file.path + ": " + std::to_string(g_layout.copies.size()) + " copies, " +
                std::to_string(g_layout.hidden.size()) + " hidden");
        } else {
            say("could not save to " + g_file.path);
        }
    }
    if (key_pressed('U')) {
        e.undo.push_back(g_layout);  // Z brings the edits back
        e.redo.clear();
        e.step_now = true;
        g_file.have = false;  // read the file again on the next poll
        g_file.tick = 0;
        e.dirty = false;
        e.pending = false;
        say("back to the saved layout");
    }
    if (changed) {
        if (e.step_now || (e.quiet > kStepGap && !e.dragging)) {
            e.undo.push_back(before);
            if (e.undo.size() > kUndoSteps) e.undo.erase(e.undo.begin());
            e.redo.clear();
            e.step_now = false;
        }
        e.quiet = 0;
        e.dirty = true;
        // A new ground costs about 50 ms to build: wait until the edge rests.
        const GroundSpec &a = before.ground, &b = g_layout.ground;
        if (a.on == b.on && (a.x0 != b.x0 || a.x1 != b.x1 || a.z0 != b.z0 || a.z1 != b.z1))
            e.ground_wait = true;
        else
            e.pending = true;
    } else if (e.quiet < 100000u) {
        ++e.quiet;
    }
    if (e.ground_wait && e.quiet >= kStepGap && !(e.dragging && e.pointer)) {
        e.ground_wait = false;
        e.pending = true;
        const GroundSpec &g = g_layout.ground;
        say("ground rebuilt: x " + format_number(g.x0) + " to " + format_number(g.x1) + ", z " + format_number(g.z0) + " to " +
            format_number(g.z1));
    }
    draw_ground_outline(m);
    draw_marker();
    draw_editor();
}

} // namespace

unsigned stage_edit_model_generation() { return g_model_generation; }

std::uint32_t stage_edit_model() { return g_ours; }

bool stage_edit_lane() { return g_layout.lane; }

bool stage_edit_lane_up() { return g_lane_up && g_ours != 0u; }
bool stage_edit_has_layout() { return !(g_file.path.empty() && g_layout.empty()); }

std::vector<std::uint8_t> stage_hits(const std::vector<std::uint8_t> &block, std::uint32_t was_at, std::uint32_t at, const std::vector<HitsTriangle> &extra,
                                     const std::function<bool(const float *corners, const float *normal)> &drop) {
    HitsEdit edit;
    edit.extra = &extra;
    edit.drop = drop;
    std::uint32_t added = 0, dropped = 0;
    return rebuild_hits(block, was_at, edit, at, added, dropped);
}

std::vector<std::uint8_t> stage_model_with_groups(const std::vector<std::uint8_t> &pmo, const std::vector<ExtraGroup> &groups) {
    return build(pmo, {}, [](float, float, float &) { return false; }, groups, {}).bytes;
}

bool stage_edit_take_mouse(float yaw, float pitch) {
    if (!g_edit.on) return false;
    const bool left = modern_controls_vk_down(VK_LBUTTON), right = modern_controls_vk_down(VK_RBUTTON);
    if (left) {
        g_edit.move_yaw += yaw;
        g_edit.move_pitch += pitch;
    } else if (right) {
        g_edit.turn_yaw += yaw;
    }
    return left || right;
}

bool stage_edit_take_return(float to[3], float &turn) {
    if (!g_return_ready) return false;
    g_return_ready = false;
    std::memcpy(to, g_return_to, sizeof g_return_to);
    turn = g_return_turn;
    return true;
}

void stage_edit_vblank(psprecomp::Runtime &rt, const StageEditView &view) {
    static const bool init = [] {
        if (const char *path = std::getenv("PSPRECOMP_MHFU_VILLAGE_LAYOUT"); path != nullptr) g_file.path = path;
        g_layout = layout_from_switches();
        return true;
    }();
    (void)init;
    static bool changed = false;
    if (g_file.path.empty() && g_layout.empty()) return;
    ++g_vblank;
    g_view = view;
    if (g_file.poll(g_layout)) {
        changed = true;
        g_edit.dirty = g_edit.pending = false;
        if (g_edit.selected >= static_cast<int>(g_layout.copies.size())) g_edit.selected = static_cast<int>(g_layout.copies.size()) - 1;
    }
    GuestMemory &m = rt.memory();
    if (g_rt == nullptr) {
        g_rt = &rt;
        // A console reset frees mod memory: give the game its own model and blocks back first.
        vcs::lua_console_on_reset([] {
            if (g_rt == nullptr) return;
            GuestMemory &mem = g_rt->memory();
            if (g_ours != 0u && mem.load32(kStageModel) == g_ours) {
                mem.store32(kStageModel, g_original);
                mem.store32(kStageModel + 4u, g_original_data);
            }
            if (g_wall_ours != 0u && mem.load32(kWallPointer) == g_wall_ours) mem.store32(kWallPointer, g_wall_original);
            if (g_floor_ours != 0u && mem.load32(kFloorPointer) == g_floor_ours) mem.store32(kFloorPointer, g_floor_original);
            restore_spots(mem, g_spots);
            g_ours = g_wall_ours = g_floor_ours = 0;
            g_free_later.clear();  // all mod memory goes with the reset
            g_zone = 0;
            g_cloud = 0;
            g_lane_up = g_lane_camera = false;
        });
    }
    for (std::size_t i = 0; i < g_free_later.size();) {
        if (static_cast<int>(g_vblank - g_free_later[i].second) >= 0) {
            vcs::mod::mod_free(g_free_later[i].first);
            g_free_later[i] = g_free_later.back();
            g_free_later.pop_back();
        } else {
            ++i;
        }
    }
    release_if_replaced(m, kWallPointer, g_wall_ours);
    release_if_replaced(m, kFloorPointer, g_floor_ours);
    const std::uint32_t p = m.load32(kStageModel);
    // The editor, in the village only (with a file to save to).
    const bool ours_up = g_ours != 0u && p == g_ours;
    follow_doors(m, view, g_placed, ours_up);
    if (ours_up) lane_camera(m, view);
    if (!g_file.path.empty() && (ours_up || village_pmo(m, p))) {
        editor_vblank(m, ours_up ? g_original : p);
    } else if (g_edit.on) {
        g_edit.on = false;
        modern_controls_capture_keys(false);
        if (g_edit.pointer) vcs::display_window_set_edit_pointer(false);
        g_edit.pointer = g_edit.dragging = false;
        vcs::ge_gpu_backend_watch_model(0.0f, 0.0f, 0.0f);
    }
    if (g_edit.pending && g_vblank - g_last_build >= kEditRebuildEvery) {
        g_edit.pending = false;
        changed = true;
    }
    g_quiet = g_edit.on;
    if (ours_up) {
        // In the village with our model: apply a changed layout over the
        // game's own model and blocks.
        if (!changed) return;
        changed = false;
        const std::uint32_t floor = g_floor_ours != 0u ? g_floor_original - 8u : village_block(m, kFloorPointer, g_original);
        const std::uint32_t walls = g_wall_ours != 0u ? g_wall_original - 8u : village_block(m, kWallPointer, g_original);
        if (floor != 0u && walls != 0u) apply(rt, g_layout, g_original, floor, walls);
        return;
    }
    if (g_ours != 0u) {  // the stage changed under us: the record is someone else's now
        vcs::mod::mod_free(g_ours);
        g_ours = 0;
        g_zone = 0;
        g_cloud = 0;
        g_lane_up = g_lane_camera = false;
    }
    if (!village_pmo(m, p)) return;
    if (p == g_failed_for && !changed) return;
    // Wait for the village's own floor and walls (same pack), so copies can
    // follow the ground and the edit has its blocks.
    const std::uint32_t floor = g_floor_ours != 0u ? g_floor_original - 8u : village_block(m, kFloorPointer, p);
    const std::uint32_t walls = g_wall_ours != 0u ? g_wall_original - 8u : village_block(m, kWallPointer, p);
    if (floor == 0u || walls == 0u) return;
    changed = false;
    apply(rt, g_layout, p, floor, walls);
}

} // namespace mhfu
