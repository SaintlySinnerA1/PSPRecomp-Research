#include "mod_anim.hpp"

#include "mod_render.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace vcs::mod {

ModelAsset::~ModelAsset() {
    for (const std::uint32_t texture : textures)
        if (texture != 0u) render_free_texture(texture);
}

std::shared_ptr<ModelAsset> load_model_asset(const std::filesystem::path &path) {
    return make_model_asset(load_model(path), path.string());
}

std::shared_ptr<ModelAsset> make_model_asset(Model model, std::string path) {
    auto asset = std::make_shared<ModelAsset>();
    asset->model = std::move(model);
    asset->path = std::move(path);
    for (const Image &image : asset->model.images) {
        asset->textures.push_back(render_create_texture(image));
    }
    // The pixels live on in the renderer until uploaded; free the copies.
    for (Image &image : asset->model.images) image.rgba = {};
    return asset;
}

ModelInstance::ModelInstance(std::shared_ptr<ModelAsset> asset) : asset_(std::move(asset)) {
    const Model &model = asset_->model;
    const std::size_t count = model.nodes.size();
    globals_.assign(count, Mat4{});
    std::vector<bool> placed(count, false);
    const std::function<void(int)> visit = [&](int node) {
        if (node < 0 || static_cast<std::size_t>(node) >= count || placed[node]) return;
        placed[node] = true;
        order_.push_back(node);
        for (const int child : model.nodes[node].children) visit(child);
    };
    for (std::size_t i = 0; i < count; ++i)
        if (model.nodes[i].parent < 0) visit(static_cast<int>(i));
    for (std::size_t i = 0; i < count; ++i) visit(static_cast<int>(i));  // cycles / orphans
}

int ModelInstance::find_animation(const std::string &name) const {
    const auto &animations = asset_->model.animations;
    for (std::size_t i = 0; i < animations.size(); ++i)
        if (animations[i].name == name) return static_cast<int>(i);
    return -1;
}

int ModelInstance::find_node(const std::string &name) const {
    const auto &nodes = asset_->model.nodes;
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name) return static_cast<int>(i);
    return -1;
}

void ModelInstance::play(int animation, bool loop, float fade_seconds, float speed) {
    if (animation >= static_cast<int>(asset_->model.animations.size())) animation = -1;
    previous_ = current_;
    current_ = {animation, 0.0f, loop};
    speed_ = speed;
    if (fade_seconds > 0.0f) {
        fade_ = 0.0f;
        fade_rate_ = 1.0f / fade_seconds;
    } else {
        fade_ = 1.0f;
        fade_rate_ = 0.0f;
    }
    dirty_ = true;
}

float ModelInstance::duration() const {
    if (current_.animation < 0) return 0.0f;
    return asset_->model.animations[current_.animation].duration;
}

bool ModelInstance::finished() const {
    return current_.animation < 0 || (!current_.loop && current_.time >= duration());
}

void ModelInstance::update(float seconds) {
    const auto advance = [&](Track &track) {
        if (track.animation < 0) return;
        const float length = asset_->model.animations[track.animation].duration;
        track.time += seconds * speed_;
        if (length <= 0.0f) {
            track.time = 0.0f;
        } else if (track.loop) {
            track.time = std::fmod(track.time, length);
            if (track.time < 0.0f) track.time += length;
        } else {
            track.time = std::clamp(track.time, 0.0f, length);
        }
    };
    advance(current_);
    if (fade_ < 1.0f) {
        advance(previous_);
        fade_ = std::min(1.0f, fade_ + seconds * fade_rate_);
    }
    dirty_ = true;
}

void ModelInstance::set_time(float seconds) {
    current_.time = std::max(0.0f, seconds);
    dirty_ = true;
}

namespace {

// Index of the last key at or before `time`, and the blend to the next.
void find_key(const std::vector<float> &times, float time, std::size_t &index, float &blend) {
    if (times.empty() || time <= times.front()) {
        index = 0u;
        blend = 0.0f;
        return;
    }
    if (time >= times.back()) {
        index = times.size() - 1u;
        blend = 0.0f;
        return;
    }
    const auto upper = std::upper_bound(times.begin(), times.end(), time);
    index = static_cast<std::size_t>(upper - times.begin()) - 1u;
    const float span = times[index + 1u] - times[index];
    blend = span > 0.0f ? (time - times[index]) / span : 0.0f;
}

} // namespace

void ModelInstance::sample(const Track &track, std::vector<Vec3> &t, std::vector<Quat> &r, std::vector<Vec3> &s) const {
    const Model &model = asset_->model;
    const std::size_t count = model.nodes.size();
    t.resize(count);
    r.resize(count);
    s.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        t[i] = model.nodes[i].translation;
        r[i] = model.nodes[i].rotation;
        s[i] = model.nodes[i].scale;
    }
    if (track.animation < 0) return;
    for (const AnimationChannel &channel : model.animations[track.animation].channels) {
        if (channel.node < 0 || static_cast<std::size_t>(channel.node) >= count || channel.times.empty()) continue;
        std::size_t key = 0u;
        float blend = 0.0f;
        find_key(channel.times, track.time, key, blend);
        if (channel.step) blend = 0.0f;
        const std::size_t next = std::min(key + 1u, channel.times.size() - 1u);
        if (channel.path == AnimationChannel::Path::rotation) {
            if (channel.values.size() < (next + 1u) * 4u) continue;
            const float *a = &channel.values[key * 4u];
            const float *b = &channel.values[next * 4u];
            r[channel.node] = nlerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, blend);
        } else {
            if (channel.values.size() < (next + 1u) * 3u) continue;
            const float *a = &channel.values[key * 3u];
            const float *b = &channel.values[next * 3u];
            const Vec3 value{a[0] + (b[0] - a[0]) * blend, a[1] + (b[1] - a[1]) * blend, a[2] + (b[2] - a[2]) * blend};
            if (channel.path == AnimationChannel::Path::translation) t[channel.node] = value;
            else s[channel.node] = value;
        }
    }
}

void ModelInstance::evaluate() {
    if (!dirty_) return;
    dirty_ = false;
    const Model &model = asset_->model;
    sample(current_, t_, r_, s_);
    if (fade_ < 1.0f) {
        sample(previous_, t2_, r2_, s2_);
        const float w = fade_;
        for (std::size_t i = 0; i < t_.size(); ++i) {
            t_[i] = {t2_[i].x + (t_[i].x - t2_[i].x) * w, t2_[i].y + (t_[i].y - t2_[i].y) * w,
                     t2_[i].z + (t_[i].z - t2_[i].z) * w};
            s_[i] = {s2_[i].x + (s_[i].x - s2_[i].x) * w, s2_[i].y + (s_[i].y - s2_[i].y) * w,
                     s2_[i].z + (s_[i].z - s2_[i].z) * w};
            r_[i] = nlerp(r2_[i], r_[i], w);
        }
    }
    for (const int node : order_) {
        const Mat4 local = compose(t_[node], r_[node], s_[node]);
        const int parent = model.nodes[node].parent;
        globals_[node] = parent >= 0 ? globals_[parent] * local : local;
    }
}

Mat4 ModelInstance::node_world(int node) const {
    if (node < 0 || static_cast<std::size_t>(node) >= globals_.size()) return last_world_;
    const_cast<ModelInstance *>(this)->evaluate();
    return last_world_ * globals_[node];
}

void ModelInstance::draw(const Mat4 &world, const DrawOptions &options) {
    evaluate();
    last_world_ = world;
    const Model &model = asset_->model;
    Vec3 light = options.light;
    {
        const float length = std::sqrt(light.x * light.x + light.y * light.y + light.z * light.z);
        light = length > 0.0f ? Vec3{light.x / length, light.y / length, light.z / length} : Vec3{0.0f, 1.0f, 0.0f};
    }
    static std::vector<DrawVertex> vertices;
    static std::vector<Mat4> joints;
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        const ModelNode &node = model.nodes[n];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= model.meshes.size()) continue;
        const ModelSkin *skin = node.skin >= 0 && static_cast<std::size_t>(node.skin) < model.skins.size()
            ? &model.skins[node.skin] : nullptr;
        if (skin != nullptr) {
            joints.resize(skin->joints.size());
            for (std::size_t j = 0; j < skin->joints.size(); ++j) {
                const int joint = skin->joints[j];
                const Mat4 global = joint >= 0 && static_cast<std::size_t>(joint) < globals_.size() ? globals_[joint] : Mat4{};
                joints[j] = j < skin->inverse_bind.size() ? global * skin->inverse_bind[j] : global;
            }
        }
        const Mat4 &node_matrix = globals_[n];
        for (const ModelPrimitive &primitive : model.meshes[node.mesh]) {
            if (primitive.vertices.empty() || primitive.indices.empty()) continue;
            const ModelMaterial *material = primitive.material >= 0 &&
                    static_cast<std::size_t>(primitive.material) < model.materials.size()
                ? &model.materials[primitive.material] : nullptr;
            float color[4] = {options.tint[0], options.tint[1], options.tint[2], options.tint[3]};
            std::uint32_t texture = 0u;
            bool blend = options.tint[3] < 0.999f;
            if (material != nullptr) {
                for (int c = 0; c < 4; ++c) color[c] *= material->color[c];
                if (material->image >= 0 && static_cast<std::size_t>(material->image) < asset_->textures.size())
                    texture = asset_->textures[material->image];
                blend = blend || material->blend;
            }
            vertices.resize(primitive.vertices.size());
            const bool skinned = skin != nullptr && primitive.skinned && !joints.empty();
            for (std::size_t i = 0; i < primitive.vertices.size(); ++i) {
                const ModelVertex &v = primitive.vertices[i];
                Vec3 p, nrm;
                if (skinned) {
                    float total = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        const float w = v.weights[k];
                        if (w <= 0.0f || v.joints[k] >= joints.size()) continue;
                        const Mat4 &m = joints[v.joints[k]];
                        const Vec3 tp = transform_point(m, v.position);
                        const Vec3 tn = transform_vector(m, v.normal);
                        p = {p.x + tp.x * w, p.y + tp.y * w, p.z + tp.z * w};
                        nrm = {nrm.x + tn.x * w, nrm.y + tn.y * w, nrm.z + tn.z * w};
                        total += w;
                    }
                    if (total <= 0.0f) {
                        p = transform_point(node_matrix, v.position);
                        nrm = transform_vector(node_matrix, v.normal);
                    } else if (std::abs(total - 1.0f) > 0.01f) {
                        p = {p.x / total, p.y / total, p.z / total};
                    }
                } else {
                    p = transform_point(node_matrix, v.position);
                    nrm = transform_vector(node_matrix, v.normal);
                }
                float shade = 1.0f;
                if (options.lit) {
                    const Vec3 wn = transform_vector(world, nrm);
                    const float length = std::sqrt(wn.x * wn.x + wn.y * wn.y + wn.z * wn.z);
                    const float d = length > 0.0f ? (wn.x * light.x + wn.y * light.y + wn.z * light.z) / length : 1.0f;
                    shade = options.ambient + (1.0f - options.ambient) * std::max(0.0f, d);
                }
                vertices[i] = DrawVertex{p.x, p.y, p.z, v.u, v.v,
                                         pack_rgba(color[0] * shade, color[1] * shade, color[2] * shade, color[3])};
            }
            render_mesh(vertices.data(), vertices.size(), primitive.indices.data(), primitive.indices.size(), world,
                        texture, blend);
        }
    }
}

} // namespace vcs::mod
