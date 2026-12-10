#pragma once
// Importers for Dragon Age: Origins content, read straight from the user's own
// install (nothing is copied or shipped): ERF/RIM archives, GFF 4.0 files, MMH
// model hierarchies, MSH meshes, MAO materials, DDS textures and ANI
// animations. The result is an ordinary mod::Model, so DAO models draw and
// animate through the same code as glTF ones.
//
// Formats are documented in re/dao_formats.md.

#include "mod_assets.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace vcs::mod::dao {

// The install folder (the one holding packages/). Empty = not found. Set
// from PSPRECOMP_DAO_DIR, else the usual Steam folders are tried.
std::filesystem::path root();
void set_root(const std::filesystem::path &path);  // re-indexes on next use

// Number of resources in the archive index (builds it on first use).
std::size_t resource_count();
// Resource names (lowercase) matching a glob with * and ?, sorted.
std::vector<std::string> find(const std::string &pattern, std::size_t limit = 200);
// A resource's bytes: first a loose file in `folders` (in order), then the
// archives. Throws std::runtime_error when it is nowhere.
std::vector<std::uint8_t> read(const std::string &name, const std::vector<std::filesystem::path> &folders = {});

// Sounds from DAO's FMOD banks (.fsb, found anywhere under the install by
// file name): the samples' names, and one sample decoded (IMA ADPCM, MP3 via
// the Windows codec, PCM). The sample name may leave off ".wav"/".p.wav".
std::vector<std::string> sound_bank_list(const std::string &bank);
Sound load_bank_sound(const std::string &bank, const std::string &sample);

// DDS (DXT1/3/5, BC4/BC5, 8/16/24/32-bit uncompressed); top mip level.
Image decode_dds(const std::uint8_t *data, std::size_t size);

struct LoadOptions {
    // Further .mmh pieces (head, eyes, hair...) sharing the main skeleton.
    std::vector<std::string> parts;
    // .ani names or globs ("c_dsogre.*"); names without .ani are fine too.
    std::vector<std::string> animations;
    // Loose files here are used before the archives.
    std::vector<std::filesystem::path> folders;
    // Hair (HairAlpha.mat) is a packed grey texture the game tints with the
    // character's hair colour; this is that colour (0..1).
    float hair_color[3]{0.36f, 0.25f, 0.16f};
};

// `mmh` is a resource name or file path ("cn_bdy_ogra_0.mmh"). The model
// is turned from DAO's Z-up (front +Y) into the game's Y-up, front +Z.
Model load_model(const std::string &mmh, const LoadOptions &options);

// Adds an archive (or every archive in a folder) to the index.
void mount(const std::filesystem::path &path);

// A level ("lak403d", a folder in packages/core/env): every placed model of
// every room, baked into level space and merged by texture, plus the static
// collision from <level>.opf. Level space is DAO's: Z up, metres.
struct LevelPiece {
    std::vector<ModelVertex> vertices;  // level space
    std::vector<std::uint32_t> indices;
    int image{-1};  // into Level::images (for terrain: the baked low-detail map)
    bool blend{false};
    int terrain{-1};  // into Level::terrains
};

// A terrain.mat material: a palette atlas of tiling textures (2 columns x 4
// rows) blended by two weight masks over the sector's UV.
struct LevelTerrain {
    int palette{-1}, mask_a{-1}, mask_b{-1};  // into Level::images
    float repeat[8]{};                        // tile row * 2 + column
    float inset_u{}, inset_v{}, inner_u{}, inner_v{};
    float cell_u{0.5f}, cell_v{0.25f};
};

// An area's lighting and sky, from <level>.arl (level space: Z up).
struct Atmosphere {
    bool found{false};
    std::string skybox;                       // e.g. "sb_day"
    Vec3 to_sun{-0.35f, 0.45f, 0.82f};        // unit, towards the sun
    Vec3 sun_color{1.0f, 1.0f, 1.0f};
    Vec3 ambient{0.5f, 0.5f, 0.5f};           // area ambient light
    Vec3 sky_light{0.6f, 0.77f, 0.81f};       // light from the sky dome
    float cloud_cover{0.3f};                  // 0..1
    float cloud_sharpness{0.12f};
    float wind_degrees{0.0f};
    Vec3 cloud_shade{0.15f, 0.26f, 0.3f};     // the shadowed side of clouds
};

struct Level {
    std::string name;
    std::vector<LevelPiece> pieces;
    std::vector<Image> images;
    std::vector<LevelTerrain> terrains;
    std::vector<Vec3> collision;  // triangle list, level space
    Vec3 min{1e30f, 1e30f, 1e30f}, max{-1e30f, -1e30f, -1e30f};  // drawn geometry
    std::size_t instances{0};
    Atmosphere atmosphere;
    std::vector<std::string> warnings;
};

struct LevelOptions {
    bool water{false};
    bool vistas{true};  // distant mountains (vst_*)
    bool collision{true};
};

Level load_level(const std::string &name, const LevelOptions &options);

} // namespace vcs::mod::dao
