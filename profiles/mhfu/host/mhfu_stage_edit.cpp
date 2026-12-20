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
#include <functional>
#include <string>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kStageModel = 0x09D639E0u;  // the village model record: +0 the PMO
constexpr std::uint32_t kPmoMagic = 0x006F6D70u;     // "pmo\0"
constexpr std::uint32_t kPmoVersion = 0x00302E31u;   // "1.0\0" (Freedom Unite)
constexpr std::uint32_t kVillagePmoSize = 0x45BE0u;
constexpr std::uint16_t kVillageMeshes = 22u;
constexpr std::uint32_t kMeshHeaderSize = 0x18u, kGroupSize = 0x10u;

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
    int copies = 0;
    std::uint32_t vertices = 0;
};

// The floor's height at x, z (the highest floor there), for ground-following copies.
using GroundFn = std::function<bool(float x, float z, float &y)>;

Built build(const std::vector<std::uint8_t> &src, const std::vector<Copy> &copies, const GroundFn &ground) {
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
            std::fprintf(stderr, "[stage] copy of mesh %d: ground %.0f -> %.0f, dy %.0f\n", c.mesh, was, now, dy);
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
                                  cx, cz, cs, sn, c.dx, dy, c.dz});
        out.vertices += moved;
        ++out.copies;
    }
    if (out.copies == 0) return out;

    // The group table, mesh by mesh, each mesh's copies after its own groups.
    pad16(b);
    const std::uint32_t new_group_hdr = static_cast<std::uint32_t>(b.size());
    std::vector<std::uint16_t> sub_count(meshes), sub_first(meshes);
    std::uint32_t written = 0;
    for (std::uint16_t m = 0; m < meshes; ++m) {
        const std::size_t h = mesh_hdr + m * kMeshHeaderSize;
        const std::uint32_t first = rd16(src, h + 0x16), count = rd16(src, h + 0x14);
        sub_first[m] = static_cast<std::uint16_t>(written);
        b.insert(b.end(), src.begin() + group_hdr + first * kGroupSize, src.begin() + group_hdr + (first + count) * kGroupSize);
        written += count;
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

// The block at h rebuilt for address at, with the triangles inside each placement's
// footprint copied the same way the scenery was. Empty when nothing is added
// or the block is not what this expects.
std::vector<std::uint8_t> rebuild_hits(GuestMemory &m, std::uint32_t h, const std::vector<Placement> &placements,
                                       std::uint32_t at, std::uint32_t &added) {
    added = 0;
    std::vector<std::uint8_t> out;
    const std::uint32_t size = m.load32(h + 4u);
    if (m.load32(h) != kHitsMagic || size < 0x28u || size > 0x200000u) return out;
    std::vector<std::uint8_t> src(size);
    m.copy_out(h, src);
    const std::uint32_t cell_x = rd32(src, 8), cell_z = rd32(src, 0xC), cols = rd32(src, 0x10), rows = rd32(src, 0x14);
    if (cell_x == 0u || cell_z == 0u || cols == 0u || rows == 0u || cols * rows > 4096u || rd32(src, 0x18) != 0u ||
        rd32(src, 0x1C) != 0u || rd32(src, 0x20) != h + 0x28u)
        return out;
    const std::uint32_t tris = rd32(src, 0x24), cells = cols * rows;
    if (tris < h + 0x28u + cells * 4u || tris >= h + size) return out;
    // The original lists, as triangle indexes.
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
    std::vector<std::uint8_t> triangles(src.begin() + (tris - h), src.begin() + (tris - h) + count * kTriangleSize);
    // Copies of the triangles under each placement.
    for (const Placement &pl : placements) {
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
            const float nx = f[9] * pl.cs + f[11] * pl.sn, nz = -f[9] * pl.sn + f[11] * pl.cs;
            f[9] = nx;
            f[11] = nz;
            const float d = -(f[9] * f[0] + f[10] * f[1] + f[11] * f[2]);
            const std::size_t o = triangles.size();
            triangles.resize(o + kTriangleSize);
            std::memcpy(triangles.data() + o, src.data() + (tris - h) + i * kTriangleSize, 4);  // same surface
            std::memcpy(triangles.data() + o + 4u, f, sizeof f);
            std::memcpy(triangles.data() + o + 52u, &d, 4);
            const std::uint32_t index = static_cast<std::uint32_t>(o / kTriangleSize);
            float lo[2] = {std::min({f[0], f[3], f[6]}), std::min({f[2], f[5], f[8]})};
            float hi[2] = {std::max({f[0], f[3], f[6]}), std::max({f[2], f[5], f[8]})};
            for (std::uint32_t cx = 0; cx < cols; ++cx) {
                if (hi[0] < static_cast<float>(cx * cell_x) || lo[0] > static_cast<float>((cx + 1u) * cell_x)) continue;
                for (std::uint32_t cz = 0; cz < rows; ++cz) {
                    if (hi[1] < static_cast<float>(cz * cell_z) || lo[1] > static_cast<float>((cz + 1u) * cell_z)) continue;
                    lists[cx * rows + cz].push_back(index);
                }
            }
            ++added;
        }
    }
    // A closed box of walls round each copy's footprint, facing out and in
    // (the game's own walls face one way only and only where the original
    // can be reached, so the copied ones leave a copy open at the back).
    for (const Placement &pl : placements) {
        if (!(pl.foot_lo[0] < pl.foot_hi[0]) || !(pl.foot_lo[1] < pl.foot_hi[1])) continue;
        float corner[4][3] = {{pl.foot_lo[0], 0, pl.foot_lo[1]}, {pl.foot_hi[0], 0, pl.foot_lo[1]},
                              {pl.foot_hi[0], 0, pl.foot_hi[1]}, {pl.foot_lo[0], 0, pl.foot_hi[1]}};
        for (auto &c : corner) pl.apply(c[0], c[1], c[2]);
        const float y0 = pl.base + pl.dy - 300.0f, y1 = pl.top + pl.dy;
        auto add = [&](const float *p0, const float *p1, const float *p2) {
            const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len <= 0.0f) return;
            for (float &v : n) v /= len;
            float f[13] = {p0[0], p0[1], p0[2], p1[0], p1[1], p1[2], p2[0], p2[1], p2[2], n[0], n[1], n[2],
                           -(n[0] * p0[0] + n[1] * p0[1] + n[2] * p0[2])};
            const std::size_t o = triangles.size();
            triangles.resize(o + kTriangleSize);
            const std::uint32_t flags = 0;  // the game's own walls use 0
            std::memcpy(triangles.data() + o, &flags, 4);
            std::memcpy(triangles.data() + o + 4u, f, sizeof f);
            const std::uint32_t index = static_cast<std::uint32_t>(o / kTriangleSize);
            const float lo[2] = {std::min({p0[0], p1[0], p2[0]}), std::min({p0[2], p1[2], p2[2]})};
            const float hi[2] = {std::max({p0[0], p1[0], p2[0]}), std::max({p0[2], p1[2], p2[2]})};
            for (std::uint32_t cx = 0; cx < cols; ++cx) {
                if (hi[0] < static_cast<float>(cx * cell_x) || lo[0] > static_cast<float>((cx + 1u) * cell_x)) continue;
                for (std::uint32_t cz = 0; cz < rows; ++cz) {
                    if (hi[1] < static_cast<float>(cz * cell_z) || lo[1] > static_cast<float>((cz + 1u) * cell_z)) continue;
                    lists[cx * rows + cz].push_back(index);
                }
            }
            ++added;
        };
        for (int s = 0; s < 4; ++s) {
            const float *a = corner[s], *b = corner[(s + 1) % 4];
            const float a0[3] = {a[0], y0, a[2]}, a1[3] = {a[0], y1, a[2]}, b0[3] = {b[0], y0, b[2]}, b1[3] = {b[0], y1, b[2]};
            add(a0, b0, a1); add(b0, b1, a1);  // one face
            add(a0, a1, b0); add(b0, a1, b1);  // and the other
        }
    }
    if (added == 0u) return out;
    // Header | cell table | lists | triangles (the game's own order: the
    // block's size then ends the triangle array exactly, as the adapter's
    // navmesh reader expects).
    std::uint32_t list_words = 0;
    for (const auto &l : lists) list_words += static_cast<std::uint32_t>(l.size()) + 1u;
    const std::uint32_t lists_at = 0x28u + cells * 4u;
    const std::uint32_t tri_at = (lists_at + list_words * 4u + 15u) & ~15u;
    out.assign(src.begin(), src.begin() + 0x28);
    out.resize(tri_at);
    std::uint32_t w = lists_at;
    for (std::uint32_t c = 0; c < cells; ++c) {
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

psprecomp::Runtime *g_rt = nullptr;
std::uint32_t g_wall_original = 0, g_wall_ours = 0;  // pointer values (block + 8)
std::vector<Placement> g_placements;
std::uint32_t g_original = 0, g_original_data = 0, g_ours = 0, g_failed_for = 0;

bool village_pmo(GuestMemory &m, std::uint32_t p) {
    if (p < 0x08800000u || p >= 0x0A000000u || (p & 3u) != 0u) return false;
    return m.load32(p) == kPmoMagic && m.load32(p + 4u) == kPmoVersion && m.load32(p + 8u) == kVillagePmoSize &&
           m.load16(p + 0x1Cu) == kVillageMeshes;
}

} // namespace

namespace {

// The village's wall block with the copies' walls, once the village's own
// block is the current one (it lives in the same DATA.BIN pack as the model).
bool g_walls_done = false;
void place_walls(psprecomp::Runtime &rt) {
    if (g_walls_done || g_placements.empty()) return;
    GuestMemory &m = rt.memory();
    const std::uint32_t h = m.load32(kWallPointer) - 8u;
    if (h < g_original || h >= g_original + 0x100000u) return;  // not the village's walls (yet)
    g_walls_done = true;
    std::uint32_t added = 0;
    const std::size_t size = rebuild_hits(m, h, g_placements, 0u, added).size();
    if (size == 0u) {
        std::fprintf(stderr, "[stage] village walls: nothing to copy\n");
        return;
    }
    const std::uint32_t at = vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(size));
    if (at == 0u) return;
    const std::vector<std::uint8_t> block = rebuild_hits(m, h, g_placements, at, added);
    m.copy_in(at, block);
    g_wall_original = h + 8u;
    g_wall_ours = at + 8u;
    m.store32(kWallPointer, g_wall_ours);
    std::fprintf(stderr, "[stage] village walls at 0x%08X: %u triangles added (was 0x%08X)\n", at, added, h);
}

} // namespace

void stage_edit_vblank(psprecomp::Runtime &rt) {
    static const std::vector<Copy> copies = parse_copies();
    if (copies.empty()) return;
    GuestMemory &m = rt.memory();
    if (g_rt == nullptr) {
        g_rt = &rt;
        // A console reset frees mod memory: give the game its own model and walls back first.
        vcs::lua_console_on_reset([] {
            if (g_rt == nullptr) return;
            GuestMemory &mem = g_rt->memory();
            if (g_ours != 0u && mem.load32(kStageModel) == g_ours) {
                mem.store32(kStageModel, g_original);
                mem.store32(kStageModel + 4u, g_original_data);
            }
            if (g_wall_ours != 0u && mem.load32(kWallPointer) == g_wall_ours) mem.store32(kWallPointer, g_wall_original);
            g_ours = g_wall_ours = 0;
            g_placements.clear();
        });
    }
    if (g_wall_ours != 0u && m.load32(kWallPointer) != g_wall_ours) {  // the game has its own walls in again
        vcs::mod::mod_free(g_wall_ours - 8u);
        g_wall_ours = 0;
        g_walls_done = false;
    }
    const std::uint32_t p = m.load32(kStageModel);
    if (g_ours != 0u && p == g_ours) {
        place_walls(rt);
        return;
    }
    if (g_ours != 0u) {  // the stage changed under us: the record is someone else's now
        vcs::mod::mod_free(g_ours);
        g_ours = 0;
        g_placements.clear();
    }
    if (p == g_failed_for || !village_pmo(m, p)) return;
    // Wait for the village's own floor (same pack) so copies can follow the ground.
    const std::uint32_t floor = m.load32(kFloorPointer) - 8u;
    if (floor < p || floor >= p + 0x100000u || m.load32(floor) != kHitsMagic) return;
    std::vector<std::uint8_t> src(kVillagePmoSize);
    m.copy_out(p, src);
    Built built = build(src, copies, [&m, floor](float x, float z, float &y) { return floor_height(m, floor, x, z, y); });
    if (built.copies == 0) { g_failed_for = p; return; }
    const std::uint32_t at = vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(built.bytes.size()));
    if (at == 0u) {
        std::fprintf(stderr, "[stage] no mod memory for the village model (%zu bytes)\n", built.bytes.size());
        g_failed_for = p;
        return;
    }
    m.copy_in(at, built.bytes);
    g_original = p;
    g_original_data = m.load32(kStageModel + 4u);
    g_ours = at;
    g_placements = built.placements;
    g_walls_done = false;
    m.store32(kStageModel + 4u, at + rd32(built.bytes, 0x34));  // the streams, now read from RAM
    m.store32(kStageModel, at);
    std::fprintf(stderr, "[stage] village model at 0x%08X: %d copies, %u vertices moved, %zu bytes (was 0x%08X, mesh data 0x%08X)\n",
                 at, built.copies, built.vertices, built.bytes.size(), p, g_original_data);
    place_walls(rt);
}

} // namespace mhfu
