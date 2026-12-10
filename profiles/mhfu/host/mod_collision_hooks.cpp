// Feeds the mod collision world (mod_collision.hpp) to the game's own
// level-collision queries, so the player, creatures, bullets, line of sight
// and AI all collide with an imported level. See re/proposals/coll_hits.txt.
//
// LevelColl_QuerySegment(a0 coll, a1 hit list, a2 p0, a3 p1, t0 gather) and
// LevelColl_QuerySphere(a0 coll, a1 hit list, a2 centre, a3 gather, f12
// radius) append one record per triangle hit to the list and return 1 if
// they added any. Neither clears the list, so ours go in first; then the
// game's own (unless the mod world replaces the level) and v0 is or-ed.

#include "mod_collision.hpp"

#include "mod_hooks.hpp"

#include <bit>
#include <cmath>
#include <utility>
#include <vector>

namespace vcs::mod {
using psprecomp::GuestMemory;
namespace {

constexpr std::uint32_t kQuerySphere = 0x088D666Cu;
constexpr std::uint32_t kQuerySegment = 0x088D67D0u;
constexpr std::uint32_t kHitPool = 0x09BCC8A0u;  // 300 slots of 0xA0, byte 0 = in use
constexpr std::uint32_t kHitPoolSlots = 300u;
constexpr std::uint32_t kHitSlotBytes = 0xA0u;
constexpr std::size_t kMaxHitsPerQuery = 24u;

bool g_installed = false;

struct Pending {
    std::uint32_t sp;
    bool added;
};
std::vector<Pending> g_pending;  // queries whose after phase must or v0
std::vector<CollisionHit> g_hits;

Vec3 load_vec3(GuestMemory &m, std::uint32_t at) {
    return {std::bit_cast<float>(m.load32(at)), std::bit_cast<float>(m.load32(at + 4u)),
            std::bit_cast<float>(m.load32(at + 8u))};
}

void store_vec4(GuestMemory &m, std::uint32_t at, const Vec3 &v, float w) {
    m.store32(at, std::bit_cast<std::uint32_t>(v.x));
    m.store32(at + 4u, std::bit_cast<std::uint32_t>(v.y));
    m.store32(at + 8u, std::bit_cast<std::uint32_t>(v.z));
    m.store32(at + 12u, std::bit_cast<std::uint32_t>(w));
}

Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The next record of hit list `list` (taking a pool slot if the list has no
// spare one), or 0 when the list or the pool is full.
std::uint32_t take_record(GuestMemory &m, std::uint32_t list) {
    const std::uint32_t count = m.load32(list), held = m.load32(list + 4u), capacity = m.load32(list + 8u);
    if (count >= capacity || count >= 0x80u) return 0u;
    if (count >= held) {
        std::uint32_t slot = 0u;
        while (slot < kHitPoolSlots && m.load8(kHitPool + slot * kHitSlotBytes) != 0u) ++slot;
        if (slot == kHitPoolSlots) return 0u;
        m.store8(kHitPool + slot * kHitSlotBytes, 1u);
        m.store32(list + 0xCu + held * 4u, slot);
        m.store32(list + 4u, held + 1u);
    }
    const std::uint32_t slot = m.load32(list + 0xCu + count * 4u);
    if (slot >= kHitPoolSlots) return 0u;
    m.store32(list, count + 1u);
    return kHitPool + slot * kHitSlotBytes + 0x10u;
}

bool append_hits(GuestMemory &m, std::uint32_t list, const std::vector<CollisionHit> &hits) {
    const CollisionWorld &world = collision_world();
    bool added = false;
    for (const CollisionHit &hit : hits) {
        const std::uint32_t r = take_record(m, list);
        if (r == 0u) break;
        added = true;
        // Surface bytes: normal ground, material 0, solid to bullets,
        // explosives and sight, double-sided.
        static const std::uint8_t kSurface[7] = {0, 0, 0, 0, 0, 1, 0};
        for (std::uint32_t i = 0; i < 7u; ++i) m.store8(r + i, kSurface[i]);
        store_vec4(m, r + 0x10u, hit.point, 1.0f);
        store_vec4(m, r + 0x20u, hit.normal, 1.0f);
        // Corners ordered so the game's normal, (v2-v0) x (v1-v0), is ours.
        const Vec3 *t = world.triangle(hit.triangle);
        Vec3 v0 = t[0], v1 = t[1], v2 = t[2];
        if (dot(cross(sub(v2, v0), sub(v1, v0)), hit.normal) < 0.0f) std::swap(v1, v2);
        store_vec4(m, r + 0x30u, v0, 1.0f);
        store_vec4(m, r + 0x40u, v1, 1.0f);
        store_vec4(m, r + 0x50u, v2, 1.0f);
        store_vec4(m, r + 0x60u, v2, 1.0f);
        m.store8(r + 0x70u, 1u);
        m.store32(r + 0x80u, 5u);
    }
    return added;
}

bool level_ready(GuestMemory &m, std::uint32_t coll) {
    return coll != 0u && m.load32(coll + 0x64u) != 0u && m.load8(coll + 0x54u) != 0u;
}

bool finish_before(psprecomp::AllegrexContext &ctx, bool added) {
    if (collision_replaces_level()) {
        ctx.set_gpr(2, added ? 1u : 0u);
        return true;  // skip the game's own geometry
    }
    g_pending.push_back({ctx.gpr[29], added});
    return false;
}

void finish_after(psprecomp::AllegrexContext &ctx) {
    // Pop to this call's frame (a nested or abandoned query may sit above).
    while (!g_pending.empty()) {
        const Pending p = g_pending.back();
        g_pending.pop_back();
        if (p.sp == ctx.gpr[29]) {
            if (p.added) ctx.set_gpr(2, 1u);
            return;
        }
    }
}

bool on_segment(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, HookPhase phase) {
    if (phase == HookPhase::after) {
        finish_after(ctx);
        return false;
    }
    GuestMemory &m = runtime.memory();
    const CollisionWorld &world = collision_world();
    if (world.empty() || !level_ready(m, ctx.gpr[4])) return false;
    const Vec3 a = load_vec3(m, ctx.gpr[6]), b = load_vec3(m, ctx.gpr[7]);
    g_hits.clear();
    world.segment_all(a, b, g_hits, kMaxHitsPerQuery);
    return finish_before(ctx, append_hits(m, ctx.gpr[5], g_hits));
}

bool on_sphere(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, HookPhase phase) {
    if (phase == HookPhase::after) {
        finish_after(ctx);
        return false;
    }
    GuestMemory &m = runtime.memory();
    const CollisionWorld &world = collision_world();
    if (world.empty() || !level_ready(m, ctx.gpr[4])) return false;
    const float radius = ctx.fpr[12];
    if (!(radius > 0.0f)) return false;
    g_hits.clear();
    world.sphere(load_vec3(m, ctx.gpr[6]), radius, g_hits, kMaxHitsPerQuery);
    return finish_before(ctx, append_hits(m, ctx.gpr[5], g_hits));
}

} // namespace

void collision_hooks_sync(psprecomp::Runtime &runtime) {
    const bool want = !collision_world().empty();
    if (want == g_installed) return;
    set_native_hook(runtime, kQuerySegment, want ? on_segment : nullptr);
    set_native_hook(runtime, kQuerySphere, want ? on_sphere : nullptr);
    g_installed = want;
    if (!want) g_pending.clear();
}

} // namespace vcs::mod
