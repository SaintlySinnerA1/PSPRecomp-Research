// Lively Pokke (2026-12-19). Read from lobby_task.ovl (LEARNINGS, "Pokke
// villagers"):
//   - The spawn function (0x09ADBC50) builds a scene's villagers from a
//     per-scene table: counts u8 at 0x09B0AE80[scene], record arrays u32 at
//     0x09B0AE68[scene]; scene 1 is the village (16 records).
//   - A record is 24 bytes: +0 villager number, +1 +2 model bytes, +3 flags,
//     +4 u16 facing, +8 f32 scale, +12 f32, +16 u32 data pointer, +20 u32
//     script pointer.
//   - A script is a list of 20-byte steps {f32 x, y, z, u32 action, u32 arg}
//     ending in action 0xFFFFFFFF. Standing villagers have one step (the
//     action is their pose); villager 12 walks 0x76/0x7B pairs at three
//     points; 29 wanders four 0x8C points.
// The table lives in the overlay's data, so it is patched after every load
// of lobby_task, before the scene's villagers are built.

#include "mhfu_village.hpp"

#include "mhfu_overlays.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kTaskBase = 0x09A5F300u;
constexpr std::uint32_t kSceneCounts = 0x09B0AE80u;    // u8 per scene
constexpr std::uint32_t kSceneRecords = 0x09B0AE68u;   // u32 per scene
constexpr std::uint32_t kRecordSize = 24u;
constexpr std::uint32_t kRecordScript = 20u;
constexpr int kVillageScene = 1;
constexpr int kHallScene = 4;      // the Guild Hall (stage085)
constexpr std::uint32_t kNpcList = 0x09B23B3Cu;        // u32 pointers
constexpr std::uint32_t kNpcCount = 0x09B23B8Cu;
constexpr std::uint32_t kNpcPosition = 0x40u;
constexpr std::uint32_t kNpcNumber = 0x480u;
constexpr std::uint32_t kNpcRecord = 0x481u;
constexpr std::uint32_t kNpcStep = 0x4E0u;

bool lobby_resident() { return std::strstr(resident_overlay(0), "lobby_task") != nullptr; }

float loadf(const GuestMemory &m, std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); }

std::uint32_t scene_records(const GuestMemory &m, int scene) { return m.load32(kSceneRecords + scene * 4u); }
int scene_count(const GuestMemory &m, int scene) { return m.load8(kSceneCounts + scene); }

// PSPRECOMP_MHFU_VILLAGE_TEST="13=12,8=12/11": village record 13 takes record
// 12's script; "/11" also sets the record's flags byte (+3) to 0x11 (an
// experiment switch).
void apply_test(GuestMemory &m) {
    const char *spec = std::getenv("PSPRECOMP_MHFU_VILLAGE_TEST");
    if (spec == nullptr || *spec == 0) return;
    const std::uint32_t records = scene_records(m, kVillageScene);
    const int count = scene_count(m, kVillageScene);
    std::string s = spec;
    std::size_t at = 0;
    while (at < s.size()) {
        std::size_t end = s.find(',', at);
        if (end == std::string::npos) end = s.size();
        const std::string item = s.substr(at, end - at);
        at = end + 1;
        int to = -1, from = -1;
        unsigned flags = 0x100u;
        if (std::sscanf(item.c_str(), "%d=%d/%x", &to, &from, &flags) < 2) continue;
        if (to < 0 || from < 0 || to >= count || from >= count) continue;
        const std::uint32_t script = m.load32(records + from * kRecordSize + kRecordScript);
        m.store32(records + to * kRecordSize + kRecordScript, script);
        if (flags < 0x100u) m.store8(records + to * kRecordSize + 3u, static_cast<std::uint8_t>(flags));
        std::fprintf(stderr, "[village] test: record %d takes record %d's script 0x%08X\n", to, from, script);
    }
}

// Free guest memory while lobby_task is resident: the task region past its
// BSS (0x09B23C40) up to the sub region (0x09C19100) is unused and zero in
// the village (runs/farmdump 4300 and 9000 equal there).
constexpr std::uint32_t kModData = 0x09B40000u;
constexpr std::uint32_t kStepSize = 20u;
constexpr std::uint32_t kActionGo = 0x76u;    // villager 12's walk pair
constexpr std::uint32_t kActionPause = 0x7Bu;
constexpr std::uint32_t kScriptEnd = 0xFFFFFFFFu;

void put_step(GuestMemory &m, std::uint32_t at, float x, float y, float z, std::uint32_t action, std::uint32_t arg) {
    m.store32(at, std::bit_cast<std::uint32_t>(x));
    m.store32(at + 4u, std::bit_cast<std::uint32_t>(y));
    m.store32(at + 8u, std::bit_cast<std::uint32_t>(z));
    m.store32(at + 12u, action);
    m.store32(at + 16u, arg);
}

// PSPRECOMP_MHFU_VILLAGE_ROUTE="9:x,y,z;x,y,z;...|13:...": village record 9
// walks a new route (each point a go + pause pair, like villager 12), its
// "stays put" flag (+3 bit 0x04) cleared. A point "x,y,z,A" uses action A
// alone (hex). An experiment switch.
void apply_routes(GuestMemory &m) {
    const char *spec = std::getenv("PSPRECOMP_MHFU_VILLAGE_ROUTE");
    if (spec == nullptr || *spec == 0) return;
    const std::uint32_t records = scene_records(m, kVillageScene);
    const int count = scene_count(m, kVillageScene);
    std::uint32_t at = kModData;
    std::string s = spec;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t end = s.find('|', pos);
        if (end == std::string::npos) end = s.size();
        const std::string route = s.substr(pos, end - pos);
        pos = end + 1;
        int record = -1;
        const std::size_t colon = route.find(':');
        if (colon == std::string::npos || std::sscanf(route.c_str(), "%d", &record) != 1 || record < 0 || record >= count) continue;
        const std::uint32_t start = at;
        int points = 0;
        std::size_t p = colon + 1;
        while (p < route.size()) {
            std::size_t e = route.find(';', p);
            if (e == std::string::npos) e = route.size();
            float x = 0, y = 0, z = 0;
            unsigned action = 0u;
            const int got = std::sscanf(route.substr(p, e - p).c_str(), "%f,%f,%f,%x", &x, &y, &z, &action);
            p = e + 1;
            if (got < 3) continue;
            if (got == 4) { put_step(m, at, x, y, z, action, 0u); at += kStepSize; }
            else {
                put_step(m, at, x, y, z, kActionGo, 0u); at += kStepSize;
                put_step(m, at, x, y, z, kActionPause, 0u); at += kStepSize;
            }
            ++points;
        }
        put_step(m, at, 0.0f, 0.0f, 0.0f, kScriptEnd, kScriptEnd); at += kStepSize;
        const std::uint32_t rec = records + static_cast<std::uint32_t>(record) * kRecordSize;
        m.store32(rec + kRecordScript, start);
        m.store8(rec + 3u, static_cast<std::uint8_t>(m.load8(rec + 3u) & ~0x04u));
        std::fprintf(stderr, "[village] route: record %d walks %d points (script 0x%08X)\n", record, points, start);
        at = (at + 15u) & ~15u;
    }
}

// Appending villagers: the village's record array is copied into mod memory
// (once per load of lobby_task) and grows there, up to 40 records; each new
// record gets a one-step script in mod memory. Any scene's array can grow
// (the Guild Hall too): each has its own 0x400 bytes.
constexpr std::uint32_t kArray = kModData + 0x8000u;
constexpr std::uint32_t kAddScripts = kModData + 0xC000u;
constexpr int kMaxRecords = 40;
constexpr int kScenes = 6;
bool g_relocated[kScenes] = {};
std::uint32_t g_add_script = kAddScripts;

std::uint32_t scene_array(int scene) { return kArray + static_cast<std::uint32_t>(scene) * 0x400u; }

void relocate_records(GuestMemory &m, int scene) {
    if (g_relocated[scene]) return;
    const std::uint32_t records = scene_records(m, scene);
    const int count = scene_count(m, scene);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(count) * kRecordSize; i += 4u)
        m.store32(scene_array(scene) + i, m.load32(records + i));
    m.store32(kSceneRecords + static_cast<std::uint32_t>(scene) * 4u, scene_array(scene));
    g_relocated[scene] = true;
}

void reset_records() {
    for (bool &r : g_relocated) r = false;
    g_add_script = kAddScripts;
}

// Appends to scene into a copy of scene's record index (type 0x100: keep its
// type) standing at x, y, z with that record's first action (or action, when
// not 0). Returns the new record's index in scene into, or -1.
int append_record(GuestMemory &m, int into, int scene, int index, unsigned type, float x, float y, float z,
                  std::uint32_t action = 0u) {
    if (into < 0 || into >= kScenes || scene < 0 || scene >= kScenes || index < 0 || index >= scene_count(m, scene)) return -1;
    const std::uint32_t src = scene_records(m, scene) + static_cast<std::uint32_t>(index) * kRecordSize;
    relocate_records(m, into);
    const int count = scene_count(m, into);
    if (count >= kMaxRecords) return -1;
    const std::uint32_t dst = scene_array(into) + static_cast<std::uint32_t>(count) * kRecordSize;
    for (std::uint32_t i = 0; i < kRecordSize; i += 4u) m.store32(dst + i, m.load32(src + i));
    if (type < 0x100u) m.store8(dst, static_cast<std::uint8_t>(type));
    const std::uint32_t old_script = m.load32(src + kRecordScript);
    if (action == 0u) action = old_script ? m.load32(old_script + 12u) : 0x66u;
    put_step(m, g_add_script, x, y, z, action, 0u);
    put_step(m, g_add_script + kStepSize, 0.0f, 0.0f, 0.0f, kScriptEnd, kScriptEnd);
    m.store32(dst + kRecordScript, g_add_script);
    g_add_script += 2u * kStepSize;
    m.store8(kSceneCounts + static_cast<std::uint32_t>(into), static_cast<std::uint8_t>(count + 1));
    std::fprintf(stderr, "[village] add: scene %d record %d = scene %d record %d (type %02X, kind %u, action %X) at %.0f,%.0f,%.0f\n",
                 into, count, scene, index, m.load8(dst), m.load8(dst + 1u), action, x, y, z);
    return count;
}

// PSPRECOMP_MHFU_VILLAGE_ADD="2.9/0C@x,y,z|4>1.8@x,y,z#6A": appends to the
// village's records a copy of scene 2's record 9 (type set to 0x0C), standing
// at x,y,z with that record's first action; then to the Guild Hall (scene 4)
// a copy of the village's record 8 with action 0x6A ("!05" would also set
// its flags byte to 0x05). An experiment switch.
void apply_adds(GuestMemory &m) {
    const char *spec = std::getenv("PSPRECOMP_MHFU_VILLAGE_ADD");
    if (spec == nullptr || *spec == 0) return;
    std::string s = spec;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t end = s.find('|', pos);
        if (end == std::string::npos) end = s.size();
        const std::string item = s.substr(pos, end - pos);
        pos = end + 1;
        int scene = -1, index = -1, into = kVillageScene;
        unsigned type = 0x100u, action = 0u;
        float x = 0, y = 0, z = 0;
        const char *p = item.c_str();
        if (const char *gt = std::strchr(p, '>')) { into = std::atoi(p); p = gt + 1; }
        if (std::sscanf(p, "%d.%d", &scene, &index) != 2) continue;
        if (const char *hash = std::strchr(p, '#')) std::sscanf(hash + 1, "%x", &action);
        unsigned flags = 0x100u;
        if (const char *bang = std::strchr(p, '!')) std::sscanf(bang + 1, "%x", &flags);
        if (const char *slash = std::strchr(p, '/')) std::sscanf(slash + 1, "%x", &type);
        const char *at = std::strchr(p, '@');
        if (at == nullptr || std::sscanf(at + 1, "%f,%f,%f", &x, &y, &z) != 3) continue;
        const int added = append_record(m, into, scene, index, type, x, y, z, action);
        if (added >= 0 && flags < 0x100u)
            m.store8(scene_records(m, into) + static_cast<std::uint32_t>(added) * kRecordSize + 3u, static_cast<std::uint8_t>(flags));
    }
}

// Calling game functions from the host (on_vblank runs while the game waits
// for vblank): an isolated context on a scratch stack in mod memory.
constexpr std::uint32_t kGuestStack = 0x09B58000u;
constexpr std::uint32_t kGp = 0x089D3BA0u;
constexpr std::uint32_t kReturnSentinel = 0xFFFFFFF0u;
constexpr std::uint32_t kSetMotion = 0x09ABD208u;    // (npc, id, blend, speed, channel): field writes
constexpr std::uint32_t kSetPersonMotion = 0x09ABD1A0u;  // (npc, id, 0, 0): both channels (id, id + 100)
constexpr std::uint32_t kPlayMotion = 0x08863E70u;   // (npc + 0x80, motion data, speed, blend, 0)
constexpr std::uint32_t kMotionPackOwner = 0x09A4F204u;  // *(*this + 0x40): lobby motion pack

bool call_guest(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args, std::uint32_t *v0 = nullptr) {
    psprecomp::AllegrexContext ctx{};
    ctx.gpr[28] = kGp;
    ctx.gpr[29] = kGuestStack;
    ctx.gpr[31] = kReturnSentinel;
    int reg = 4;
    for (const std::uint32_t a : args) ctx.gpr[reg++] = a;
    if (!rt.invoke_isolated_aot(pc, ctx)) return false;
    if (v0 != nullptr) *v0 = ctx.gpr[2];
    return true;
}

// Plays motion id on a villager the way the game starts a script action
// (0x09ABBC58): set the id, look each channel's motion up through the
// villager's method (+0x20 in its table), hand it to the animation player at
// npc + 0x80. People (+0x1E8 0 or 1) play two channels at once, a pair from
// neighbouring pack groups (657 and 757); Felynes one.
bool play_motion(psprecomp::Runtime &rt, std::uint32_t npc, std::uint32_t id) {
    GuestMemory &m = rt.memory();
    const bool person = m.load8(npc + 0x1E8u) <= 1u && id < 1000u;
    if (!call_guest(rt, person ? kSetPersonMotion : kSetMotion, {npc, id, 0u, 0u, 0u})) return false;
    const std::uint32_t lookup = m.load32(m.load32(npc) + 0x20u);
    for (std::uint32_t channel = 0; channel < (person ? 2u : 1u); ++channel) {
        std::uint32_t data = 0u;
        const std::uint32_t channel_id = m.load16(npc + 0x324u + channel * 2u);
        if (!call_guest(rt, lookup, {npc, channel_id}, &data) || data == 0u) return false;
        if (!call_guest(rt, kPlayMotion, {npc + 0x80u, data, m.load16(npc + 0x32Cu + channel * 2u),
                                          static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(m.load16(npc + 0x334u + channel * 2u)))),
                                          channel}))
            return false;
    }
    return true;
}

// Valid motion ids in one group of the lobby pack (id = group * 100 + index).
std::vector<std::uint32_t> pack_group(const GuestMemory &m, std::uint32_t group) {
    std::vector<std::uint32_t> ids;
    const std::uint32_t owner = m.load32(kMotionPackOwner);
    if (owner == 0u) return ids;
    const std::uint32_t pack = m.load32(owner + 0x40u);
    if (pack == 0u) return ids;
    const std::uint32_t n = m.load32(pack + group * 8u), off = m.load32(pack + group * 8u + 4u);
    for (std::uint32_t i = 0; i < n && i < 100u; ++i)
        if (m.load32(pack + off + i * 4u) != 0xFFFFFFFFu) ids.push_back(group * 100u + i);
    return ids;
}

std::uint32_t npc_by_record(const GuestMemory &m, int record) {
    const std::uint32_t n = m.load32(kNpcCount);
    for (std::uint32_t i = 0; i < n && i < 64u; ++i) {
        const std::uint32_t npc = m.load32(kNpcList + i * 4u);
        if (npc >= 0x08800000u && npc < 0x0A000000u && m.load16(npc + 0x1E6u) == static_cast<std::uint32_t>(record)) return npc;
    }
    return 0u;
}

// PSPRECOMP_MHFU_VILLAGE_SWEEP="record,group,start,step": from vblank start,
// every step vblanks play the next valid motion of that pack group on that
// village record's villager (an experiment switch, for finding motions).
void motion_sweep(psprecomp::Runtime &rt, std::uint64_t vblank) {
    static int record = -1, group = 0;
    static long long start = 0, step = 0;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SWEEP"))
            if (std::sscanf(v, "%d,%d,%lld,%lld", &record, &group, &start, &step) != 4) record = -1;
    }
    if (record < 0 || step <= 0 || static_cast<long long>(vblank) < start || (static_cast<long long>(vblank) - start) % step != 0) return;
    const auto ids = pack_group(rt.memory(), static_cast<std::uint32_t>(group));
    const std::size_t k = static_cast<std::size_t>((static_cast<long long>(vblank) - start) / step);
    if (k >= ids.size()) return;
    const std::uint32_t npc = npc_by_record(rt.memory(), record);
    const bool ok = npc != 0u && play_motion(rt, npc, ids[k]);
    std::fprintf(stderr, "[village] sweep vblank=%llu record %d motion %u (%zu of %zu) %s\n",
                 static_cast<unsigned long long>(vblank), record, ids[k], k + 1, ids.size(), ok ? "playing" : "FAILED");
}

// ---- People who walk -------------------------------------------------
// The game has no walking action for people (the person behaviour, +0x1E8 0
// or 1, never leaves its first step), but their animations come from the
// lobby pack: people play a pair at once (channel 0 from an even group,
// channel 1 the same index + 100). Motion 2 (+102) is a plain walk whose root
// motion moves the villager itself, about 1.5 units a vblank the way it faces
// (vmc2 against vmc620). So the mod steers: each vblank it turns the villager
// (+0x1F4, u16, 0x10000 a turn) toward its next point, puts it on the floor and
// keeps the game's copies of its position in step; at a point it stands for a
// while in the motion the game gave it.
constexpr std::uint32_t kNpcFacing = 0x1F4u;
constexpr std::uint32_t kNpcMotion = 0x324u;
constexpr std::uint32_t kFloorHitsPointer = 0x09D19A94u;  // "HITS" block + 8
constexpr std::uint32_t kTriangleSize = 56u;

// A route point: stand > 0 stops there that many vblanks, in motion pose
// (-1: the villager's own) and turned to face (-1: as it came; 0x10000 a
// full turn, 0 faces +z, 0x4000 +x).
struct Point { float x, z; int stand = 0; int pose = -1; int face = -1; };

// Places villagers walk between: nodes joined by straight walks that were
// seen to work. A node with stand_max > 0 is a spot to stop at (for a random
// time in [stand_min, stand_max], facing face unless -1); the others are
// waypoints. Routes are found on the graph (fewest nodes).
struct Node { float x, z; int stand_min = 0, stand_max = 0; int face = -1; };
struct Graph {
    std::vector<Node> nodes;
    std::vector<std::vector<int>> links;
    Graph(std::vector<Node> n, const std::vector<std::array<int, 2>> &edges) : nodes(std::move(n)), links(nodes.size()) {
        for (const auto &e : edges) { links[e[0]].push_back(e[1]); links[e[1]].push_back(e[0]); }
    }
};

// One random generator per load of lobby_task, seeded from
// PSPRECOMP_MHFU_VILLAGE_SEED (tests) or else from the clock, so every visit
// differs and a logged seed can be replayed.
std::mt19937 g_rng;
int rand_in(int lo, int hi) { return hi <= lo ? lo : std::uniform_int_distribution<int>(lo, hi)(g_rng); }

// Plans are kept by scene and record: plan_key(scene, record).
constexpr int plan_key(int scene, int record) { return scene * 64 + record; }

struct Plan {
    std::vector<Point> route;  // a fixed loop (no graph)
    bool trip = false;
    int away = 0;
    int delay = 60;      // vblanks before the first step
    // Random walks: with a graph, the villager goes from spot to spot (spots:
    // the nodes it may stop at), each time to a random one by the graph's
    // route. A trip's walker comes in at node gate, visits visits_min to
    // visits_max random spots, goes back out and is away a random time.
    const Graph *graph = nullptr;
    std::vector<int> spots;
    int gate = -1;
    int visits_min = 1, visits_max = 1;
    int away_min = 0, away_max = 0;
};

// The route (node positions) from node a to node b, a left out; b stands at
// its spot time.
std::vector<Point> graph_route(const Graph &g, int a, int b) {
    std::vector<int> from(g.nodes.size(), -1);
    std::deque<int> todo{a};
    from[a] = a;
    while (!todo.empty() && from[b] < 0) {
        const int n = todo.front();
        todo.pop_front();
        for (int k : g.links[n]) if (from[k] < 0) { from[k] = n; todo.push_back(k); }
    }
    std::vector<Point> out;
    if (from[b] < 0) return out;
    for (int n = b; n != a; n = from[n]) out.push_back(Point{g.nodes[n].x, g.nodes[n].z});
    std::reverse(out.begin(), out.end());
    const Node &end = g.nodes[b];
    out.back().stand = rand_in(end.stand_min, end.stand_max);
    out.back().face = end.face;
    return out;
}

int random_spot(const std::vector<int> &spots, int not_this) {
    if (spots.empty()) return not_this;
    for (int tries = 0; tries < 8; ++tries) {
        const int s = spots[static_cast<std::size_t>(rand_in(0, static_cast<int>(spots.size()) - 1))];
        if (s != not_this) return s;
    }
    return spots.front();
}

// A trip: in at the gate, a few random spots, out at the gate. The route's
// first point is the gate (where it appears), its last the gate (where it
// goes away).
std::vector<Point> trip_route(const Plan &p) {
    const Graph &g = *p.graph;
    std::vector<Point> out{Point{g.nodes[p.gate].x, g.nodes[p.gate].z}};
    int at = p.gate;
    const int visits = rand_in(p.visits_min, p.visits_max);
    for (int v = 0; v < visits; ++v) {
        const int to = random_spot(p.spots, at);
        for (const Point &q : graph_route(g, at, to)) out.push_back(q);
        at = to;
    }
    std::vector<Point> back = graph_route(g, at, p.gate);
    if (!back.empty()) back.back().stand = 0;
    for (const Point &q : back) out.push_back(q);
    return out;
}

int nearest_node(const Graph &g, float x, float z) {
    int best = 0;
    float bd = 1e30f;
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
        const float dx = g.nodes[i].x - x, dz = g.nodes[i].z - z, d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = static_cast<int>(i); }
    }
    return best;
}
struct Walker {
    int record = -1;     // the village record it walks for
    std::vector<Point> route;
    bool trip = false;   // walks the route once, then is away (hidden) for a while and comes back
    int away = 0;        // vblanks a trip's walker stays away
    std::size_t next = 0;
    int pause = 0;       // vblanks left standing (or away)
    bool walking = false;
    bool hidden = false;
    std::uint32_t pose = 1u;   // the motion the game gave it
    bool pose_known = false;
    std::uint16_t facing = 0;  // as last written
    bool steering = false;
    float best = 1e9f;   // nearest it has come to the point it walks to
    int stalled = 0;     // vblanks without getting nearer
    float last_x = 0.0f, last_z = 0.0f;  // where the mod left it last vblank
    bool moved = false;
    bool talking = false;
    Plan plan;           // what it was given (random walks: its graph and spots)
    int at = -1;         // a random walker: the node it is at or walking to
};
std::map<std::uint32_t, Walker> g_walkers;  // by villager object
std::map<int, Plan> g_plans;                // by village record

float env_float(const char *name, float fallback) {
    const char *v = std::getenv(name);
    return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : fallback;
}

// The floor's height under (x, z): the village floor triangles (skipping the
// skirt out to the collision box), the one nearest the height given.
bool floor_height(const GuestMemory &m, float x, float z, float near_y, float &out) {
    const std::uint32_t hits = m.load32(kFloorHitsPointer) - 8u;
    if (hits < 0x08800000u || hits >= 0x0A000000u || m.load32(hits) != 0x53544948u) return false;
    const std::uint32_t mesh = m.load32(hits + 0x24u), end = hits + m.load32(hits + 4u);
    if (mesh <= hits || end <= mesh || (end - mesh) / kTriangleSize > 20000u) return false;
    bool found = false;
    for (std::uint32_t a = mesh; a + kTriangleSize <= end; a += kTriangleSize) {
        float v[9];
        for (int k = 0; k < 9; ++k) v[k] = loadf(m, a + 4u + k * 4u);
        const float d0x = v[3] - v[0], d0z = v[5] - v[2], d1x = v[6] - v[0], d1z = v[8] - v[2];
        const float den = d0x * d1z - d1x * d0z;
        if (std::fabs(den) < 1e-3f || std::fabs(d0x) > 3000.0f || std::fabs(d0z) > 3000.0f || std::fabs(d1x) > 3000.0f ||
            std::fabs(d1z) > 3000.0f)
            continue;
        const float px = x - v[0], pz = z - v[2];
        const float s = (px * d1z - d1x * pz) / den, u = (d0x * pz - px * d0z) / den;
        if (s < -0.001f || u < -0.001f || s + u > 1.001f) continue;
        const float y = v[1] + s * (v[4] - v[1]) + u * (v[7] - v[1]);
        if (!found || std::fabs(y - near_y) < std::fabs(out - near_y)) out = y;
        found = true;
    }
    return found;
}

// PSPRECOMP_MHFU_VILLAGE_PEOPLE="11:x,z;x,z|4.8:x,z,stand,pose,face": people
// who walk these points in a loop, standing 240 vblanks at each (village
// records, or scene.record; a point may give its stand, pose and facing, as
// in Point). An experiment switch; the built-in plan is apply_plan.
void parse_people() {
    const char *spec = std::getenv("PSPRECOMP_MHFU_VILLAGE_PEOPLE");
    if (spec == nullptr) return;
    std::string s = spec;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t end = s.find('|', pos);
        if (end == std::string::npos) end = s.size();
        const std::string item = s.substr(pos, end - pos);
        pos = end + 1;
        int record = -1, scene = kVillageScene;
        const std::size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        if (std::sscanf(item.c_str(), "%d.%d", &scene, &record) != 2) {
            scene = kVillageScene;
            if (std::sscanf(item.c_str(), "%d", &record) != 1) continue;
        }
        std::vector<Point> route;
        std::size_t p = colon + 1;
        while (p < item.size()) {
            std::size_t e = item.find(';', p);
            if (e == std::string::npos) e = item.size();
            Point pt{};
            pt.stand = 240;
            if (std::sscanf(item.substr(p, e - p).c_str(), "%f,%f,%d,%d,%i", &pt.x, &pt.z, &pt.stand, &pt.pose, &pt.face) >= 2) route.push_back(pt);
            p = e + 1;
        }
        if (!route.empty()) g_plans[plan_key(scene, record)] = Plan{route, false, 0, 60};
    }
}

void put_villager(GuestMemory &m, std::uint32_t npc, float x, float y, float z) {
    // The game keeps copies of where the villager stands (+0x200, +0x210,
    // +0x260, +0x490: all the spawn point while it never moves) and puts it
    // back there when the hunter comes near (vpeopleD dumps), so the copies
    // move with it.
    for (const std::uint32_t at : {kNpcPosition, 0x200u, 0x210u, 0x260u, 0x490u}) {
        m.store32(npc + at, std::bit_cast<std::uint32_t>(x));
        m.store32(npc + at + 4u, std::bit_cast<std::uint32_t>(y));
        m.store32(npc + at + 8u, std::bit_cast<std::uint32_t>(z));
    }
}

// Away (out on a quest): far below and outside the village, where no hunter
// walks near enough to see a talk bubble or a shadow.
constexpr float kHiddenDepth = 6000.0f;
constexpr float kHiddenX = 0.0f, kHiddenZ = 0.0f;
// While the hunter talks to a villager: lobby_task's word at 0x09B100C8 is 1
// (0 otherwise; vtalkE, two talks against three quiet dumps), and 0x09D16868
// holds the villager talked to (it keeps the last one after the talk).
constexpr std::uint32_t kTalkOpen = 0x09B100C8u;
constexpr std::uint32_t kTalkTarget = 0x09D16868u;
constexpr float kRootSpeed = 1.5f;  // motion 2's root motion a vblank (vmc2)  // a trip's walker while away: under the village

void walk_people(psprecomp::Runtime &rt) {
    GuestMemory &m = rt.memory();
    // Extra speed the mod adds (0: the animation's own root motion only).
    static const float speed = env_float("PSPRECOMP_MHFU_VILLAGE_WALK_SPEED", 0.0f);
    static const std::uint32_t walk_motion = static_cast<std::uint32_t>(env_float("PSPRECOMP_MHFU_VILLAGE_WALK_MOTION", 2.0f));
    constexpr float kArrive = 40.0f;
    if (g_plans.empty()) return;
    // A new scene (the house and back, a quest) builds new villager objects,
    // maybe at the old addresses: start over.
    static std::uint32_t seen_changes = 0u;
    if (overlay_changes() != seen_changes) { seen_changes = overlay_changes(); g_walkers.clear(); }
    const std::uint32_t n = m.load32(kNpcCount);
    for (std::uint32_t i = 0; i < n && i < 64u; ++i) {
        const std::uint32_t npc = m.load32(kNpcList + i * 4u);
        if (npc < 0x08800000u || npc >= 0x0A000000u) continue;
        if (m.load8(npc + 0x1E8u) > 1u) continue;  // people only
        // Which scene's villager: lobby_task's scenes (village, house, Guild
        // Hall) share record indices. A person's script never advances, so
        // its step is its record's script.
        const int index = static_cast<int>(m.load16(npc + 0x1E6u));
        auto plan = g_plans.end();
        for (int scene = 0; scene < kScenes && plan == g_plans.end(); ++scene) {
            const auto found = g_plans.find(plan_key(scene, index));
            if (found == g_plans.end() || index >= scene_count(m, scene)) continue;
            const std::uint32_t record = scene_records(m, scene) + static_cast<std::uint32_t>(index) * kRecordSize;
            if (m.load32(npc + kNpcStep) == m.load32(record + kRecordScript)) plan = found;
        }
        if (plan == g_plans.end() || (plan->second.route.empty() && plan->second.graph == nullptr)) continue;
        Walker &w = g_walkers[npc];
        if (w.record != plan->first) w = Walker{};
        if (w.route.empty()) {
            w.record = plan->first;
            w.plan = plan->second;
            w.trip = plan->second.trip;
            w.away = plan->second.away;
            w.pause = plan->second.delay;
            if (w.plan.graph != nullptr && w.trip) {
                w.route = trip_route(w.plan);
                w.hidden = true;           // out on a quest until its delay is over
            } else if (w.plan.graph != nullptr) {
                w.at = nearest_node(*w.plan.graph, loadf(m, npc + kNpcPosition), loadf(m, npc + kNpcPosition + 8u));
                const int to = random_spot(w.plan.spots, w.at);
                w.route = graph_route(*w.plan.graph, w.at, to);
                w.at = to;
                if (w.route.empty()) w.route = {Point{w.plan.graph->nodes[w.at].x, w.plan.graph->nodes[w.at].z, 240}};
            } else {
                w.route = plan->second.route;
                w.hidden = w.trip && w.pause > 600;  // a hunter still out on a quest
            }
            w.next = w.trip ? 1u : 0u;
        }
        if (!w.pose_known) { w.pose = m.load16(npc + kNpcMotion); w.pose_known = true; }
        const float x = loadf(m, npc + kNpcPosition), y = loadf(m, npc + kNpcPosition + 4u), z = loadf(m, npc + kNpcPosition + 8u);
        if (w.hidden) {
            const Point &home = w.route.front();
            if (w.pause > 0) {
                --w.pause;
                put_villager(m, npc, kHiddenX, -kHiddenDepth, kHiddenZ);
                continue;
            }
            float fy = -700.0f;
            floor_height(m, home.x, home.z, -700.0f, fy);
            put_villager(m, npc, home.x, fy, home.z);
            if (w.plan.graph != nullptr) w.route = trip_route(w.plan);   // somewhere else this time
            std::fprintf(stderr, "[village] scene %d record %d back in the %s\n", w.record / 64, w.record % 64,
                         w.record / 64 == kHallScene ? "Guild Hall" : "village");
            w.hidden = false;
            w.next = 1u;
            continue;
        }
        // Being talked to: it stands (the game turns it to the hunter) until
        // the conversation closes, then a moment more.
        if (m.load32(kTalkOpen) != 0u && m.load32(kTalkTarget) == npc) {
            if (w.walking) { play_motion(rt, npc, w.pose); w.walking = false; }
            if (!w.talking) std::fprintf(stderr, "[village] scene %d record %d stops to talk\n", w.record / 64, w.record % 64);
            w.talking = true;
            w.steering = false;
            w.moved = false;
            w.pause = std::max(w.pause, 120);
            continue;
        }
        w.talking = false;
        // The game turned it (toward the hunter, to talk): it stops and stands.
        if (w.steering && m.load16(npc + kNpcFacing) != w.facing) {
            w.steering = false;
            if (w.walking) { play_motion(rt, npc, w.pose); w.walking = false; }
            w.pause = 240;
            continue;
        }
        if (w.pause > 0) { --w.pause; continue; }
        const Point target = w.route[w.next % w.route.size()];
        const float dx = target.x - x, dz = target.z - z, dist = std::sqrt(dx * dx + dz * dz);
        // Blocked (a wall, a villager, the hunter): after 90 vblanks without
        // getting nearer it counts as there.
        if (w.walking && dist < w.best - 4.0f) { w.best = dist; w.stalled = 0; }
        else if (w.walking && ++w.stalled > 90) w.best = 0.0f;
        if (dist <= std::max(speed, kArrive) || (w.walking && w.stalled > 90)) {
            w.best = 1e9f;
            w.stalled = 0;
            const bool last = w.next + 1u >= w.route.size();
            w.next = (w.next + 1u) % w.route.size();
            if (last && !w.trip && w.plan.graph != nullptr) {   // there: choose the next spot
                const int to = random_spot(w.plan.spots, w.at);
                std::vector<Point> leg = graph_route(*w.plan.graph, w.at, to);
                if (!leg.empty()) { w.route = std::move(leg); w.at = to; }
                w.next = 0u;
            }
            if (w.trip && last) {   // gone out of the village: away for a while
                std::fprintf(stderr, "[village] scene %d record %d out on a quest\n", w.record / 64, w.record % 64);
                w.hidden = true;
                w.pause = w.plan.graph != nullptr ? rand_in(w.plan.away_min, w.plan.away_max) : w.away;
                w.walking = false;
                w.steering = false;
                w.moved = false;
                play_motion(rt, npc, w.pose);
                put_villager(m, npc, kHiddenX, -kHiddenDepth, kHiddenZ);
                continue;
            }
            if (target.stand > 0) {
                w.pause = target.stand;
                w.walking = false;
                w.steering = false;
                w.moved = false;
                play_motion(rt, npc, target.pose >= 0 ? static_cast<std::uint32_t>(target.pose) : w.pose);
                if (target.face >= 0) {
                    m.store16(npc + kNpcFacing, static_cast<std::uint16_t>(target.face));
                    m.store16(npc + 0x4D2u, static_cast<std::uint16_t>(target.face));
                }
                continue;
            }
        }
        const Point aim = w.route[w.next % w.route.size()];
        const float ax = aim.x - x, az = aim.z - z;
        if (!w.walking) { play_motion(rt, npc, walk_motion); w.walking = true; }
        const float len = std::sqrt(ax * ax + az * az);
        // The walk's root motion moves it about 1.5 a vblank, but only while
        // the game animates it: far from the hunter (about 1800 on, vhunt8g)
        // the game stops, so when it has not moved since the last vblank the
        // mod moves it.
        float step = speed;
        if (w.moved && std::fabs(x - w.last_x) + std::fabs(z - w.last_z) < 0.3f) step = std::max(step, kRootSpeed);
        const float nx = len > 0.0f ? x + ax / len * step : x, nz = len > 0.0f ? z + az / len * step : z;
        float ny = y;
        static const bool floor = std::getenv("PSPRECOMP_MHFU_VILLAGE_NO_FLOOR") == nullptr;
        if (floor) floor_height(m, nx, nz, y, ny);
        put_villager(m, npc, nx, ny, nz);
        w.last_x = nx;
        w.last_z = nz;
        w.moved = true;
        const float turn = std::atan2(ax, az) * (32768.0f / 3.14159265f);
        w.facing = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(turn)) & 0xFFFF);
        m.store16(npc + kNpcFacing, w.facing);
        m.store16(npc + 0x4D2u, w.facing);  // the facing it returns to after a talk
        w.steering = true;
    }
}

// ---- The plan (PSPRECOMP_MHFU_VILLAGE=1) ---------------------------------
// Who walks where. Village records (scene 1): 10 and 11 the two women who
// chat in the plaza, 8 the hunter (body kind 3, armoured), 12 a Felyne that
// walks by the game's own script, 1 the store (stays), 3 a man (kind 1).
// Routes are on the floor the hunter's own test routes cross (route_area1);
// past the Elder the departure zone ends at a wall (villagers collide with
// walls: one put beyond it at (9400, 8100) never got in, vplanA), so the
// hunters come in and go out at the zone's edge, (9640, 8300).
constexpr int kRecordHunter = 8, kRecordMan = 3, kRecordFelyne = 12;
constexpr unsigned kTypeHunter = 0x08u, kTypeChat = 0x0Au;  // talk lines: the hunter's, the women's

// The village's places. Nodes 0..6 are the main street from the departure
// zone's edge (0, where hunters come in and go out) up to the plaza; the
// rest are plaza spots and waypoints. Every link is a straight walk taken by
// an earlier fixed route (vplanD, vroot) or a short one across the open
// plaza; a villager blocked on one counts as there after 90 vblanks.
const Graph kVillage{
    {
        {9640, 8300}, {9800, 8380}, {10027, 8438}, {10150, 8600}, {10195, 8900}, {10170, 9127}, {10285, 9290},  // 0-6 street
        {10450, 9300, 300, 900},    // 7 store front
        {10310, 9560},              // 8
        {10320, 9850, 200, 600},    // 9 plaza middle
        {10330, 10250, 200, 500},   // 10 below the house path
        {10000, 9500, 150, 400},    // 11
        {10700, 9500, 100, 300},    // 12
        {10700, 10100, 200, 500},   // 13
        {9909, 9873, 200, 600},     // 14 where the women chat
        {10300, 10150, 150, 400},   // 15
        {10550, 9900},              // 16
        {10250, 9650, 150, 300},    // 17
        {10089, 9873, 200, 500},    // 18 where the women chat
        {11050, 10150, 250, 600},   // 19 by the farm path
        {10700, 10230},             // 20
        {10450, 9650, 200, 500},    // 21
    },
    {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 6}, {6, 7}, {6, 8}, {7, 12}, {7, 21}, {8, 9}, {9, 10}, {11, 12}, {12, 13},
     {13, 14}, {14, 11}, {15, 16}, {16, 17}, {17, 18}, {18, 15}, {19, 20}, {20, 10}, {10, 21}, {21, 19}, {14, 18}, {10, 15},
     {13, 20}, {13, 16}, {17, 21}, {17, 8}, {9, 17}, {9, 18}, {11, 8}, {12, 21}},
};
const std::vector<int> kVillageSpots = {7, 9, 10, 11, 13, 14, 15, 17, 18, 19, 21};
constexpr int kVillageGate = 0;

// A Felyne walk the game itself runs: go + pause pairs at each point.
void felyne_route(GuestMemory &m, int record, const std::vector<std::array<float, 3>> &points) {
    if (record < 0) return;
    const std::uint32_t start = g_add_script;
    for (const auto &p : points) {
        put_step(m, g_add_script, p[0], p[1], p[2], kActionGo, 0u); g_add_script += kStepSize;
        put_step(m, g_add_script, p[0], p[1], p[2], kActionPause, 0u); g_add_script += kStepSize;
    }
    put_step(m, g_add_script, 0.0f, 0.0f, 0.0f, kScriptEnd, kScriptEnd); g_add_script += kStepSize;
    const std::uint32_t rec = scene_records(m, kVillageScene) + static_cast<std::uint32_t>(record) * kRecordSize;
    m.store32(rec + kRecordScript, start);
    m.store8(rec + 3u, static_cast<std::uint8_t>(m.load8(rec + 3u) & ~0x04u));
}

bool plan_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE");
        return v != nullptr && *v != 0 && *v != '0';
    }();
    return on;
}

// The Guild Hall (scene 4, stage085): hunters at the table, one who comes in
// to read the quest board and check in at the counter, one who wanders.
// Type 8 (the village's "Hunter") does not spawn here (0x09ADC578 allows it
// in area 0x8B only), and the hall's other types open the Guild Manager's,
// the shop's or Treshi's menus; 0x13 is the rival hunter's talk, the one
// that fits a hunter (vhallT13 against vhallT0E, vhallT11, vhallN).
// Seats: the table's benches run north-south at x 4800 (west, facing +x)
// and x 5025 (east, facing -x), z 5260 and 5460; pose 609 sits there eating
// (vhallSeat2; 604 slides off by itself). The hall's camera looks -z.
constexpr unsigned kTypeRival = 0x13u;
// Not village record 5 (another hunter look): its villager is behaviour class
// 1, whose own motion bank is not loaded in the hall: the game crashed in its
// motion player there (vhallPlan, guest_pc 0x088637C4). All use record 8.
constexpr int kRecordHunterB = kRecordHunter;
constexpr int kPoseSit = 609;

// The hall's places: 0 the door (in and out), the quest board (3, 6), the
// counter (5), the north wall by the shop (7), Treshi's corner (8).
const Graph kHall{
    {
        {4500, 5700},                    // 0 door
        {4560, 5300}, {4620, 4800},      // 1, 2
        {4650, 4720, 300, 700, 0x8000},  // 3 quest board
        {4350, 5000},                    // 4
        {4250, 5250, 300, 600, 0xC000},  // 5 counter
        {4820, 4780, 250, 500, 0x8000},  // 6 quest board, east end
        {5300, 4850, 300, 600, 0x8000},  // 7 north wall
        {5450, 5450, 200, 500},          // 8 Treshi's corner
    },
    {{0, 1}, {1, 2}, {2, 3}, {3, 6}, {2, 4}, {4, 5}, {1, 5}, {6, 7}, {7, 8}, {3, 4}},
};
const std::vector<int> kHallSpots = {3, 5, 6, 7, 8};

void apply_hall_plan(GuestMemory &m) {
    // One to three of the table's four seats taken, at random.
    struct Seat { float x, z; int face; };
    std::vector<Seat> seats = {{5025, 5460, 0xC000}, {4800, 5260, 0x4000}, {5025, 5260, 0xC000}, {4800, 5460, 0x4000}};
    std::shuffle(seats.begin(), seats.end(), g_rng);
    const int sitting = rand_in(1, 3);
    for (int k = 0; k < sitting; ++k) {
        const Seat &s = seats[static_cast<std::size_t>(k)];
        const int r = append_record(m, kHallScene, kVillageScene, kRecordHunterB, kTypeRival, s.x, 4.0f, s.z);
        if (r >= 0) g_plans[plan_key(kHallScene, r)] = Plan{{{s.x, s.z, 100000, kPoseSit, s.face}}, false, 0, rand_in(10, 60)};
    }
    // One or two come in, see to their business and go out again.
    const int visitors = rand_in(1, 2);
    for (int k = 0; k < visitors; ++k) {
        const int r = append_record(m, kHallScene, kVillageScene, kRecordHunterB, kTypeRival, 4500.0f, 4.0f, 5700.0f);
        if (r < 0) continue;
        Plan p;
        p.trip = true;
        p.delay = rand_in(60, 1800);
        p.graph = &kHall;
        p.spots = kHallSpots;
        p.gate = 0;
        p.visits_min = 1; p.visits_max = 3;
        p.away_min = 900; p.away_max = 2700;
        g_plans[plan_key(kHallScene, r)] = p;
    }
    // Maybe one who stays and wanders.
    const int wanderers = rand_in(0, 1);
    for (int k = 0; k < wanderers; ++k) {
        const int start = random_spot(kHallSpots, -1);
        const Node &n = kHall.nodes[static_cast<std::size_t>(start)];
        const int r = append_record(m, kHallScene, kVillageScene, kRecordHunter, kTypeRival, n.x, 4.0f, n.z);
        if (r < 0) continue;
        Plan p;
        p.delay = rand_in(30, 400);
        p.graph = &kHall;
        p.spots = kHallSpots;
        g_plans[plan_key(kHallScene, r)] = p;
    }
    std::fprintf(stderr, "[village] hall plan: %d sitting, %d coming and going, %d wandering; Guild Hall has %d records\n",
                 sitting, visitors, wanderers, scene_count(m, kHallScene));
}

void apply_plan(GuestMemory &m) {
    if (!plan_enabled()) return;
    std::uint32_t seed = 0u;
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SEED"); v != nullptr && *v != 0) seed = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 0));
    else seed = std::random_device{}();
    g_rng.seed(seed);
    std::fprintf(stderr, "[village] seed %u\n", seed);
    auto roam = [](int delay_max) {
        Plan p;
        p.delay = rand_in(30, delay_max);
        p.graph = &kVillage;
        p.spots = kVillageSpots;
        return p;
    };
    // The two women walk the plaza from spot to spot.
    g_plans[plan_key(kVillageScene, 10)] = roam(300);
    g_plans[plan_key(kVillageScene, 11)] = roam(300);
    // One to three hunters come in by the gate, see the village and go out
    // again on a quest; when each first comes, and for how long it is away,
    // is random.
    const int hunters = rand_in(1, 3);
    for (int k = 0; k < hunters; ++k) {
        const int r = append_record(m, kVillageScene, kVillageScene, kRecordHunter, kTypeHunter, 9640.0f, -959.0f, 8300.0f);
        if (r < 0) continue;
        Plan p;
        p.trip = true;
        p.delay = rand_in(60, 2400);
        p.graph = &kVillage;
        p.spots = kVillageSpots;
        p.gate = kVillageGate;
        p.visits_min = 1; p.visits_max = 3;
        p.away_min = 1200; p.away_max = 3600;
        g_plans[plan_key(kVillageScene, r)] = p;
    }
    // One or two more people about the plaza: copies of the man (record 3)
    // or of the women (10, 11), with the women's talk.
    const int people = rand_in(1, 2);
    for (int k = 0; k < people; ++k) {
        const int looks[] = {kRecordMan, 10, 11};
        const int look = looks[rand_in(0, 2)];
        const int start = random_spot(kVillageSpots, -1);
        const Node &n = kVillage.nodes[static_cast<std::size_t>(start)];
        const int r = append_record(m, kVillageScene, kVillageScene, look, kTypeChat, n.x, -704.0f, n.z);
        if (r >= 0) g_plans[plan_key(kVillageScene, r)] = roam(600);
    }
    // One more Felyne, walked by the game round three random plaza spots.
    const int felyne = append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, 10450.0f, -704.0f, 9650.0f);
    std::vector<std::array<float, 3>> cat;
    for (int k = 0, at = -1; k < 3; ++k) {
        at = random_spot(kVillageSpots, at);
        const Node &n = kVillage.nodes[static_cast<std::size_t>(at)];
        cat.push_back({n.x, -704.0f, n.z});
    }
    felyne_route(m, felyne, cat);
    int village_walkers = 0;
    for (const auto &p : g_plans) village_walkers += p.first / 64 == kVillageScene ? 1 : 0;
    std::fprintf(stderr, "[village] plan: %d hunters, %d more people, %d walkers; village has %d records\n",
                 hunters, people, village_walkers, scene_count(m, kVillageScene));
    apply_hall_plan(m);
}

std::uint64_t g_vblank = 0u;

} // namespace

void village_overlay_loaded(GuestMemory &memory, std::uint32_t base) {
    if (base != kTaskBase || !lobby_resident()) return;
    std::fprintf(stderr, "[village] lobby_task loaded: village has %d records at 0x%08X\n",
                 scene_count(memory, kVillageScene), scene_records(memory, kVillageScene));
    g_walkers.clear();
    g_plans.clear();
    reset_records();
    parse_people();
    apply_plan(memory);
    apply_adds(memory);
    apply_test(memory);
    apply_routes(memory);
}

// The scene a live villager was spawned for, or -1: its record index is
// shared between lobby_task's scenes, its script step tells them apart (a
// person's never advances).
int npc_scene(const GuestMemory &m, std::uint32_t npc) {
    const int index = static_cast<int>(m.load16(npc + 0x1E6u));
    for (int scene = 0; scene < kScenes; ++scene) {
        if (index >= scene_count(m, scene)) continue;
        const std::uint32_t record = scene_records(m, scene) + static_cast<std::uint32_t>(index) * kRecordSize;
        if (m.load32(npc + kNpcStep) == m.load32(record + kRecordScript)) return scene;
    }
    return -1;
}

// PSPRECOMP_MHFU_VILLAGE_RETYPE="4.9=8": after it spawns, scene 4's record 9
// gets talk identity 8 (object +0x480). An experiment switch: a record's own
// type decides whether it spawns in a scene, the object's what it says.
void apply_retype(GuestMemory &m) {
    static const std::vector<std::array<int, 3>> list = [] {
        std::vector<std::array<int, 3>> out;
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_RETYPE");
        for (const char *p = v; p != nullptr && *p != 0;) {
            int scene = 0, record = 0;
            unsigned type = 0;
            if (std::sscanf(p, "%d.%d=%x", &scene, &record, &type) == 3) out.push_back({scene, record, static_cast<int>(type)});
            p = std::strchr(p, ',');
            if (p != nullptr) ++p;
        }
        return out;
    }();
    if (list.empty()) return;
    const std::uint32_t n = m.load32(kNpcCount);
    for (std::uint32_t i = 0; i < n && i < 64u; ++i) {
        const std::uint32_t npc = m.load32(kNpcList + i * 4u);
        if (npc < 0x08800000u || npc >= 0x0A000000u) continue;
        for (const auto &e : list)
            if (m.load16(npc + 0x1E6u) == e[1] && npc_scene(m, npc) == e[0]) m.store8(npc + 0x480u, static_cast<std::uint8_t>(e[2]));
    }
}

void village_vblank(psprecomp::Runtime &runtime) {
    GuestMemory &memory = runtime.memory();
    ++g_vblank;
    if (lobby_resident()) {
        motion_sweep(runtime, g_vblank);
        walk_people(runtime);
        apply_retype(memory);
    }
    static const int log_every = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_LOG");
        return v ? std::atoi(v) : 0;
    }();
    if (log_every <= 0 || g_vblank % static_cast<std::uint64_t>(log_every) != 0u || !lobby_resident()) return;
    const std::uint32_t n = memory.load32(kNpcCount);
    if (n == 0u || n > 64u) return;
    std::string line;
    char buf[96];
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t npc = memory.load32(kNpcList + i * 4u);
        if (npc < 0x08800000u || npc >= 0x0A000000u) continue;
        std::snprintf(buf, sizeof buf, " %u/%u/%u:%.0f,%.0f,%.0f@%X/%X/%X", memory.load8(npc + kNpcNumber), memory.load8(npc + kNpcRecord), memory.load8(npc + 0x1E8u),
                      loadf(memory, npc + kNpcPosition), loadf(memory, npc + kNpcPosition + 4u),
                      loadf(memory, npc + kNpcPosition + 8u),
                      memory.load32(npc + kNpcStep) & 0xFFFFu, memory.load16(npc + 0x1F4u), memory.load8(npc + 0x4ECu));
        line += buf;
    }
    std::fprintf(stderr, "[village] vblank=%llu n=%u%s\n", static_cast<unsigned long long>(g_vblank), n, line.c_str());
}

} // namespace mhfu
