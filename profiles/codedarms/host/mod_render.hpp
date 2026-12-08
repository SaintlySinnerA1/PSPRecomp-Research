#pragma once
// Drawing for mods, done by the DX12 backend (mod_render_dx12.inl, compiled
// into ge_gpu_backend_dx12.cpp):
//
//  * World meshes: triangles in a model's own space plus a world matrix, lit
//    on the CPU, drawn into the game's 3D scene with the game's camera, depth
//    buffer and fog, before the game draws its weapon and HUD. They follow
//    smooth mouse look and frame interpolation like the game's own geometry.
//  * Lines (debug drawing), as thin boxes in the world.
//  * HUD: rectangles, images and text over the finished picture, in the
//    game's 480x272 picture coordinates (x right, y down), drawn at the
//    window's full resolution.
//
// Scripts rebuild the lists every game frame (render_begin_frame clears
// them); between game frames the last lists are drawn again. Emulation
// thread only.

#include "mod_assets.hpp"
#include "mod_math.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace psprecomp { class GuestMemory; }

namespace vcs::mod {

struct DrawVertex {
    float x{}, y{}, z{};
    float u{}, v{};
    std::uint32_t rgba{0xFFFFFFFFu};  // r in the low byte
};

// Runs fn over [0, count) in chunks, split across a small worker pool when
// count is large (defined in mod_anim.cpp). fn must be safe to run
// concurrently on disjoint ranges.
void parallel_for(std::size_t count, const std::function<void(std::size_t, std::size_t)> &fn);

// Textures live until freed (or render_reset). 0 is "no texture".
std::uint32_t render_create_texture(const Image &image);
void render_free_texture(std::uint32_t texture);

void render_begin_frame();
// Where the scene camera is (roughly) this frame. With the game's level
// hidden the view with the most geometry can be the weapon's; a hint picks
// the view whose camera is nearest to it instead. Lasts a few frames.
void render_camera_hint(const Vec3 &position);
// A triangle list in model space, placed by `world`.
void render_mesh(const DrawVertex *vertices, std::size_t vertex_count, const std::uint32_t *indices,
                 std::size_t index_count, const Mat4 &world, std::uint32_t texture, bool blend);
void render_line(const Vec3 &a, const Vec3 &b, std::uint32_t rgba, float width);
// A camera-facing square (particles, fire): size in world units, turned by
// rotation (radians) on screen, showing [u0,v0]-[u1,v1] of the texture.
// additive: adds light (fire, sparks) instead of covering what is behind.
void render_sprite(const Vec3 &centre, float size, std::uint32_t texture, std::uint32_t rgba, float rotation,
                   float u0, float v0, float u1, float v1, bool additive);

// Static meshes (levels): uploaded to the GPU once, then drawn each frame
// by id with no per-frame copying. Live until freed (or render_reset).
std::uint32_t render_create_static(const DrawVertex *vertices, std::size_t vertex_count, const std::uint32_t *indices,
                                   std::size_t index_count);
void render_free_static(std::uint32_t id);
// sky: drawn behind everything else of the frame (before the other meshes,
// without writing depth), e.g. a dome around the camera.
void render_static(std::uint32_t id, const Mat4 &world, std::uint32_t texture, bool blend, bool sky = false);

// Skinned meshes on the GPU: the bind-pose vertices go up once; each draw
// sends only the joint matrices, and a compute shader poses and lights the
// vertices into this frame's vertex list. Crowds cost the GPU, not the CPU.
struct SkinVertex {
    float x{}, y{}, z{};
    float nx{}, ny{}, nz{};
    float u{}, v{};
    std::uint32_t joints01{0u}, joints23{0u};  // joint indices, 16 bits each (low half first)
    float weights[4]{};
};
static_assert(sizeof(SkinVertex) == 56u);
struct SkinShading {
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool lit{true};
    Vec3 light{0.0f, 1.0f, 0.0f};  // normalized, world space
    float ambient{0.55f};
};
// False when the renderer can't skin (no compute support, or
// PSPRECOMP_GPU_SKIN=0): callers skin on the CPU instead.
bool render_gpu_skinning();
std::uint32_t render_create_skin_mesh(const SkinVertex *vertices, std::size_t vertex_count,
                                      const std::uint32_t *indices, std::size_t index_count);
void render_free_skin_mesh(std::uint32_t id);
// joints: model-space skinning matrices (joint global * inverse bind), then
// one more, `fallback`, for vertices with no weights (and for every vertex
// when joint_count is 0: a rigid mesh). The result is in model space, placed
// by `world` like render_mesh.
void render_skinned(std::uint32_t mesh, const Mat4 *joints, std::size_t joint_count, const Mat4 &fallback,
                    const Mat4 &world, const SkinShading &shading, std::uint32_t texture, bool blend);

// Dragon Age style terrain: a palette atlas of tiling textures, two columns
// by four rows, blended per pixel by two weight masks over the mesh UV
// (mask_a rgba weighs column 0 rows 0..3, mask_b column 1). Opaque; the
// vertex colour lights it.
struct TerrainMaterial {
    std::uint32_t palette{0}, mask_a{0}, mask_b{0};  // textures
    float repeat[8]{};                                // tile row * 2 + column: repeats over UV 0..1
    float inset_u{}, inset_v{}, inner_u{}, inner_v{}; // the tiling part of a cell, atlas units
    float cell_u{0.5f}, cell_v{0.25f};                // a cell of the atlas
};
std::uint32_t render_create_terrain(const TerrainMaterial &material);
void render_free_terrain(std::uint32_t id);
void render_terrain(std::uint32_t mesh, const Mat4 &world, std::uint32_t terrain);

void hud_rect(float x, float y, float w, float h, std::uint32_t rgba);
void hud_image(std::uint32_t texture, float x, float y, float w, float h, std::uint32_t rgba,
               float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f);
// align: 0 left, 1 centre, 2 right. size: height of a line in picture units.
// font: 0 the built-in one; 1.. fonts set with hud_set_font (1 = the game's
// menu face, 2 its big face, 3 its 8 px face; see mod_game_font.cpp). A font
// not set (yet) falls back to 0.
void hud_text(float x, float y, const std::string &text, float size, std::uint32_t rgba, int align = 0,
              int font = 0);
float hud_text_width(const std::string &text, float size, int font = 0);

// A bitmap font: glyphs for ASCII 32..126 (index c - 32) in one texture.
struct HudFontGlyph {
    bool present{false};
    float u0{0.0f}, v0{0.0f}, u1{0.0f}, v1{0.0f};
    float advance{0.0f};  // in source pixels
};
struct HudFont {
    std::uint32_t texture{0u};
    float cell_w{16.0f}, cell_h{16.0f};  // source pixels; the quad is the whole cell
    float space{7.0f};
    std::array<HudFontGlyph, 96> glyphs{};
};
constexpr int kHudFontSlots = 4;
void hud_set_font(int slot, const HudFont &font);
bool hud_has_font(int slot);

// The game's own font into HUD fonts 1..3, once the game has loaded it
// (mod_game_font.cpp). Cheap to call every frame; false until then.
bool game_font_ready(const psprecomp::GuestMemory &memory);
void game_font_forget();  // after render_reset freed its texture

// The game's scene camera as of the last drawn frame (valid once a 3D
// scene has been drawn). Follows smooth mouse look.
struct CameraInfo {
    bool valid{false};
    Mat4 view_from_world;
    Mat4 clip_from_world;
    Vec3 position, forward, right, up;
    float near_distance{0.0f}, far_distance{0.0f};  // view distances of the depth range as drawn (0 = unknown)
};
CameraInfo render_camera();
// Mod geometry is drawn out to this view distance (game units) instead of the
// game's own far plane; 0 = the game's. Only for scenes that are all mod
// geometry (the game's world hidden): depth no longer matches the game's.
void render_set_far(float distance);
// A world point in the game's 480x272 picture coordinates; false when it is
// behind the camera.
bool render_to_screen(const Vec3 &point, float &x, float &y);

// Every list emptied and every texture freed (Lua reset).
void render_reset();
// Counts for diagnostics: meshes, triangles, HUD quads drawn last frame.
std::string render_stats();

inline std::uint32_t pack_rgba(float r, float g, float b, float a) {
    const auto c = [](float v) {
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        return static_cast<std::uint32_t>(v * 255.0f + 0.5f);
    };
    return c(r) | (c(g) << 8u) | (c(b) << 16u) | (c(a) << 24u);
}

} // namespace vcs::mod
