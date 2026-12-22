// Room for more than 20 people in the village: see mhfu_people.hpp.
#include "mhfu_people.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;
using Function = psprecomp::Runtime::RecompiledFunction;

// The list's owner (lobby_task's BSS, reached through the pointer at
// 0x09B23B98): +0x0C the 20 people, +0x5C how many.
constexpr std::uint32_t kOwner = 0x09B23B30u;
constexpr std::uint32_t kList = 0x0Cu, kCount = 0x5Cu, kRoom = 20u;

constexpr std::uint32_t kAdd = 0x09ADB450u;      // (owner, person): nothing when it is full
constexpr std::uint32_t kStep = 0x09ADB3C8u;     // (owner): each frame; steps the group, frees whoever's +4 bit 0 is clear
constexpr std::uint32_t kClear = 0x09ADC350u;    // (owner): frees everyone (the scene changes)
constexpr std::uint32_t kFreeze = 0x09ADC4C8u;   // (owner): +4 bit 2 for everyone
constexpr std::uint32_t kMark = 0x09ADCA08u;     // (owner): +0x485 bit 0 for everyone

constexpr std::uint32_t kFlags = 0x04u, kPosition = 0x40u, kIndex = 0x1E4u, kScriptStep = 0x4E0u;
constexpr std::uint32_t kTalking = 0x09B100C8u;          // 1 while a conversation is open
constexpr std::uint32_t kPlayerPointer = 0x08A62D7Cu;    // -> the player's hunter: position +0x80
constexpr std::uint32_t kModScripts = 0x09B48000u, kModScriptsEnd = 0x09B58000u;

std::vector<std::uint32_t> g_more;
bool g_own_clear = false;     // our own call of the game's clear is running
Function g_add = nullptr, g_step = nullptr, g_clear = nullptr, g_freeze = nullptr, g_mark = nullptr;

bool plausible(std::uint32_t at) { return at >= 0x08800000u && at < 0x0A000000u; }
void done(psprecomp::AllegrexContext &ctx) { ctx.pc = ctx.gpr[31]; }

void add_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    if (m.load32(ctx.gpr[4] + kCount) < kRoom) { g_add(rt, ctx); return; }
    const std::uint32_t person = ctx.gpr[5];
    m.store8(person + kIndex, static_cast<std::uint8_t>(kRoom + g_more.size()));
    g_more.push_back(person);
    done(ctx);
}

void change_places(GuestMemory &m, std::uint32_t owner, std::uint32_t slot, std::size_t more) {
    const std::uint32_t at = owner + kList + slot * 4u, there = m.load32(at), here = g_more[more];
    const std::uint8_t index = static_cast<std::uint8_t>(m.load8(there + kIndex));
    m.store8(there + kIndex, static_cast<std::uint8_t>(m.load8(here + kIndex)));
    m.store8(here + kIndex, index);
    m.store32(at, here);
    g_more[more] = there;
}

bool added_by_mod(const GuestMemory &m, std::uint32_t person) {
    const std::uint32_t step = m.load32(person + kScriptStep);
    return step >= kModScripts && step < kModScriptsEnd;
}

void step_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t owner = ctx.gpr[4];
    // Room again on the game's list (it freed someone): the first of ours.
    while (!g_more.empty() && m.load32(owner + kCount) < kRoom) {
        const std::uint32_t n = m.load32(owner + kCount);
        m.store32(owner + kList + n * 4u, g_more.front());
        m.store8(g_more.front() + kIndex, static_cast<std::uint8_t>(n));
        m.store32(owner + kCount, n + 1u);
        g_more.erase(g_more.begin());
    }
    if (!g_more.empty()) {
        // One of ours is to go: the game frees it from its own list, next.
        for (std::size_t i = 0; i < g_more.size(); ++i)
            if ((m.load32(g_more[i] + kFlags) & 1u) == 0u) { change_places(m, owner, kRoom - 1u, i); break; }
        static std::uint32_t frame = 0u;
        const std::uint32_t player = m.load32(kPlayerPointer);
        if (++frame % 10u == 0u && m.load32(kTalking) == 0u && plausible(player)) {
            const float px = std::bit_cast<float>(m.load32(player + 0x80u)), pz = std::bit_cast<float>(m.load32(player + 0x88u));
            const auto far = [&](std::uint32_t person) {
                const float dx = std::bit_cast<float>(m.load32(person + kPosition)) - px, dz = std::bit_cast<float>(m.load32(person + kPosition + 8u)) - pz;
                return std::sqrt(dx * dx + dz * dz);
            };
            std::size_t near = 0u;
            for (std::size_t i = 1; i < g_more.size(); ++i) if (far(g_more[i]) < far(g_more[near])) near = i;
            std::uint32_t slot = kRoom;
            float most = 0.0f;
            for (std::uint32_t i = 0; i < kRoom; ++i) {
                const std::uint32_t person = m.load32(owner + kList + i * 4u);
                if (!plausible(person) || !added_by_mod(m, person)) continue;
                if (const float d = far(person); d > most) { most = d; slot = i; }
            }
            // Not one close by: the hunter may be about to talk to it.
            if (slot < kRoom && most > 400.0f && far(g_more[near]) + 100.0f < most) change_places(m, owner, slot, near);
        }
    }
    g_step(rt, ctx);
}

// The game's clear goes through its list; ours goes through the same function
// first, 20 at a time, in the list's place.
void clear_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (!g_own_clear && !g_more.empty()) {
        GuestMemory &m = rt.memory();
        const std::uint32_t owner = ctx.gpr[4], n = m.load32(owner + kCount);
        std::uint32_t kept[kRoom];
        for (std::uint32_t i = 0; i < kRoom; ++i) kept[i] = m.load32(owner + kList + i * 4u);
        const std::size_t freed = g_more.size();
        g_own_clear = true;
        psprecomp::AllegrexContext *const base = vcs::host_call_base();
        vcs::set_host_call_base(&ctx);
        while (!g_more.empty()) {
            std::uint32_t k = 0u;
            for (; k < kRoom && !g_more.empty(); ++k) {
                m.store32(owner + kList + k * 4u, g_more.back());
                g_more.pop_back();
            }
            m.store32(owner + kCount, k);
            vcs::GuestCallNow call;
            call.function = kClear;
            call.args[0] = owner;
            vcs::call_guest_now(rt, call);
        }
        vcs::set_host_call_base(base);
        g_own_clear = false;
        for (std::uint32_t i = 0; i < kRoom; ++i) m.store32(owner + kList + i * 4u, kept[i]);
        m.store32(owner + kCount, n);
        std::fprintf(stderr, "[village] people: %u on the game's list, %zu on ours, all freed\n", n, freed);
    }
    g_clear(rt, ctx);
}

void freeze_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    for (const std::uint32_t p : g_more) m.store32(p + kFlags, m.load32(p + kFlags) | 4u);
    g_freeze(rt, ctx);
}
void mark_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    for (const std::uint32_t p : g_more) m.store8(p + 0x485u, static_cast<std::uint8_t>(m.load8(p + 0x485u) | 1u));
    g_mark(rt, ctx);
}

void hook(psprecomp::Runtime &rt, std::uint32_t at, Function with, Function &original, const char *name) {
    const Function now = rt.function_at(at);
    if (now == nullptr || now == with) return;
    original = now;
    rt.register_function(at, with, name);
    rt.set_guest_hook(at, true);
}

} // namespace

bool village_people_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_CROWD");
        return v == nullptr || (std::strcmp(v, "20") != 0 && std::strcmp(v, "old") != 0);
    }();
    return on;
}

std::vector<std::uint32_t> village_people(const GuestMemory &m) {
    std::vector<std::uint32_t> out;
    const std::uint32_t n = std::min(m.load32(kOwner + kCount), kRoom);
    out.reserve(n + g_more.size());
    for (std::uint32_t i = 0; i < n; ++i)
        if (const std::uint32_t p = m.load32(kOwner + kList + i * 4u); plausible(p)) out.push_back(p);
    out.insert(out.end(), g_more.begin(), g_more.end());
    return out;
}

std::size_t village_people_more() { return g_more.size(); }

void village_people_forget() { g_more.clear(); }

void village_people_loaded(psprecomp::Runtime &rt) {
    g_more.clear();
    if (!village_people_enabled()) return;
    hook(rt, kAdd, &add_hook, g_add, "mhfu_people_add");
    hook(rt, kStep, &step_hook, g_step, "mhfu_people_step");
    hook(rt, kClear, &clear_hook, g_clear, "mhfu_people_clear");
    hook(rt, kFreeze, &freeze_hook, g_freeze, "mhfu_people_freeze");
    hook(rt, kMark, &mark_hook, g_mark, "mhfu_people_mark");
}

} // namespace mhfu
