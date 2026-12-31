// See mhfu_pack_host.hpp. The pick-up is one more gathering point in the quest's own file:
// the game itself then has the action button, the kneeling, "... obtained." and what
// happens to a full pouch. What is seen is put together from models every quest has in
// memory. (LEARNINGS.md, 2026-12-26, "A pack left in the snow".)

#include "mhfu_pack_host.hpp"

#include "lua/console_lua.hpp"
#include "mhfu_bodies.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_roam.hpp"
#include "mhfu_world.hpp"
#include "mod/mod_hooks.hpp"
#include "nav/nav_grid.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <string>
#include <vector>

using psprecomp::GuestMemory;
using psprecomp::Runtime;

namespace mhfu {
namespace {

constexpr std::uint32_t kGame = 0x089CC558u, kState = 0x2Eu, kWhere = 0x6AF14u, kMapByte = 0x6AF10u, kPouch = 0x6AEA6u, kHome = 0x43C8u;
constexpr std::uint32_t kPouchPlaces = 24u, kStands = 0x80u;   // where the hunter is, in its object
constexpr std::uint32_t kQuest = 0x08A62D9Cu;      // +0x28 the quest's flags, +0x50 its file, +0x60 the areas' lists of points
constexpr std::uint32_t kStages = 0x09CE4808u;     // by map: how many stages, their numbers
constexpr std::uint32_t kScreen = 0x089CBD0Cu, kAsking = 0x52Fu;   // "The pouch is full": the question is open
constexpr std::uint32_t kPoint = 24u;              // x y z radius, u16 list, uses, kind, uses that are certain
constexpr std::uint32_t kLists = 64u, kPoints = 12u;   // room for: the files have 48 and 4 at most
constexpr float kReach = 150.0f;                   // as the game gives what a monster drops

// What is drawn: the common models of a quest (DATA.BIN 0x17CE), and how the game draws one.
constexpr std::uint32_t kModels = 0x09D19860u, kRecord = 0x19040u, kTextures = 0x19460u, kMeshes = 153u;
constexpr std::uint32_t kDrawList = 0x089CC120u, kLayers = 0x089CC11Cu;
constexpr std::uint32_t kQueue = 0x0884CBD8u, kPlace = 0x08862354u, kDraw = 0x0886171Cu;
constexpr std::uint32_t kHuntersDrawn = 0x08866708u;   // once a picture: the hunters are put in the layers
constexpr std::uint32_t kDropsShine = 0x0886CADCu, kEffect = 0x09C6F5B8u;   // once a frame: what monsters dropped glints
constexpr std::uint32_t kComradeNotes = 0x088738D4u;   // the Felyne found a point: it brings something from its list too
constexpr std::uint32_t kOurDraw = 0x00003000u;        // a free address: the layers call it for our node

struct Part { int mesh; float size[3], turn[3], at[3]; int material; std::uint32_t colour; };   // turns in degrees, about x, then z, then y; the colour of that material, 0 its own
// A canvas sack with two straps, a blanket rolled and tied on top, a horn at its side, a
// pickaxe behind it and a net on the ground.
constexpr std::uint32_t kCanvas = 0x466E9Cu, kStrap = 0x182438u, kBlanket = 0x34448Cu;   // blue, green, red
constexpr Part kParts[] = {
    {41, {3.0f, 4.0f, 2.4f}, {}, {0.0f, 30.0f, 0.0f}, 42, kCanvas},
    {41, {0.45f, 4.12f, 2.5f}, {}, {-10.0f, 30.0f, 0.0f}, 42, kStrap},
    {41, {0.45f, 4.12f, 2.5f}, {}, {10.0f, 30.0f, 0.0f}, 42, kStrap},
    {41, {3.6f, 1.4f, 1.1f}, {}, {0.0f, 70.0f, 0.0f}, 42, kBlanket},
    {41, {0.4f, 1.5f, 1.2f}, {}, {-17.0f, 70.0f, 0.0f}, 42, kStrap},
    {41, {0.4f, 1.5f, 1.2f}, {}, {17.0f, 70.0f, 0.0f}, 42, kStrap},
    {19, {1.0f, 1.0f, 1.0f}, {}, {28.0f, 34.0f, 4.0f}, 0, 0u},
    {70, {1.0f, 1.0f, 1.0f}, {-65.0f, 0.0f, 0.0f}, {0.0f, 45.0f, -36.0f}, 0, 0u},
    {71, {1.0f, 1.0f, 1.0f}, {21.0f, 0.0f, -60.0f}, {-62.0f, 42.0f, 10.0f}, 0, 0u},
};

struct Trip {   // what this quest has seen of it
    bool on{false};
    int map{-1}, state{0};
    long long at{-1};                       // which pack
    std::array<int, pack::kTakes> things{};
    int next{0}, got{0};
    int uses{0}, had{0}, asked{0};          // of the point, of the thing in the pouch, vblanks the answer is waited for
    bool wrong{false};                      // no place for it in this quest's file
    bool nowhere{false};                    // and none in this area: asked again when the player comes back to it
    bool settled{false};                    // it is known whether it came home
} g_trip;
std::uint32_t g_block = 0u;                 // the lists, the points, the node: ours, kept for good
std::uint32_t g_file = 0u, g_area_word = 0u, g_old_lists = 0u, g_old_points = 0u;   // what was where ours is
bool g_shown = false, g_queued = false, g_torn = false, g_hooked = false;
int g_here = 0;                             // vblanks in this area
int g_area = -1;
float g_at[3]{}, g_turn = 0.0f;
unsigned g_frames = 0u;

struct Search { std::uint64_t revision{0}; bool there{false}; host::Vec3 at{}; std::size_t of{0}; int look{0}; };
std::future<Search> g_search;
long long g_searched = -1;
std::array<int, pack::kTakes> g_found{};    // on the last trip, to say what is left of it at home
int g_home_in = 0;

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }
float loadf(const GuestMemory &m, std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); }
void storef(GuestMemory &m, std::uint32_t a, float v) { m.store32(a, std::bit_cast<std::uint32_t>(v)); }

std::uint32_t lists_at() { return g_block; }                         // 0x100
std::uint32_t points_at() { return g_block + 0x100u; }               // 0x180: ours first
std::uint32_t list_at() { return g_block + 0x280u; }                 // 0x10
std::uint32_t node_at() { return g_block + 0x2A0u; }                 // 0x40
std::uint32_t table_at() { return g_block + 0x2E0u; }                // 0x20: the node's methods
std::uint32_t matrix_at() { return g_block + 0x300u; }               // 0x40
std::uint32_t spot_at() { return g_block + 0x340u; }                 // 0x10
constexpr std::uint32_t kBlock = 0x360u;

int in_pouch(const GuestMemory &m, int item) {
    const std::uint32_t pouch = m.load32(kGame) + kPouch;
    int n = 0;
    for (std::uint32_t k = 0; k < kPouchPlaces; ++k) if (m.load16(pouch + 4u * k) == item) n += m.load16(pouch + 4u * k + 2u);
    return n;
}

// The game's file as it was, if it is still that one.
void take_out(GuestMemory &m) {
    if (g_file != 0u && g_block != 0u) {
        if (m.load32(g_file + 0x24u) == lists_at() - g_file) m.store32(g_file + 0x24u, g_old_lists);
        if (m.load32(g_area_word) == points_at() - g_file) m.store32(g_area_word, g_old_points);
    }
    g_file = 0u;
}
bool put_in(const GuestMemory &m) { return g_file != 0u && m.load32(g_file + 0x24u) == lists_at() - g_file && m.load32(g_area_word) == points_at() - g_file; }

// One more point in the list of that area, and one more list of things.
bool put_point(Runtime &rt, int area) {
    GuestMemory &m = rt.memory();
    const std::uint32_t game = m.load32(kGame), quest = m.load32(kQuest), file = m.load32(quest + 0x50u), areas = m.load32(quest + 0x60u);
    if (!in_ram(file) || !in_ram(areas) || areas != file + m.load32(file + 0x1Cu)) return false;
    const std::uint32_t entry = kStages + 8u * m.load8(game + kMapByte), count = m.load32(entry), ids = m.load32(entry + 4u);
    if (count == 0u || count > 32u || !in_ram(ids)) return false;
    std::uint32_t which = count, most = 0u;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (map_by_day(m.load16(ids + 2u * i)) == area) which = i;
        const std::uint32_t list = m.load32(areas + 4u * i);
        for (std::uint32_t at = file + list, n = 0; list != 0u && loadf(m, at) != -1.0f; at += kPoint, ++n) {
            if (n > kPoints || !in_ram(at)) return false;
            most = std::max(most, static_cast<std::uint32_t>(m.load16(at + 0x10u) & 0x7FFFu));
        }
    }
    if (which == count || most + 2u > kLists) return false;
    if (g_block == 0u && (g_block = vcs::mod::mod_alloc(rt, kBlock)) == 0u) return false;
    const std::uint32_t lists = file + m.load32(file + 0x24u), old = m.load32(areas + 4u * which);
    for (std::uint32_t k = 0; k <= most; ++k) m.store32(lists_at() + 4u * k, m.load32(lists + 4u * k));
    m.store32(lists_at() + 4u * (most + 1u), list_at() - file);
    const std::uint32_t p = points_at();
    for (std::uint32_t k = 0; k < kPoint; k += 4u) m.store32(p + k, 0u);   // no reach yet
    m.store16(p + 0x10u, static_cast<std::uint16_t>(most + 1u));
    std::uint32_t to = p + kPoint;
    if (old != 0u)
        for (std::uint32_t at = file + old; loadf(m, at) != -1.0f; at += kPoint, to += kPoint) {
            if (to + 2u * kPoint > p + 0x180u) return false;
            for (std::uint32_t k = 0; k < kPoint; k += 4u) m.store32(to + k, m.load32(at + k));
        }
    storef(m, to, -1.0f);
    g_file = file;
    g_area_word = areas + 4u * which;
    g_old_lists = m.load32(file + 0x24u);
    g_old_points = old;
    m.store32(file + 0x24u, lists_at() - file);
    m.store32(g_area_word, p - file);
    return true;
}

// The thing the next kneeling finds. Never an empty list: the game divides by what is in it.
void set_thing(GuestMemory &m) {
    const int left = pack::kTakes - g_trip.next, item = g_trip.things[static_cast<std::size_t>(std::min(g_trip.next, pack::kTakes - 1))];
    m.store16(list_at(), 100u);
    m.store16(list_at() + 2u, static_cast<std::uint16_t>(item));
    m.store16(list_at() + 4u, 0xFFFFu);
    m.store16(points_at() + 0x12u, static_cast<std::uint16_t>(left));
    m.store16(points_at() + 0x16u, static_cast<std::uint16_t>(left));   // that many for certain: no skill changes it
    g_trip.uses = left;
    g_trip.had = in_pouch(m, item);
}

// One of ours was taken, or could not be: then it is still in there.
void watch_taking(GuestMemory &m) {
    if (g_trip.next >= pack::kTakes) return;
    const int item = g_trip.things[static_cast<std::size_t>(g_trip.next)], now = in_pouch(m, item), uses = m.load16(points_at() + 0x12u);
    if (uses == g_trip.uses && g_trip.asked == 0) { g_trip.had = now; return; }
    const std::uint32_t screen = m.load32(kScreen);
    const bool open = in_ram(screen) && m.load8(screen + kAsking) != 0u;
    if (now <= g_trip.had && (open || g_trip.asked < 20)) { ++g_trip.asked; if (open) g_trip.asked = 1; return; }
    const bool got = now > g_trip.had;
    g_trip.asked = 0;
    if (got) { ++g_trip.got; ++g_trip.next; }
    std::fprintf(stderr, "[pack] item %d %s, %d of %d taken\n", item, got ? "taken" : "did not fit, it stays there", g_trip.got, pack::kTakes);
    set_thing(m);
}

// ---- What is seen ------------------------------------------------------------
using Matrix = std::array<float, 16>;   // rows; a point is a row before it
Matrix times(const Matrix &a, const Matrix &b) {
    Matrix out{};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) out[static_cast<std::size_t>(4 * r + c)] += a[static_cast<std::size_t>(4 * r + k)] * b[static_cast<std::size_t>(4 * k + c)];
    return out;
}
Matrix turned(int axis, float degrees) {
    const float a = degrees * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
    if (axis == 0) return {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1};
    if (axis == 1) return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    return {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}
Matrix placed(const Part &p) {
    const Matrix size{p.size[0], 0, 0, 0, 0, p.size[1], 0, 0, 0, 0, p.size[2], 0, 0, 0, 0, 1};
    Matrix out = times(times(times(size, turned(0, p.turn[0])), turned(2, p.turn[1])), turned(1, p.turn[2]));
    for (std::size_t k = 0; k < 3u; ++k) out[12u + k] = p.at[k];
    out = times(out, turned(1, g_turn));
    for (std::size_t k = 0; k < 3u; ++k) out[12u + k] += g_at[k];
    return out;
}

// The models, if they are what they should be. 0 if not.
std::uint32_t models(const GuestMemory &m) {
    const std::uint32_t all = m.load32(kModels), record = all + kRecord;
    if (!in_ram(all) || !in_ram(record)) return 0u;
    const std::uint32_t model = m.load32(record);
    return in_ram(model) && m.load32(model) == 0x006F6D70u && m.load16(model + 0x1Cu) == kMeshes ? record : 0u;
}

// The layers' turn for our node: the game's own two calls for each part, as its traps are drawn.
void draw_pack(Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t list = m.load32(kDrawList), record = models(m);
    g_queued = false;
    if (g_shown && !g_torn && list != 0u && record != 0u && g_block != 0u) {
        psprecomp::AllegrexContext *const base = vcs::host_call_base();
        vcs::set_host_call_base(&ctx);
        m.store32(list, 0xDBFF8007u);
        m.store32(kDrawList, list + 4u);
        for (const Part &p : kParts) {
            const Matrix at = placed(p);
            for (std::uint32_t k = 0; k < 16u; ++k) storef(m, matrix_at() + 4u * k, at[k]);
            call_game(rt, kPlace, {matrix_at(), record + 0x10u});
            const std::uint32_t colour = m.load32(record + 8u) + 16u * static_cast<std::uint32_t>(p.material), was = m.load32(colour);
            if (p.colour != 0u) m.store32(colour, 0xFF000000u | p.colour);   // read as it is drawn
            call_game(rt, kDraw, {record, 0u, record - kRecord + kTextures, static_cast<std::uint32_t>(p.mesh)});
            if (p.colour != 0u) m.store32(colour, was);
        }
        vcs::set_host_call_base(base);
    }
    ctx.pc = ctx.gpr[31];
}

bool on_hunters_drawn(Runtime &rt, psprecomp::AllegrexContext &, vcs::mod::HookPhase phase) {
    if (phase != vcs::mod::HookPhase::before || !g_shown || g_torn || g_queued || g_block == 0u) return false;
    GuestMemory &m = rt.memory();
    if (models(m) == 0u) return false;
    m.store32(node_at(), table_at());
    m.store32(node_at() + 4u, 0u);
    m.store32(table_at() + 0xCu, kOurDraw);
    for (std::uint32_t k = 0; k < 3u; ++k) storef(m, node_at() + 0x20u + 4u * k, g_at[k]);
    // Never twice before it was drawn: linked behind itself the layer would have no end.
    g_queued = call_game(rt, kQueue, {m.load32(kLayers), 5u, node_at(), node_at() + 0x20u, 0u}) != 0u;
    return false;
}

bool on_drops_shine(Runtime &rt, psprecomp::AllegrexContext &, vcs::mod::HookPhase phase) {
    if (phase != vcs::mod::HookPhase::before || !g_shown || g_torn || g_block == 0u || (++g_frames & 63u) != 0u) return false;
    GuestMemory &m = rt.memory();
    for (std::uint32_t k = 0; k < 3u; ++k) storef(m, spot_at() + 4u * k, g_at[k] + (k == 1u ? 70.0f : 0.0f));
    call_game_f(rt, kEffect, {spot_at(), 0x15u}, {0.5f});
    return false;
}

bool on_comrade_notes(Runtime &, psprecomp::AllegrexContext &ctx, vcs::mod::HookPhase phase) {
    return phase == vcs::mod::HookPhase::before && g_block != 0u && ctx.gpr[5] == points_at();   // ours is not for it
}

void hook_all(Runtime &rt) {
    g_hooked = true;
    if (rt.function_at(kOurDraw) != nullptr) { std::fprintf(stderr, "[pack] %08X is taken: the pack is not seen\n", kOurDraw); return; }
    rt.register_function(kOurDraw, draw_pack, "mhfu_pack_draw");
    vcs::mod::set_native_hook(rt, kHuntersDrawn, on_hunters_drawn);
    vcs::mod::set_native_hook(rt, kDropsShine, on_drops_shine);
    vcs::mod::set_native_hook(rt, kComradeNotes, on_comrade_notes);
    before_objects_are_freed([](GuestMemory &) { g_torn = g_trip.on; g_shown = false; });
    static Runtime *of = nullptr;
    of = &rt;
    vcs::lua_console_on_reset([] {   // a console reset frees mod memory
        GuestMemory &m = of->memory();
        if (put_in(m)) {   // what is used up stays so, and what the Felyne noted is a point of the game's file again
            const std::uint32_t was = g_file + g_old_points, notes = m.load32(kQuest) + 0x828u;
            for (std::uint32_t at = points_at() + kPoint, to = was, n = 0; g_old_points != 0u && n < kPoints && loadf(m, at) != -1.0f; at += kPoint, to += kPoint, ++n) {
                m.store16(to + 0x12u, m.load16(at + 0x12u));
                m.store16(to + 0x16u, m.load16(at + 0x16u));
                for (std::uint32_t k = 0; k < 20u; ++k) if (m.load32(notes + 4u * k) == at) m.store32(notes + 4u * k, to);
            }
        }
        take_out(m);
        g_block = 0u;
        g_shown = g_queued = false;
    });
}

// ---- Where -------------------------------------------------------------------
// The guild knows the area only. A place the player can walk to, level, beside one of the
// area's gathering points (there is room there, and people go there), off the ways out.
void look_for_place(const WorldFrame &f, const GuildPack &p) {
    const GuestMemory &m = *f.memory;
    std::vector<host::CollisionTriangle> triangles;
    std::uint64_t revision = 0;
    if (f.collision == nullptr || !f.collision(triangles, revision) || triangles.empty()) return;
    std::vector<host::Landmark> marks;
    if (f.landmarks != nullptr) (void)f.landmarks(marks);
    struct Point { host::Vec3 at; float r; };
    std::vector<Point> points;
    for (std::uint32_t at = points_at() + kPoint, n = 0; n < kPoints && loadf(m, at) != -1.0f; at += kPoint, ++n) points.push_back({{loadf(m, at), loadf(m, at + 4u), loadf(m, at + 8u)}, loadf(m, at + 0xCu)});
    const host::Vec3 from{loadf(m, f.hunter + kStands), loadf(m, f.hunter + kStands + 4u), loadf(m, f.hunter + kStands + 8u)};
    g_searched = p.at;
    g_search = std::async(std::launch::async, [triangles = std::move(triangles), marks = std::move(marks), points = std::move(points), from, revision, seed = p.seed] {
        Search out;
        out.revision = revision;
        // First with every wall there is and no ledge, up or down. As a rule the long walls are left out (they can
        // close a narrow way), and a pack lay behind one in the Volcano; and in the Forest one lay past a ledge
        // that looks like one to climb and is not. Then with ledges, and last as a rule.
        for (int look = 1; look <= 3; ++look) {
            host::nav::Settings how;   // as the hunters' own (mhfu_field.cpp)
            how.agent_radius = 60.0f;
            how.climb = look == 1 ? 0.0f : 320.0f;
            how.drop = look == 1 ? 0.0f : 1500.0f;   // the grid drops through walls (nav_grid.cpp, step 5)
            if (look <= 2) how.obstacle_max_extent = 1e30f;
            host::nav::NavGrid grid;
            grid.build(triangles, how);
            const auto way = [&](const host::Vec3 &a, const host::Vec3 &b) {   // how far to walk, < 0: no way
                std::vector<host::Vec3> path;
                if (!grid.find_path(a, b, path)) return -1.0f;
                float length = 0.0f;
                host::Vec3 at = a;
                for (const host::Vec3 &p : path) { length += std::hypot(p.x - at.x, p.z - at.z); at = p; }
                return length;
            };
            struct Spot { host::Vec3 at; bool beside; };   // beside: a few steps from where people gather
            std::vector<Spot> good;
            std::vector<Point> about = points;
            if (about.empty()) about.push_back({from, 800.0f});
            for (const Point &p : about) {
                // A plant, which one stands before. (The wide ones are ore, in a wall, with a wrong side.)
                host::Vec3 stand{};
                const bool plant = !points.empty() && p.r <= 250.0f && grid.snap(p.at, 200.0f, stand) && std::fabs(stand.y - p.at.y) < 100.0f;
                for (int k = 0; k < 32; ++k) {
                    const float a = static_cast<float>(k) * 6.2831853f / 16.0f, d = p.r + (k < 16 ? 200.0f : 420.0f);
                    host::Vec3 at{};
                    if (!grid.snap({p.at.x + d * std::sin(a), p.at.y, p.at.z + d * std::cos(a)}, 120.0f, at)) continue;
                    const auto near = [&](const host::Vec3 &o, float room) { return std::hypot(o.x - at.x, o.z - at.z) < room; };
                    if (near(from, 500.0f) || std::any_of(points.begin(), points.end(), [&](const Point &o) { return near(o.at, o.r + kReach); })) continue;
                    if (std::any_of(marks.begin(), marks.end(), [&](const host::Landmark &l) { return near(l.position, 450.0f); })) continue;
                    bool level = true;
                    for (int s = 0; s < 8 && level; ++s) {
                        host::Vec3 by{};
                        const float b = static_cast<float>(s) * 0.7853982f;
                        level = grid.snap({at.x + 80.0f * std::sin(b), at.y, at.z + 80.0f * std::cos(b)}, 10.0f, by) && std::fabs(by.y - at.y) < 14.0f;
                    }
                    if (!level) continue;
                    const float walk = plant ? way(stand, at) : -1.0f;
                    good.push_back({at, walk >= 0.0f && walk < d + 250.0f});
                }
            }
            // The first the player can reach, from one the seed names, beside a plant if there is one: in the
            // Forest one lay in a pocket between two of them. In some areas the way in on
            // one side does not lead to the rest of it (a ledge): then one by another way in or out, and only
            // when none can be reached from here (the ground by an exit may lie behind a wall).
            std::vector<host::Vec3> starts{from};
            for (const host::Landmark &l : marks)
                if (host::Vec3 at{}; l.kind == host::Landmark::Kind::Exit && grid.snap_main(l.position, 700.0f, 400.0f, at)) starts.push_back(at);
            for (const host::Vec3 &start : starts)
                for (const bool beside : {true, false})
                    for (std::size_t k = 0; k < good.size() && !out.there; ++k)
                        if (const Spot &s = good[(seed / 7u + k) % good.size()]; s.beside == beside && way(start, s.at) >= 0.0f) { out.there = true; out.at = s.at; }
            out.of = good.size();
            out.look = look;
            if (out.there) break;
        }
        return out;
    });
}

void settle(GuestMemory &m, Guild &g) {
    if (!g_trip.on || g_trip.settled) return;
    const std::uint32_t game = m.load32(kGame);
    if (in_ram(game)) g_trip.state = m.load8(game + kState);
    // 3 and 4 cleared, 5 and 6 failed: what was found is kept. 7: given up, and the game puts the pouch
    // back; not on a trip without a quest, whose finds are kept (mhfu_roam.cpp). 2: it never ended.
    const bool kept = (g_trip.state >= 3 && g_trip.state <= 6) || (g_trip.state == 7 && roam_kept());
    if (g_trip.at >= 0) {
        std::fprintf(stderr, "[pack] the trip is over (%d), %d taken: %s\n", g_trip.state, g_trip.got, g_trip.got == 0 ? "it lies there still" : kept ? "brought home" : "given back, it lies there still");
        if (g_trip.got > 0 && kept && pack_home(g, g_trip.map)) guild_note()("the player brings the hunters' pack home");
    }
    g_trip.settled = true;
}
void leave(GuestMemory &m, Guild &g) {
    settle(m, g);
    if (g_trip.got > 0) { g_found = g_trip.things; g_home_in = 600; }
    g.packs.player_map = -1;
    take_out(m);
    g_trip = {};
    g_shown = g_queued = g_torn = false;
    g_area = -1;
}

}  // namespace

void pack_saving(GuestMemory &m) {
    if (Guild *g = guild_live(); g != nullptr && g->packs.on && in_ram(m.load32(kGame)) && m.load8(m.load32(kGame) + kState) >= 3) settle(m, *g);
}
void pack_forget() { g_searched = -1; }

void pack_vblank(Runtime &rt, const WorldFrame &f) {
    Guild *g = guild_live();
    if (g == nullptr || !g->packs.on) return;
    GuestMemory &m = rt.memory();
    if (!f.hunt) {
        if (g_trip.on) leave(m, *g);
        g_torn = false;   // leaving the village frees objects too
        if (g_home_in > 0 && --g_home_in == 0) {
            const std::uint32_t home = m.load32(kGame) + kHome;
            std::string text;
            for (const int item : g_found) {
                int n = 0;
                for (std::uint32_t k = 0; k < kPouchPlaces; ++k) if (m.load16(home + 4u * k) == item) n += m.load16(home + 4u * k + 2u);
                text += " " + std::to_string(item) + "x" + std::to_string(n);
            }
            std::fprintf(stderr, "[pack] in the pouch at home:%s\n", text.c_str());
        }
        return;
    }
    if (g_torn || f.hunter == 0u || f.area < 0) return;
    const std::uint32_t game = m.load32(kGame), quest = m.load32(kQuest);
    if (!in_ram(game) || !in_ram(quest)) return;
    const int map = map_of(f.area);
    // Not in the school's arena, nor on a hunt with a pouch of its own: that one is taken away again.
    if (const std::uint32_t where = m.load32(game + kWhere), kind = m.load32(quest + 0x28u); map < 0 || (where & 4u) != 0u || (kind & 0x10u) != 0u) {
        static std::uint32_t said = 0u;
        if (said != m.load32(quest + 0x50u) + kind) { said = m.load32(quest + 0x50u) + kind; std::fprintf(stderr, "[pack] none on this hunt: map %d, 0x%X, 0x%X\n", map, where, kind); }
        return;
    }
    if (!g_hooked) hook_all(rt);
    if (f.area != g_area) {
        g_area = f.area;
        g_here = 0;
        g_trip.nowhere = false;
    }
    ++g_here;
    g_trip.on = true;
    g_trip.map = g->packs.player_map = map;
    // PSPRECOMP_MHFU_PACK_TOUR=1 (test, with PSPRECOMP_MHFU_PACK): it lies in whichever area the player comes to.
    static const bool tour = [] { const char *t = std::getenv("PSPRECOMP_MHFU_PACK_TOUR"); return t != nullptr && *t == '1'; }();
    if (tour && g_here == 1 && !g_search.valid() && hunt_maps()[static_cast<std::size_t>(map)].camp != map_by_day(f.area))
        for (GuildPack &o : g->packs.all)
            if (o.map == map && o.home == 0 && o.area != map_by_day(f.area)) {
                o.area = map_by_day(f.area);
                o.placed = false;
                ++o.at;
                take_out(m);
                g_trip.wrong = false;
            }
    const GuildPack *p = world_region() == 0 ? pack_on(*g, map) : nullptr;
    if (p == nullptr || g_trip.wrong) { g_shown = false; if (put_in(m)) storef(m, points_at() + 0xCu, 0.0f); return; }
    if (g_trip.settled) return;   // the quest is over
    if (g_trip.at != p->at) {
        const int is_on = g_trip.map;
        g_trip = {};
        g_trip.on = true;
        g_trip.map = is_on;
        g_trip.at = p->at;
        g_trip.things = pack_holds(*p).finder;
    }
    if (!put_in(m)) {
        if (!put_point(rt, p->area)) {
            g_trip.wrong = true;
            std::fprintf(stderr, "[pack] no place for it in this quest's file\n");
            return;
        }
        set_thing(m);
        std::fprintf(stderr, "[pack] one lies in area %d: %d, %d, %d\n", p->area, g_trip.things[0], g_trip.things[1], g_trip.things[2]);
    }
    watch_taking(m);
    // A hunt that was just lost here: not before they are carried off.
    const bool here = map_by_day(f.area) == p->area && g_here > 30 && g->time - p->at >= 8, there = here && p->placed && g_trip.next < pack::kTakes;
    if (there && !g_shown) std::fprintf(stderr, "[pack] seen at (%d, %d, %d)\n", p->x, p->y, p->z);
    g_shown = there;
    storef(m, points_at() + 0xCu, there || g_trip.asked > 0 ? kReach : 0.0f);
    if (p->placed) {
        const int at[3] = {p->x, p->y, p->z};
        for (std::uint32_t k = 0; k < 3u; ++k) { g_at[k] = static_cast<float>(at[k]); storef(m, points_at() + 4u * k, g_at[k]); }
        g_turn = static_cast<float>(p->seed % 360u);
    } else if (g_search.valid()) {
        if (g_search.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const Search found = g_search.get();
        std::fprintf(stderr, "[pack] a place in area %d: %s of %zu (look %d)\n", f.area, found.there ? "one" : "none", found.of, found.look);
        if (g_searched != p->at || !here) return;
        if (!found.there) { g_trip.nowhere = true; return; }
        if (pack_place(*g, p->party, p->at, f.area, static_cast<int>(found.at.x), static_cast<int>(found.at.y), static_cast<int>(found.at.z)))
            guild_note()("the pack in area " + std::to_string(p->area) + " lies at (" + std::to_string(p->x) + ", " + std::to_string(p->y) + ", " + std::to_string(p->z) + ")");
    } else if (here && g_here > 60 && !g_trip.nowhere) look_for_place(f, *p);
}

}  // namespace mhfu
