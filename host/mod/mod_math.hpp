#pragma once
// Small vector / quaternion / 4x4 matrix helpers for mod models and
// animation. Matrices are column-major (m[column * 4 + row]) like glTF, and
// transform column vectors: p' = M * p.

#include <array>
#include <cmath>

namespace vcs::mod {

struct Vec3 {
    float x{0.0f}, y{0.0f}, z{0.0f};
};

struct Quat {
    float x{0.0f}, y{0.0f}, z{0.0f}, w{1.0f};
};

struct Mat4 {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float &operator()(int row, int column) { return m[column * 4 + row]; }
    float operator()(int row, int column) const { return m[column * 4 + row]; }
};

inline Mat4 operator*(const Mat4 &a, const Mat4 &b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a(row, k) * b(k, c);
            r(row, c) = sum;
        }
    return r;
}

inline Vec3 transform_point(const Mat4 &a, const Vec3 &p) {
    return {a(0, 0) * p.x + a(0, 1) * p.y + a(0, 2) * p.z + a(0, 3),
            a(1, 0) * p.x + a(1, 1) * p.y + a(1, 2) * p.z + a(1, 3),
            a(2, 0) * p.x + a(2, 1) * p.y + a(2, 2) * p.z + a(2, 3)};
}

inline Vec3 transform_vector(const Mat4 &a, const Vec3 &v) {
    return {a(0, 0) * v.x + a(0, 1) * v.y + a(0, 2) * v.z,
            a(1, 0) * v.x + a(1, 1) * v.y + a(1, 2) * v.z,
            a(2, 0) * v.x + a(2, 1) * v.y + a(2, 2) * v.z};
}

inline Quat normalize(Quat q) {
    const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (length <= 0.0f) return {};
    return {q.x / length, q.y / length, q.z / length, q.w / length};
}

// Shortest-path normalized lerp; plenty for animation keys a frame apart.
inline Quat nlerp(const Quat &a, Quat b, float t) {
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f) b = {-b.x, -b.y, -b.z, -b.w};
    return normalize({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
}

inline Mat4 compose(const Vec3 &t, const Quat &q, const Vec3 &s) {
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat4 r;
    r(0, 0) = (1 - 2 * (yy + zz)) * s.x;
    r(1, 0) = (2 * (xy + wz)) * s.x;
    r(2, 0) = (2 * (xz - wy)) * s.x;
    r(0, 1) = (2 * (xy - wz)) * s.y;
    r(1, 1) = (1 - 2 * (xx + zz)) * s.y;
    r(2, 1) = (2 * (yz + wx)) * s.y;
    r(0, 2) = (2 * (xz + wy)) * s.z;
    r(1, 2) = (2 * (yz - wx)) * s.z;
    r(2, 2) = (1 - 2 * (xx + yy)) * s.z;
    r(0, 3) = t.x;
    r(1, 3) = t.y;
    r(2, 3) = t.z;
    return r;
}

// Translation, rotation about +Y by `yaw` radians, uniform scale -- how a
// mod places a model in the game world (the game's yaw: 0 faces +Z).
inline Mat4 place(const Vec3 &position, float yaw, float scale) {
    const float half = yaw * 0.5f;
    return compose(position, {0.0f, std::sin(half), 0.0f, std::cos(half)}, {scale, scale, scale});
}

// The same, tilted by pitch radians about the model's own X axis first
// (pitch > 0 lifts its +Z end): an arrow along its flight.
inline Mat4 place(const Vec3 &position, float yaw, float scale, float pitch) {
    const float hy = yaw * 0.5f, hp = -pitch * 0.5f;
    const float cy = std::cos(hy), sy = std::sin(hy), cp = std::cos(hp), sp = std::sin(hp);
    // (0, sy, 0, cy) * (sp, 0, 0, cp)
    return compose(position, {cy * sp, sy * cp, -sy * sp, cy * cp}, {scale, scale, scale});
}

} // namespace vcs::mod
