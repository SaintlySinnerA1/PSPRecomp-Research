#pragma once
// What the pieces added to the town maps are made of (mhfu_map_look.cpp,
// mhfu_house_backs.cpp): reading a PMO's numbers, and a block of triangles
// that is drawn only while the eye is on the right side of it.

#include "mhfu_ground.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mhfu::map {

using Bytes = std::vector<std::uint8_t>;

inline std::uint32_t r32(const Bytes &b, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4u <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}
inline std::uint16_t r16(const Bytes &b, std::size_t at) {
    std::uint16_t v = 0;
    if (at + 2u <= b.size()) std::memcpy(&v, b.data() + at, 2);
    return v;
}
inline float rf(const Bytes &b, std::size_t at) { return std::bit_cast<float>(r32(b, at)); }
inline void put32(Bytes &b, std::uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>(v >> (8 * k))); }
inline void put16(Bytes &b, std::uint16_t v) { b.push_back(static_cast<std::uint8_t>(v)); b.push_back(static_cast<std::uint8_t>(v >> 8)); }

struct Vec { float x, y, z; };

// The front of a piece: it is drawn only while the eye is in front of it.
struct Plane { float x = 0, y = 0, z = 0, d = 0; };  // in front: x*ex + y*ey + z*ez > d

// The game draws its maps without back-face culling (and the GPU path of the
// renderer has none, ge_renderer.cpp gpu_hardware_cull_enabled), and its own
// cameras stand outside these rooms: a wall there would hide the room. So
// each block says after its stream which way it faces, and face_pieces()
// (mhfu_map_look.cpp) empties the PRIM of those the eye is behind, once per
// vblank.
constexpr std::uint32_t kStreamWords = 15u, kPrimWord = 9u, kMark = 0x4B4F4F4Cu;  // "LOOK"
constexpr std::uint32_t kMarkTurned = 0x4B434142u;  // "BACK": drawn only while the free camera is turned from the game's own view
// "RND ": as BACK, but there too, at once and always, for an eye on the lower
// lane's side (its first plane's front).
constexpr std::uint32_t kMarkRound = 0x20444E52u;
// "SCRN": a screen fence, which fades while it stands between the eye and the
// hunter. Its first plane's words are its two ends (x, z, x, z), the second's
// first its top, and the next how deep it is to either side of that line (a
// house; 0 for a fence).
constexpr std::uint32_t kMarkScreen = 0x4E524353u;
// "CANT": the second plane counts only while the hunter is not in the canteen.
constexpr std::uint32_t kMarkCanteen = 0x544E4143u;
constexpr std::uint32_t kMarkWords = 10u;  // the mark, two planes, the PRIM
// Three words before the PRIM and three after it are empty, or while a piece
// fades: a blend by a constant (the game's own is by the texture's alpha, and
// its alpha test drops what is more than half see-through), and the game's back.
constexpr std::uint32_t kFadeOn = 6u, kFadeOff = 10u, kFadeWords = 3u;
constexpr std::uint32_t kGameBlend[kFadeWords] = {0xDF000032u, 0xE0FFFFFFu, 0xE1FFFFFFu};  // as every town material has it

// Triangles as a group: vertices of 12 bytes (u16 UV, RGBA4444, s16
// position), u16 indexes, and the two planes the eye must be in front of (all
// zero: none).
inline ExtraGroup faced_group(int mesh, std::uint8_t material, const Bytes &vertices, const std::vector<std::uint16_t> &indexes, const Plane &own, const Plane &room, std::uint32_t mark = kMark, bool floats = false) {
    ExtraGroup g;
    g.mesh = mesh;
    g.material = material;
    const std::uint32_t vat = ((kStreamWords + kMarkWords) * 4u + 15u) & ~15u;
    const std::uint32_t iat = (vat + static_cast<std::uint32_t>(vertices.size()) + 3u) & ~3u;
    const std::uint32_t prim = 0x04030000u | static_cast<std::uint32_t>(indexes.size());
    put32(g.block, 0x14000000u);          // ORIGIN
    put32(g.block, 0x10000000u);          // BASE 0
    put32(g.block, 0x02000000u | iat);    // IADDR
    put32(g.block, 0x01000000u | vat);    // VADDR
    put32(g.block, floats ? 0x1200119Au : 0x1200111Au);  // VTYPE: u16 UV, RGBA4444, s16 (or float) position, u16 indexes
    put32(g.block, 0x9B000000u);          // FACE
    for (std::uint32_t k = 0; k < kFadeWords; ++k) put32(g.block, 0u);
    put32(g.block, prim);                 // PRIM: triangles
    for (std::uint32_t k = 0; k < kFadeWords; ++k) put32(g.block, 0u);
    put32(g.block, 0x13000000u);          // OFFSET 0
    put32(g.block, 0x0B000000u);          // RET
    put32(g.block, mark);
    for (const Plane &s : {own, room})
        for (const float f : {s.x, s.y, s.z, s.d}) put32(g.block, std::bit_cast<std::uint32_t>(f));
    put32(g.block, prim);
    g.block.resize(vat);
    g.block.insert(g.block.end(), vertices.begin(), vertices.end());
    g.block.resize(iat);
    for (const std::uint16_t k : indexes) put16(g.block, k);
    while (g.block.size() % 16u != 0u) g.block.push_back(0);
    g.vertices_at = vat;
    g.indices_at = iat;
    return g;
}

} // namespace mhfu::map

namespace mhfu {

// A triangle of one of a PMO's meshes: corners in the world, UVs in textures,
// the light baked into it (RGBA4444).
struct ModelTriangle {
    struct { float x, y, z, u, v; std::uint16_t colour; } corner[3];
    std::uint8_t material;
};
std::vector<ModelTriangle> model_triangles(const std::vector<std::uint8_t> &pmo, int mesh);

// The backs of Pokke's houses (mhfu_house_backs.cpp).
void house_backs(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out);

// The far side of Pokke Farm: sky, mountains, shore (mhfu_farm_back.cpp).
void farm_back(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out);
// The same for the farm's second model: clouds and water.
void farm_back_second(const std::vector<std::uint8_t> &pmo, std::vector<ExtraGroup> &out);

} // namespace mhfu
