#include "mhfu_camera_walls.hpp"

#include <algorithm>
#include <cmath>

namespace mhfu {
namespace {
float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void minus(const float a[3], const float b[3], float out[3]) { for (int k = 0; k < 3; ++k) out[k] = a[k] - b[k]; }

// The first root of |w + d t| = r going in, for w outside; 2 for none.
float meets(float dd, float dw, float ww, float r) {
    const float root = dw * dw - dd * (ww - r * r);
    if (dd < 1e-9f || root < 0.0f) return 2.0f;
    const float t = (-dw - std::sqrt(root)) / dd;
    return t >= 0.0f ? t : 2.0f;
}
} // namespace

float wall_sweep(const std::vector<WallTriangle> &walls, const float from[3], const float to[3], float radius) {
    float d[3], best = 1.0f;
    minus(to, from, d);
    const float dd = dot(d, d);
    if (dd < 1e-6f) return 1.0f;
    for (const WallTriangle &wall : walls) {
        float w[3];
        minus(from, wall.corner[0], w);
        const float away = dot(w, wall.normal), into = dot(d, wall.normal);
        if (away < 0.0f || into >= 0.0f) continue;
        const float t = (radius - away) / into;   // the plane; behind him: he is nearer to it than the radius
        if (t < 0.0f || t >= best) continue;
        float at[3];
        for (int k = 0; k < 3; ++k) at[k] = from[k] + d[k] * t - wall.normal[k] * radius;
        int inside = 0;
        float hit = 2.0f;
        for (int e = 0; e < 3; ++e) {
            const float *p = wall.corner[e], *q = wall.corner[(e + 1) % 3];
            float side[3], off[3];
            minus(q, p, side);
            minus(at, p, off);
            const float cross[3] = {side[1] * off[2] - side[2] * off[1], side[2] * off[0] - side[0] * off[2], side[0] * off[1] - side[1] * off[0]};
            const float s = dot(cross, wall.normal);
            if (s >= -1e-3f) ++inside;
            if (s <= 1e-3f) inside += 8;
        }
        if ((inside & 7) == 3 || inside >= 24) hit = t;
        else for (int e = 0; e < 3; ++e) {   // the edges and the corners
            const float *p = wall.corner[e], *q = wall.corner[(e + 1) % 3];
            float side[3], off[3];
            minus(q, p, side);
            minus(from, p, off);
            const float length = std::sqrt(dot(side, side));
            if (length > 1e-3f) {
                for (float &v : side) v /= length;
                const float along_d = dot(d, side), along_w = dot(off, side);
                const float x = meets(dd - along_d * along_d, dot(d, off) - along_d * along_w, dot(off, off) - along_w * along_w, radius);
                if (const float on = along_w + along_d * x; x < hit && on >= 0.0f && on <= length) hit = x;
            }
            hit = std::min(hit, meets(dd, dot(d, off), dot(off, off), radius));
        }
        best = std::min(best, hit);
    }
    return best;
}

float SoftWalls::step(const std::vector<WallTriangle> &walls, const float at[3], const float wanted[3], float has) {
    constexpr float kPi = 3.14159265f, kRadius = 30.0f, kIn = 0.5f, kOut = 0.08f, kThere = 4.0f;
    constexpr float kMostTurn = 0.35f, kMostWay = 30.0f, kJump = 200.0f, kBeside = 0.175f;   // radians and units an update; 10 degrees
    constexpr float kQuick = 0.03f;   // a turn from which on the side it goes to counts in full
    constexpr float kBody = 60.0f;
    constexpr int kAhead = 10, kBesides = 4;
    float line[3], way[3] = {};
    minus(wanted, at, line);
    const float length = std::sqrt(dot(line, line)), heading = std::atan2(line[0], line[2]);
    // Further out than wanted: the game has pushed the eye out of a monster's
    // body. No wall's doing, so not eased.
    const float free = std::min(has, length);
    nearer_ = false;
    limit_ = free;
    if (!(length > 1.0f) || !std::isfinite(length) || !std::isfinite(has)) {
        known_ = false;
        return has;
    }
    float turn = 0.0f;
    if (known_) {
        turn = std::remainder(heading - heading_, 2.0f * kPi);
        minus(at, at_.data(), way);
        if (dot(way, way) > kJump * kJump) known_ = false;
    }
    std::copy_n(at, 3, at_.begin());
    heading_ = heading;
    // The player's own way out (the zoom, a sprint) is not held back.
    if (known_ && length > length_) reach_ *= length / length_;
    length_ = length;
    if (!known_) {
        known_ = true;
        reach_ = free;
        return has;
    }
    turn = std::clamp(turn, -kMostTurn, kMostTurn);
    if (const float far = std::sqrt(dot(way, way)); far > kMostWay) for (float &v : way) v *= kMostWay / far;
    const auto clear = [&](const std::vector<WallTriangle> &from, float angle, float ahead) {
        const float c = std::cos(angle), s = std::sin(angle);
        const float start[3] = {at[0] + way[0] * ahead, at[1] + way[1] * ahead, at[2] + way[2] * ahead};
        const float end[3] = {start[0] + line[0] * c + line[2] * s, start[1] + line[1], start[2] + line[2] * c - line[0] * s};
        return wall_sweep(from, start, end, kRadius) * length;
    };
    const bool turns = std::fabs(turn) > 1e-3f, goes = dot(way, way) > 0.25f;
    if (turns || goes) {
        // Only the walls round about.
        const float span = length + kRadius + kMostWay * kAhead;
        std::vector<WallTriangle> close;
        for (const WallTriangle &w : walls) {
            bool apart = false;
            for (int k = 0; k < 3; ++k) {
                const auto [least, most] = std::minmax({w.corner[0][k], w.corner[1][k], w.corner[2][k]});
                apart |= least > at[k] + span || most < at[k] - span;
            }
            if (!apart) close.push_back(w);
        }
        for (int k = 1; k <= kAhead && !close.empty(); ++k) {
            if (std::fabs(turn) * k > kPi / 2.0f) break;
            if (goes) {
                const float there[3] = {at[0] + way[0] * k, at[1] + way[1] * k, at[2] + way[2] * k};
                if (wall_sweep(close, at, there, kRadius) < 1.0f) break;   // he cannot go there
            }
            limit_ = std::min(limit_, clear(close, turn * k, static_cast<float>(k)) + 0.08f * length * static_cast<float>(k - 1));
        }
        // A turn begun beside a wall: the side it goes to, less the further off,
        // and less for a slow one (a run along a cliff, the mouse hardly moving).
        const float quick = std::min(1.0f, std::fabs(turn) / kQuick);
        if (turns) for (int k = 1; k <= kBesides && !close.empty(); ++k) {
            const float share = static_cast<float>(k) / kBesides, open = clear(close, std::copysign(kBeside * share, turn), 0.0f);
            limit_ = std::min(limit_, length + (open - length) * (1.0f - share) * quick);
        }
    }
    reach_ = std::min(reach_ + (limit_ - reach_) * (limit_ < reach_ ? kIn : kOut), free);
    // Nearly out again and a monster's body there: the eye would be in it.
    const float rest = has > length + kThere ? kBody : kThere;
    if (limit_ >= free && free - reach_ <= rest) reach_ = free;
    nearer_ = reach_ < free;
    return nearer_ ? reach_ : has;
}
} // namespace mhfu
