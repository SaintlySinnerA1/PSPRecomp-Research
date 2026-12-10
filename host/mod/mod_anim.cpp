#include "mod_anim.hpp"

#include "mod_render.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace vcs::mod {

namespace {

struct DrawStats {
    double skin{0.0}, submit{0.0}, pose{0.0};
    std::size_t models{0u}, culled{0u}, reused{0u}, primitives{0u}, vertices{0u}, parallel{0u};
} g_stats;

double seconds_now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Skinning a crowd is the CPU cost of mod models: large vertex loops are
// split over a few worker threads (and the calling thread). The pool lives
// for the whole process; its threads are detached and never torn down.
class SkinPool {
public:
    static SkinPool &get() {
        static SkinPool *pool = new SkinPool();
        return *pool;
    }

    void run(std::size_t count, std::size_t chunk, const std::function<void(std::size_t, std::size_t)> &fn) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            job_ = &fn;
            count_ = count;
            chunk_ = chunk;
            next_.store(0u);
            busy_atomic_.store(static_cast<int>(workers_));
            generation_.fetch_add(1u, std::memory_order_release);
        }
        if (sleepers_.load() > 0) wake_.notify_all();
        work();
        // The workers finish within microseconds of this thread: spin.
        while (busy_atomic_.load(std::memory_order_acquire) != 0) std::this_thread::yield();
        std::lock_guard<std::mutex> lock(mutex_);
        job_ = nullptr;
    }

    std::size_t workers() const { return workers_; }

private:
    SkinPool() {
        const unsigned cores = std::thread::hardware_concurrency();
        // Leave room for the game, the renderer and the audio threads.
        workers_ = cores > 6u ? std::min<std::size_t>(cores - 4u, 6u) : (cores > 2u ? 1u : 0u);
        // PSPRECOMP_SKIN_THREADS overrides the worker count (0 = all on the
        // calling thread).
        if (const char *env = std::getenv("PSPRECOMP_SKIN_THREADS"); env != nullptr && *env != 0)
            workers_ = static_cast<std::size_t>(std::clamp(std::atoi(env), 0, 32));
        for (std::size_t i = 0; i < workers_; ++i) std::thread([this] { loop(); }).detach();
    }

    void work() {
        for (;;) {
            const std::size_t first = next_.fetch_add(chunk_);
            if (first >= count_) return;
            (*job_)(first, std::min(count_, first + chunk_));
        }
    }

    // Spin a while for the next job (a crowd draws model after model), then
    // sleep until woken.
    void loop() {
        std::uint64_t seen = 0u;
        for (;;) {
            const auto spin_until = std::chrono::steady_clock::now() + std::chrono::microseconds(300);
            while (generation_.load(std::memory_order_acquire) == seen &&
                   std::chrono::steady_clock::now() < spin_until)
                std::this_thread::yield();
            if (generation_.load(std::memory_order_acquire) == seen) {
                std::unique_lock<std::mutex> lock(mutex_);
                ++sleepers_;
                wake_.wait(lock, [&] { return generation_.load() != seen; });
                --sleepers_;
            }
            seen = generation_.load(std::memory_order_acquire);
            work();
            busy_atomic_.fetch_sub(1, std::memory_order_acq_rel);
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    const std::function<void(std::size_t, std::size_t)> *job_{nullptr};
    std::size_t count_{0u}, chunk_{1u};
    std::atomic<std::size_t> next_{0u};
    std::atomic<int> busy_atomic_{0};
    std::atomic<int> sleepers_{0};
    std::atomic<std::uint64_t> generation_{0u};
    std::size_t workers_{0u};
};

} // namespace

void parallel_for(std::size_t count, const std::function<void(std::size_t, std::size_t)> &fn) {
    constexpr std::size_t chunk = 512u;
    SkinPool &pool = SkinPool::get();
    if (count < 2u * chunk || pool.workers() == 0u) {
        fn(0u, count);
        return;
    }
    ++g_stats.parallel;
    pool.run(count, chunk, fn);
}

std::string model_draw_stats() {
    char text[256];
    std::snprintf(text, sizeof text,
                  "%zu models (%zu culled, %zu reused), %zu primitives, %zu vertices skinned (%zu split), "
                  "pose %.2f ms, skin %.2f ms, submit %.2f ms",
                  g_stats.models, g_stats.culled, g_stats.reused, g_stats.primitives, g_stats.vertices, g_stats.parallel,
                  g_stats.pose * 1000.0, g_stats.skin * 1000.0, g_stats.submit * 1000.0);
    g_stats = {};
    return text;
}

std::uint32_t ModelAsset::gpu_mesh(int mesh, int primitive) {
    const std::uint64_t key = (static_cast<std::uint64_t>(mesh) << 32u) | static_cast<std::uint32_t>(primitive);
    if (const auto found = gpu_meshes.find(key); found != gpu_meshes.end()) return found->second;
    std::uint32_t id = 0u;
    if (mesh >= 0 && static_cast<std::size_t>(mesh) < model.meshes.size() && primitive >= 0 &&
        static_cast<std::size_t>(primitive) < model.meshes[mesh].size()) {
        const ModelPrimitive &p = model.meshes[mesh][primitive];
        std::vector<SkinVertex> vertices(p.vertices.size());
        for (std::size_t i = 0; i < p.vertices.size(); ++i) {
            const ModelVertex &v = p.vertices[i];
            SkinVertex &o = vertices[i];
            o.x = v.position.x;
            o.y = v.position.y;
            o.z = v.position.z;
            o.nx = v.normal.x;
            o.ny = v.normal.y;
            o.nz = v.normal.z;
            o.u = v.u;
            o.v = v.v;
            o.joints01 = v.joints[0] | (static_cast<std::uint32_t>(v.joints[1]) << 16u);
            o.joints23 = v.joints[2] | (static_cast<std::uint32_t>(v.joints[3]) << 16u);
            for (int k = 0; k < 4; ++k) o.weights[k] = p.skinned ? v.weights[k] : 0.0f;
        }
        id = render_create_skin_mesh(vertices.data(), vertices.size(), p.indices.data(), p.indices.size());
    }
    gpu_meshes.emplace(key, id);
    return id;
}

ModelAsset::~ModelAsset() {
    for (const auto &[key, id] : gpu_meshes)
        if (id != 0u) render_free_skin_mesh(id);
    if (texture_owner) return;  // the owner frees them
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

std::shared_ptr<ModelAsset> share_model_asset(const std::shared_ptr<ModelAsset> &original, Model model, std::string path) {
    auto asset = std::make_shared<ModelAsset>();
    asset->model = std::move(model);
    asset->path = std::move(path);
    asset->textures = original->textures;
    asset->texture_owner = original;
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
    const float before = current_.time;
    advance(current_);
    if (fade_ < 1.0f) {
        advance(previous_);
        fade_ = std::min(1.0f, fade_ + seconds * fade_rate_);
        dirty_ = true;
    }
    // A finished one-shot (or a paused track) keeps its pose: no new
    // evaluation, and draw() can reuse the last skinned vertices.
    if (current_.time != before) dirty_ = true;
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
    cache_valid_ = false;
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

void ModelInstance::measure_bounds() {
    const Model &model = asset_->model;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        const ModelNode &node = model.nodes[n];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= model.meshes.size()) continue;
        for (const ModelPrimitive &primitive : model.meshes[node.mesh])
            for (const ModelVertex &v : primitive.vertices) {
                const Vec3 p = primitive.skinned && node.skin >= 0 ? v.position : transform_point(globals_[n], v.position);
                lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
            }
    }
    if (lo.x > hi.x) {
        bound_radius_ = 0.0f;
        return;
    }
    bound_centre_ = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float dx = hi.x - lo.x, dy = hi.y - lo.y, dz = hi.z - lo.z;
    // Animation moves limbs (and wings) past the bind pose: generous margin.
    bound_radius_ = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) * 1.6f;
}

void ModelInstance::draw(const Mat4 &world, const DrawOptions &options) {
    const double start = seconds_now();
    evaluate();
    g_stats.pose += seconds_now() - start;
    ++g_stats.models;
    last_world_ = world;
    const Model &model = asset_->model;
    if (bound_radius_ < 0.0f) measure_bounds();
    if (bound_radius_ <= 0.0f) return;
    // Outside the view: nothing to skin or draw. The sphere is tested against
    // the side planes of the camera (and behind it) in world space.
    const CameraInfo camera = render_camera();
    if (camera.valid) {
        const Vec3 c = transform_point(world, bound_centre_);
        float scale = 0.0f;
        for (int k = 0; k < 3; ++k)
            scale = std::max(scale, std::sqrt(world(0, k) * world(0, k) + world(1, k) * world(1, k) + world(2, k) * world(2, k)));
        // Root motion can carry the whole pose away from the bind pose (a
        // take-off): grow the sphere to every joint as posed.
        float reach = bound_radius_;
        for (const Mat4 &g : globals_) {
            const float jx = g(0, 3) - bound_centre_.x, jy = g(1, 3) - bound_centre_.y, jz = g(2, 3) - bound_centre_.z;
            reach = std::max(reach, std::sqrt(jx * jx + jy * jy + jz * jz) + bound_radius_ * 0.4f);
        }
        const float r = reach * scale;
        const Mat4 &p = camera.clip_from_world;
        const auto outside = [&](int row, float sign) {
            const float a = p(3, 0) + sign * p(row, 0), b = p(3, 1) + sign * p(row, 1), cc = p(3, 2) + sign * p(row, 2),
                        d = p(3, 3) + sign * p(row, 3);
            const float length = std::sqrt(a * a + b * b + cc * cc);
            return length > 0.0f && (a * c.x + b * c.y + cc * c.z + d) / length < -r;
        };
        const Vec3 to{c.x - camera.position.x, c.y - camera.position.y, c.z - camera.position.z};
        if (outside(0, 1.0f) || outside(0, -1.0f) || outside(1, 1.0f) || outside(1, -1.0f) ||
            to.x * camera.forward.x + to.y * camera.forward.y + to.z * camera.forward.z < -r) {
            ++g_stats.culled;
            return;
        }
    }
    if (render_gpu_skinning()) {
        draw_gpu(world, options);
        return;
    }
    // The cached vertices are in model space: only the rotation and scale of
    // the placement (the lighting) matter, not where it stands.
    const auto same_basis = [&] {
        for (int i : {0, 1, 2, 4, 5, 6, 8, 9, 10})
            if (cache_world_[i] != world.m[i]) return false;
        return true;
    };
    const bool reuse = cache_valid_ && same_basis() && cache_options_.lit == options.lit &&
        cache_options_.ambient == options.ambient && cache_options_.light.x == options.light.x &&
        cache_options_.light.y == options.light.y && cache_options_.light.z == options.light.z &&
        std::equal(std::begin(options.tint), std::end(options.tint), std::begin(cache_options_.tint));
    if (reuse) ++g_stats.reused;
    if (!reuse) {
        cache_world_ = world.m;
        cache_options_ = options;
    }
    std::size_t slot = 0u;
    Vec3 light = options.light;
    {
        const float length = std::sqrt(light.x * light.x + light.y * light.y + light.z * light.z);
        light = length > 0.0f ? Vec3{light.x / length, light.y / length, light.z / length} : Vec3{0.0f, 1.0f, 0.0f};
    }
    static std::vector<Mat4> joints;
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        const ModelNode &node = model.nodes[n];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= model.meshes.size()) continue;
        const ModelSkin *skin = node.skin >= 0 && static_cast<std::size_t>(node.skin) < model.skins.size()
            ? &model.skins[node.skin] : nullptr;
        if (skin != nullptr && !reuse) {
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
            if (slot >= cache_.size()) cache_.resize(slot + 1u);
            std::vector<DrawVertex> &vertices = cache_[slot++];
            ++g_stats.primitives;
            if (reuse && vertices.size() == primitive.vertices.size()) {
                const double t = seconds_now();
                render_mesh(vertices.data(), vertices.size(), primitive.indices.data(), primitive.indices.size(), world,
                            texture, blend);
                g_stats.submit += seconds_now() - t;
                continue;
            }
            const double skin_start = seconds_now();
            g_stats.vertices += primitive.vertices.size();
            vertices.resize(primitive.vertices.size());
            const bool skinned = skin != nullptr && primitive.skinned && !joints.empty();
            parallel_for(primitive.vertices.size(), [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                const ModelVertex &v = primitive.vertices[i];
                Vec3 p, nrm;
                if (skinned) {
                    // Blend the joint matrices first (3x4, column-major),
                    // then transform once.
                    float b[12] = {};
                    float total = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        const float w = v.weights[k];
                        if (w <= 0.0f || v.joints[k] >= joints.size()) continue;
                        const auto &jm = joints[v.joints[k]].m;
                        for (int col = 0; col < 4; ++col)
                            for (int row = 0; row < 3; ++row) b[col * 3 + row] += jm[col * 4 + row] * w;
                        total += w;
                    }
                    if (total <= 0.0f) {
                        p = transform_point(node_matrix, v.position);
                        nrm = transform_vector(node_matrix, v.normal);
                    } else {
                        if (std::abs(total - 1.0f) > 0.01f) {
                            const float inv = 1.0f / total;
                            for (float &f : b) f *= inv;
                        }
                        const Vec3 &q = v.position, &n = v.normal;
                        p = {b[0] * q.x + b[3] * q.y + b[6] * q.z + b[9], b[1] * q.x + b[4] * q.y + b[7] * q.z + b[10],
                             b[2] * q.x + b[5] * q.y + b[8] * q.z + b[11]};
                        nrm = {b[0] * n.x + b[3] * n.y + b[6] * n.z, b[1] * n.x + b[4] * n.y + b[7] * n.z,
                               b[2] * n.x + b[5] * n.y + b[8] * n.z};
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
            });
            const double t = seconds_now();
            g_stats.skin += t - skin_start;
            render_mesh(vertices.data(), vertices.size(), primitive.indices.data(), primitive.indices.size(), world,
                        texture, blend);
            g_stats.submit += seconds_now() - t;
        }
    }
    cache_valid_ = true;
}

void ModelInstance::draw_gpu(const Mat4 &world, const DrawOptions &options) {
    const double start = seconds_now();
    const Model &model = asset_->model;
    SkinShading shading;
    shading.lit = options.lit;
    shading.ambient = options.ambient;
    {
        const Vec3 &l = options.light;
        const float length = std::sqrt(l.x * l.x + l.y * l.y + l.z * l.z);
        shading.light = length > 0.0f ? Vec3{l.x / length, l.y / length, l.z / length} : Vec3{0.0f, 1.0f, 0.0f};
    }
    static std::vector<Mat4> joints;
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        const ModelNode &node = model.nodes[n];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= model.meshes.size()) continue;
        const ModelSkin *skin = node.skin >= 0 && static_cast<std::size_t>(node.skin) < model.skins.size()
            ? &model.skins[node.skin] : nullptr;
        joints.clear();
        if (skin != nullptr) {
            joints.resize(skin->joints.size());
            for (std::size_t j = 0; j < skin->joints.size(); ++j) {
                const int joint = skin->joints[j];
                const Mat4 global = joint >= 0 && static_cast<std::size_t>(joint) < globals_.size() ? globals_[joint] : Mat4{};
                joints[j] = j < skin->inverse_bind.size() ? global * skin->inverse_bind[j] : global;
            }
        }
        const auto &primitives = model.meshes[node.mesh];
        for (std::size_t p = 0; p < primitives.size(); ++p) {
            const ModelPrimitive &primitive = primitives[p];
            if (primitive.vertices.empty() || primitive.indices.empty()) continue;
            const ModelMaterial *material = primitive.material >= 0 &&
                    static_cast<std::size_t>(primitive.material) < model.materials.size()
                ? &model.materials[primitive.material] : nullptr;
            for (int c = 0; c < 4; ++c) shading.color[c] = options.tint[c];
            std::uint32_t texture = 0u;
            bool blend = options.tint[3] < 0.999f;
            if (material != nullptr) {
                for (int c = 0; c < 4; ++c) shading.color[c] *= material->color[c];
                if (material->image >= 0 && static_cast<std::size_t>(material->image) < asset_->textures.size())
                    texture = asset_->textures[material->image];
                blend = blend || material->blend;
            }
            const std::uint32_t mesh = asset_->gpu_mesh(node.mesh, static_cast<int>(p));
            if (mesh == 0u) continue;
            const bool skinned = skin != nullptr && primitive.skinned && !joints.empty();
            render_skinned(mesh, skinned ? joints.data() : nullptr, skinned ? joints.size() : 0u, globals_[n], world,
                           shading, texture, blend);
            ++g_stats.primitives;
            g_stats.vertices += primitive.vertices.size();
        }
    }
    g_stats.submit += seconds_now() - start;
}

} // namespace vcs::mod
