#pragma once
// File loaders for mod content, written here so the port needs no extra
// libraries: images (PNG, TGA, BMP), sounds (WAV) and models (glTF 2.0 as
// .gltf or .glb, with skins and animations; Wavefront .obj). Every loader
// throws std::runtime_error with a readable message on a file it cannot use.
//
// Not supported (yet): JPEG images, OGG/MP3 sound, interlaced PNG, glTF
// sparse accessors and morph targets, cubic-spline keys are sampled linearly.

#include "mod_math.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace vcs::mod {

struct Image {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> rgba;  // width * height * 4, top row first
};

struct Sound {
    int rate{44100};
    int channels{2};
    std::vector<float> samples;  // interleaved, -1..1
};

struct ModelVertex {
    Vec3 position;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float u{0.0f}, v{0.0f};
    std::uint16_t joints[4]{0, 0, 0, 0};
    float weights[4]{0.0f, 0.0f, 0.0f, 0.0f};
};

struct ModelPrimitive {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;  // triangle list
    int material{-1};
    bool skinned{false};
};

struct ModelMaterial {
    std::string name;
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    int image{-1};  // index into Model::images, -1 = none
    bool blend{false};
    bool double_sided{false};
};

struct ModelNode {
    std::string name;
    int parent{-1};
    std::vector<int> children;
    Vec3 translation;
    Quat rotation;
    Vec3 scale{1.0f, 1.0f, 1.0f};
    int mesh{-1};
    int skin{-1};
};

struct ModelSkin {
    std::vector<int> joints;  // node indices
    std::vector<Mat4> inverse_bind;
};

struct AnimationChannel {
    enum class Path { translation, rotation, scale };
    int node{-1};
    Path path{Path::translation};
    bool step{false};
    std::vector<float> times;
    std::vector<float> values;  // 3 or 4 floats per key
};

struct ModelAnimation {
    std::string name;
    float duration{0.0f};
    std::vector<AnimationChannel> channels;
};

struct Model {
    std::vector<std::vector<ModelPrimitive>> meshes;  // per glTF mesh
    std::vector<ModelMaterial> materials;
    std::vector<Image> images;
    std::vector<ModelNode> nodes;
    std::vector<ModelSkin> skins;
    std::vector<ModelAnimation> animations;
    std::vector<int> roots;
    std::vector<std::string> warnings;
};

Image load_image(const std::filesystem::path &path);  // by extension
Image decode_png(const std::uint8_t *data, std::size_t size);
Sound load_sound(const std::filesystem::path &path);
Model load_model(const std::filesystem::path &path);  // .gltf, .glb or .obj

// zlib stream (RFC 1950/1951) to bytes. Used by PNG.
std::vector<std::uint8_t> inflate_zlib(const std::uint8_t *data, std::size_t size);

} // namespace vcs::mod
