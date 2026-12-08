// Animation retargeting: plays one skeleton's animations on another (for
// example Dragon Age soldiers' on Coded Arms' own soldier model).
//
// Joints are paired by the caller (target -> source). Each paired target
// joint turns, in the world, by the same rotation its source joint turns away
// from the source's rest pose. Two corrections make that work between two
// different skeletons:
//   * the models may face or stand differently: a rotation A, from the up
//     and left directions of each rest pose, carries source rotations over;
//   * the rest poses differ (Coded Arms' arms hang 42 degrees, Dragon Age's
//     are out): each target bone is first turned so it points along its
//     source bone (C), then follows the source's movement.
// Unpaired target joints keep their rest pose relative to their parent. The
// root pair also moves the target's root, scaled by the ratio of hip heights.
// The result is sampled at a fixed rate into ordinary animations.

#include "mod_retarget.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace vcs::mod {
namespace {

Quat mul(const Quat &a, const Quat &b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Quat conj(const Quat &q) { return {-q.x, -q.y, -q.z, q.w}; }
Vec3 rotate(const Quat &q, const Vec3 &v) {
    const Quat p = mul(mul(q, {v.x, v.y, v.z, 0.0f}), conj(q));
    return {p.x, p.y, p.z};
}
Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(const Vec3 &a, const Vec3 &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(const Vec3 &a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(const Vec3 &a) { return std::sqrt(dot(a, a)); }
Vec3 unit(const Vec3 &a) { const float l = length(a); return l > 1e-8f ? scale(a, 1.0f / l) : Vec3{}; }

// The rotation taking direction a onto direction b (both unit).
Quat arc(const Vec3 &a, const Vec3 &b) {
    const float d = dot(a, b);
    if (d < -0.9999f) {
        Vec3 axis = cross({1.0f, 0.0f, 0.0f}, a);
        if (length(axis) < 1e-4f) axis = cross({0.0f, 1.0f, 0.0f}, a);
        axis = unit(axis);
        return {axis.x, axis.y, axis.z, 0.0f};
    }
    const Vec3 c = cross(a, b);
    return normalize({c.x, c.y, c.z, 1.0f + d});
}

Quat from_basis(const Vec3 &x, const Vec3 &y, const Vec3 &z) {  // columns of a rotation matrix
    const float t = x.x + y.y + z.z;
    Quat q;
    if (t > 0.0f) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4.0f};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        q = {s / 4.0f, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        q = {(y.x + x.y) / s, s / 4.0f, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, s / 4.0f, (x.y - y.x) / s};
    }
    return normalize(q);
}

struct Pose {
    std::vector<Vec3> t, s;
    std::vector<Quat> r;
};

Pose rest_pose(const Model &model) {
    Pose p;
    for (const ModelNode &n : model.nodes) {
        p.t.push_back(n.translation);
        p.r.push_back(n.rotation);
        p.s.push_back(n.scale);
    }
    return p;
}

void sample(const ModelAnimation &animation, float time, Pose &pose) {
    for (const AnimationChannel &c : animation.channels) {
        if (c.node < 0 || static_cast<std::size_t>(c.node) >= pose.t.size() || c.times.empty()) continue;
        const std::size_t n = c.times.size();
        std::size_t i = 0;
        while (i + 1 < n && c.times[i + 1] <= time) ++i;
        float f = 0.0f;
        if (!c.step && i + 1 < n && time > c.times[i])
            f = std::clamp((time - c.times[i]) / std::max(1e-6f, c.times[i + 1] - c.times[i]), 0.0f, 1.0f);
        const std::size_t j = std::min(i + 1, n - 1);
        if (c.path == AnimationChannel::Path::rotation) {
            const Quat a{c.values[i * 4], c.values[i * 4 + 1], c.values[i * 4 + 2], c.values[i * 4 + 3]};
            const Quat b{c.values[j * 4], c.values[j * 4 + 1], c.values[j * 4 + 2], c.values[j * 4 + 3]};
            pose.r[static_cast<std::size_t>(c.node)] = nlerp(a, b, f);
        } else {
            const Vec3 a{c.values[i * 3], c.values[i * 3 + 1], c.values[i * 3 + 2]};
            const Vec3 b{c.values[j * 3], c.values[j * 3 + 1], c.values[j * 3 + 2]};
            const Vec3 v = add(a, scale(sub(b, a), f));
            (c.path == AnimationChannel::Path::translation ? pose.t : pose.s)[static_cast<std::size_t>(c.node)] = v;
        }
    }
}

// Parents before children.
std::vector<int> order_of(const Model &model) {
    std::vector<int> order;
    std::function<void(int)> visit = [&](int i) {
        order.push_back(i);
        for (const int c : model.nodes[static_cast<std::size_t>(i)].children) visit(c);
    };
    for (std::size_t i = 0; i < model.nodes.size(); ++i)
        if (model.nodes[i].parent < 0) visit(static_cast<int>(i));
    return order;
}

struct World {
    std::vector<Quat> rotation;
    std::vector<Mat4> matrix;
};

World world_of(const Model &model, const std::vector<int> &order, const Pose &pose) {
    World w;
    w.rotation.resize(model.nodes.size());
    w.matrix.resize(model.nodes.size());
    for (const int i : order) {
        const std::size_t k = static_cast<std::size_t>(i);
        const Mat4 local = compose(pose.t[k], pose.r[k], pose.s[k]);
        const int parent = model.nodes[k].parent;
        if (parent < 0) {
            w.rotation[k] = normalize(pose.r[k]);
            w.matrix[k] = local;
        } else {
            w.rotation[k] = normalize(mul(w.rotation[static_cast<std::size_t>(parent)], pose.r[k]));
            w.matrix[k] = w.matrix[static_cast<std::size_t>(parent)] * local;
        }
    }
    return w;
}

Vec3 position(const World &w, int node) {
    const Mat4 &m = w.matrix[static_cast<std::size_t>(node)];
    return {m(0, 3), m(1, 3), m(2, 3)};
}

int pair_of(const std::vector<RetargetPair> &pairs, int target) {
    for (std::size_t i = 0; i < pairs.size(); ++i)
        if (pairs[i].target == target) return static_cast<int>(i);
    return -1;
}

} // namespace

int retarget_animations(Model &target, const Model &source, const RetargetOptions &options) {
    const std::vector<RetargetPair> &pairs = options.pairs;
    if (pairs.empty()) throw std::runtime_error("retarget: no joints paired");
    const std::vector<int> t_order = order_of(target), s_order = order_of(source);
    const Pose t_rest = rest_pose(target), s_rest = rest_pose(source);
    const World tw = world_of(target, t_order, t_rest), sw = world_of(source, s_order, s_rest);

    // A: source model space -> target model space, from up (root -> up joint)
    // and left (right joint -> left joint) in each rest pose.
    const auto basis = [](const Vec3 &up, const Vec3 &left) {
        const Vec3 u = unit(up);
        const Vec3 l = unit(sub(left, scale(u, dot(left, u))));
        return from_basis(l, u, cross(l, u));
    };
    const auto pos_pair = [&](int pair, bool tgt) {
        const RetargetPair &p = pairs[static_cast<std::size_t>(pair)];
        return tgt ? position(tw, p.target) : position(sw, p.source);
    };
    const int root = options.root >= 0 ? options.root : 0;
    const Quat bt = basis(sub(pos_pair(options.up, true), pos_pair(root, true)),
                          sub(pos_pair(options.left, true), pos_pair(options.right, true)));
    const Quat bs = basis(sub(pos_pair(options.up, false), pos_pair(root, false)),
                          sub(pos_pair(options.left, false), pos_pair(options.right, false)));
    const Quat align = normalize(mul(bt, conj(bs)));

    // C: per paired joint, turn the target bone onto the source bone. A bone
    // is the way to its one paired child (or a clearly longest one); joints
    // without one take their parent's correction.
    std::vector<Quat> correction(pairs.size());
    for (const int node : t_order) {
        const int pi = pair_of(pairs, node);
        if (pi < 0) continue;
        int best = -1;
        float best_len = 0.0f, second = 0.0f;
        for (std::size_t k = 0; k < pairs.size(); ++k) {
            const int parent = target.nodes[static_cast<std::size_t>(pairs[k].target)].parent;
            if (parent != node) continue;
            const float len = length(sub(position(tw, pairs[k].target), position(tw, node)));
            if (len > best_len) { second = best_len; best_len = len; best = static_cast<int>(k); }
            else second = std::max(second, len);
        }
        Quat c{};
        const int parent_pair = pair_of(pairs, target.nodes[static_cast<std::size_t>(node)].parent);
        if (best >= 0 && best_len > 1e-4f && best_len > second * 1.3f) {
            const RetargetPair &child = pairs[static_cast<std::size_t>(best)];
            const RetargetPair &self = pairs[static_cast<std::size_t>(pi)];
            const Vec3 dt = unit(sub(position(tw, child.target), position(tw, self.target)));
            const Vec3 ds = unit(rotate(align, sub(position(sw, child.source), position(sw, self.source))));
            if (length(ds) > 0.5f) c = arc(dt, ds);
        } else if (parent_pair >= 0 && (best < 0 || best_len <= 1e-4f)) {
            c = correction[static_cast<std::size_t>(parent_pair)];
        }
        correction[static_cast<std::size_t>(pi)] = c;
    }

    const RetargetPair &root_pair = pairs[static_cast<std::size_t>(root)];
    const float t_height = length(position(tw, root_pair.target));
    const float s_height = length(position(sw, root_pair.source));
    const float k = s_height > 1e-6f ? t_height / s_height : 1.0f;

    int made = 0;
    const float step = 1.0f / std::max(1.0f, options.fps);
    for (const ModelAnimation &anim : source.animations) {
        if (!options.filter.empty() && anim.name.find(options.filter) == std::string::npos) continue;
        ModelAnimation out;
        out.name = options.prefix + anim.name;
        out.duration = anim.duration;
        const int frames = std::max(2, static_cast<int>(std::ceil(anim.duration / step)) + 1);
        std::vector<AnimationChannel> rot(target.nodes.size());
        AnimationChannel root_t;
        root_t.node = root_pair.target;
        root_t.path = AnimationChannel::Path::translation;
        for (int f = 0; f < frames; ++f) {
            const float time = std::min(anim.duration, static_cast<float>(f) * step);
            Pose sp = s_rest;
            sample(anim, time, sp);
            const World sworld = world_of(source, s_order, sp);
            std::vector<Quat> world(target.nodes.size());
            for (const int node : t_order) {
                const std::size_t n = static_cast<std::size_t>(node);
                const int parent = target.nodes[n].parent;
                const Quat parent_world = parent < 0 ? Quat{} : world[static_cast<std::size_t>(parent)];
                const int pi = pair_of(pairs, node);
                if (pi >= 0) {
                    const std::size_t s = static_cast<std::size_t>(pairs[static_cast<std::size_t>(pi)].source);
                    const Quat delta = mul(mul(align, mul(sworld.rotation[s], conj(sw.rotation[s]))), conj(align));
                    world[n] = normalize(mul(mul(delta, correction[static_cast<std::size_t>(pi)]), tw.rotation[n]));
                } else {
                    world[n] = normalize(mul(parent_world, t_rest.r[n]));
                }
                const Quat local = normalize(mul(conj(parent_world), world[n]));
                AnimationChannel &c = rot[n];
                c.node = node;
                c.path = AnimationChannel::Path::rotation;
                c.times.push_back(time);
                c.values.insert(c.values.end(), {local.x, local.y, local.z, local.w});
            }
            // The root moves as the source's root does, scaled.
            const Vec3 moved = scale(rotate(align, sub(position(sworld, root_pair.source), position(sw, root_pair.source))), k);
            Vec3 p = add(position(tw, root_pair.target), moved);
            if (options.in_place) p = {position(tw, root_pair.target).x, p.y, position(tw, root_pair.target).z};
            const int parent = target.nodes[static_cast<std::size_t>(root_pair.target)].parent;
            if (parent >= 0) {
                // Into the parent's space (its rest pose: parents of the root
                // are not animated here).
                const Mat4 &pm = tw.matrix[static_cast<std::size_t>(parent)];
                const Vec3 d = sub(p, {pm(0, 3), pm(1, 3), pm(2, 3)});
                p = rotate(conj(tw.rotation[static_cast<std::size_t>(parent)]), d);
            }
            root_t.times.push_back(time);
            root_t.values.insert(root_t.values.end(), {p.x, p.y, p.z});
        }
        for (AnimationChannel &c : rot)
            if (c.node >= 0) out.channels.push_back(std::move(c));
        out.channels.push_back(std::move(root_t));
        target.animations.push_back(std::move(out));
        ++made;
    }
    return made;
}

} // namespace vcs::mod
