#pragma once
// Models in the game world for mods: a loaded model (its textures on the
// GPU) and instances of it that play animations with cross-fades, are
// skinned (on the GPU where the renderer can, else on the CPU) and drawn
// through mod_render. Emulation thread only.

#include "mod_assets.hpp"
#include "mod_math.hpp"
#include "mod_render.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vcs::mod {

struct ModelAsset {
    Model model;
    std::vector<std::uint32_t> textures;  // per Model::images entry (0 = failed)
    std::string path;
    // Set when the textures are another asset's (share_model_asset): that
    // asset owns them and is kept alive.
    std::shared_ptr<const ModelAsset> texture_owner;
    // A primitive's bind pose on the GPU (render_create_skin_mesh), made on
    // first use; 0 if it could not be.
    std::uint32_t gpu_mesh(int mesh, int primitive);
    std::map<std::uint64_t, std::uint32_t> gpu_meshes;
    ~ModelAsset();
};

std::shared_ptr<ModelAsset> load_model_asset(const std::filesystem::path &path);
// Uploads the textures of a model loaded some other way (e.g. mod_dao).
std::shared_ptr<ModelAsset> make_model_asset(Model model, std::string path);
// A changed copy of an asset's model (more animations, say) drawn with the
// original's textures.
std::shared_ptr<ModelAsset> share_model_asset(const std::shared_ptr<ModelAsset> &original, Model model, std::string path);

// Where model drawing spent its time since the last call (and resets):
// for profiling crowds.
std::string model_draw_stats();

struct DrawOptions {
    float tint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool lit{true};
    // Direction the light comes from (world space, normalized on use).
    Vec3 light{0.3f, 1.0f, 0.25f};
    float ambient{0.55f};
};

class ModelInstance {
public:
    explicit ModelInstance(std::shared_ptr<ModelAsset> asset);

    const ModelAsset &asset() const { return *asset_; }
    int find_animation(const std::string &name) const;
    int find_node(const std::string &name) const;

    // Starts an animation (-1 = bind pose), fading from the current pose.
    void play(int animation, bool loop, float fade_seconds, float speed);
    void update(float seconds);
    void set_time(float seconds);
    void set_speed(float speed) { speed_ = speed; }
    int animation() const { return current_.animation; }
    float time() const { return current_.time; }
    float duration() const;
    bool finished() const;

    // Draws the model with `world` placing it; remembers `world` for
    // node_world().
    void draw(const Mat4 &world, const DrawOptions &options);
    // A node's matrix in the world as of the last draw (or with `world` if
    // never drawn).
    Mat4 node_world(int node) const;

private:
    struct Track {
        int animation{-1};
        float time{0.0f};
        bool loop{true};
    };
    void evaluate();  // fills globals_ from the tracks
    void sample(const Track &track, std::vector<Vec3> &t, std::vector<Quat> &r, std::vector<Vec3> &s) const;

    std::shared_ptr<ModelAsset> asset_;
    Track current_;
    Track previous_;
    float fade_{0.0f};       // 0..1 progress of the cross-fade
    float fade_rate_{0.0f};  // per second, 0 = no fade
    float speed_{1.0f};
    bool dirty_{true};
    Mat4 last_world_;
    std::vector<Mat4> globals_;
    std::vector<int> order_;  // parents before children
    // Scratch, kept to avoid reallocating every frame.
    std::vector<Vec3> t_, s_, t2_, s2_;
    std::vector<Quat> r_, r2_;
    // The last drawn vertices per primitive (skinned and lit): reused while
    // the pose, the placement and the options stay the same (a corpse, a
    // held pose, a sword in a still hand).
    std::vector<std::vector<DrawVertex>> cache_;
    std::array<float, 16> cache_world_{};
    DrawOptions cache_options_;
    bool cache_valid_{false};
    // Bounding sphere of the bind pose in model space (radius < 0: not yet
    // measured), for skipping models outside the view.
    Vec3 bound_centre_;
    float bound_radius_{-1.0f};
    void measure_bounds();
    void draw_gpu(const Mat4 &world, const DrawOptions &options);
};

} // namespace vcs::mod
