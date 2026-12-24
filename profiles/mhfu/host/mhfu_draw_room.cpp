// Room for the game's drawing commands.
//
// The game builds each picture's GE commands in one of two buffers of 256 KB,
// in its list manager (*0x08A62D60 = 0x08A8C640: +4 which one, +0x198 the
// first, +0x40198 the second, +0x80198 where the next command goes). Sprites
// and the like ask first whether theirs still fit; the drawing of models
// (0x0884C89C begins a stretch of commands, 0x0884C914 links it into its
// layer) does not. A village full of people, with the lane's houses behind
// them, ran over the end of the second buffer onto the object after it, whose
// first word became a GE command (0x2A000024, bone matrix 36), and the game
// stopped at 0x0888FDA0 with a read at 0x0000000C (run h2, 2026-12-24: at the
// hot spring, the camera turned towards the lane).
//
// Those stretches go into a buffer of ours, one for each of the two. Each is
// joined to the one before by a jump with its BASE, so where it lies does not
// matter; the word before it puts BASE back to 0x08, which it always was
// there. The game's own buffer, and the questions asked of it, stay.
// PSPRECOMP_MHFU_DRAW_ROOM=0 has everything in the game's buffer (the control).
#include "mhfu_draw_room.hpp"

#include "mod/mod_hooks.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace mhfu {
namespace {
using psprecomp::AllegrexContext;
using psprecomp::Runtime;
using vcs::mod::HookPhase;

constexpr std::uint32_t kBegin = 0x088592E4u;      // (manager): the picture's empty layers, after the buffers swap
constexpr std::uint32_t kGet = 0x088597FCu;        // (manager): where the next command goes
constexpr std::uint32_t kSet = 0x0885980Cu;        // (manager, at)
constexpr std::uint32_t kLink = 0x088596C8u;       // (manager, start, words, layer)
constexpr std::uint32_t kModelsReturn = 0x0884C8D4u;  // after the call of kGet in 0x0884C89C
constexpr std::uint32_t kGameRoom = 0x40000u;
constexpr std::uint32_t kRoom = 0x100000u, kKeep = 0x20000u;   // a stretch may be long: none begins in the last 128 KB
constexpr std::uint32_t kBase08 = 0x10080000u;     // GE BASE, for addresses 0x08......

std::uint32_t g_buffer[2]{}, g_next[2]{};
std::uint32_t g_most = 0u, g_most_game = 0u, g_said = 0u, g_said_game = 0u;
bool g_full_said = false;

std::uint32_t side(const psprecomp::GuestMemory &m, std::uint32_t manager) { return m.load32(manager + 4u) & 1u; }
bool ours(std::uint32_t at) {
    return g_buffer[0] != 0u && at >= g_buffer[0] && at < g_buffer[0] + 2u * kRoom;
}

bool on_begin(Runtime &rt, AllegrexContext &ctx, HookPhase phase) {
    if (phase != HookPhase::before) return false;
    if (g_buffer[0] == 0u) {
        const std::uint32_t at = vcs::mod::mod_alloc(rt, 2u * kRoom);
        if (at == 0u) return false;
        g_buffer[0] = at;
        g_buffer[1] = at + kRoom;
    }
    const std::uint32_t k = side(rt.memory(), ctx.gpr[4]);
    g_next[k] = g_buffer[k];
    // How much the fullest picture so far took, each 64 KB more.
    if (g_most / 0x10000u > g_said / 0x10000u || g_most_game / 0x10000u > g_said_game / 0x10000u) {
        std::fprintf(stderr, "[draw] a picture's commands: %u KB for models, %u KB of the game's %u\n", g_most / 1024u, g_most_game / 1024u, kGameRoom / 1024u);
        g_said = g_most;
        g_said_game = g_most_game;
    }
    return false;
}

bool on_get(Runtime &rt, AllegrexContext &ctx, HookPhase phase) {
    if (phase != HookPhase::before || ctx.gpr[31] != kModelsReturn) return false;
    const std::uint32_t k = side(rt.memory(), ctx.gpr[4]);
    if (g_next[k] == 0u) return false;   // no picture begun yet
    if (g_next[k] - g_buffer[k] > kRoom - kKeep) {
        if (!g_full_said) std::fprintf(stderr, "[draw] no room for more models in this picture\n");
        g_full_said = true;
        ctx.gpr[2] = 0u;   // the game's own answer for none: this stretch is not drawn
        return true;
    }
    rt.memory().store32(g_next[k], kBase08);
    ctx.gpr[2] = g_next[k] + 4u;
    return true;
}

bool on_set(Runtime &rt, AllegrexContext &ctx, HookPhase phase) {
    if (phase != HookPhase::before) return false;
    const std::uint32_t manager = ctx.gpr[4], at = ctx.gpr[5], k = side(rt.memory(), manager);
    if (!ours(at)) {
        const std::uint32_t begin = manager + k * kGameRoom + 0x198u;
        if (at >= begin && at - begin < 2u * kGameRoom) g_most_game = std::max(g_most_game, at - begin);
        return false;
    }
    g_next[k] = at;
    g_most = std::max(g_most, at - g_buffer[k]);
    return true;
}

bool on_link(Runtime &, AllegrexContext &ctx, HookPhase phase) {
    if (phase == HookPhase::before && ours(ctx.gpr[5])) {   // with the word before it
        ctx.gpr[5] -= 4u;
        ctx.gpr[6] += 1u;
    }
    return false;
}
} // namespace

void install_draw_room(Runtime &runtime) {
    if (const char *v = std::getenv("PSPRECOMP_MHFU_DRAW_ROOM"); v != nullptr && *v == '0') return;
    try {
        vcs::mod::install_mod_hooks(runtime);
        vcs::mod::set_native_hook(runtime, kBegin, &on_begin);
        vcs::mod::set_native_hook(runtime, kGet, &on_get);
        vcs::mod::set_native_hook(runtime, kSet, &on_set);
        vcs::mod::set_native_hook(runtime, kLink, &on_link);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[draw] cannot hook the game's list: %s\n", error.what());
    }
}

} // namespace mhfu
