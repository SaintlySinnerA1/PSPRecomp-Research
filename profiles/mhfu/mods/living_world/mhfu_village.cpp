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
#include "mhfu_camera.hpp"
#include "mhfu_canteen.hpp"
#include "mhfu_bodies.hpp"
#include "mhfu_lane.hpp"
#include "mhfu_people.hpp"
#include "mhfu_stage_edit.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_talk.hpp"
#include "mhfu_world.hpp"
#include "mhfu_shelf.hpp"
#include "mhfu_stalls.hpp"

#include "mhfu_overlays.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"
#include "vcs_profile.hpp"
#include "mod/mod_hooks.hpp"
#include "lua/console_lua.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
// (once per load of lobby_task) and grows there, up to 90 records; each new
// record gets a one-step script in mod memory. Any scene's array can grow
// (the Guild Hall too): each has its own 0x900 bytes.
constexpr std::uint32_t kArray = kModData + 0x8000u;
constexpr std::uint32_t kAddScripts = kModData + 0xC000u;
constexpr int kMaxRecords = 90;
constexpr int kScenes = 6;
bool g_relocated[kScenes] = {};
std::uint32_t g_add_script = kAddScripts;

std::uint32_t scene_array(int scene) { return kArray + static_cast<std::uint32_t>(scene) * 0x900u; }
static_assert(kArray + 6u * 0x900u <= kAddScripts && 90u * kRecordSize <= 0x900u);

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
// its flags byte to 0x05; "%3.1" its body kind 3, variant 1). An experiment
// switch.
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
        // %kind.variant: the body (record +1, +2).
        unsigned kind = 0u, variant = 0u;
        if (const char *pct = std::strchr(p, '%'); added >= 0 && pct != nullptr && std::sscanf(pct + 1, "%u.%u", &kind, &variant) == 2) {
            const std::uint32_t rec = scene_records(m, into) + static_cast<std::uint32_t>(added) * kRecordSize;
            m.store8(rec + 1u, static_cast<std::uint8_t>(kind));
            m.store8(rec + 2u, static_cast<std::uint8_t>(variant));
        }
    }
}

// Calling game functions from the host (on_vblank runs while the game waits
// for vblank): an isolated context on a scratch stack in mod memory.
constexpr std::uint32_t kSetMotion = 0x09ABD208u;    // (npc, id, blend, speed, channel): field writes
constexpr std::uint32_t kSetPersonMotion = 0x09ABD1A0u;  // (npc, id, 0, 0): both channels (id, id + 100)
constexpr std::uint32_t kPlayMotion = 0x08863E70u;   // (npc + 0x80, motion data, speed, blend, 0)
constexpr std::uint32_t kMotionPackOwner = 0x09A4F204u;  // *(*this + 0x40): lobby motion pack
// A motion change cross-fades from the pose it leaves over this many frames:
// the animation player's own blend (0x08863E70's a3; 0x08863DF4 gives it
// only when the channel already has a motion at +0x38 of its 0x40-byte
// block, and 0x08865810 is the hunters' way in, f12 the frames). Before
// 2026-12-20 the mod passed 0, a hard cut at every stop and gesture.
// PSPRECOMP_MHFU_VILLAGE_BLEND=N sets the frames (0: the old cut, for control runs).
int blend_frames() {
    static const int frames = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_BLEND");
        return v != nullptr && *v != 0 ? std::clamp(std::atoi(v), 0, 60) : 8;
    }();
    return frames;
}

// Plays motion id on a villager the way the game starts a script action
// (0x09ABBC58): set the id, look each channel's motion up through the
// villager's method (+0x20 in its table), hand it to the animation player at
// npc + 0x80. People (+0x1E8 0 or 1) play two channels at once, a pair from
// neighbouring pack groups (657 and 757); Felynes one.
bool play_motion(psprecomp::Runtime &rt, std::uint32_t npc, std::uint32_t id, int blend = -1) {
    if (blend < 0) blend = blend_frames();
    GuestMemory &m = rt.memory();
    const bool person = m.load8(npc + 0x1E8u) <= 1u && id < 1000u;
    if (!call_guest(rt, person ? kSetPersonMotion : kSetMotion, {npc, id, 0u, 0u, 0u})) return false;
    const std::uint32_t lookup = m.load32(m.load32(npc) + 0x20u);
    for (std::uint32_t channel = 0; channel < (person ? 2u : 1u); ++channel) {
        std::uint32_t data = 0u;
        const std::uint32_t channel_id = m.load16(npc + 0x324u + channel * 2u);
        if (!call_guest(rt, lookup, {npc, channel_id}, &data) || data == 0u) return false;
        // Blend only from a motion the channel already plays. Through the
        // dispatcher: the blend's set-up calls into other units (0x0885F9A0).
        const bool playing = m.load32(npc + 0x80u + channel * 0x40u + 0x38u) != 0u;
        call_game(rt, kPlayMotion, {npc + 0x80u, data, m.load16(npc + 0x32Cu + channel * 2u), static_cast<std::uint32_t>(playing ? blend : 0), channel});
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
    for (const std::uint32_t npc : village_people(m)) {
        if (npc >= 0x08800000u && npc < 0x0A000000u && m.load16(npc + 0x1E6u) == static_cast<std::uint32_t>(record)) return npc;
    }
    return 0u;
}

// PSPRECOMP_MHFU_VILLAGE_SWEEP="record,group,start,step": from vblank start,
// every step vblanks play the next valid motion of that pack group on that
// village record's villager (an experiment switch, for finding motions).
void put_villager(GuestMemory &m, std::uint32_t npc, float x, float y, float z);

void motion_sweep(psprecomp::Runtime &rt, std::uint64_t vblank) {
    static int record = -1;
    static std::vector<std::uint32_t> groups;
    static long long start = 0, step = 0;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SWEEP")) {
            // "record,group[+group...],start,step"
            char list[64] = {};
            if (std::sscanf(v, "%d,%63[0-9+],%lld,%lld", &record, list, &start, &step) != 4) record = -1;
            for (const char *p = list; *p != 0;) {
                groups.push_back(static_cast<std::uint32_t>(std::atoi(p)));
                p = std::strchr(p, '+');
                if (p == nullptr) break;
                ++p;
            }
        }
    }
    if (record < 0 || step <= 0 || static_cast<long long>(vblank) < start) return;
    // Held where it stood when the sweep began, facing as it was: motions with
    // root motion (walks, runs) would carry it out of view.
    static float hold[3] = {};
    static std::uint16_t hold_facing = 0;
    static bool held = false;
    if (const std::uint32_t who = npc_by_record(rt.memory(), record); who != 0u) {
        if (!held) {
            for (int k = 0; k < 3; ++k) hold[k] = loadf(rt.memory(), who + kNpcPosition + 4u * k);
            hold_facing = rt.memory().load16(who + 0x1F4u);
            held = true;
        }
        put_villager(rt.memory(), who, hold[0], hold[1], hold[2]);
        rt.memory().store16(who + 0x1F4u, hold_facing);
    }
    if ((static_cast<long long>(vblank) - start) % step != 0) return;
    std::vector<std::uint32_t> ids;
    for (std::uint32_t g : groups) for (std::uint32_t id : pack_group(rt.memory(), g)) ids.push_back(id);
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
// motion moves the villager itself, about 2.8 units a vblank the way it faces
// (5.6 to 5.9 a frame of the game, measured on 2026-12-29). So the mod steers: each vblank it turns the villager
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
std::mt19937 g_looks;   // who wears what: its own stream, so a seed's scenes stay the same
std::mt19937 g_style;   // how they move (lanes, detours, hurrying, which way in or out): its own stream too
int rand_look(int lo, int hi) { return hi <= lo ? lo : std::uniform_int_distribution<int>(lo, hi)(g_looks); }
int rand_in(int lo, int hi) { return hi <= lo ? lo : std::uniform_int_distribution<int>(lo, hi)(g_rng); }
int rand_style(int lo, int hi) { return hi <= lo ? lo : std::uniform_int_distribution<int>(lo, hi)(g_style); }

// Plans are kept by scene and record: plan_key(scene, record).
// A record's number across the areas. 64 an area are nearly used up in Pokke
// (72 records with the cats, 2026-12-22); any past that come after all
// others, so the first 64 keep their numbers, which choose looks and sets.
constexpr int kFarKeys = 4096;
constexpr int plan_key(int scene, int record) { return record < 64 ? scene * 64 + record : kFarKeys + scene * 256 + record; }

// The route (node positions) from node a to node b, a left out; b stands at
// its spot time. The shortest way with every link's length stretched by a
// random 0-60 % (g_style), so walkers between the same places take
// different ways when two are about as long (all links were seen to work).
std::vector<Point> graph_route(const Graph &g, int a, int b) {
    std::vector<Point> out;
    if (a < 0 || b < 0) return out;
    if (a == b) {
        out.push_back(Point{g.nodes[b].x, g.nodes[b].z, rand_in(g.nodes[b].stand_min, g.nodes[b].stand_max), -1, g.nodes[b].face});
        return out;
    }
    const std::size_t count = g.nodes.size();
    std::vector<int> from(count, -1);
    std::vector<float> cost(count, 1e30f);
    std::vector<bool> done(count, false);
    from[a] = a;
    cost[a] = 0.0f;
    for (std::size_t round = 0; round < count; ++round) {
        int n = -1;
        for (std::size_t i = 0; i < count; ++i)
            if (!done[i] && cost[i] < 1e29f && (n < 0 || cost[i] < cost[static_cast<std::size_t>(n)])) n = static_cast<int>(i);
        if (n < 0 || n == b) break;
        done[static_cast<std::size_t>(n)] = true;
        for (int k : g.links[static_cast<std::size_t>(n)]) {
            const float dx = g.nodes[k].x - g.nodes[n].x, dz = g.nodes[k].z - g.nodes[n].z;
            const float c = cost[static_cast<std::size_t>(n)] + std::sqrt(dx * dx + dz * dz) * (1.0f + rand_style(0, 60) / 100.0f);
            if (c < cost[static_cast<std::size_t>(k)]) { cost[static_cast<std::size_t>(k)] = c; from[static_cast<std::size_t>(k)] = n; }
        }
    }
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

int nearest_node(const Graph &g, float x, float z) {
    int best = 0;
    float bd = 1e30f;
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
        const float dx = g.nodes[i].x - x, dz = g.nodes[i].z - z, d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = static_cast<int>(i); }
    }
    return best;
}

float env_float(const char *name, float fallback) {
    const char *v = std::getenv(name);
    return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : fallback;
}

// The floor's height under (x, z): the village floor triangles (skipping the
// skirt out to the collision box), the one nearest the height given.
// A collision block's triangles, read once and kept by where they lie. Each
// look-up read all of them out of the game's memory, thousands of the floor's
// and of the walls', several times a vblank for everyone who walked: some 5 ms
// of a game frame with 69 people (runs tm_a, tm_b, 2026-12-22).
// PSPRECOMP_MHFU_VILLAGE_GRID=0 goes through the whole list, to compare.
class TriangleGrid {
public:
    // room: how far past a triangle's own box a look-up may ask for it.
    explicit TriangleGrid(float room) : room_(room) {}
    const std::vector<std::array<float, 9>> &near(const GuestMemory &m, std::uint32_t first, std::uint32_t end, float x, float z) {
        // The same block, still with the same things in it?
        const std::uint32_t count = (end - first) / kTriangleSize;
        std::uint32_t sum = stage_edit_model_generation() * 2654435761u;
        for (std::uint32_t k = 0; k < 24u; ++k) sum = (sum ^ m.load32(first + (count - 1u) * k / 23u * kTriangleSize + 4u + k % 9u * 4u)) * 16777619u;
        if (first != first_ || end != end_ || sum != sum_) read(m, first, end, sum);
        static const std::vector<std::array<float, 9>> none;
        if (!sorted()) return all_;
        const auto cell = cells_.find(key(at(x), at(z)));
        return cell == cells_.end() ? none : cell->second;
    }

private:
    static constexpr float kCell = 256.0f, kLongest = 12000.0f;   // (no look-up takes a longer one)
    static bool sorted() {
        static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_GRID"); return v == nullptr || std::strcmp(v, "0") != 0; }();
        return on;
    }
    static int at(float v) { return static_cast<int>(std::floor(v / kCell)); }
    static std::uint64_t key(int x, int z) { return static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32u | static_cast<std::uint32_t>(z); }
    void read(const GuestMemory &m, std::uint32_t first, std::uint32_t end, std::uint32_t sum) {
        first_ = first; end_ = end; sum_ = sum;
        cells_.clear();
        all_.clear();
        for (std::uint32_t a = first; a + kTriangleSize <= end; a += kTriangleSize) {
            std::array<float, 9> v{};
            for (std::uint32_t k = 0; k < 9u; ++k) v[k] = loadf(m, a + 4u + k * 4u);
            if (!sorted()) { all_.push_back(v); continue; }
            const float x0 = std::min({v[0], v[3], v[6]}), x1 = std::max({v[0], v[3], v[6]}), z0 = std::min({v[2], v[5], v[8]}), z1 = std::max({v[2], v[5], v[8]});
            if (!(x1 - x0 < 2.0f * kLongest) || !(z1 - z0 < 2.0f * kLongest)) continue;
            for (int x = at(x0 - room_); x <= at(x1 + room_); ++x)
                for (int z = at(z0 - room_); z <= at(z1 + room_); ++z) cells_[key(x, z)].push_back(v);
        }
    }
    float room_;
    std::uint32_t first_ = 0, end_ = 0, sum_ = 0;
    std::unordered_map<std::uint64_t, std::vector<std::array<float, 9>>> cells_;
    std::vector<std::array<float, 9>> all_;
};

bool floor_height(const GuestMemory &m, float x, float z, float near_y, float &out) {
    const std::uint32_t hits = m.load32(kFloorHitsPointer) - 8u;
    // A layout's own floor (mhfu_stage_edit.cpp) is in mod memory.
    if (hits < 0x08800000u || (hits >= 0x0A000000u && (hits < 0x0A400000u || hits >= 0x0C000000u)) || m.load32(hits) != 0x53544948u) return false;
    const std::uint32_t mesh = m.load32(hits + 0x24u), end = hits + m.load32(hits + 4u);
    if (mesh <= hits || end <= mesh || (end - mesh) / kTriangleSize > 20000u) return false;
    // East of the village's wall is only the lower lane, and the village's
    // skirt runs on there in long slopes: 230 under the upper street (two
    // stood in the ground, only the game's red arrow showing, run rd_on), and
    // 210 over the stalls (three floated, run hs_b). The lane's own pieces
    // are short, and the ground of a layout is not walked by villagers.
    const bool lane = x > 12700.0f;
    if (lane) near_y = 1e6f;
    bool found = false;
    static TriangleGrid grid(26.0f);   // (a hit may lie a thousandth of its length outside)
    if (end - mesh < kTriangleSize) return false;
    for (const std::array<float, 9> &v : grid.near(m, mesh, end, x, z)) {
        if ((v[0] < x - 1.0f && v[3] < x - 1.0f && v[6] < x - 1.0f) || (v[0] > x + 1.0f && v[3] > x + 1.0f && v[6] > x + 1.0f)) continue;   // most of them
        const float d0x = v[3] - v[0], d0z = v[5] - v[2], d1x = v[6] - v[0], d1z = v[8] - v[2];
        const float den = d0x * d1z - d1x * d0z;
        // (The ground by the Guild Hall and the school is strips 9400 long: a
        // limit of 3000 here left it out, and two stood 17 apart there, run
        // ro_b: neither could be moved, with no floor under it.)
        const float kLong = lane ? 1000.0f : 12000.0f;
        if (std::fabs(den) < 1e-3f || std::fabs(d0x) > kLong || std::fabs(d0z) > kLong || std::fabs(d1x) > kLong || std::fabs(d1z) > kLong) continue;
        const float px = x - v[0], pz = z - v[2];
        const float s = (px * d1z - d1x * pz) / den, u = (d0x * pz - px * d0z) / den;
        if (s < -0.001f || u < -0.001f || s + u > 1.001f) continue;
        const float y = v[1] + s * (v[4] - v[1]) + u * (v[7] - v[1]);
        if (!found || std::fabs(y - near_y) < std::fabs(out - near_y)) out = y;
        found = true;
    }
    return found;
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

// The facing into the villager's matrix (rows +0x10 and +0x30, x and z; the
// size, row +0x20's y, kept). Near the hunter the game builds the matrix from
// the facing itself; further off (about 1800 on, the same distance where it
// stops animating them) it does not, so a villager the mod walked kept the
// facing it last had there: run hf1, record 18 drawn at 60 degrees for 24
// logged steps while it walked at 108 to 135 ("they only look one way even
// when walking another", play test 2026-12-20). Near, the game's own matrix
// replaces this before the draw.
// PSPRECOMP_MHFU_VILLAGE_FACE=0 leaves both facings as before (the control).
bool face_allowed() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_FACE"); return v == nullptr || std::string(v) != "0"; }();
    return on;
}
void face_matrix(GuestMemory &m, std::uint32_t npc) {
    const float size = loadf(m, npc + 0x24u);
    const float s = std::isfinite(size) && size > 0.3f && size < 3.0f ? size : 1.0f;
    const float f = static_cast<float>(m.load16(npc + kNpcFacing)) * (3.14159265f / 32768.0f);
    const float c = std::cos(f) * s, n = std::sin(f) * s;
    m.store32(npc + 0x10u, std::bit_cast<std::uint32_t>(c));
    m.store32(npc + 0x18u, std::bit_cast<std::uint32_t>(-n));
    m.store32(npc + 0x30u, std::bit_cast<std::uint32_t>(n));
    m.store32(npc + 0x38u, std::bit_cast<std::uint32_t>(c));
}

// Away (out on a quest): far below and outside the village, where no hunter
// walks near enough to see a talk bubble or a shadow.
constexpr float kHiddenDepth = 6000.0f;
constexpr float kHiddenX = 0.0f, kHiddenZ = 0.0f;
// While the hunter talks to a villager: lobby_task's word at 0x09B100C8 is 1
// (0 otherwise; vtalkE, two talks against three quiet dumps).
constexpr std::uint32_t kTalkOpen = 0x09B100C8u;
// Who with: the word at +0x2F4 of the player's own hunter, where the talk's
// routine reads it (0x09A960D8), or 0. Until 2026-12-22 this was 0x09D16868,
// which only follows it: that is whose sound was played last, so at a stall by
// the great steps it was a cat splashing in a basin 800 away (run tk_lane3).
std::uint32_t talk_target(GuestMemory &m) {
    if (m.load32(kTalkOpen) == 0u) return 0u;
    const auto in_ram = [](std::uint32_t at) { return at >= 0x08800000u && at < 0x0A000000u; };
    const std::uint32_t hunters = m.load32(0x09A4F204u), system = m.load32(0x089CC558u);
    if (!in_ram(hunters) || !in_ram(system)) return 0u;
    const std::uint32_t own = m.load8(system + 0x28u);
    const std::uint32_t hunter = own < 6u ? m.load32(hunters + 0xCu + own * 4u) : 0u;
    return in_ram(hunter) ? m.load32(hunter + 0x2F4u) : 0u;
}
constexpr int kOwnVillage = 16, kOwnHall = 8;   // the records from here on are ours: the game has as many
constexpr float kRootSpeed = 2.7f;  // motion 2's root motion a vblank: 5.6 to 5.9 a frame of the game, and its feet cover as much (2026-12-29)
constexpr float kRunSpeed = 3.0f;   // motion 3 (a run), when the game does not animate it
constexpr int kFrameAtMost = 4;     // vblanks one frame of the game takes, at most
constexpr std::uint32_t kMotionWalk = 2u, kMotionRun = 3u;

std::uint64_t g_vblank = 0u;

// ---- Actors ----------------------------------------------------------------
// Every villager the mod moves is an actor with a queue of tasks; a director
// per scene (village, Guild Hall) gives idle actors something to do: alone
// (walk somewhere and stand, read the quest board, leave) or with others (a
// party comes in, a chat, an argument where one storms out, a meal at the
// hall's table, a party heads out on a quest).
enum class Do { Walk, Stand, Talk, Sync, Leave, Enter };
enum class Mood { Chat, Argue, Board, Shop, Seated, Alone };

struct Task {
    Do what = Do::Stand;
    float x = 0.0f, z = 0.0f;  // Walk: to; Enter: where it appears; Talk: what it faces (the circle's middle)
    int time = 0;              // Stand, Talk: vblanks; Enter: vblanks still away; Sync: the barrier
    int motion = -1;           // Stand: the pose (-1: its own)
    int face = -1;             // Stand, Talk: a fixed facing (-1: none)
    bool run = false;          // Walk: a run (storming out)
    int group = -1;            // Talk, Sync
    Mood mood = Mood::Chat;    // Talk
    int seat = -1;             // Talk: sitting at this table seat (the hall)
    bool exact = false;        // Walk: to this very point (a bench), not a free place beside it
    bool close = false;        // Walk: stops within kArriveClose (its place in a conversation)
    int patience = 600;        // Sync: vblanks it waits at most
};

struct Group {
    std::vector<int> members;   // actor keys
    int speaker = -1;
    int turn = 0;               // vblanks left in the speaker's turn
    std::map<int, int> need, arrived;  // Sync barrier: members given it, members there
};

struct Actor {
    int key = -1;
    bool hunter = false;           // comes and goes by the gate or door
    int home = 0;                  // lives on the lower lane: 1 in the family home, 2 in the hunters' cottage, 3 and 4 on its upper street, 5 to 8 bathe, 9 keeps a stall, 10 to 29 are visitors, who stay at the bathhouse or (even numbers, and pairs 21 and 23) the guesthouse; 24 are hunters from the bunkhouse, 30 to 32 live in the hollow
    LanePlace post{}, post_look{};  // home 9: where on the lane it stands, and what it looks to
    LanePlace seat{};               // home 9 with a stall: its stool
    int stall = -1;                // home 9: which stall it keeps
    bool seated = false;
    int post_pose = -1;            // home 9: the motion it stands (or sits) there with
    int try_hair = -1;             // the line-up of hair (a test)
    int outfit = -1;               // clothes from the wardrobe (kOutfits) over the villager's own look
    bool out = false;              // home > 0 and hidden: by the gate, not indoors
    int lodge = -1;                // one of a party that lives in this one of the two newer cottages (lodgers)
    bool indoors = false;          // hidden, and in there
    bool been = false;             // a bather: has soaked once this visit
    bool begun = false;            // a visitor: has been out once this visit
    int party = -1;                // hunters who go out and come back together (-1: on its own)
    bool quest = false;            // took a quest from the Elder: reports to him on its return
    int packing = -1;              // in the Guild Hall: its party (g_packing) leaves on a quest once all are done here
    std::deque<Task> tasks;
    std::vector<Point> loop;       // an experiment's fixed loop (PSPRECOMP_MHFU_VILLAGE_PEOPLE)
    std::uint32_t npc = 0u;        // its villager object while one is live
    bool seen = false;             // has had an object (a new one means the scene was built again)
    bool hidden = false;           // away
    std::uint64_t ready_at = 0u;   // away: may come back from then on
    std::uint64_t idle_since = 0u;
    int idle_wait = 0;
    int node = -1;                 // the graph node it is at or last went to
    bool in_table = false;         // where no one should be (out_of_table)
    // the task in hand
    bool started = false;
    int timer = 0;
    int gesture_left = 0;          // Talk: vblanks the accent still plays
    int base = -2;                 // Talk: the base loop (-1 its own pose, -2 none yet)
    int next_accent = 0;           // Talk: vblanks to the next accent
    int role = -1;                 // Talk: 1 speaking, 0 listening
    // walking
    bool walking = false, running = false;
    std::uint32_t pose = 1u;
    bool pose_known = false;
    int alone_for = 0;             // Talk: vblanks with no one of its group there
    float best = 1e9f;
    int stalled = 0;
    float last_x = 0.0f, last_z = 0.0f;
    bool moved = false;
    int still = 0;   // vblanks since the game last moved it
    bool talking = false;          // to the hunter
    float lane = -1.0f;            // walks this far to one side of the way (-1: not drawn yet)
    bool claimed = false;          // standing at, or walking to, claim_x, claim_z
    float claim_x = 0.0f, claim_z = 0.0f;
    int enter_wait = 0;            // vblanks waited at the gate for it to clear
    // a hunter's armoured body (Armoured hunters)
    int body = -1;                 // in g_bodies; -1 none yet, -2 none to be had
    int tier = 0;                  // 0 low, 1 high, 2 G rank
    bool female = false;
    // One of the background hunters (mhfu_guild.hpp): what it wore when the
    // scene was loaded, which is what it wears until the next load.
    int guild = 0;                 // its id there, 0 none
    int hall_slot = -1;            // in the Guild Hall: which of those at home it may be
    int member = 0;                // and who that is, 0 a visitor
    int guild_party = -1;
    int gear = 0;                  // its armour's level
    std::uint32_t look = 0u;
    GuildOutfit clothes;           // as the guild has it
    int weapon = -1, weapon_level = 0;   // its class and level, the same way
    bool redress = false;          // the scene was built again: new clothes, if it bought any
    std::string wears;             // the name of its armour set
    std::string told;              // what it last said to the hunter
};
std::map<int, Actor> g_actors;     // by plan_key(scene, record)
std::map<int, Group> g_groups;
int g_next_group = 0;

int scene_of(int key) { return key < kFarKeys ? key / 64 : (key - kFarKeys) / 256; }
int record_of(int key) { return key < kFarKeys ? key % 64 : (key - kFarKeys) % 256; }
const char *scene_name(int scene) { return scene == kHallScene ? "Guild Hall" : "village"; }

// Gestures (lobby pack group 6, swept on a hunter and a woman: vgest, vgestW).
// -1 is the actor's own standing pose. Measured 2026-12-20 (run chd4: each
// played 300 vblanks on a villager the director left alone, its frame
// counter at npc + 0x90): most of them loop (652 and 656-658 talking with an
// arm out, 659 and 661 arms folded, 650, 609 eating, 615 and 618 seated, 620
// a fist, 622 arms flung, 623 down on the ground (run slam2), 625 a stomp), a few play once and
// hold their last frame (651 70 frames, 653 56, 640 62, 624 16). Before, a
// gesture was swapped for another every 100-220 vblanks (50-110 in a row):
// a one-off froze on its last frame, a loop repeated on the spot (the stomp,
// the fist). Now a talker keeps one base loop for its whole turn and adds a
// one-off accent now and then, which plays its own length and goes back.
const std::vector<int> kSpeak = {656, 657, 658, 652};
const std::vector<int> kListen = {-1, -1, 659, 661, 650};
const std::vector<int> kArgueSpeak = {622, 657, 656};
const std::vector<int> kArgueListen = {659, 661, -1};
const std::vector<int> kBoard = {-1, 650};
const std::vector<int> kShop = {656, 652, -1};
const std::vector<int> kSeatedSpeak = {615, 618};
const std::vector<int> kSeatedListen = {609};
// Standing alone: its own pose, which is quiet (see run_actor: arms crossed,
// 661), or hands clasped in front (650). Not 659: arms crossed with a nod,
// a listener's loop (the owner: "awkward just nodding while crossed arms").
const std::vector<int> kAlone = {-1, -1, 650};
struct Accent { int motion, frames; };   // frames: one play (a loop: one round, cut)
// Not 623: it is no pointing but a drop to the ground with a fist (run
// slam2: down from about its 70th frame, still down at 140; the stills at
// 30 frames missed it). The owner, third play test: hunters "talking and
// then doing the go to the ground and slam fist emote", and standing too.
const std::vector<Accent> kSpeakAccent = {{651, 70}, {653, 56}, {640, 62}};
const std::vector<Accent> kListenAccent = {{640, 62}};
const std::vector<Accent> kArgueAccent = {{620, 82}, {625, 64}, {651, 70}, {630, 120}};
const std::vector<Accent> kBoardAccent = {{640, 62}};
const std::vector<Accent> kShopAccent = {{651, 70}, {653, 56}};
constexpr int kPoseSit = 609;         // sits at the hall's table, eating (vhallSeat2)
constexpr int kStomp = 625, kShrug = 630, kThink = 640, kCheer = 620, kArmsUp = 622;

int pick(const std::vector<int> &v) { return v[static_cast<std::size_t>(rand_in(0, static_cast<int>(v.size()) - 1))]; }

// A talker's base loop for a turn, its accents, and the wait before the next.
int talk_base(Mood mood, int role) {
    switch (mood) {
    case Mood::Chat: return pick(role ? kSpeak : kListen);
    case Mood::Argue: return pick(role ? kArgueSpeak : kArgueListen);
    case Mood::Board: return pick(role ? kBoard : kListen);
    case Mood::Shop: return pick(role ? kShop : kListen);
    case Mood::Seated: return pick(role ? kSeatedSpeak : kSeatedListen);
    case Mood::Alone: return pick(kAlone);
    }
    return -1;
}
const std::vector<Accent> *talk_accents(Mood mood, int role) {
    switch (mood) {
    case Mood::Chat: return role ? &kSpeakAccent : &kListenAccent;
    case Mood::Argue: return role ? &kArgueAccent : &kListenAccent;
    case Mood::Board: return &kBoardAccent;
    case Mood::Shop: return role ? &kShopAccent : &kListenAccent;
    case Mood::Alone: return &kListenAccent;
    case Mood::Seated: return nullptr;
    }
    return nullptr;
}
int accent_gap(Mood mood, int role) {
    if (mood == Mood::Argue) return role ? rand_in(70, 160) : rand_in(240, 500);
    return role ? rand_in(180, 420) : rand_in(420, 900);
}
// How long things last, at a person's pace (the owner, after the second
// play test: "authentic"; at 20-40 s a chat ended before it looked like
// one). Most conversations 1-3 minutes, one in four 5-20; a meal 2-10
// minutes, some 10-20; a visit to the store or the board 30 s to 2 minutes.
constexpr int kMinute = 3600;   // vblanks
int chat_length() { return rand_in(0, 99) < 75 ? rand_in(kMinute, 3 * kMinute) : rand_in(5 * kMinute, 20 * kMinute); }
int meal_length() { return rand_in(0, 99) < 70 ? rand_in(2 * kMinute, 10 * kMinute) : rand_in(10 * kMinute, 20 * kMinute); }
int visit_length() { return rand_in(kMinute / 2, 2 * kMinute); }

// A standing villager turns at most this a vblank (about 2.5 degrees, 150 a
// second; it was 4.2-5.6, a snap).
constexpr int kStandTurn = 0x1C0;

int face_to(float x, float z, float tx, float tz) {
    return static_cast<int>(std::lround(std::atan2(tx - x, tz - z) * (32768.0f / 3.14159265f))) & 0xFFFF;
}

void set_facing(GuestMemory &m, std::uint32_t npc, int face) {
    m.store16(npc + kNpcFacing, static_cast<std::uint16_t>(face));
    m.store16(npc + 0x4D2u, static_cast<std::uint16_t>(face));  // the facing it returns to after a talk
}

// Turns toward face by at most rate a vblank.
void turn_toward(GuestMemory &m, std::uint32_t npc, int face, int rate) {
    const int now = m.load16(npc + kNpcFacing);
    const int d = ((face - now + 0x8000) & 0xFFFF) - 0x8000;
    set_facing(m, npc, (now + std::clamp(d, -rate, rate)) & 0xFFFF);
}

// ---- Scenes: where things happen -------------------------------------------
struct Seat { float x, z; int face; float ax, az; int node; };  // ax, az: where it is reached from, and from which node; four to a table
struct Stage {
    const Graph *graph = nullptr;
    std::vector<int> spots;       // nodes to stand about at
    int gate = 0;                 // in and out
    std::vector<int> gates;       // every way in and out (gate first)
    std::vector<int> gather;      // nodes a chat may meet at
    std::vector<int> side_spots, side_gather;  // the same along the sides, taken first: the villagers'
    std::vector<int> hunter_spots, hunter_gather;  // and the hunters', by the shops and the Guild Hall
    int guild = -1;               // the Guild Hall's door, another way in and out for hunters
    int shop = -1, quest = -1;    // the village store front and the Elder; the hall's counter and quest board
    float shop_x = 0, shop_z = 0, quest_x = 0, quest_z = 0;  // what is faced there
    int counter_node = -1;        // the village store: customers stand at counter_x, z, in front of the shopkeeper
    float counter_x = 0, counter_z = 0;
    int smith_node = -1;          // the smithy: customers stand at smith_x, z, facing smith_face
    float smith_x = 0, smith_z = 0;
    int smith_face = 0;
    std::vector<Seat> seats;
    std::vector<int> seat_by;     // actor key per seat, -1 free
    int pack_node = -1;           // the hall's item box: by which node, where one kneels, and the door out on a quest
    float pack_x = 0, pack_z = 0, door_x = 0, door_z = 0;
    int away_min = 1200, away_max = 3600;
    int cooldown = 0;
    bool lane = false;            // the lower lane is there, and people live on it
};
Stage g_stage[kScenes];

// A way in or out: the gate most of the time, now and then another (g_style).
int pick_gate(const Stage &s) {
    if (s.guild >= 0 && rand_style(0, 99) < 60) return s.guild;
    if (s.gates.size() < 2 || rand_style(0, 99) < 65) return s.gate;
    return s.gates[static_cast<std::size_t>(rand_style(1, static_cast<int>(s.gates.size()) - 1))];
}

// PSPRECOMP_MHFU_VILLAGE_CROWD=old: the people of before 2026-12-22 (five
// hunters, each on its own), "20": the crowd, but only the game's own list
// (mhfu_people.cpp). For comparing.
bool crowd() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_CROWD");
        return v == nullptr || std::strcmp(v, "old") != 0;
    }();
    return on;
}

// PSPRECOMP_MHFU_HALL_CROWD=<n>: hunters passing through the Guild Hall beyond
// those the game's 20 people leave room for (default 8, at most 12; 0 none).
// The dining room has the floor for them.
int hall_more() {
    static const int more = [] {
        if (!crowd() || !village_people_enabled() || !canteen_on()) return 0;
        const char *v = std::getenv("PSPRECOMP_MHFU_HALL_CROWD");
        return v != nullptr && *v != 0 ? std::clamp(std::atoi(v), 0, 12) : 8;
    }();
    return more;
}
// Scenes full enough that a place someone stands at alone is taken too.
bool full_scene(int scene) { return crowd() && (scene == kVillageScene || (scene == kHallScene && hall_more() > 0)); }

// People go round the hall's tables (out_of_table).
// PSPRECOMP_MHFU_VILLAGE_TABLES=0: as before (a control).
bool round_tables() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_TABLES");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

// ---- Building scenes: tasks queued for each member --------------------------
// A task may carry a note, logged when it starts (what the scene is).
std::map<int, std::deque<std::string>> g_notes;  // per actor key, in task order ("": none)

void queue(Actor &a, Task t, const char *note = nullptr) {
    a.tasks.push_back(t);
    g_notes[a.key].push_back(note != nullptr ? note : "");
}
void walk_to(Actor &a, float x, float z, bool run = false, bool exact = false) {
    Task t; t.what = Do::Walk; t.x = x; t.z = z; t.run = run; t.exact = exact; queue(a, t);
}
// Along the stage's graph to node to (the last point left out when it ends
// at x, z instead, so a group does not crowd the node's middle). The points
// on the way are moved to one side of the way by the walker's own lane
// (14-38, a different one for each of four walkers in turn), so walkers keep
// apart and two going opposite ways pass side by side, not through each other;
// each leg moves it by up to 10 more either way, so no one walks the same
// line twice (the owner: "not uniformed"). The ways keep 45 from the walls.
int g_lanes = 0;
void walk_path(Actor &a, const Graph &g, int to, bool run = false, bool to_point = false, float x = 0.0f, float z = 0.0f) {
    if (a.lane < 0.0f) a.lane = 14.0f + 8.0f * static_cast<float>(g_lanes++ % 4);
    const int from = a.node >= 0 ? a.node : to;
    std::vector<Point> route = graph_route(g, from, to);
    if (to_point && !route.empty()) route.pop_back();
    float px = g.nodes[static_cast<std::size_t>(from)].x, pz = g.nodes[static_cast<std::size_t>(from)].z;
    for (std::size_t i = 0; i < route.size(); ++i) {
        const Point &p = route[i];
        const bool last = i + 1 == route.size() && !to_point;
        float ox = 0.0f, oz = 0.0f;
        if (const float dx = p.x - px, dz = p.z - pz, d = std::sqrt(dx * dx + dz * dz); !last && d > 1.0f) {
            const float lane = a.lane + static_cast<float>(rand_style(-10, 10));
            ox = dz / d * lane;
            oz = -dx / d * lane;
        }
        walk_to(a, p.x + ox, p.z + oz, run);
        px = p.x;
        pz = p.z;
    }
    if (to_point) {
        walk_to(a, x, z, run);
        a.tasks.back().close = true;
    }
    a.node = to;
}
void stand(Actor &a, int time, int motion = -1, int face = -1, const char *note = nullptr) {
    Task t; t.what = Do::Stand; t.time = time; t.motion = motion; t.face = face; queue(a, t, note);
}
// Up from the bench: beside it, then to the node it is reached from. A path
// leaves out the node it starts at, so straight on from the bench it began
// with the next one, on the other side of the table.
void get_up(Actor &a, const Graph &g, const Seat &seat) {
    walk_to(a, seat.ax, seat.az);
    if (const Node &n = g.nodes[static_cast<std::size_t>(seat.node)]; round_tables()) walk_to(a, n.x, n.z);
    a.node = seat.node;
}
int new_barrier(int group) { return static_cast<int>(g_groups[group].need.size()); }
void sync(Actor &a, int group, int barrier, int patience = 600) {
    Task t; t.what = Do::Sync; t.group = group; t.time = barrier; t.patience = patience; queue(a, t);
    ++g_groups[group].need[barrier];
}
void talk(Actor &a, int group, Mood mood, int time, float cx, float cz, int face = -1, int seat = -1, const char *note = nullptr) {
    Task t; t.what = Do::Talk; t.group = group; t.mood = mood; t.time = time; t.x = cx; t.z = cz; t.face = face; t.seat = seat;
    queue(a, t, note);
}
void leave(Actor &a) { Task t; t.what = Do::Leave; queue(a, t); }
void go_indoors(Actor &a) { Task t; t.what = Do::Leave; t.time = 1; queue(a, t); }
void enter(Actor &a, const Stage &s, int delay, const char *note = nullptr, int gate = -1) {
    if (gate < 0) gate = s.gate;
    Task t; t.what = Do::Enter; t.time = delay; t.x = s.graph->nodes[gate].x; t.z = s.graph->nodes[gate].z; queue(a, t, note);
    a.node = gate;
}
int new_group(const std::vector<int> &keys) {
    const int id = g_next_group++;
    g_groups[id].members = keys;
    return id;
}

// The class of the weapon on a hunter's back: the guild's hunters have their own,
// the others one by their looks. And whether one of these carries a big one (all
// but the sword and shield, 4, and the dual blades, 6): they stand further apart.
std::uint32_t look_pick(int key);
int weapon_carried(const Actor &a) {
    static constexpr int classes[] = {0, 2, 3, 4, 6, 7, 8, 9, 10, 1, 5};
    return a.guild > 0 || a.member > 0 ? a.weapon : classes[(look_pick(a.key) >> 7) % std::size(classes)];
}
bool big_weapon(int kind) { return kind >= 0 && kind != 4 && kind != 6; }
bool big_weapon(const Actor &a) { return a.hunter && big_weapon(weapon_carried(a)); }
bool big_weapons(const std::vector<int> &keys) {
    return std::any_of(keys.begin(), keys.end(), [](int k) { return big_weapon(g_actors[k]); });
}

using Spots = std::vector<std::array<float, 2>>;
// Places for n people around (cx, cz), facing in; wide with big weapons about.
Spots ring(float cx, float cz, int n, bool wide = false) {
    Spots out;
    // 116 apart for two, 118 for three. At 96 (48), with walks ending up
    // to 30 short, pairs stood 60-80 apart and armour clipped (the owner's
    // third play test, 2026-12-20; run auth3: 266 samples under 60).
    // With a lance or a hammer on a back even that looked like a hug: about 148.
    const float r = (n <= 2 ? 58.0f : n == 3 ? 68.0f : 84.0f) + (wide ? 16.0f : 0.0f), a0 = static_cast<float>(rand_in(0, 359)) * 3.14159265f / 180.0f;
    for (int i = 0; i < n; ++i) {
        const float a = a0 + static_cast<float>(i) * 2.0f * 3.14159265f / static_cast<float>(n);
        out.push_back({cx + r * std::sin(a), cz + r * std::cos(a)});
    }
    return out;
}
// Places for n people side by side at (cx, cz), all facing face.
Spots row(float cx, float cz, int face, int n, bool wide = false) {
    Spots out;
    const float a = static_cast<float>(face) * 3.14159265f / 32768.0f, px = std::cos(a), pz = -std::sin(a);
    // Four stand two behind two: a row of four is 195 wide. With big weapons on their backs three do too.
    const int across = n > 3 || (wide && n > 2) ? 2 : n;
    for (int i = 0; i < n; ++i) {
        const float off = (static_cast<float>(i % across) - static_cast<float>(across - 1) / 2.0f) * (wide ? 115.0f : n > 3 ? 80.0f : 65.0f);
        const float back = static_cast<float>(i / across) * (wide ? 115.0f : 85.0f);
        out.push_back({cx + px * off - std::sin(a) * back, cz + pz * off - std::cos(a) * back});
    }
    return out;
}

// Everyone in as to its place at node, then waits for the others.
void meet(const Stage &s, const std::vector<Actor *> &as, int group, int node, const Spots &at, bool run = false) {
    const int barrier = new_barrier(group);
    for (std::size_t i = 0; i < as.size(); ++i) {
        walk_path(*as[i], *s.graph, node, run, true, at[i][0], at[i][1]);
        sync(*as[i], group, barrier);
    }
}

std::vector<Actor *> actors_of(const std::vector<int> &keys) {
    std::vector<Actor *> out;
    for (int k : keys) out.push_back(&g_actors[k]);
    return out;
}

char g_note[160];
const char *note(const char *fmt, int scene, int a, int b = -1, int c = -1) {
    std::snprintf(g_note, sizeof g_note, fmt, scene, a, b, c);
    return g_note;
}

int node_face(const Stage &s, int node, float tx, float tz) {
    return face_to(s.graph->nodes[node].x, s.graph->nodes[node].z, tx, tz);
}

// The player's hunter, when known (gather_others, each vblank).
float g_player_x = 0.0f, g_player_z = 0.0f;
bool g_player_known = false;

// Whether a group already talks at a place (within 200 of it), or the
// player stands there: two groups
// sent to one meeting place made a single clump of two conversations, each
// turned to the wrong people (run auth0, vblank 8700).
bool place_busy(int scene, float px, float pz, float within = 0.0f) {
    // With the crowd, 200 let three groups stand in one knot (run cr_new).
    const float apart = crowd() && scene == kVillageScene ? (within > 0.0f ? within : 290.0f) : 200.0f;
    // Where the player stands too: the places were taken, so a pair met
    // 180 apart with the player between them (run auth2, vblank 15000).
    if (g_player_known && (g_player_x - px) * (g_player_x - px) + (g_player_z - pz) * (g_player_z - pz) < 120.0f * 120.0f) return true;
    for (const auto &[k, o] : g_actors) {
        if (scene_of(k) != scene) continue;
        for (const Task &t : o.tasks)
            if (t.what == Do::Talk && t.group >= 0 && (t.x - px) * (t.x - px) + (t.z - pz) * (t.z - pz) < apart * apart) return true;
    }
    return false;
}

// How near someone not in keys stands, or is going to stand, to a place. A
// party met where one stood alone: its third member found its spot taken and
// talked from the middle, turned away (run aq_b, vblank 22480).
float nearest_stander(int scene, float px, float pz, const std::vector<int> &keys = {}) {
    float best = 1e9f;
    for (const auto &[k, o] : g_actors) {
        if (scene_of(k) != scene || o.hidden || o.npc == 0u || std::find(keys.begin(), keys.end(), k) != keys.end()) continue;
        float x = o.last_x, z = o.last_z;
        bool goes = false;
        for (const Task &t : o.tasks) {
            if (t.what == Do::Walk) { x = t.x; z = t.z; }
            goes = goes || t.what == Do::Leave;
        }
        if (!goes) best = std::min(best, std::hypot(x - px, z - pz));
    }
    return best;
}

// place_busy, or someone stands there alone (with the crowd).
bool place_taken(int scene, float px, float pz, const std::vector<int> &keys = {}, float within = 0.0f) {
    return place_busy(scene, px, pz, within) || (full_scene(scene) && nearest_stander(scene, px, pz, keys) < 130.0f);
}

// A circle for keys round a place, turned so that no one else stands on a spot.
Spots circle(int scene, float cx, float cz, const std::vector<int> &keys) {
    const bool wide = big_weapons(keys);
    Spots best = ring(cx, cz, static_cast<int>(keys.size()), wide);
    if (!full_scene(scene)) return best;
    float clear = -1.0f;
    for (int tries = 0; tries < 8 && clear < 80.0f; ++tries) {
        const Spots at = tries == 0 ? best : ring(cx, cz, static_cast<int>(keys.size()), wide);
        float c = 1e9f;
        for (const auto &p : at) c = std::min(c, nearest_stander(scene, p[0], p[1], keys));
        if (c > clear) { clear = c; best = at; }
    }
    return best;
}

// One of these nodes that is free, or -1.
int free_node(const Stage &s, int scene, const std::vector<int> &nodes, const std::vector<int> &keys, float within = 0.0f) {
    std::vector<int> free;
    for (int g : nodes)
        if (const Node &n = s.graph->nodes[static_cast<std::size_t>(g)]; !place_taken(scene, n.x, n.z, keys, within)) free.push_back(g);
    return free.empty() ? -1 : free[static_cast<std::size_t>(rand_in(0, static_cast<int>(free.size()) - 1))];
}

// A spot to stand about at alone where no group talks and the player does
// not stand: one stood still 93 behind a talker for half a minute (run
// kneel1, vblank 7140; the owner's third play test: "some have their backs
// to another person"). Any spot when every one is busy.
// A hunter in seven is out of its own part of the village.
bool at_the_guild(const Stage &s, const Actor &a) { return a.hunter && !s.hunter_spots.empty() && rand_in(0, 99) >= 15; }

int quiet_spot(const Stage &s, int scene, const Actor &a) {
    const int not_this = a.node;
    if (!s.side_spots.empty()) {   // by a wall, the plaza before it
        const bool guild = at_the_guild(s, a);
        for (const std::vector<int> *from : {guild ? &s.hunter_spots : &s.side_spots, guild ? &s.side_spots : &s.hunter_spots}) {
            std::vector<int> other;   // somewhere else than now, a villager a good way off: they get about
            const Node &h = s.graph->nodes[static_cast<std::size_t>(std::max(0, a.node))];
            for (int k : *from) {
                const Node &n = s.graph->nodes[static_cast<std::size_t>(k)];
                if (k != a.node && (a.hunter || std::hypot(n.x - h.x, n.z - h.z) > 500.0f)) other.push_back(k);
            }
            const int side = free_node(s, scene, other, {}, 170.0f);
            if (side >= 0) return side;
        }
    }
    for (int tries = 0; tries < 8; ++tries) {
        const int to = random_spot(s.spots, not_this);
        const Node &n = s.graph->nodes[static_cast<std::size_t>(to)];
        if (!place_taken(scene, n.x, n.z)) return to;
    }
    return random_spot(s.spots, not_this);
}

// Where someone standing about on its own looks, at a spot with no facing of
// its own (it kept the way it came: some stood with their back to everyone,
// one at the store front facing the fence): the village's plaza (from the
// plaza itself, the store), the hall's table.
int look_out(int scene, const Node &n) {
    float tx = 4900.0f, tz = 5350.0f;
    if (scene == kVillageScene) {
        tx = 10320.0f; tz = 9850.0f;
        if ((n.x - tx) * (n.x - tx) + (n.z - tz) * (n.z - tz) < 200.0f * 200.0f) { tx = 10813.0f; tz = 9451.0f; }
    }
    return face_to(n.x, n.z, tx, tz);
}

// Out on a quest together: in the village by the Elder first (taking the
// quest), then out by the gate one after another; in the hall out by the door.
void depart(Stage &s, int scene, const std::vector<int> &keys, int group) {
    auto as = actors_of(keys);
    const bool busy = crowd() && scene == kVillageScene && s.quest >= 0 && place_busy(scene, s.graph->nodes[s.quest].x, s.graph->nodes[s.quest].z);
    // Some take theirs in the Guild Hall (those of the lane's cottage go by the Elder).
    const bool hall = scene == kVillageScene && s.guild >= 0 && as.front()->home == 0 && (busy || rand_in(0, 99) < 45);
    for (Actor *a : as) a->quest = scene == kVillageScene && !hall;
    if (scene == kVillageScene && s.quest >= 0 && !busy && !hall) {   // another party with the Elder: straight out
        const int face = node_face(s, s.quest, s.quest_x, s.quest_z);
        const Node &n = s.graph->nodes[s.quest];
        meet(s, as, group, s.quest, row(n.x, n.z, face, static_cast<int>(as.size()), big_weapons(keys)));
        const int time = rand_in(kMinute / 3, crowd() ? kMinute / 2 : kMinute);
        for (std::size_t i = 0; i < as.size(); ++i)
            talk(*as[i], group, Mood::Shop, crowd() ? time : rand_in(kMinute / 3, kMinute), n.x, n.z, face, -1,
                 i == 0 ? note("[village] scene %d: record %d takes a quest from the Elder (%d in the party)", scene, record_of(keys[0]),
                               static_cast<int>(keys.size()))
                        : nullptr);
    }
    const bool hurry = rand_style(0, 99) < 30;   // some parties run for it
    for (std::size_t i = 0; i < as.size(); ++i) {
        stand(*as[i], 1 + static_cast<int>(i) * rand_in(20, 40), -1, -1,
              hall && i == 0 ? note("[village] scene %d: record %d goes into the Guild Hall (%d in the party)", scene, record_of(keys[0]), static_cast<int>(keys.size())) : nullptr);
        walk_path(*as[i], *s.graph, hall ? s.guild : s.gate, hurry && !hall);
        leave(*as[i]);
    }
}

// ---- The last stop before a hunt: the Guild Hall's item box ---------------
// The hall has the game's own Small Item Box (spot type 7) beside the door that
// leads out on a quest (type 2). A party that is done in the hall goes over to
// it together, kneels at it one after another, and leaves by that door. Whether
// the box is free is asked when they are done and again when they are there, not
// when they come in: a meal lies between, and then the way over.
struct Packing {
    std::vector<int> keys;
    bool there = false;
    std::uint64_t since = 0u;   // waiting for the box from then on
    int meal = 0;               // first a meal this long, at whichever table is free by then
};
std::map<int, Packing> g_packing;
int g_next_packing = 0;
constexpr int kKneel = 643;
constexpr int kPackWait = kMinute;   // then without it

int box_mode() {
    // PSPRECOMP_MHFU_VILLAGE_BOX=0: they go out by the way they came, as before (a control); =first: whoever comes into the hall goes straight to its box (a test).
    static const int mode = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_BOX"); return v == nullptr ? 1 : *v == '0' ? 0 : *v == 'f' ? 2 : 1; }();
    return mode;
}
bool will_pack(const Stage &s, const std::vector<int> &keys, int meal = 0) {
    if (box_mode() == 0 || s.pack_node < 0) return false;
    const int id = g_next_packing++;
    g_packing[id] = {keys};
    g_packing[id].meal = meal;
    for (int k : keys) g_actors[k].packing = id;
    return true;
}
void go_to_box(Stage &s, const std::vector<int> &keys) {
    static constexpr float wait[3][2] = {{5200.0f, 4770.0f}, {5300.0f, 4760.0f}, {5290.0f, 4850.0f}};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        Actor &a = g_actors[keys[i]];
        const float x = wait[i % 3u][0], z = wait[i % 3u][1];
        walk_path(a, *s.graph, s.pack_node, false, true, x, z);
        stand(a, 30, -1, face_to(x, z, s.pack_x, s.pack_z));
    }
}
void pack_up(Stage &s, int scene, const std::vector<int> &keys, bool box) {
    static constexpr float done[3][2] = {{5400.0f, 4650.0f}, {5320.0f, 4690.0f}, {5450.0f, 4720.0f}};   // for the others
    const int group = new_group(keys), n = static_cast<int>(keys.size());
    auto as = actors_of(keys);
    for (int turn = 0; box && turn < n; ++turn) {
        const int over = new_barrier(group), time = rand_style(240, 480);
        for (int i = 0; i < n; ++i) {
            Actor &a = *as[static_cast<std::size_t>(i)];
            if (i == turn) {
                walk_to(a, s.pack_x, s.pack_z, false, true);
                a.tasks.back().close = true;
                stand(a, 45, -1, 0x8000);
                stand(a, time, kKneel, 0x8000, note("[village] scene %d: record %d packs at the item box (%d of %d)", scene, record_of(a.key), turn + 1, n));
            }
            sync(a, group, over, 1500);
            if (i == turn && turn + 1 < n) {
                walk_to(a, done[i % 3][0], done[i % 3][1]);
                stand(a, 40, -1, face_to(done[i % 3][0], done[i % 3][1], s.pack_x, s.pack_z));
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        Actor &a = *as[static_cast<std::size_t>(i)];
        stand(a, 1 + i * rand_style(25, 45), -1, -1,
              i > 0 ? nullptr
                    : note(box ? "[village] scene %d: record %d goes out on a quest by the hall's door (%d in the party)"
                               : "[village] scene %d: record %d goes out on a quest without packing (%d in the party)",
                           scene, record_of(a.key), n));
        walk_to(a, s.door_x, s.door_z, false, true);
        leave(a);
    }
}
bool sit_down(Stage &s, int scene, const std::vector<int> &keys, int group, int time);
void packers_due(Stage &s, int scene) {
    for (auto it = g_packing.begin(); it != g_packing.end();) {
        const int id = it->first;
        Packing &p = it->second;
        if (std::any_of(p.keys.begin(), p.keys.end(), [id](int k) { return g_actors[k].packing != id; })) {   // the scene was built again
            for (int k : p.keys) if (g_actors[k].packing == id) g_actors[k].packing = -1;
            it = g_packing.erase(it);
            continue;
        }
        if (!std::all_of(p.keys.begin(), p.keys.end(), [](int k) { return g_actors[k].tasks.empty() && g_actors[k].npc != 0u; })) { ++it; continue; }
        // The table is chosen now, not when they came in: seats kept for a party
        // still at the counter were empty ones that the player could not take.
        if (const int time = std::exchange(p.meal, 0); time > 0 && sit_down(s, scene, p.keys, new_group(p.keys), time)) { ++it; continue; }
        if (p.since == 0u) p.since = g_vblank;
        const bool late = g_vblank - p.since > static_cast<std::uint64_t>(kPackWait);
        // Another party at the box, or on its way there; once there, the player.
        bool taken = p.there && g_player_known && std::hypot(g_player_x - s.pack_x, g_player_z - s.pack_z) < 130.0f;
        for (const auto &[k, o] : g_actors)
            if (scene_of(k) == scene) for (const Task &t : o.tasks) taken = taken || (t.what == Do::Stand && t.motion == kKneel);
        for (const auto &[other, q] : g_packing) taken = taken || (other != id && q.there);
        if (taken && !late) { ++it; continue; }
        if (!p.there) {
            p.there = true;
            p.since = 0u;
            go_to_box(s, p.keys);
            ++it;
            continue;
        }
        const std::vector<int> keys = p.keys;
        for (int k : keys) g_actors[k].packing = -1;
        it = g_packing.erase(it);
        pack_up(s, scene, keys, !taken);
    }
}

// The hall's table: each takes a free seat, they eat and talk, then go.
bool sit_down(Stage &s, int scene, const std::vector<int> &keys, int group, int time) {
    // At one table, where there are more.
    std::vector<std::vector<int>> tables;
    for (std::size_t t = 0; t < s.seat_by.size(); t += 4u) {
        std::vector<int> at;
        for (std::size_t k = t; k < std::min(t + 4u, s.seat_by.size()); ++k) {
            // Nor where the player sits, or stands about to.
            const bool players = g_player_known && std::hypot(g_player_x - s.seats[k].x, g_player_z - s.seats[k].z) < 90.0f;
            if (s.seat_by[k] < 0 && !players) at.push_back(static_cast<int>(k));
        }
        if (at.size() >= keys.size()) tables.push_back(at);
    }
    if (tables.empty()) return false;
    std::vector<int> free = tables[tables.size() == 1u ? 0u : static_cast<std::size_t>(rand_in(0, static_cast<int>(tables.size()) - 1))];
    std::shuffle(free.begin(), free.end(), g_rng);
    auto as = actors_of(keys);
    const int barrier = new_barrier(group);
    for (std::size_t i = 0; i < as.size(); ++i) {
        const Seat &seat = s.seats[static_cast<std::size_t>(free[i])];
        s.seat_by[static_cast<std::size_t>(free[i])] = keys[i];
        walk_path(*as[i], *s.graph, seat.node);
        walk_to(*as[i], seat.ax, seat.az);
        walk_to(*as[i], seat.x, seat.z, false, true);
        sync(*as[i], group, barrier);
        talk(*as[i], group, Mood::Seated, time, seat.x, seat.z, seat.face, free[i],
             i == 0 ? note("[village] scene %d: record %d sits down at the table (%d), for %d s", scene, record_of(keys[0]), static_cast<int>(keys.size()), time / 60)
                    : nullptr);
        get_up(*as[i], *s.graph, seat);
    }
    return true;
}

// ---- The background hunters (mhfu_guild.hpp) ------------------------------------
const GuildHunter *guild_hunter(const Actor &a) {
    const int id = a.guild > 0 ? a.guild : a.member;
    const Guild *g = id > 0 ? guild_live() : nullptr;
    if (g != nullptr) for (const GuildHunter &h : g->hunters) if (h.id == id) return &h;
    return nullptr;
}
const GuildParty *guild_party(const Actor &a) {
    const Guild *g = a.guild > 0 ? guild_live() : nullptr;
    if (g != nullptr) for (const GuildParty &p : g->parties) if (p.id == a.guild_party) return &p;
    return nullptr;
}
// In bed, or no more among them.
bool laid_up(const Actor &a) {
    if (a.guild <= 0 || guild_live() == nullptr) return false;
    const GuildHunter *h = guild_hunter(a);
    return h == nullptr || !guild_fit(*guild_live(), *h);
}
// When a party at home sets off, on the village's clock.
std::uint64_t guild_due(const GuildParty &p) { return g_vblank + 60u * static_cast<std::uint64_t>(std::max(0ll, p.due - guild_live()->time)); }

// When each party is to set off again (set when it comes in).
std::map<int, std::uint64_t> g_party_due;

// Back from a quest: to the Elder with the news, then a cheer, or not.
// how: 1 done, 0 failed, -1 by dice (no one's hunt behind it).
void report(Stage &s, int scene, const std::vector<int> &keys, int group, int how = -1) {
    auto as = actors_of(keys);
    const Node &n = s.graph->nodes[static_cast<std::size_t>(s.quest)];
    const int face = node_face(s, s.quest, s.quest_x, s.quest_z), size = static_cast<int>(as.size());
    const bool won = how < 0 ? rand_in(0, 99) < 80 : how == 1;
    const int time = rand_in(kMinute / 5, kMinute / 3);
    meet(s, as, group, s.quest, row(n.x, n.z, face, size, big_weapons(keys)));
    for (std::size_t i = 0; i < as.size(); ++i) {
        talk(*as[i], group, Mood::Shop, time, n.x, n.z, face, -1,
             i == 0 ? note(won ? "[village] scene %d: record %d tells the Elder of a quest done (%d in the party)"
                               : "[village] scene %d: record %d tells the Elder of a quest failed (%d in the party)",
                           scene, record_of(keys[0]), size)
                    : nullptr);
        stand(*as[i], 82, won ? (rand_in(0, 1) ? kCheer : kArmsUp) : kShrug);
    }
}

// To the store or the smithy, whichever is free (the smithy only for hunters).
bool visit(Stage &s, int scene, const std::vector<int> &keys, int group) {
    std::vector<int> open;
    if (s.counter_node >= 0 && !place_taken(scene, s.counter_x, s.counter_z, keys)) open.push_back(0);
    if (s.smith_node >= 0 && g_actors[keys[0]].hunter && !place_taken(scene, s.smith_x, s.smith_z, keys)) open.push_back(1);
    if (open.empty()) return false;
    const bool smith = open[static_cast<std::size_t>(rand_in(0, static_cast<int>(open.size()) - 1))] == 1;
    const float x = smith ? s.smith_x : s.counter_x, z = smith ? s.smith_z : s.counter_z;
    const int face = smith ? s.smith_face : face_to(x, z, s.shop_x, s.shop_z), n = static_cast<int>(keys.size());
    auto as = actors_of(keys);
    meet(s, as, group, smith ? s.smith_node : s.counter_node, row(x, z, face, n, big_weapons(keys)));
    const int time = visit_length();
    for (std::size_t i = 0; i < as.size(); ++i)
        talk(*as[i], group, Mood::Shop, time, x, z, face, -1,
             i == 0 ? note(smith ? "[village] scene %d: record %d is at the smithy (%d)" : "[village] scene %d: record %d shops at the store (%d)", scene, record_of(keys[0]), n)
                    : nullptr);
    return true;
}

// The hunters of the two newer cottages go there (below, "The hunters of the two newer cottages").
constexpr std::uint64_t kLodgeWay = 170u * 60u;   // from the gate by the Elder up to the cottage, and a moment there
void home_to_lodge(Stage &s, int scene, const std::vector<int> &keys, int group);

// A party comes in.
void arrival(Stage &s, int scene, std::vector<int> keys) {
    const int group = new_group(keys);
    auto as = actors_of(keys);
    const int n = static_cast<int>(as.size());
    const bool quest = std::any_of(as.begin(), as.end(), [](const Actor *a) { return a->quest; });
    const int gate = crowd() && quest ? s.gate : pick_gate(s);   // from a quest by the gate
    for (int i = 0; i < n; ++i)
        enter(*as[static_cast<std::size_t>(i)], s, i * rand_in(30, 60),
              i == 0 ? note(n > 1 ? "[village] scene %d: a party comes in, record %d and %d more" : "[village] scene %d: record %d comes in alone",
                            scene, record_of(keys[0]), n - 1)
                     : nullptr,
              gate);
    const int roll = rand_in(0, 99);
    bool back = false, won = true;
    if (crowd() && scene == kVillageScene) {
        if (as.front()->party >= 0) g_party_due[as.front()->party] = g_vblank + static_cast<std::uint64_t>(rand_in(3 * kMinute / 2, 4 * kMinute));
        if (const GuildParty *p = guild_party(*as.front()); p != nullptr) {   // back from its own hunt: that is the news
            back = p->state == PartyState::Back;
            won = p->won;
            if (back) report(s, scene, keys, group, won ? 1 : 0);
            guild_told(*guild_live(), p->id);
            for (Actor *a : as) a->quest = false;
        }
        for (Actor *a : as) { back = back || a->quest; a->quest = false; }
        const Node &e = s.graph->nodes[static_cast<std::size_t>(s.quest)];
        if (back && as.front()->guild == 0 && !place_busy(scene, e.x, e.z)) report(s, scene, keys, group);
        if (const GuildParty *p = guild_party(*as.front()); back && p != nullptr && as.front()->lodge >= 0 && (keys.size() == 1u || guild_due(*p) > g_vblank + kLodgeWay)) {   // (one alone does not set off again before its friend is well)
            home_to_lodge(s, scene, keys, group);
            return;
        }
    }
    if (scene == kVillageScene) {
        if (n > 1) {
            int at = s.hunter_gather.empty() ? -1 : free_node(s, scene, s.hunter_gather, keys);
            if (at < 0 && !s.side_gather.empty()) at = free_node(s, scene, s.side_gather, keys);
            if (at < 0) {
                std::vector<int> free;
                for (int g : s.gather)
                    if (!place_taken(scene, s.graph->nodes[static_cast<std::size_t>(g)].x, s.graph->nodes[static_cast<std::size_t>(g)].z, keys)) free.push_back(g);
                const std::vector<int> &from = free.empty() ? s.gather : free;
                at = from[static_cast<std::size_t>(rand_in(0, static_cast<int>(from.size()) - 1))];
            }
            const Node &c = s.graph->nodes[static_cast<std::size_t>(at)];
            meet(s, as, group, at, circle(scene, c.x, c.z, keys));
            const int time = rand_in(kMinute / 2, crowd() ? kMinute : 2 * kMinute);
            for (Actor *a : as) talk(*a, group, Mood::Chat, crowd() ? time : rand_in(kMinute / 2, 2 * kMinute), c.x, c.z);
        }
        if (crowd()) {   // to spend it, or to get ready
            if (roll < 65 && won) visit(s, scene, keys, group);   // (nothing to spend after a loss)
            if (roll >= 80 && !back && as.front()->guild == 0) depart(s, scene, keys, group);
            return;
        }
        if (roll < 45 && s.counter_node >= 0) {   // at the counter, in front of the shopkeeper
            const int face = face_to(s.counter_x, s.counter_z, s.shop_x, s.shop_z);
            meet(s, as, group, s.counter_node, row(s.counter_x, s.counter_z, face, n));
            for (int i = 0; i < n; ++i)
                talk(*as[static_cast<std::size_t>(i)], group, Mood::Shop, visit_length(), s.counter_x, s.counter_z, face, -1,
                     i == 0 ? note("[village] scene %d: record %d shops at the store (%d)", scene, record_of(keys[0]), n) : nullptr);
        }
        if (roll >= 70) depart(s, scene, keys, group);
        return;
    }
    // The Guild Hall: the quest board, the counter, then a meal or straight out.
    if (box_mode() == 2 && will_pack(s, keys)) return;
    // With more parties about, one that finds the board or the counter taken
    // stands somewhere free and talks instead.
    const Node &b = s.graph->nodes[static_cast<std::size_t>(s.quest)];
    const Node &c = s.graph->nodes[static_cast<std::size_t>(s.shop)];
    const bool board = hall_more() == 0 || !place_taken(scene, b.x, b.z, keys);
    const bool counter = hall_more() == 0 || !place_taken(scene, c.x, c.z, keys);
    if (const int at = board && counter ? -1 : free_node(s, scene, s.gather, keys); at >= 0) {
        const Node &g = s.graph->nodes[static_cast<std::size_t>(at)];
        const int time = visit_length();
        meet(s, as, group, at, n > 1 ? circle(scene, g.x, g.z, keys) : Spots{{g.x, g.z}});
        for (int i = 0; i < n; ++i)
            talk(*as[static_cast<std::size_t>(i)], group, n > 1 ? Mood::Chat : Mood::Alone, time, g.x, g.z, n > 1 ? -1 : look_out(scene, g), -1,
                 i == 0 ? note("[village] scene %d: record %d waits for room at the board or the counter (%d)", scene, record_of(keys[0]), n) : nullptr);
    }
    if (board) {
        meet(s, as, group, s.quest, row(b.x, b.z, 0x8000, n, big_weapons(keys)));
        for (Actor *a : as) talk(*a, group, n > 1 ? Mood::Board : Mood::Alone, visit_length(), b.x, b.z, 0x8000);
    }
    if (counter) {
        meet(s, as, group, s.shop, row(c.x, c.z, 0xC000, n, big_weapons(keys)));
        for (Actor *a : as) talk(*a, group, Mood::Shop, rand_in(kMinute / 3, kMinute), c.x, c.z, 0xC000);
    }
    const int meal = roll < 55 ? meal_length() : 0;
    if (will_pack(s, keys, meal)) return;
    if (meal > 0) sit_down(s, scene, keys, group, meal);
    depart(s, scene, keys, group);
}

int g_opening = 0;                   // 1 chat, 2 argue, 3 shop (PSPRECOMP_MHFU_VILLAGE_OPENING)
std::vector<int> g_opening_pair;
std::uint64_t g_opening_at = 0u;

int g_meet_at = -1;                  // the opening's meeting node (-1: nearest)

// The meeting place nearest an actor.
int nearest_gather(const Stage &s, GuestMemory &m, const Actor &a, const std::vector<int> &keys) {
    const float lx = loadf(m, a.npc + kNpcPosition), lz = loadf(m, a.npc + kNpcPosition + 8u);
    int at = s.gather.front();
    float bd = 1e30f;
    // A free one first, along the sides before the open.
    const std::vector<int> &own = at_the_guild(s, a) ? s.hunter_gather : s.side_gather;
    for (int pass = own.empty() ? 1 : 0; pass < 3 && bd == 1e30f; ++pass)
    for (int g : pass == 0 ? own : s.gather) {
        if (pass < 2 && place_taken(scene_of(a.key), s.graph->nodes[static_cast<std::size_t>(g)].x, s.graph->nodes[static_cast<std::size_t>(g)].z, keys)) continue;
        const float dx = s.graph->nodes[static_cast<std::size_t>(g)].x - lx, dz = s.graph->nodes[static_cast<std::size_t>(g)].z - lz;
        if (dx * dx + dz * dz < bd) { bd = dx * dx + dz * dz; at = g; }
    }
    return at;
}

// Two or three meet and talk.
void chat(Stage &s, int scene, const std::vector<int> &keys, GuestMemory &m, int place = -1) {
    const int group = new_group(keys);
    auto as = actors_of(keys);
    const int at = place >= 0 ? place : nearest_gather(s, m, *as[0], keys);
    const Node &c = s.graph->nodes[static_cast<std::size_t>(at)];
    meet(s, as, group, at, circle(scene, c.x, c.z, keys));
    // The villagers have a word and go on; hunters stand about longer.
    const bool word = s.guild >= 0 && std::any_of(as.begin(), as.end(), [](const Actor *a) { return !a->hunter; });
    const int time = word ? rand_in(kMinute / 3, kMinute) : chat_length();
    for (std::size_t i = 0; i < as.size(); ++i)
        talk(*as[i], group, Mood::Chat, time, c.x, c.z, -1, -1,
             i == 0 ? note("[village] scene %d: record %d and record %d chat, for %d s", scene, record_of(keys[0]), record_of(keys[1]), time / 60) : nullptr);
    if (rand_in(0, 99) < 30)
        for (Actor *a : as) stand(*a, 80, rand_in(0, 1) ? kCheer : kArmsUp);
}

// Two hunters talk, it turns into a row, and one storms out.
void argue(Stage &s, int scene, int a, int b, GuestMemory &m, int place = -1) {
    const std::vector<int> keys = {a, b};
    const int group = new_group(keys);
    auto as = actors_of(keys);
    float cx, cz;
    if (scene == kHallScene) {   // over a quest at the board
        const Node &n = s.graph->nodes[static_cast<std::size_t>(s.quest)];
        cx = n.x; cz = n.z + 40.0f;
        meet(s, as, group, s.quest, row(n.x, n.z + 40.0f, 0x8000, 2, big_weapons(keys)));
    } else {
        const int at = place >= 0 ? place : nearest_gather(s, m, *as[0], keys);
        const Node &n = s.graph->nodes[static_cast<std::size_t>(at)];
        cx = n.x; cz = n.z;
        meet(s, as, group, at, circle(scene, n.x, n.z, keys));
    }
    for (Actor *x : as) talk(*x, group, Mood::Chat, rand_in(kMinute / 2, kMinute), cx, cz);
    const int row_time = rand_in(kMinute / 2, kMinute);
    talk(*as[0], group, Mood::Argue, row_time, cx, cz, -1, -1, note("[village] scene %d: record %d and record %d argue", scene, record_of(a), record_of(b)));
    talk(*as[1], group, Mood::Argue, row_time, cx, cz);
    stand(*as[0], 60, kStomp, -1, note("[village] scene %d: record %d storms out", scene, record_of(a)));
    walk_path(*as[0], *s.graph, s.gate, true);
    leave(*as[0]);
    stand(*as[1], 110, kShrug);
    stand(*as[1], 62, kThink);
}

// Whether an actor's tasks may be dropped for a chat: nothing with others,
// no coming or going, no seat.
bool free_to_talk(const Actor &a) {
    if (a.hidden || a.npc == 0u || a.home != 0 || a.packing >= 0 || !a.loop.empty()) return false;
    if (g_opening != 0 && std::find(g_opening_pair.begin(), g_opening_pair.end(), a.key) != g_opening_pair.end()) return false;
    for (const Task &t : a.tasks)
        if (t.group >= 0 || t.seat >= 0 || t.what == Do::Leave || t.what == Do::Enter || t.what == Do::Sync) return false;
    return true;
}

// A hunter goes over to someone near and they talk, or argue.
bool seek_company(Stage &s, int scene, Actor &a, GuestMemory &m) {
    const float x = loadf(m, a.npc + kNpcPosition), z = loadf(m, a.npc + kNpcPosition + 8u);
    int best = -1;
    float bd = 1500.0f * 1500.0f;
    for (auto &[k, o] : g_actors) {
        if (k == a.key || scene_of(k) != scene || !free_to_talk(o)) continue;
        const float dx = loadf(m, o.npc + kNpcPosition) - x, dz = loadf(m, o.npc + kNpcPosition + 8u) - z;
        const float d = (dx * dx + dz * dz) * (o.hunter || s.guild < 0 ? 1.0f : 4.0f);   // another hunter rather
        if (d < bd) { bd = d; best = k; }
    }
    if (best < 0) return false;
    Actor &o = g_actors[best];
    o.tasks.clear();
    g_notes[o.key].clear();
    o.started = false;
    o.node = nearest_node(*s.graph, loadf(m, o.npc + kNpcPosition), loadf(m, o.npc + kNpcPosition + 8u));
    if (o.hunter && rand_in(0, 99) < 40) argue(s, scene, a.key, best, m);
    else chat(s, scene, {a.key, best}, m);
    return true;
}

// A party drops what it is doing and goes out on a quest together.
void set_off(Stage &s, int scene, const std::vector<int> &keys, GuestMemory &m) {
    for (int k : keys) {
        Actor &o = g_actors[k];
        o.node = nearest_node(*s.graph, loadf(m, o.npc + kNpcPosition), loadf(m, o.npc + kNpcPosition + 8u));
        o.tasks.clear();
        g_notes[k].clear();
        o.started = false;
    }
    g_party_due.erase(g_actors[keys[0]].party);
    const int group = new_group(keys);
    if (rand_in(0, 99) < 60) visit(s, scene, keys, group);   // supplies first
    depart(s, scene, keys, group);
}

// The parties whose time has come: everyone back in the village, standing
// about or in a chat (which can go on for 20 minutes) and nothing else.
void parties_due(Stage &s, int scene, GuestMemory &m) {
    for (const auto &[party, at] : g_party_due) {
        if (g_vblank < at) continue;
        std::vector<int> keys;
        bool free = true;
        for (const auto &[k, o] : g_actors) {
            if (scene_of(k) != scene || o.party != party || laid_up(o)) continue;
            keys.push_back(k);
            const bool chatting = !o.hidden && o.npc != 0u && !o.tasks.empty() && o.tasks.front().what == Do::Talk && o.tasks.front().mood == Mood::Chat &&
                std::none_of(o.tasks.begin(), o.tasks.end(), [](const Task &t) { return t.what == Do::Leave || t.what == Do::Walk || t.mood == Mood::Argue; });
            free = free && (chatting || free_to_talk(o));
        }
        if (!free || keys.empty() || (g_actors[keys[0]].guild > 0 && keys.size() < 2u)) continue;   // (of two with one laid up, the other waits)
        set_off(s, scene, keys, m);
        return;   // g_party_due changed; the next one next vblank
    }
}

// A villager about the village: an errand to the store, or off to a place a
// good way away to stand a little, or half a minute. One thing at a time:
// with three places planned ahead two ended up on one (run ro_a).
void roam(Stage &s, int scene, Actor &a) {
    if (rand_in(0, 99) < 15 && s.counter_node >= 0 && !place_taken(scene, s.counter_x, s.counter_z, {a.key})) {
        const int face = face_to(s.counter_x, s.counter_z, s.shop_x, s.shop_z);
        walk_path(a, *s.graph, s.counter_node, false, true, s.counter_x, s.counter_z);
        talk(a, -1, Mood::Shop, rand_in(kMinute / 4, kMinute / 2), s.counter_x, s.counter_z, face, -1,
             note("[village] scene %d: record %d shops at the store (%d)", scene, record_of(a.key), 1));
        return;
    }
    const int to = quiet_spot(s, scene, a);
    walk_path(a, *s.graph, to);
    const Node &n = s.graph->nodes[static_cast<std::size_t>(to)];
    stand(a, rand_in(0, 99) < 45 ? rand_in(240, 720) : rand_in(kMinute / 4, kMinute / 2), -1, n.face >= 0 ? n.face : look_out(scene, n));
    if (rand_in(0, 99) < 15) stand(a, 62, kThink);
}

// Something to do alone.
void solo(Stage &s, int scene, Actor &a, int hunters_here, GuestMemory &m) {
    if (s.guild >= 0 && !a.hunter) { roam(s, scene, a); return; }
    const int roll = rand_in(0, 99);
    if (a.hunter && roll < 40 && seek_company(s, scene, a, m)) return;
    if (scene == kHallScene) {
        if (roll < 35) {   // the quest board, the counter, maybe a meal, out
            const Node &b = s.graph->nodes[static_cast<std::size_t>(s.quest)];
            const float x = b.x + static_cast<float>(rand_in(-80, 80));
            walk_path(a, *s.graph, s.quest, false, true, x, b.z);
            talk(a, -1, Mood::Alone, visit_length(), x, b.z, 0x8000, -1, note("[village] scene %d: record %d reads the quest board", scene, record_of(a.key)));
            const Node &c = s.graph->nodes[static_cast<std::size_t>(s.shop)];
            walk_path(a, *s.graph, s.shop);
            talk(a, -1, Mood::Shop, rand_in(kMinute / 3, kMinute), c.x, c.z, 0xC000);
            const int meal = rand_in(0, 99) < 40 ? meal_length() : 0;
            if (will_pack(s, {a.key}, meal)) return;
            if (meal > 0) sit_down(s, scene, {a.key}, new_group({a.key}), meal);
            walk_path(a, *s.graph, s.gate);
            leave(a);
            return;
        }
        if (roll < 75) {
            const int to = quiet_spot(s, scene, a);
            walk_path(a, *s.graph, to);
            const Node &n = s.graph->nodes[static_cast<std::size_t>(to)];
            talk(a, -1, Mood::Alone, rand_in(kMinute / 2, 2 * kMinute), n.x, n.z, n.face >= 0 ? n.face : look_out(scene, n));
            return;
        }
        walk_path(a, *s.graph, s.gate);
        leave(a);
        return;
    }
    if (a.guild > 0) {
        // Out on a quest when their time has come (parties_due), not by dice.
        if (roll >= 58 && roll < 70 && visit(s, scene, {a.key}, new_group({a.key}))) return;
    } else if (a.hunter && a.party >= 0) {
        // Out again only all together, when none of them is busy.
        if (roll >= 40 && roll < 58) {
            std::vector<int> keys;
            bool free = true;
            for (const auto &[k, o] : g_actors)
                if (scene_of(k) == scene && o.party == a.party) { keys.push_back(k); free = free && free_to_talk(o); }
            if (free) { set_off(s, scene, keys, m); return; }
        }
        if (roll >= 58 && roll < 70 && visit(s, scene, {a.key}, new_group({a.key}))) return;
    } else if (a.hunter && roll >= 40 && roll < 52 && hunters_here > 2) { depart(s, scene, {a.key}, new_group({a.key})); return; }
    // Now and then a hunter goes off another way (the Training School) and
    // comes back later, by any way in (g_style, so a seed's scenes stay).
    if (a.hunter && a.guild == 0 && s.gates.size() > 1 && rand_style(0, 99) < 10) {
        stand(a, 1, -1, -1, note("[village] scene %d: record %d heads for the Training School", scene, record_of(a.key)));
        walk_path(a, *s.graph, s.gates[static_cast<std::size_t>(rand_style(1, static_cast<int>(s.gates.size()) - 1))]);
        leave(a);
        return;
    }
    if (roll >= 52 && roll < 64 && s.counter_node >= 0) {   // to the store
        const int face = face_to(s.counter_x, s.counter_z, s.shop_x, s.shop_z);
        walk_path(a, *s.graph, s.counter_node, false, true, s.counter_x, s.counter_z);
        talk(a, -1, Mood::Shop, visit_length(), s.counter_x, s.counter_z, face, -1,
             note("[village] scene %d: record %d shops at the store (%d)", scene, record_of(a.key), 1));
        return;
    }
    const int to = quiet_spot(s, scene, a);
    walk_path(a, *s.graph, to);
    const Node &n = s.graph->nodes[static_cast<std::size_t>(to)];
    stand(a, rand_in(kMinute / 2, 3 * kMinute), -1, n.face >= 0 ? n.face : look_out(scene, n));
    if (roll < 25) stand(a, 62, kThink);
}

void free_seat(int key) {
    for (Stage &s : g_stage)
        for (int &k : s.seat_by) if (k == key) k = -1;
}

// ---- The lower lane's people (mhfu_lane.cpp; only with a layout that has it) -----
// The village's graph with the way there and the lane added to it: from the
// house path (10) over the ledge beside the Farm Lift and the bridge.
struct LaneNodes { int family_door, cottage_door, yard, wood, ore, end, upper_door[2], view, bow, gate, pool[kLanePools], way_top, way_foot, way_seat[kLaneGreat], way_look[kLaneGreat], chat[2 * kLaneGreat + 2], bath_door, foot_bath, seat[2], cascade[kLaneCascades], stall[kLaneStalls], bunk_door, guest_door, low_door[3], well, low_wood, low_seat, low_chat[4], top_door[2], top_seat, top_yard, lodge_door[2], lodge_yard[2], lodge_gear[2]; };
LaneNodes g_lane_nodes{};
Graph lane_graph(const Graph &village) {
    Graph g = village;
    const auto add = [&g](float x, float z, int from) {
        g.nodes.push_back(Node{x, z});
        g.links.emplace_back();
        const int n = static_cast<int>(g.nodes.size()) - 1;
        g.links[static_cast<std::size_t>(n)].push_back(from);
        g.links[static_cast<std::size_t>(from)].push_back(n);
        return n;
    };
    const auto along = [&](float s, float off, int from) { const LanePlace p = lane_place(s, off); return add(p.x, p.z, from); };
    const auto door = [&](int house, int from) { const LanePlace p = lane_door(house, 75.0f); return add(p.x, p.z, from); };
    int n = 10;
    for (const auto &p : {std::array{10400.0f, 10550.0f}, {10520.0f, 10880.0f}, {10380.0f, 11000.0f}, {10300.0f, 11150.0f}, {10700.0f, 11150.0f}, {11250.0f, 11130.0f},
                          {11700.0f, 11150.0f}, {12080.0f, 11060.0f}, {12600.0f, 11055.0f}, {13450.0f, 11055.0f}})
        n = add(p[0], p[1], n);
    const int bridge_end = n;
    const int first = n = along(600.0f, 0.0f, n);
    const int family = along(1180.0f, 0.0f, n);
    g_lane_nodes.family_door = door(0, family);
    n = along(1800.0f, 0.0f, family);
    const int below = n;
    const int middle = along(2350.0f, 0.0f, n), in = along(2350.0f, -240.0f, middle);
    g_lane_nodes.yard = along(2350.0f, -430.0f, in);
    g_lane_nodes.wood = along(2210.0f, -430.0f, g_lane_nodes.yard);
    g_lane_nodes.ore = along(2550.0f, -500.0f, g_lane_nodes.yard);
    const int cottage = along(2600.0f, 0.0f, middle);
    g_lane_nodes.cottage_door = door(1, cottage);
    const int turning = n = along(2850.0f, 0.0f, cottage);
    n = along(3300.0f, 0.0f, n);
    const int below_east = n;
    n = along(4000.0f, 0.0f, n);
    n = along(4200.0f, 0.0f, n);
    n = along(4700.0f, 0.0f, n);
    [[maybe_unused]] const auto join = [&g](int a, int b) { g.links[static_cast<std::size_t>(a)].push_back(b); g.links[static_cast<std::size_t>(b)].push_back(a); };
    // The hot springs: from the road under their arch and down the great steps,
    // a landing with a stall and a pool to each, to the old pools at the foot.
    const auto on_way = [&](float down, float aside, int from) { const LanePlace p = lane_way(down, aside); return add(p.x, p.z, from); };
    int landing = g_lane_nodes.way_top = on_way(40.0f, 0.0f, along(2850.0f, -265.0f, turning));
    for (int k = 0; k < kLaneGreat; ++k) {
        const float down = kLaneTier * static_cast<float>(k);
        landing = on_way(down + 190.0f, 0.0f, landing);
        const int by_pool = g_lane_nodes.pool[3 + k] = on_way(down + 262.0f, 265.0f, landing);
        const LanePlace p = lane_stall(5 + k, 92.0f);
        const int by_stall = g_lane_nodes.stall[5 + k] = add(p.x, p.z, landing);
        g_lane_nodes.way_seat[k] = on_way(down + 238.0f, -315.0f, by_stall);
        g_lane_nodes.way_look[k] = on_way(down + 140.0f, 130.0f, landing);   // by the pool's side of the landing
        g_lane_nodes.chat[2 * k] = on_way(down + 455.0f, 300.0f, by_pool);
        g_lane_nodes.chat[2 * k + 1] = on_way(down + 85.0f, -300.0f, landing);
    }
    const int bottom = g_lane_nodes.way_foot = on_way(kLaneTier * kLaneGreat + 80.0f, -40.0f, landing);
    g_lane_nodes.seat[0] = along(kLaneSeats[0].at, kLaneSeats[0].off - 62.0f, bottom);
    // By the last landing's yard to the old pools: the bathhouse, the wide
    // pool, and round to the two under the road's wall.
    const int foot_of_it = along(3950.0f, -1000.0f, on_way(1040.0f, -720.0f, on_way(1600.0f, -740.0f, on_way(kLaneTier * kLaneGreat + 60.0f, -420.0f, bottom))));
    g_lane_nodes.chat[2 * kLaneGreat] = on_way(kLaneTier * kLaneGreat + 170.0f, -480.0f, bottom);
    g_lane_nodes.chat[2 * kLaneGreat + 1] = along(4010.0f, -860.0f, foot_of_it);
    const int by_door = along(4015.0f, -470.0f, along(4040.0f, -780.0f, foot_of_it));
    g_lane_nodes.bath_door = door(9, by_door);
    const int brink = along(4300.0f, -1170.0f, along(4150.0f, -1080.0f, foot_of_it));
    g_lane_nodes.pool[2] = along(4300.0f, -1280.0f, brink);
    g_lane_nodes.seat[1] = along(kLaneSeats[1].at, kLaneSeats[1].off - 62.0f, along(4680.0f, -1050.0f, brink));
    const int under = along(4420.0f, -455.0f, by_door);
    g_lane_nodes.pool[0] = along(4420.0f, -595.0f, under);
    g_lane_nodes.pool[1] = along(5300.0f, -600.0f, along(5300.0f, -455.0f, along(4860.0f, -452.0f, under)));
    g_lane_nodes.foot_bath = along(kLaneFootBathAt, -150.0f, along(kLaneFootBathAt, 0.0f, n));
    for (int k = 0; k < kLaneStalls; ++k) {
        const LanePlace p = lane_stall(k, 92.0f);
        if (k < 4) g_lane_nodes.stall[k] = add(p.x, p.z, k == 0 ? cottage : k == 1 ? first : k == 2 ? n : family);
    }
    for (int k = 0; k < kLaneCascades; ++k) {   // by the lowest basin of each stair
        const LanePool q = lane_cascade(k, 0);
        g_lane_nodes.cascade[k] = along(q.at, q.off - 75.0f, k == 0 ? below : below_east);
    }
    g_lane_nodes.end = n;
    g_lane_nodes.gate = along(5560.0f, 30.0f, along(5200.0f, 0.0f, n));
    // The upper street, from the first stair past the second.
    const auto climb = [&](int stair, float up, int from) { const LanePlace p = lane_stair(stair, up); return add(p.x, p.z, from); };
    n = climb(0, 1.0f, climb(0, 0.0f, below));
    g_lane_nodes.upper_door[0] = door(5, n);
    n = along(2500.0f, 1155.0f, n);
    const LanePlace above = lane_stall(4, 92.0f);   // (the great steps' own are with those)
    g_lane_nodes.stall[4] = add(above.x, above.z, n);
    g_lane_nodes.view = along(2750.0f, 1050.0f, n);
    n = along(3000.0f, 1155.0f, n);
    const int foot = climb(1, 0.0f, below_east), head = climb(1, 1.0f, foot);
    join(n, head);
    n = head;
    for (const float s : {3950.0f, 4420.0f}) n = along(s, 1155.0f, n);
    g_lane_nodes.upper_door[1] = door(7, n);
    const int by_bow = n = along(4800.0f, 1155.0f, n);
    g_lane_nodes.bow = along(5180.0f, 1190.0f, n);
    // The hollow: from the bridge's end down its stair, between the homes to the
    // well, and on to the seat at its edge.
    const auto low = [&](float x, float z, int from) { return add(x, z, from); };
    const LanePlace over_it = lane_down(0.0f), under_it = lane_down(1.0f);
    const int turn = low(over_it.x, 11100.0f, bridge_end);
    join(turn, first);
    const int down = low(under_it.x, under_it.z + 45.0f, low(over_it.x, over_it.z - 40.0f, turn));
    const int green = low(13820.0f, 12420.0f, down), brow = low(13770.0f, 13220.0f, low(13810.0f, 12900.0f, green));
    const LanePlace bunk = lane_door(kLaneBunkhouse, 75.0f), guest = lane_door(kLaneGuesthouse, 75.0f), homes[3] = {lane_door(kLaneHollowHome, 75.0f), lane_door(kLaneHollowHome + 1, 75.0f), lane_door(kLaneHollowHome + 2, 75.0f)};
    g_lane_nodes.bunk_door = low(bunk.x, bunk.z, low(13720.0f, bunk.z, green));
    g_lane_nodes.low_door[0] = low(homes[0].x, homes[0].z, green);
    g_lane_nodes.low_chat[0] = low(13730.0f, 12330.0f, down);
    g_lane_nodes.low_chat[1] = low(13930.0f, 13000.0f, brow - 1);
    const int landing_low = low(13770.0f, 13690.0f, brow);
    g_lane_nodes.low_chat[2] = low(13560.0f, 13490.0f, landing_low);
    const int before = low(13780.0f, 14020.0f, landing_low);
    g_lane_nodes.low_door[1] = low(homes[1].x, homes[1].z, low(13710.0f, homes[1].z, before));
    g_lane_nodes.guest_door = low(guest.x, guest.z, before);
    g_lane_nodes.well = low(13700.0f, 14400.0f, before);
    g_lane_nodes.low_door[2] = low(homes[2].x, homes[2].z, g_lane_nodes.well);
    g_lane_nodes.low_wood = low(13430.0f, 14270.0f, g_lane_nodes.well);
    g_lane_nodes.low_chat[3] = low(14010.0f, 14540.0f, low(13880.0f, 14420.0f, g_lane_nodes.well));
    g_lane_nodes.low_seat = low(13800.0f, 15322.0f, low(13690.0f, 15322.0f, low(13690.0f, 15200.0f, low(13745.0f, 15040.0f, low(13745.0f, 14800.0f, g_lane_nodes.well)))));
    // The top street: up the third stair, along it both ways, and down the slope
    // at its west end, round behind the first home to the upper street.
    const auto top = [&](float s, float in, int from) { const LanePlace p = lane_top(s, in); return add(p.x, p.z, from); };
    const int third = climb(2, 0.0f, head);
    const int stair_top = climb(2, 1.0f, third);
    int up_there = stair_top;
    const LanePlace doors[2] = {lane_door(kLaneTopHome[0], 75.0f), lane_door(kLaneTopHome[1], 75.0f)};
    g_lane_nodes.top_door[1] = add(doors[1].x, doors[1].z, top(5100.0f, 170.0f, top(4650.0f, 170.0f, up_there)));
    for (const float s : {3750.0f, 3250.0f}) up_there = top(s, 170.0f, up_there);
    g_lane_nodes.top_door[0] = add(doors[0].x, doors[0].z, up_there);
    up_there = g_lane_nodes.top_seat = top(kLaneTopSeat, 185.0f, up_there);
    g_lane_nodes.top_yard = add(15800.0f, 9330.0f, up_there);
    for (const float s : {2000.0f, 1500.0f, 1050.0f}) up_there = top(s, 170.0f, up_there);
    up_there = along(880.0f, 2200.0f, up_there);
    up_there = along(1270.0f, 1700.0f, along(1130.0f, 1985.0f, along(930.0f, 2020.0f, up_there)));
    join(along(1270.0f, 1155.0f, up_there), g_lane_nodes.upper_door[0]);
    // The two newer cottages: where they stand and talk before the door, and the bench with their gear.
    const int by[2] = {stair_top, along(5110.0f, 1270.0f, by_bow)};
    static constexpr float yard_at[2][2] = {{100.0f, 185.0f}, {-70.0f, 190.0f}};
    for (int k = 0; k < 2; ++k) {
        const LanePlace yard = lane_front(kLaneCottage[k], yard_at[k][0], yard_at[k][1]), gear = lane_front(kLaneCottage[k], kLaneCottageGear[k], 118.0f);
        g_lane_nodes.lodge_yard[k] = add(yard.x, yard.z, by[k]);
        g_lane_nodes.lodge_door[k] = door(kLaneCottage[k], g_lane_nodes.lodge_yard[k]);
        g_lane_nodes.lodge_gear[k] = add(gear.x, gear.z, g_lane_nodes.lodge_yard[k]);
    }
    return g;
}

// The stalls sell. A villager's number (+0x480) says what talking to it opens:
// number 1's is the store's Buy, Sell, Buy (to Box). A keeper has it only
// while the player is at its stall, for the game looks its own people up by it.
// PSPRECOMP_MHFU_VILLAGE_STALLS=0 leaves them to chat (a control).
constexpr unsigned kTypeChat = 0x0Au, kTypeHunter = kTypeChat, kTypeStore = 1u, kTypeSmith = 3u;
bool stalls_sell() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_STALLS"); return v == nullptr || *v != '0'; }();
    return on;
}
void keep_shop(GuestMemory &m, const Actor &a, bool buyer) {
    if (!stalls_sell() || talk_target(m) == a.npc) return;
    m.store8(a.npc + kNpcNumber, static_cast<std::uint8_t>(!buyer ? kTypeChat : a.stall == kLaneSmithy ? kTypeSmith : kTypeStore));
}

// Who lives there: one at the family home, who goes to the yard for wood and
// ore and back in; two hunters in the cottage, who meet in the yard, take a
// quest from the Elder, go out by the gate, and come home over the bridge.
void lane_people(GuestMemory &m, Stage &s, int scene) {
    const Graph &g = *s.graph;
    const auto face_place = [&](int node, float at, float off) { const LanePlace p = lane_place(at, off); return node_face(s, node, p.x, p.z); };
    std::vector<int> cottage;
    bool ready = true;
    for (auto &[k, a] : g_actors) {
        if (scene_of(k) != scene || a.home == 0 || a.npc == 0u) continue;
        const bool now = a.hidden && a.tasks.empty() && g_vblank >= a.ready_at;
        if (a.home == 9 && a.stall >= 0) {   // behind the counter: on the stool, and up when someone comes to buy
            if (a.hidden) continue;
            const LanePlace front = lane_stall(a.stall, 100.0f);
            bool asked = g_player_known && std::hypot(g_player_x - front.x, g_player_z - front.z) < 150.0f;
            for (const auto &[ok, o] : g_actors) {
                if (asked || ok == k || scene_of(ok) != scene || o.hidden || o.npc == 0u || o.home == 9) continue;
                asked = std::hypot(loadf(m, o.npc + kNpcPosition) - front.x, loadf(m, o.npc + kNpcPosition + 8u) - front.z) < 125.0f;
            }
            keep_shop(m, a, g_player_known && std::hypot(g_player_x - front.x, g_player_z - front.z) < 220.0f);
            if (a.tasks.empty()) {
                const LanePlace &at = asked ? a.post : a.seat;
                a.seated = !asked;
                walk_to(a, at.x, at.z, false, true);
                stand(a, 4 * kMinute, asked ? -1 : kPoseSit, face_to(at.x, at.z, asked ? front.x : at.x + a.post_look.x - a.post.x, asked ? front.z : at.z + a.post_look.z - a.post.z),
                      note(asked ? "[village] scene %d: keeper %d gets up for a customer" : "[village] scene %d: keeper %d sits down", scene, record_of(k)));
            } else if (a.tasks.front().what == Do::Stand && a.started && a.seated == asked) {
                a.timer = std::min(a.timer, a.seated ? 1 : 200);   // up at once, down again when they have gone
            }
            continue;
        }
        if (a.home == 9) {   // stays where it was put, all day
            if (a.tasks.empty() && !a.hidden) {
                stand(a, 4 * kMinute, a.post_pose, face_to(a.post.x, a.post.z, a.post_look.x, a.post_look.z));
            }
            continue;
        }
        if (a.home == 2) {
            if (laid_up(a)) continue;   // in bed
            cottage.push_back(k);
            ready = ready && now;
            continue;
        }
        if (!now) continue;
        if (a.home >= 35 && a.home < 40) {   // from the top street: its yard and its bench, or down to a stall
            const int own = g_lane_nodes.top_door[a.home - 35];
            enter(a, s, 0, note("[village] scene %d: record %d comes out of a home on the top street", scene, record_of(k)), own);
            int stop = a.been ? rand_in(0, 2) : a.home - 35;
            a.been = true;
            for (int i = 0; i < 2; ++i, stop += rand_in(1, 2)) {
                if (stop % 3 == 0) {
                    const LanePlace seat = lane_top(kLaneTopSeat, 66.0f), out = lane_top(kLaneTopSeat, -300.0f);
                    const Node &by = g.nodes[static_cast<std::size_t>(g_lane_nodes.top_seat)];
                    walk_path(a, g, g_lane_nodes.top_seat);
                    walk_to(a, seat.x, seat.z);
                    stand(a, rand_in(kMinute / 2, kMinute), kPoseSit, face_to(seat.x, seat.z, out.x, out.z), note("[village] scene %d: record %d sits at the top street's edge", scene, record_of(k)));
                    walk_to(a, by.x, by.z);
                    continue;
                }
                const bool yard = stop % 3 == 1;
                const LanePlace stall = lane_stall(4, 0.0f);
                const int node = yard ? g_lane_nodes.top_yard : g_lane_nodes.stall[4];
                walk_path(a, g, node);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, yard ? node_face(s, node, 15850.0f, 9210.0f) : node_face(s, node, stall.x, stall.z),
                      note(yard ? "[village] scene %d: record %d looks at the snowman" : "[village] scene %d: record %d is down from the top street, at a stall", scene, record_of(k)));
            }
            walk_path(a, g, own);
            go_indoors(a);
            continue;
        }
        if (a.home >= 30) {   // from the hollow: to the well, the wood, the seat with the view, or up to the lane
            const int own = g_lane_nodes.low_door[a.home - 30];
            enter(a, s, 0, note("[village] scene %d: record %d comes out of a home in the hollow", scene, record_of(k)), own);
            const auto look = [&](int node, float x, float z, const char *what) {
                walk_path(a, g, node);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, node_face(s, node, x, z), note(what, scene, record_of(k)));
            };
            int stop = a.been ? rand_in(0, 3) : (a.home - 30) * 2;
            a.been = true;
            for (int i = 0; i < 2; ++i, stop += rand_in(1, 3)) {
                switch (stop % 4) {
                case 0: look(g_lane_nodes.well, 13840.0f, 14560.0f, "[village] scene %d: record %d at the well"); break;
                case 1: look(g_lane_nodes.low_wood, 13290.0f, 14260.0f, "[village] scene %d: record %d at the hollow's woodpile"); break;
                case 2: {
                    walk_path(a, g, g_lane_nodes.low_seat);
                    walk_to(a, 13782.0f, 15264.0f);
                    stand(a, rand_in(kMinute / 2, kMinute), kPoseSit, face_to(13782.0f, 15264.0f, 13782.0f, 15800.0f), note("[village] scene %d: record %d sits at the hollow's edge", scene, record_of(k)));
                    walk_to(a, 13800.0f, 15322.0f);
                    break;
                }
                default: {
                    const LanePlace to = lane_stall(1, 0.0f);
                    look(g_lane_nodes.stall[1], to.x, to.z, "[village] scene %d: record %d is up from the hollow, at a stall");
                    break;
                }
                }
            }
            walk_path(a, g, own);
            go_indoors(a);
            continue;
        }
        if (a.home >= 20) continue;   // in pairs, below
        if (a.home >= 10) {   // a visitor: three things to see, and back to the bathhouse
            const int i = a.home - 10;
            const float beside = static_cast<float>(i % 5 - 2);
            const bool guest = i % 2 == 0;
            const int lodging = guest ? g_lane_nodes.guest_door : g_lane_nodes.bath_door;
            // Seven who came out of two doors together went in a line over the grass
            // behind the stalls, the bathhouse's way round, and nobody was on the
            // great steps. The first time each is out already, on the steps, and goes
            // up and down them from landing to landing; later from its door. The
            // seventh comes out of the guesthouse from the start, for the hollow.
            enum class See { Stall, Bench, Pool };
            struct Sight { See what; int tier; };
            static constexpr Sight first[][3] = {{{See::Stall, 0}, {See::Pool, 2}, {See::Stall, 1}}, {{See::Pool, 1}, {See::Stall, 2}, {See::Bench, 0}}, {{See::Bench, 1}, {See::Pool, 0}, {See::Stall, 2}},
                                                 {{See::Pool, 2}, {See::Stall, 0}, {See::Bench, 1}}, {{See::Stall, 2}, {See::Pool, 0}, {See::Bench, 2}}, {{See::Bench, 2}, {See::Stall, 1}, {See::Pool, 1}}};
            const bool out = !a.begun && i < static_cast<int>(std::size(first));
            a.begun = true;
            const auto place_of = [&](const Sight &q) { return q.what == See::Stall ? g_lane_nodes.stall[5 + q.tier] : q.what == See::Bench ? g_lane_nodes.way_seat[q.tier] : g_lane_nodes.way_look[q.tier]; };
            enter(a, s, 0, note(out ? "[village] scene %d: visitor %d is on the great steps" : guest ? "[village] scene %d: visitor %d comes out of the guesthouse" : "[village] scene %d: visitor %d comes out of the bathhouse", scene, record_of(k)), out ? place_of(first[i][0]) : lodging);
            const auto sit_at = [&](int node, float at, float off, const char *what) {
                const LanePlace seat = lane_place(at, off), front = lane_place(at, off - 200.0f);
                walk_path(a, g, node);
                walk_to(a, seat.x, seat.z);
                stand(a, rand_in(kMinute / 2, kMinute), kPoseSit, face_to(seat.x, seat.z, front.x, front.z), note(what, scene, record_of(k)));
                const Node &out = g.nodes[static_cast<std::size_t>(node)];
                walk_to(a, out.x, out.z);
            };
            const auto look_at = [&](int node, float at, float off, const char *what) {
                walk_path(a, g, node);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, face_place(node, at, off), note(what, scene, record_of(k)));
            };
            const auto bench = [&](int tier) {   // by one of the great steps' stalls
                const LanePlace seat = lane_way_bench(tier, i % 2 == 0 ? -36.0f : 36.0f), front = lane_way(kLaneTier * static_cast<float>(tier), -330.0f);
                const Node &by = g.nodes[static_cast<std::size_t>(g_lane_nodes.way_seat[tier])];
                walk_path(a, g, g_lane_nodes.way_seat[tier]);
                walk_to(a, seat.x, seat.z);
                stand(a, rand_in(kMinute / 2, kMinute), kPoseSit, face_to(seat.x, seat.z, front.x, front.z), note("[village] scene %d: visitor %d sits by a stall", scene, record_of(k)));
                walk_to(a, by.x, by.z);
            };
            const auto at_stall = [&](int stall) {
                const LanePlace p = lane_stall(stall, 92.0f + 8.0f * static_cast<float>(i % 2), 46.0f * beside * (stall < 5 ? 1.0f : 0.8f));
                walk_path(a, g, g_lane_nodes.stall[stall]);
                walk_to(a, p.x, p.z);
                const LanePlace to = lane_stall(stall, 0.0f);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, face_to(p.x, p.z, to.x, to.z), note("[village] scene %d: visitor %d at a stall", scene, record_of(k)));
            };
            const auto over_pool = [&](int tier) {   // from a landing, over its pool
                const float down = kLaneTier * static_cast<float>(tier);
                const LanePlace p = lane_way(down + 180.0f + 75.0f * beside, 130.0f), to = lane_way(down + 200.0f, 700.0f);
                walk_path(a, g, g_lane_nodes.way_look[tier]);
                walk_to(a, p.x, p.z);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, face_to(p.x, p.z, to.x, to.z), note("[village] scene %d: visitor %d looks out over a great pool", scene, record_of(k)));
            };
            if (out)
                for (const Sight &q : first[i]) {
                    if (q.what == See::Stall) at_stall(5 + q.tier);
                    else if (q.what == See::Bench) bench(q.tier);
                    else over_pool(q.tier);
                }
            int stop = i;   // each begins elsewhere
            for (int n = 0; n < 3 && !out; ++n, stop += rand_in(1, 3)) {
                switch (stop % 14) {
                case 10: case 11: bench(i / 2 % kLaneGreat); break;   // its own place: no two on one
                case 12: case 13: over_pool(rand_in(0, kLaneGreat - 1)); break;
                case 0: case 2: case 6: case 9: at_stall(n == 0 ? (5 + i) % kLaneStalls : rand_in(0, kLaneStalls - 1)); break;
                case 1: case 5: sit_at(g_lane_nodes.foot_bath, kLaneFootBathAt + 55.0f * beside, kLaneFootBathOff, "[village] scene %d: visitor %d rests at the foot bath"); break;
                case 8: {   // the lowest basin by a stair, looking up at it
                    const int c = rand_in(0, kLaneCascades - 1);
                    const LanePool q = lane_cascade(c, 0);
                    const LanePlace seat = lane_place(q.at + (i % 2 == 0 ? -66.0f : 66.0f), q.off + 3.0f), up = lane_place(q.at, q.off + 300.0f);
                    const Node &by = g.nodes[static_cast<std::size_t>(g_lane_nodes.cascade[c])];
                    walk_path(a, g, g_lane_nodes.cascade[c]);
                    walk_to(a, seat.x, seat.z);
                    stand(a, rand_in(kMinute / 2, kMinute), kPoseSit, face_to(seat.x, seat.z, up.x, up.z), note("[village] scene %d: visitor %d sits at the basins by the stairs", scene, record_of(k)));
                    walk_to(a, by.x, by.z);
                    break;
                }
                case 3: case 7: {
                    const LaneSeat &b = kLaneSeats[stop % 14 / 4];
                    sit_at(g_lane_nodes.seat[stop % 14 / 4], b.at + 32.0f * beside, b.off, "[village] scene %d: visitor %d sits under a parasol");
                    break;
                }
                default: look_at(g_lane_nodes.view, 2750.0f, -600.0f, "[village] scene %d: visitor %d looks out from the upper street"); break;
                }
            }
            walk_path(a, g, lodging);
            go_indoors(a);
            continue;
        }
        if (a.home >= 5) {   // a bather: one pool, often another, and in again
            // Each its own place in every pool, clear of the way in.
            static constexpr float places[4][2] = {{-0.52f, 0.2f}, {0.5f, 0.2f}, {-0.3f, -0.45f}, {0.32f, -0.45f}};
            const float *own = places[a.home - 5];
            int pool = 3 + (a.home - 5) % kLaneGreat;   // the great ones first
            if (a.been) pool = rand_in(0, kLanePools - 1);
            const bool in = !a.been && a.home % 2 == 1;   // two of the four are there from the start
            enter(a, s, 0, note(in ? "[village] scene %d: record %d is at the great pools" : "[village] scene %d: record %d comes out of the bathhouse", scene, record_of(k)), in ? g_lane_nodes.pool[pool] : g_lane_nodes.bath_door);
            a.been = true;
            const int count = rand_in(1, 2);
            for (int n = 0; n < count; ++n, pool = (pool + 1) % kLanePools) {
                const LanePlace sit = lane_in_pool(pool, own[0], own[1]), to = lane_in_pool(pool, 0.0f, 0.0f);
                walk_path(a, g, g_lane_nodes.pool[pool]);
                walk_to(a, sit.x, sit.z);
                stand(a, rand_in(kMinute, 2 * kMinute), kPoseSit, face_to(sit.x, sit.z, to.x, to.z), note("[village] scene %d: record %d soaks in the hot spring", scene, record_of(k)));
                const Node &in = g.nodes[static_cast<std::size_t>(g_lane_nodes.pool[pool])];
                walk_to(a, in.x, in.z);
            }
            walk_path(a, g, g_lane_nodes.bath_door);
            go_indoors(a);
            continue;
        }
        if (a.home >= 3) {   // from the upper street: to the rail, the bow, or down the stairs
            const int own = g_lane_nodes.upper_door[a.home - 3];
            enter(a, s, 0, note("[village] scene %d: record %d comes out of a home on the upper street", scene, record_of(k)), own);
            struct Stop { int node; float at, off; const char *what; };
            const Stop stops[] = {{g_lane_nodes.view, 2750.0f, -600.0f, "[village] scene %d: record %d looks out from the upper street"},
                                  {g_lane_nodes.bow, 5420.0f, 1150.0f, "[village] scene %d: record %d at the great bow"},
                                  {g_lane_nodes.gate, 5800.0f, 0.0f, "[village] scene %d: record %d at the lane's gate"},
                                  {g_lane_nodes.wood, 2050.0f, -590.0f, "[village] scene %d: record %d at the woodpile"},
                                  {g_lane_nodes.stall[1], 560.0f, 260.0f, "[village] scene %d: record %d at a stall"},
                                  {g_lane_nodes.foot_bath, kLaneFootBathAt, kLaneFootBathOff, "[village] scene %d: record %d stops by the foot bath"}};
            const int first = rand_in(0, 5);
            for (int i = 0; i < 2; ++i) {
                const Stop &p = stops[(first + i * rand_in(1, 5)) % 6];
                walk_path(a, g, p.node);
                stand(a, rand_in(kMinute / 4, kMinute / 2), -1, face_place(p.node, p.at, p.off), note(p.what, scene, record_of(k)));
            }
            walk_path(a, g, own);
            go_indoors(a);
            continue;
        }
        enter(a, s, 0, note("[village] scene %d: record %d comes out of the family home", scene, record_of(k)), g_lane_nodes.family_door);
        const int roll = rand_in(0, 99);
        if (roll < 75) {
            walk_path(a, g, g_lane_nodes.wood);
            stand(a, rand_in(kMinute / 3, kMinute), -1, face_place(g_lane_nodes.wood, 2050.0f, -590.0f), note("[village] scene %d: record %d at the woodpile", scene, record_of(k)));
            stand(a, 62, kThink);
        }
        if (roll >= 40) {
            walk_path(a, g, g_lane_nodes.ore);
            stand(a, rand_in(kMinute / 3, kMinute), -1, face_place(g_lane_nodes.ore, 2680.0f, -490.0f), note("[village] scene %d: record %d at the ore bins", scene, record_of(k)));
        }
        if (roll >= 80) {   // along the lane to its end, for the view
            walk_path(a, g, g_lane_nodes.end);
            stand(a, rand_in(kMinute / 2, kMinute), -1, face_place(g_lane_nodes.end, 4700.0f, -600.0f));
        }
        walk_path(a, g, g_lane_nodes.family_door);
        go_indoors(a);
    }
    // Two who came together: they walk down and about, and stop to talk.
    // The last of them are hunters who sleep at the bunkhouse, and keep to the hollow.
    for (int pair = 0; pair < 5; ++pair) {
        const bool bunk = pair == 4;
        const int lodging = bunk ? g_lane_nodes.bunk_door : pair % 2 == 1 ? g_lane_nodes.guest_door : g_lane_nodes.bath_door;
        std::vector<int> two;
        bool both = true;
        for (const auto &[k, a] : g_actors)
            if (scene_of(k) == scene && a.home == 20 + pair) { two.push_back(k); both = both && a.npc != 0u && a.hidden && a.tasks.empty() && g_vblank >= a.ready_at; }
        if (two.size() != 2u || !both) continue;
        const int group = new_group(two);
        auto as = actors_of(two);
        // The bathhouse's pairs begin at the head and at the foot of the great steps.
        const int from = as[0]->been || bunk || pair % 2 == 1 ? lodging : pair == 0 ? g_lane_nodes.way_top : g_lane_nodes.way_foot;
        for (std::size_t i = 0; i < 2u; ++i) enter(*as[i], s, static_cast<int>(i) * 80, i > 0u ? nullptr : note(bunk ? "[village] scene %d: records %d and %d come out of the bunkhouse" : "[village] scene %d: records %d and %d go for a walk by the springs", scene, record_of(two[0]), record_of(two[1])), from);
        const int places = bunk ? static_cast<int>(std::size(g_lane_nodes.low_chat)) : 2 * kLaneGreat + 2;
        const int *spots = bunk ? g_lane_nodes.low_chat : g_lane_nodes.chat;
        int at = as[0]->been ? rand_in(0, places - 1) : bunk ? 0 : pair * 2 + 1;
        for (int n = 0; n < 3; ++n, at = (at + rand_in(1, places - 1)) % places) {
            const Node &c = g.nodes[static_cast<std::size_t>(spots[at])];
            meet(s, as, group, spots[at], ring(c.x, c.z, 2, big_weapons(two)));
            for (std::size_t i = 0; i < 2u; ++i) talk(*as[i], group, Mood::Chat, rand_in(kMinute / 2, kMinute + kMinute / 2), c.x, c.z, -1, -1, i > 0u ? nullptr : note(bunk ? "[village] scene %d: records %d and %d stop to talk in the hollow (%d)" : "[village] scene %d: records %d and %d stop to talk by the springs (%d)", scene, record_of(two[0]), record_of(two[1]), at));
        }
        for (std::size_t i = 0; i < 2u; ++i) {
            as[i]->been = true;
            stand(*as[i], 1 + static_cast<int>(i) * 70);
            walk_path(*as[i], g, lodging);
            go_indoors(*as[i]);
        }
    }
    if (!ready || cottage.empty()) return;
    const int group = new_group(cottage), n = static_cast<int>(cottage.size());
    auto as = actors_of(cottage);
    const bool out = as.front()->out;
    for (int i = 0; i < n; ++i)
        enter(*as[static_cast<std::size_t>(i)], s, i * rand_in(60, 120),
              i > 0 ? nullptr : note(out ? "[village] scene %d: record %d and %d more come home to the cottage" : "[village] scene %d: record %d and %d more leave the cottage", scene, record_of(cottage[0]), n - 1),
              out ? s.gate : g_lane_nodes.cottage_door);
    if (const GuildParty *p = guild_party(*as.front()); p != nullptr && p->state == PartyState::Back) {
        report(s, scene, cottage, group, p->won ? 1 : 0);
        guild_told(*guild_live(), p->id);
    }
    const Node &c = g.nodes[static_cast<std::size_t>(g_lane_nodes.yard)];
    meet(s, as, group, g_lane_nodes.yard, ring(c.x, c.z, n, big_weapons(cottage)));
    for (Actor *a : as) talk(*a, group, Mood::Chat, rand_in(kMinute / 3, kMinute), c.x, c.z);
    if (!out) { depart(s, scene, cottage, group); return; }
    for (int i = 0; i < n; ++i) {
        stand(*as[static_cast<std::size_t>(i)], 1 + i * 70);
        walk_path(*as[static_cast<std::size_t>(i)], g, g_lane_nodes.cottage_door);
        go_indoors(*as[static_cast<std::size_t>(i)]);
    }
}

// ---- The hunters of the two newer cottages --------------------------------------
// Two of the guild's parties live on the lane: one on the top street, one at
// the upper street's east end. It is a long way (100 s from the plaza), so they
// do not go to and fro: at a load one of the two is at its cottage, the other
// about the village, by turns; and home from a hunt, once the Elder has heard,
// they go there if there is time. There they see to their gear and talk before
// the door, until they set off again. The hunters before the Guild Hall stay
// the most.
constexpr int kLodgers[2] = {1, 3};   // the guild's parties
int lodge_of(int party) { return party == kLodgers[0] ? 0 : party == kLodgers[1] ? 1 : -1; }
bool lodge_first(const Guild &g, int lodge) { return (g.time / 1200 + lodge) % 2 == 0; }
void home_to_lodge(Stage &s, int scene, const std::vector<int> &keys, int group) {
    auto as = actors_of(keys);
    const int k = as.front()->lodge, yard = g_lane_nodes.lodge_yard[k];
    const Node &c = s.graph->nodes[static_cast<std::size_t>(yard)];
    if (as.size() > 1u) {
        meet(s, as, group, yard, ring(c.x, c.z, static_cast<int>(as.size()), big_weapons(keys)));
        const int time = rand_style(kMinute / 3, kMinute * 2 / 3);
        for (Actor *a : as)
            talk(*a, group, Mood::Chat, time, c.x, c.z, -1, -1,
                 a != as.front() ? nullptr : note(k == 0 ? "[village] scene %d: record %d and %d more talk before the cottage on the top street" : "[village] scene %d: record %d and %d more talk before the cottage by the great bow", scene, record_of(keys[0]), static_cast<int>(as.size()) - 1));
    }
    for (std::size_t i = 0; i < as.size(); ++i) {
        stand(*as[i], 1 + static_cast<int>(i) * 70);
        walk_path(*as[i], *s.graph, g_lane_nodes.lodge_door[k]);
        go_indoors(*as[i]);
    }
}
void lodgers(Stage &s, int scene) {
    const Guild *g = guild_live();
    if (g == nullptr) return;
    for (const GuildParty &p : g->parties) {
        const int k = lodge_of(p.id);
        if (k < 0 || p.state != PartyState::Home) continue;
        std::vector<int> in;
        bool busy = false;   // the other is still on its way in
        for (const auto &[key, a] : g_actors) {
            if (scene_of(key) != scene || a.lodge != k || a.npc == 0u || laid_up(a)) continue;
            if (a.hidden && a.indoors && a.tasks.empty()) in.push_back(key);
            else busy = true;
        }
        if (in.empty() || busy) continue;
        const bool off = in.size() > 1u && guild_due(p) <= g_vblank + 600u;
        if (!off && std::any_of(in.begin(), in.end(), [](int key) { return g_actors[key].ready_at > g_vblank; })) continue;
        const int group = new_group(in), yard = g_lane_nodes.lodge_yard[k], n = static_cast<int>(in.size());
        auto as = actors_of(in);
        for (int i = 0; i < n; ++i) {
            as[static_cast<std::size_t>(i)]->indoors = false;
            enter(*as[static_cast<std::size_t>(i)], s, i * 80,
                  i > 0 ? nullptr : note(k == 0 ? "[village] scene %d: record %d comes out of the cottage on the top street (%d)" : "[village] scene %d: record %d comes out of the cottage by the great bow (%d)", scene, record_of(in[0]), n),
                  g_lane_nodes.lodge_door[k]);
        }
        const Node &c = s.graph->nodes[static_cast<std::size_t>(yard)];
        if (off) {
            meet(s, as, group, yard, ring(c.x, c.z, n, big_weapons(in)));
            const int time = rand_style(kMinute / 10, kMinute / 6);
            for (Actor *a : as) talk(*a, group, Mood::Chat, time, c.x, c.z);
            depart(s, scene, in, group);
            continue;
        }
        // One sees to the gear on the bench, by turns; then they talk.
        const std::size_t who = as.size() > 1u ? static_cast<std::size_t>(rand_style(0, 1)) : 0u;
        const int bench = g_lane_nodes.lodge_gear[k];
        const LanePlace on = lane_front(kLaneCottage[k], kLaneCottageGear[k], 0.0f);
        const Node &b = s.graph->nodes[static_cast<std::size_t>(bench)];
        const int work = rand_style(kMinute / 6, kMinute / 3);
        for (std::size_t i = 0; i < as.size(); ++i) {   // the other looks on, from where they will talk
            if (i == who) continue;
            walk_path(*as[i], *s.graph, yard);
            stand(*as[i], work, -1, node_face(s, yard, on.x, on.z));
        }
        walk_path(*as[who], *s.graph, bench, false, true, b.x, b.z);
        stand(*as[who], 40, -1, node_face(s, bench, on.x, on.z));
        stand(*as[who], work, kKneel, node_face(s, bench, on.x, on.z), note("[village] scene %d: record %d sees to the gear before the cottage", scene, record_of(in[who])));
        home_to_lodge(s, scene, in, group);
    }
}

// ---- The background hunters come and go ----------------------------------------
// The guild says who is out and for how long; the village's hunters follow it:
// one out hunting stays away until the hunt is over, a party that is back
// comes in by the gate with its news, one laid up is not seen, and when the
// last of a party has left by the gate its hunt begins.
void follow_guild(Stage &s, int scene) {
    Guild *g = guild_live();
    if (g == nullptr) return;
    constexpr std::uint64_t kNotYet = 1u << 30;
    const Node &elder = s.graph->nodes[static_cast<std::size_t>(s.quest)];
    for (const GuildParty &p : g->parties) {
        std::vector<Actor *> fit;
        for (auto &[k, a] : g_actors) {
            if (scene_of(k) != scene || a.guild == 0 || a.guild_party != p.id || a.npc == 0u) continue;
            guild_watched();
            if (!laid_up(a)) fit.push_back(&a);
            else if (a.hidden) {
                a.ready_at = g_vblank + kNotYet;
                if (a.lodge >= 0 && p.state == PartyState::Home && guild_hunter(a) != nullptr) { a.indoors = true; a.out = false; }   // in bed there
            }
        }
        if (fit.empty()) continue;
        if (p.state == PartyState::Home && fit.front()->party >= 0) g_party_due[fit.front()->party] = guild_due(p);
        const bool gone = std::all_of(fit.begin(), fit.end(), [](const Actor *a) { return a->hidden && a->tasks.empty(); });
        if (p.state == PartyState::Home && gone && std::all_of(fit.begin(), fit.end(), [](const Actor *a) { return a->out; })) {
            if (!guild_set_off(*g, p.id, guild_note())) for (Actor *a : fit) a->out = false;   // back in, then
        }
        // The scene was built again: they come in together, not one by one.
        if (p.state == PartyState::Home && gone && fit.front()->home != 2 && std::none_of(fit.begin(), fit.end(), [](const Actor *a) { return a->out || a->indoors; }))
            for (Actor *a : fit) a->ready_at = fit.front()->ready_at;
        // Well again, and the friend is about the village, not at the cottage or on
        // the way there: it comes in by the gate to the friend, as anyone does.
        const bool about = std::any_of(fit.begin(), fit.end(), [](const Actor *o) {
            return !o->hidden && std::none_of(o->tasks.begin(), o->tasks.end(), [](const Task &t) { return t.what == Do::Leave && t.time == 1; });
        });
        for (Actor *a : fit) {
            if (!a->hidden) continue;
            if (about && a->tasks.empty()) a->indoors = false;
            if (p.state != PartyState::Home) a->indoors = false;
            if (p.state == PartyState::Out) {
                a->ready_at = g_vblank + kNotYet;
                a->out = true;
            } else if (p.state == PartyState::Back) {
                a->ready_at = place_busy(scene, elder.x, elder.z) ? g_vblank + 60u : g_vblank;
                a->out = a->quest = true;
            } else if (a->home == 2) {
                if (!a->out) a->ready_at = guild_due(p);   // indoors until then
            } else if (a->ready_at > g_vblank + 3600u) {
                a->ready_at = g_vblank + 200u;
            }
        }
    }
}

// ---- The director -----------------------------------------------------------

void direct(GuestMemory &m, int scene) {
    Stage &s = g_stage[scene];
    if (s.graph == nullptr) return;
    if (g_opening != 0 && scene == kVillageScene && g_opening_pair.size() == 2 && g_vblank >= g_opening_at && g_actors[g_opening_pair[0]].npc != 0u &&
        g_actors[g_opening_pair[1]].npc != 0u) {
        for (int k : g_opening_pair) {
            Actor &a = g_actors[k];
            a.tasks.clear();
            g_notes[a.key].clear();
            a.started = false;
            a.node = nearest_node(*s.graph, loadf(m, a.npc + kNpcPosition), loadf(m, a.npc + kNpcPosition + 8u));
        }
        if (g_opening == 3 && s.counter_node >= 0) {   // to the store's counter together
            const int group = new_group(g_opening_pair);
            auto as = actors_of(g_opening_pair);
            const int face = face_to(s.counter_x, s.counter_z, s.shop_x, s.shop_z);
            meet(s, as, group, s.counter_node, row(s.counter_x, s.counter_z, face, 2));
            for (std::size_t i = 0; i < as.size(); ++i)
                talk(*as[i], group, Mood::Shop, visit_length(), s.counter_x, s.counter_z, face, -1,
                     i == 0 ? note("[village] scene %d: record %d shops at the store (%d)", scene, record_of(g_opening_pair[0]), 2) : nullptr);
        } else if (g_opening == 2) argue(s, scene, g_opening_pair[0], g_opening_pair[1], m, g_meet_at);
        else chat(s, scene, g_opening_pair, m, g_meet_at);
        g_opening = 0;
    }
    if (scene == kVillageScene) follow_guild(s, scene);
    if (scene == kVillageScene && s.lane) { lane_people(m, s, scene); lodgers(s, scene); }
    if (scene == kVillageScene) parties_due(s, scene, m);
    if (scene == kHallScene) packers_due(s, scene);
    // Whoever of Pokke's own is about in here is at home: their party waits with
    // its next quest until the player has gone.
    if (Guild *g = scene == kHallScene ? guild_live() : nullptr; g != nullptr)
        for (const auto &[k, a] : g_actors)
            if (const GuildHunter *h = scene_of(k) == scene && a.member > 0 && a.npc != 0u ? guild_hunter(a) : nullptr; h != nullptr)
                for (GuildParty &p : g->parties)
                    if (p.id == h->party && p.state == PartyState::Home) {
                        static std::map<int, long long> told;
                        if (g->time >= p.due && std::exchange(told[p.id], p.due) != p.due) std::fprintf(stderr, "[village] party %d would go now, but sits in the hall\n", p.id);
                        p.seen_until = g->time + 20;
                    }
    std::vector<int> idle, ready, soon, idle_hunters;
    int hunters_here = 0;
    for (auto &[k, a] : g_actors) {
        if (scene_of(k) != scene || a.npc == 0u || a.home != 0 || a.packing >= 0 || a.indoors || !a.loop.empty()) continue;
        if (g_opening != 0 && std::find(g_opening_pair.begin(), g_opening_pair.end(), k) != g_opening_pair.end()) continue;
        if (!a.hidden && a.hunter) ++hunters_here;
        if (!a.tasks.empty()) { a.idle_since = 0u; continue; }
        if (a.hidden) {
            if (a.hunter && g_vblank >= a.ready_at) ready.push_back(k);
            else if (a.hunter && a.ready_at <= g_vblank + 900u) soon.push_back(k);
            continue;
        }
        if (a.idle_since == 0u) { a.idle_since = g_vblank; a.idle_wait = s.guild >= 0 && !a.hunter ? rand_in(60, 300) : rand_in(240, 900); }
        idle.push_back(k);
        if (a.hunter) idle_hunters.push_back(k);
    }
    if (s.cooldown > 0) --s.cooldown;
    if (s.cooldown == 0 && !ready.empty()) {
        std::shuffle(ready.begin(), ready.end(), g_rng);
        // Others due back within 15 s may come with the first, as a party:
        // waiting for two to be ready on the same vblank, 16 of 16 came in
        // alone (run hall_long; none in the village's auth0 either).
        if (!soon.empty() && rand_in(0, 99) < 50) ready.insert(ready.end(), soon.begin(), soon.end());
        // A party set at the start (one ready_at for all, the hall's plan)
        // comes in together.
        if (const int party = g_actors[ready[0]].party; party >= 0) {
            std::vector<int> keys;
            for (int k : ready) if (g_actors[k].party == party) keys.push_back(k);
            arrival(s, scene, keys);
            s.cooldown = rand_in(200, 600);
            return;
        }
        std::erase_if(ready, [](int k) { return g_actors[k].party >= 0; });
        const std::uint64_t at = g_actors[ready[0]].ready_at;
        const auto split = std::stable_partition(ready.begin(), ready.end(), [&](int k) { return g_actors[k].ready_at == at; });
        const int same = static_cast<int>(split - ready.begin());
        int n = 1;
        if (same >= 2) n = std::min(3, same);
        else if (ready.size() >= 2 && rand_in(0, 99) < 60) n = rand_in(2, std::min(3, static_cast<int>(ready.size())));
        arrival(s, scene, std::vector<int>(ready.begin(), ready.begin() + n));
        s.cooldown = rand_in(200, 600);
    } else if (s.cooldown == 0 && idle.size() >= 2 && rand_in(0, 99) < 1) {
        const int lead = idle[static_cast<std::size_t>(rand_in(0, static_cast<int>(idle.size()) - 1))];
        const float lx = loadf(m, g_actors[lead].npc + kNpcPosition), lz = loadf(m, g_actors[lead].npc + kNpcPosition + 8u);
        std::vector<std::pair<float, int>> near;
        for (int k : idle) {
            if (k == lead) continue;
            const float dx = loadf(m, g_actors[k].npc + kNpcPosition) - lx, dz = loadf(m, g_actors[k].npc + kNpcPosition + 8u) - lz;
            if (dx * dx + dz * dz < 1400.0f * 1400.0f) near.push_back({dx * dx + dz * dz, k});
        }
        std::sort(near.begin(), near.end());
        if (!near.empty()) {
            const int other = near.front().second;
            if (g_actors[lead].hunter && g_actors[other].hunter && rand_in(0, 99) < 35) argue(s, scene, lead, other, m);
            else {
                std::vector<int> keys = {lead, other};
                if (near.size() >= 2 && rand_in(0, 99) < 40) keys.push_back(near[1].second);
                chat(s, scene, keys, m);
            }
            s.cooldown = rand_in(400, 1200);
        }
    }
    for (int k : idle) {
        Actor &a = g_actors[k];
        if (!a.tasks.empty() || g_vblank - a.idle_since < static_cast<std::uint64_t>(a.idle_wait)) continue;
        if (a.node < 0) a.node = nearest_node(*s.graph, loadf(m, a.npc + kNpcPosition), loadf(m, a.npc + kNpcPosition + 8u));
        solo(s, scene, a, hunters_here, m);
    }
}

// Who speaks in each group that is talking now.
void turn_speakers() {
    for (auto &[id, g] : g_groups) {
        std::vector<int> talking;
        Mood mood = Mood::Chat;
        for (int k : g.members) {
            const Actor &a = g_actors[k];
            if (a.npc != 0u && !a.hidden && !a.tasks.empty() && a.tasks.front().what == Do::Talk && a.tasks.front().group == id) {
                talking.push_back(k);
                mood = a.tasks.front().mood;
            }
        }
        if (talking.empty()) continue;
        const bool still = std::find(talking.begin(), talking.end(), g.speaker) != talking.end();
        if (--g.turn > 0 && still) continue;
        int next = talking[static_cast<std::size_t>(rand_in(0, static_cast<int>(talking.size()) - 1))];
        if (next == g.speaker && talking.size() > 1) next = talking[(std::find(talking.begin(), talking.end(), next) - talking.begin() + 1) % talking.size()];
        g.speaker = next;
        g.turn = mood == Mood::Argue ? rand_in(120, 260) : mood == Mood::Seated ? rand_in(360, 720) : rand_in(300, 660);
    }
}

// ---- Moving like people (2026-12-20) --------------------------------------------
// A play test found hunters standing inside each other (three came in at one
// point; loners and groups stopped on the same node: 41 % of logged vblanks
// had two villagers nearer than 45, run vh1), every walk on the same straight
// lines with the facing snapped round at each corner, and every motion change
// a cut. Now walkers turn at a limited rate and round the corners on the way,
// keep to a lane of their own (walk_path), steer round anyone close ahead (the
// player too), and a spot someone stands at or is walking to sends a newcomer
// to a free place beside it; a newcomer waits until the gate is clear.
constexpr int kWalkTurn = 0x2C0;       // a walker turns at most this a vblank (about 3.9 degrees)
constexpr float kCorner = 60.0f;       // a point on the way counts as passed this near
constexpr float kArrive = 30.0f;       // the end of a walk
constexpr float kArriveClose = 10.0f;  // the end of a walk to a place in a conversation
constexpr float kAvoidStill = 125.0f;  // a walker keeps this far from people standing (not its company)
constexpr float kPersonal = 60.0f;     // standing villagers keep this far apart
constexpr float kAvoid = 95.0f;        // a walker steers round anyone nearer than this ahead of it
constexpr float kGateClear = 80.0f;    // a newcomer waits until nobody is this near its way in
constexpr int kGateWaitMax = 600;
constexpr std::uint32_t kPlayerPointer = 0x08A62D7Cu;  // -> the player's hunter: position +0x80, max HP +0x45E
constexpr std::uint32_t kPlayerMaxHp = 0x45Eu;

// Everyone in the scene to keep clear of: the live villagers (actors or not)
// and the player; built once a vblank by run_actors.
struct Other { std::uint32_t npc; float x, z; bool walking; };
std::vector<Other> g_others;

void gather_others(const GuestMemory &m) {
    g_others.clear();
    g_player_known = false;
    for (const std::uint32_t npc : village_people(m)) {
        if (npc < 0x08800000u || npc >= 0x0A000000u) continue;
        if (loadf(m, npc + kNpcPosition + 4u) < 1000.0f - kHiddenDepth) continue;   // away
        bool walking = false;
        for (const auto &[k, a] : g_actors) if (a.npc == npc) walking = a.walking;
        g_others.push_back(Other{npc, loadf(m, npc + kNpcPosition), loadf(m, npc + kNpcPosition + 8u), walking});
    }
    const std::uint32_t player = m.load32(kPlayerPointer);
    if (player >= 0x08800000u && player < 0x0A000000u) {
        const auto hp = static_cast<std::int16_t>(m.load16(player + kPlayerMaxHp));
        const float px = loadf(m, player + 0x80u), pz = loadf(m, player + 0x88u);
        if (hp >= 50 && hp <= 200 && std::isfinite(px) && std::isfinite(pz)) {
            g_others.push_back(Other{0u, px, pz, false});
            g_player_x = px;
            g_player_z = pz;
            g_player_known = true;
        }
    }
}

// ---- Tables ----------------------------------------------------------------
// People go round the hall's tables, never through them (the owner, 2026-12-27:
// "NPC hunter walked inside the table").
// Where (x, z) is within `side` of a table's long sides or `end` of its ends:
// moved out by the shorter way. The seats, on the benches, are at 108 and 117.
bool out_of_table(int scene, float side, float end, float &x, float &z) {
    if (scene != kHallScene) return false;
    const auto out = [&](float cx, float cz) {
        const float dx = x - cx, dz = z - cz, ox = 90.0f + side - std::fabs(dx), oz = 232.0f + end - std::fabs(dz);
        if (ox <= 0.0f || oz <= 0.0f) return false;
        if (ox < oz) x += dx < 0.0f ? -ox : ox;
        else z += dz < 0.0f ? -oz : oz;
        return true;
    };
    bool any = out(4908.0f, 5370.0f);   // the hall's own
    if (canteen_on()) for (const CanteenTable &t : kCanteenTables) any = out(t.x, t.z) || any;
    return any;
}
float wall_distance(const GuestMemory &m, float x, float y, float z);
// Nothing to walk into on the straight way there.
bool way_clear(const GuestMemory &m, int scene, float x, float y, float z, float to_x, float to_z) {
    const float d = std::hypot(to_x - x, to_z - z);
    const int n = static_cast<int>(d / 25.0f) + 1;
    for (int i = 0; i <= n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n);
        float px = x + (to_x - x) * u, pz = z + (to_z - z) * u;
        if (out_of_table(scene, 15.0f, 22.0f, px, pz) || wall_distance(m, px, y, pz) < 18.0f) return false;
    }
    return true;
}

// Whether (x, z) is free for a to stand at: nobody standing there and no one
// else walking there.
bool spot_clear(const Actor &a, float x, float z) {
    if (float px = x, pz = z; round_tables() && out_of_table(scene_of(a.key), 35.0f, 35.0f, px, pz)) return false;
    for (const Other &o : g_others) {
        if (o.npc == a.npc || o.walking || (o.x - x) * (o.x - x) + (o.z - z) * (o.z - z) >= kPersonal * kPersonal) continue;
        // Unless it is just setting off itself: of three called to one talk the
        // last went to the middle, the first two still standing where it was to be.
        const bool goes = std::any_of(g_actors.begin(), g_actors.end(), [&](const auto &e) {
            const Actor &p = e.second;
            return p.npc == o.npc && o.npc != 0u && !p.tasks.empty() && p.tasks.front().what == Do::Walk && std::hypot(p.tasks.front().x - x, p.tasks.front().z - z) > kPersonal;
        });
        if (!goes) return false;
    }
    for (const auto &[k, o] : g_actors) {
        if (k == a.key || scene_of(k) != scene_of(a.key) || o.npc == 0u || o.hidden || !o.claimed) continue;
        if ((o.claim_x - x) * (o.claim_x - x) + (o.claim_z - z) * (o.claim_z - z) < kPersonal * kPersonal) return false;
    }
    return true;
}

// A free place beside (tx, tz), on the walker's side first (it stops short
// of whoever is there), on floor about as high as the spot.
bool free_spot(const GuestMemory &m, const Actor &a, float tx, float tz, float x, float y, float z, float &out_x, float &out_z) {
    float ty = y;
    floor_height(m, tx, tz, y, ty);
    const float base = std::atan2(x - tx, z - tz);
    for (const float r : {65.0f, 125.0f}) {
        for (int k = 0; k < 8; ++k) {
            const float off = static_cast<float>((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f) * (3.14159265f / 4.0f);
            const float cx = tx + r * std::sin(base + off), cz = tz + r * std::cos(base + off);
            float fy = ty;
            if (!floor_height(m, cx, cz, ty, fy) || std::fabs(fy - ty) > 80.0f || !spot_clear(a, cx, cz)) continue;
            out_x = cx;
            out_z = cz;
            return true;
        }
    }
    return false;
}

// Whether o talks in the conversation t is part of, at the same place: a party
// goes from stop to stop as one group, and the last at one stop went on talking
// to the others already at the next (run lq_b, record 26 at vblank 12720).
bool talks_here(const Actor &o, const Task &t) {
    if (o.npc == 0u || o.hidden || o.tasks.empty()) return false;
    const Task &u = o.tasks.front();
    if (u.what != Do::Talk || u.group != t.group) return false;
    return t.seat >= 0 || u.seat >= 0 || ((u.x - t.x) * (u.x - t.x) + (u.z - t.z) * (u.z - t.z) < 1.0f);
}

// ---- Running an actor ---------------------------------------------------------
void finish(Actor &a) {
    a.tasks.pop_front();
    auto &notes = g_notes[a.key];
    if (!notes.empty()) notes.pop_front();
    a.started = false;
}

void reset_actor(Actor &a) {
    a.tasks.clear();
    g_notes[a.key].clear();
    free_seat(a.key);
    a.started = false;
    a.walking = false;
    a.pose_known = false;
    a.moved = false;
    a.node = -1;
    a.idle_since = 0u;
    a.claimed = false;
    a.enter_wait = 0;
    a.packing = -1;
    a.out = false;
    a.redress = a.guild > 0 || a.hall_slot >= 0;
    if ((a.hunter || a.home != 0) && a.home != 9 && !a.hidden) { a.hidden = true; a.ready_at = g_vblank + static_cast<std::uint64_t>(rand_in(60, 900)); }
    a.indoors = false;
    if (const GuildParty *p = guild_party(a); a.lodge >= 0 && p != nullptr) a.indoors = p->state == PartyState::Home && lodge_first(*guild_live(), a.lodge);
}

void run_actor(psprecomp::Runtime &rt, Actor &a) {
    GuestMemory &m = rt.memory();
    const std::uint32_t npc = a.npc;
    if (!a.pose_known) {
        a.pose = m.load16(npc + kNpcMotion);
        a.pose_known = true;
        // Up onto the ground: ours are put at the plaza's height, and the two
        // who argue on the slope east of it stood 68 and 102 deep in it (run
        // sk_a). Only ours, and only while it stands in the village.
        if (scene_of(a.key) == kVillageScene && !a.hidden) {
            const float x = loadf(m, npc + kNpcPosition), y = loadf(m, npc + kNpcPosition + 4u), z = loadf(m, npc + kNpcPosition + 8u);
            float floor = y;
            if (std::fabs(y + 704.0f) < 0.5f && floor_height(m, x, z, y, floor) && std::fabs(floor - y) > 2.0f && std::fabs(floor - y) < 300.0f) {
                put_villager(m, npc, x, floor, z);
                std::fprintf(stderr, "[village] scene %d record %d: set on the ground, %.0f from %.0f\n", scene_of(a.key), record_of(a.key), floor, y);
            }
        }
        std::fprintf(stderr, "[village] scene %d record %d%s: own pose %d\n", scene_of(a.key), record_of(a.key), a.hunter ? " (hunter)" : "", a.pose);
        // The own poses are not still: the people's (656, 657) are talking
        // loops with an arm out, so anyone standing alone or waiting talked
        // to the air (the owner's fourth play test: "a single npc talking to
        // air ... I rather they just stand silently"); the hunters' (659)
        // crosses the arms with a nod ("awkward just nodding while crossed
        // arms"). Everyone stands with 661 instead: arms crossed, still but
        // for breathing. Pictures through the loops facing the camera (run
        // still4): the head moves 30-50 a shot in 659, 10-30 in 661, as in
        // 650 (hands clasped, the stillest standing pose).
        if (a.pose == 656 || a.pose == 657 || a.pose == 658 || a.pose == 652 || a.pose == 659) {
            a.pose = 661;
            std::fprintf(stderr, "[village] scene %d record %d: stands quietly with %d\n", scene_of(a.key), record_of(a.key), a.pose);
        }
    }
    // Nothing to do yet: not the talking pose it came with, to no one (asked
    // again while it plays: on the scene's first vblanks the game sets its own).
    if (a.tasks.empty() && a.loop.empty() && !a.hidden && g_vblank % 15u == 0u)
        if (const std::uint32_t now = m.load16(npc + kNpcMotion); now != a.pose && now >= 650u && now <= 659u) play_motion(rt, npc, a.pose);
    if (a.tasks.empty() && !a.loop.empty())
        for (const Point &p : a.loop) { walk_to(a, p.x, p.z); if (p.stand > 0) stand(a, p.stand, p.pose, p.face); }
    const float x = loadf(m, npc + kNpcPosition), y = loadf(m, npc + kNpcPosition + 4u), z = loadf(m, npc + kNpcPosition + 8u);
    auto &notes = g_notes[a.key];
    if (a.hidden) {
        if (!a.tasks.empty() && a.tasks.front().what == Do::Enter && a.tasks.front().time <= 0) {
            const Task &t = a.tasks.front();
            // Nobody comes in on top of someone: it waits until its way in is clear.
            bool clear = true;
            for (const Other &o : g_others)
                if (o.npc != npc && (o.x - t.x) * (o.x - t.x) + (o.z - t.z) * (o.z - t.z) < kGateClear * kGateClear) clear = false;
            if (!clear && ++a.enter_wait < kGateWaitMax) {
                put_villager(m, npc, kHiddenX, -kHiddenDepth, kHiddenZ);
                return;
            }
            a.enter_wait = 0;
            if (!notes.empty() && !notes.front().empty()) std::fprintf(stderr, "%s\n", notes.front().c_str());
            float fy = -700.0f;
            floor_height(m, t.x, t.z, scene_of(a.key) == kHallScene ? 4.0f : -900.0f, fy);
            put_villager(m, npc, t.x, fy, t.z);
            // For whoever else would come in this same vblank: two of a party
            // came in as one and walked so for 160 vblanks (run sd_b, 22730).
            g_others.push_back(Other{npc, t.x, t.z, true});
            // facing the way it goes
            if (a.tasks.size() > 1 && a.tasks[1].what == Do::Walk) set_facing(m, npc, face_to(t.x, t.z, a.tasks[1].x, a.tasks[1].z));
            a.hidden = false;
            a.indoors = false;
            a.walking = false;
            a.moved = false;
            a.claimed = false;
            std::fprintf(stderr, "[village] scene %d record %d back in the %s\n", scene_of(a.key), record_of(a.key), scene_name(scene_of(a.key)));
            finish(a);
            return;
        }
        if (!a.tasks.empty() && a.tasks.front().what == Do::Enter) --a.tasks.front().time;
        put_villager(m, npc, kHiddenX, -kHiddenDepth, kHiddenZ);
        return;
    }
    // Being talked to by the hunter: it stands (the game turns it to the
    // hunter) until the conversation closes, then a moment more.
    if (talk_target(m) == npc) {
        if (a.walking) { play_motion(rt, npc, a.pose); a.walking = false; }
        if (!a.talking) std::fprintf(stderr, "[village] scene %d record %d stops to talk\n", scene_of(a.key), record_of(a.key));
        a.talking = true;
        a.moved = false;
        return;
    }
    a.talking = false;
    if (a.tasks.empty()) {
        if (a.walking) { play_motion(rt, npc, a.pose); a.walking = false; }
        return;
    }
    Task &t = a.tasks.front();
    if (a.walking && t.what != Do::Walk) { play_motion(rt, npc, a.pose); a.walking = false; }
    if (!a.started && !notes.empty() && !notes.front().empty()) std::fprintf(stderr, "%s\n", notes.front().c_str());
    switch (t.what) {
    case Do::Walk: {
        // A point on the way (another walk follows) or where it stops.
        const bool via = a.tasks.size() > 1 && a.tasks[1].what == Do::Walk;
        // Setting off from a stand with the first point behind it (it stood
        // past it, at a place beside the node): straight on to the next, unless
        // something is in between. Up from a bench the first point is the way off
        // it, and those skipping it went through the table.
        if (!a.started && via && !a.walking) {
            const Task &n = a.tasks[1];
            if ((n.x - x) * (n.x - x) + (n.z - z) * (n.z - z) < (n.x - t.x) * (n.x - t.x) + (n.z - t.z) * (n.z - t.z) &&
                (!round_tables() || way_clear(m, scene_of(a.key), x, y, z, n.x, n.z))) { finish(a); return; }
        }
        if (!a.started) {
            a.started = true;
            a.best = 1e9f;
            a.stalled = 0;
            a.claimed = false;
            if (!via) {
                // Someone already stands there, or is on the way there: a
                // free place beside it instead.
                float fx = t.x, fz = t.z;
                if (!t.exact && !spot_clear(a, t.x, t.z) && free_spot(m, a, t.x, t.z, x, y, z, fx, fz)) { t.x = fx; t.z = fz; }
                a.claimed = true;
                a.claim_x = t.x;
                a.claim_z = t.z;
            }
        }
        const float dx = t.x - x, dz = t.z - z, dist = std::sqrt(dx * dx + dz * dz);
        // Blocked (a wall, a villager, the hunter): after 90 vblanks without
        // getting nearer it counts as there.
        if (dist < a.best - 4.0f) { a.best = dist; a.stalled = 0; }
        else ++a.stalled;
        if (dist <= (via ? kCorner : t.close ? kArriveClose : kArrive) || a.stalled > 90) {
            if (float px = x, pz = z; a.stalled > 90)
                std::fprintf(stderr, "[village] scene %d record %d stuck%s at %.0f,%.0f short of %.0f,%.0f (vblank %llu)\n", scene_of(a.key), record_of(a.key),
                             out_of_table(scene_of(a.key), 20.0f, 27.0f, px, pz) ? " beside a table" : "", x, z, t.x, t.z, static_cast<unsigned long long>(g_vblank));
            finish(a);
            return;
        }
        if (!a.walking || a.running != t.run) { play_motion(rt, npc, t.run ? kMotionRun : kMotionWalk); a.walking = true; a.running = t.run; }
        // Heading: the point, bent away from anyone close ahead (to the side
        // they are not on; straight ahead, to its lane's side), less so as it
        // comes to where it stops. It turns toward that at a limited rate, so corners round.
        const float ux = dx / dist, uz = dz / dist;
        float sx = 0.0f, sz = 0.0f;
        for (const Other &o : g_others) {
            if (o.npc == npc) continue;
            const float rx = o.x - x, rz = o.z - z, d = std::sqrt(rx * rx + rz * rz);
            // Wider round people standing still who are not where it is
            // going (its company): walkers cut through conversations, 58
            // behind a talker (auth3, vblank 9610).
            const bool company = (o.x - t.x) * (o.x - t.x) + (o.z - t.z) * (o.z - t.z) < 160.0f * 160.0f;
            const float reach = !o.walking && !company ? kAvoidStill : kAvoid;
            if (d < 1.0f || d > reach) continue;
            const float ahead = (rx * ux + rz * uz) / d;
            if (ahead < -0.2f) continue;
            const float w = (reach - d) / reach * (0.4f + 0.6f * std::max(ahead, 0.0f));
            const float sign = rx * uz - rz * ux > 0.0f ? -1.0f : 1.0f;   // > 0: it is on the lane side (uz, -ux)
            sx += sign * uz * w;
            sz -= sign * ux * w;
        }
        const float fade = via ? 1.0f : std::min(1.0f, dist / 120.0f);
        const int want = face_to(0.0f, 0.0f, ux + 1.6f * fade * sx, uz + 1.6f * fade * sz);
        // Near the point it turns harder (up to 4x), so it cannot circle a
        // point inside its turning circle (a run's is about 44 across at the
        // plain rate).
        const float boost = std::clamp(150.0f / dist, 1.0f, 4.0f) * (t.run ? 1.5f : 1.0f);
        turn_toward(m, npc, want, static_cast<int>(static_cast<float>(kWalkTurn) * boost));
        // The walk's root motion moves it the way it faces, but only while
        // the game animates it: far from the hunter (about 1800 on, vhunt8g)
        // the game stops, so when it has not moved it for some vblanks the mod
        // does. (Some: the game's frame is two vblanks, now and then more. The
        // mod used to add its own step between any two, and people near the
        // hunter slid along a third faster than their feet.)
        float step = 0.0f;
        a.still = a.moved && std::fabs(x - a.last_x) + std::fabs(z - a.last_z) < 0.3f ? a.still + 1 : 0;
        if (a.still > kFrameAtMost) step = t.run ? kRunSpeed : kRootSpeed;
        const float f = static_cast<float>(m.load16(npc + kNpcFacing)) * (3.14159265f / 32768.0f);
        float nx = x + std::sin(f) * step, nz = z + std::cos(f) * step;
        if (round_tables()) out_of_table(scene_of(a.key), 15.0f, 22.0f, nx, nz);
        if (float px = nx, pz = nz; out_of_table(scene_of(a.key), -20.0f, -20.0f, px, pz)) {
            if (!a.in_table) std::fprintf(stderr, "[village] scene %d record %d walks through a table at %.0f,%.0f (vblank %llu)\n", scene_of(a.key), record_of(a.key), nx, nz, static_cast<unsigned long long>(g_vblank));
            a.in_table = true;
        } else a.in_table = false;
        float ny = y;
        floor_height(m, nx, nz, y, ny);
        put_villager(m, npc, nx, ny, nz);
        a.last_x = nx;
        a.last_z = nz;
        a.moved = true;
        return;
    }
    case Do::Stand:
        if (!a.started) {
            a.started = true;
            a.timer = t.time;
            play_motion(rt, npc, t.motion >= 0 ? static_cast<std::uint32_t>(t.motion) : a.pose);
        } else if (a.post_pose >= 0 && t.motion == a.post_pose && a.timer % 30 == 0 && m.load16(npc + kNpcMotion) != static_cast<std::uint32_t>(t.motion)) {
            play_motion(rt, npc, static_cast<std::uint32_t>(t.motion));   // its clothes came after, and stood it up
        }
        if (t.face >= 0) turn_toward(m, npc, t.face, kStandTurn);
        if (--a.timer <= 0) {
            if (t.motion >= 0) play_motion(rt, npc, a.pose);   // a gesture: back to standing
            finish(a);
        }
        return;
    case Do::Talk: {
        if (!a.started) {
            a.started = true;
            a.timer = t.time;
            a.gesture_left = 0;
            a.role = -1;
            a.base = -2;
            if (t.seat >= 0) {   // sits down: exactly on the bench
                float fy = y;
                floor_height(m, t.x, t.z, y, fy);
                put_villager(m, npc, t.x, fy, t.z);
                set_facing(m, npc, t.face);
            }
        }
        const auto g = g_groups.find(t.group);
        int speaker = g != g_groups.end() ? g->second.speaker : -1;
        if (speaker >= 0 && speaker != a.key && !talks_here(g_actors[speaker], t)) speaker = -1;   // talks elsewhere by now
        // Everyone else of the group gone (left, called away, never came):
        // after two seconds it stops talking to no one.
        if (t.group >= 0) {
            int there = 0;
            if (g != g_groups.end())
                for (int k : g->second.members) {
                    if (k == a.key) continue;
                    const Actor &o = g_actors[k];
                    if (talks_here(o, t)) ++there;
                }
            // On its own with a shopkeeper or the Elder there is no one to wait
            // for (such a visit ended after the two seconds).
            const bool alone = g != g_groups.end() && g->second.members.size() == 1u;
            a.alone_for = there > 0 || alone ? 0 : a.alone_for + 1;
            if (a.alone_for > 120) {
                a.alone_for = 0;
                if (t.seat >= 0) free_seat(a.key);
                play_motion(rt, npc, a.pose);
                std::fprintf(stderr, "[village] scene %d record %d: no one left to talk to, stops\n", scene_of(a.key), record_of(a.key));
                finish(a);
                return;
            }
        }
        const int role = speaker == a.key || t.group < 0 ? 1 : 0;
        // A little to one side with a big weapon on its back, so that it points past the others.
        const int aside = t.mood == Mood::Chat && big_weapon(a) ? 0x900 : 0;
        if (t.seat >= 0) set_facing(m, npc, t.face);
        else if (t.face >= 0) turn_toward(m, npc, t.face, kStandTurn);
        else if (role == 1 || speaker < 0 || g_actors[speaker].npc == 0u) {
            // The speaker faces whoever listens, where they really stand (a
            // place may have been moved beside a taken one), else the middle.
            float sx = 0.0f, sz = 0.0f;
            int with = 0;
            if (g != g_groups.end())
                for (int k : g->second.members) {
                    const Actor &o = g_actors[k];
                    if (k == a.key || !talks_here(o, t)) continue;
                    sx += loadf(m, o.npc + kNpcPosition);
                    sz += loadf(m, o.npc + kNpcPosition + 8u);
                    ++with;
                }
            const float fx = with > 0 ? sx / static_cast<float>(with) : t.x, fz = with > 0 ? sz / static_cast<float>(with) : t.z;
            if ((fx - x) * (fx - x) + (fz - z) * (fz - z) > 1.0f) turn_toward(m, npc, face_to(x, z, fx, fz) + aside, kStandTurn);
        } else {
            const std::uint32_t other = g_actors[speaker].npc;
            turn_toward(m, npc, face_to(x, z, loadf(m, other + kNpcPosition), loadf(m, other + kNpcPosition + 8u)) + aside, kStandTurn);
        }
        // One base loop for the whole turn; now and then a one-off accent,
        // which plays its own length and goes back to the base.
        if (role != a.role || a.base == -2) {
            a.role = role;
            a.base = talk_base(t.mood, role);
            if (t.seat >= 0 && a.base < 0) a.base = kPoseSit;
            play_motion(rt, npc, a.base >= 0 ? static_cast<std::uint32_t>(a.base) : a.pose);
            a.gesture_left = 0;
            a.next_accent = accent_gap(t.mood, role);
        } else if (a.gesture_left > 0) {
            if (--a.gesture_left == 0) play_motion(rt, npc, a.base >= 0 ? static_cast<std::uint32_t>(a.base) : a.pose);
        } else if (--a.next_accent <= 0) {
            if (const std::vector<Accent> *list = talk_accents(t.mood, role); list != nullptr && !list->empty()) {
                const Accent &c = (*list)[static_cast<std::size_t>(rand_in(0, static_cast<int>(list->size()) - 1))];
                play_motion(rt, npc, static_cast<std::uint32_t>(c.motion));
                a.gesture_left = c.frames;
            }
            a.next_accent = accent_gap(t.mood, role);
        }
        if (--a.timer <= 0) {
            if (t.seat >= 0) free_seat(a.key);
            play_motion(rt, npc, a.pose);
            finish(a);
        }
        return;
    }
    case Do::Sync: {
        Group &g = g_groups[t.group];
        if (!a.started) { a.started = true; a.timer = t.patience; ++g.arrived[t.time]; }
        if (g.arrived[t.time] >= g.need[t.time] || --a.timer <= 0) finish(a);
        return;
    }
    case Do::Leave:
        a.out = t.time == 0;
        std::fprintf(stderr, a.out ? "[village] scene %d record %d out on a quest\n" : "[village] scene %d record %d goes indoors\n", scene_of(a.key), record_of(a.key));
        a.hidden = true;
        a.ready_at = g_vblank + static_cast<std::uint64_t>(rand_in(g_stage[scene_of(a.key)].away_min, g_stage[scene_of(a.key)].away_max));
        a.indoors = a.lodge >= 0 && t.time == 1;
        if (a.indoors) a.ready_at = g_vblank + static_cast<std::uint64_t>(rand_style(kMinute / 2, kMinute));
        if (a.party >= 0)   // back when the ones ahead of it are
            for (const auto &[k, o] : g_actors)
                if (k != a.key && scene_of(k) == scene_of(a.key) && o.party == a.party && o.hidden && o.tasks.empty() && !laid_up(o)) a.ready_at = o.ready_at;
        a.walking = false;
        a.moved = false;
        a.claimed = false;
        a.node = g_stage[scene_of(a.key)].gate;
        play_motion(rt, npc, a.pose);
        put_villager(m, npc, kHiddenX, -kHiddenDepth, kHiddenZ);
        finish(a);
        return;
    case Do::Enter:
        finish(a);
        return;
    }
}

// ---- Armoured hunters ---------------------------------------------------------
// Every NPC hunter is a villager (a copy of record 8: the director steers it,
// the hunter can talk to it) wearing a hunter body of our own in one of the
// game's armour sets, with its weapon on its back as the player has it there
// (PSPRECOMP_MHFU_VILLAGE_ARMS=0, a control: none). The villager's own model is
// hidden (its model count, +0x1A0, at 0) and each vblank the body takes the
// villager's matrix (where, facing, size) and its two motion ids. Bodies are
// built in mod memory when their hunter first appears and freed when
// lobby_task loads again (the next visit builds its own).
// PSPRECOMP_MHFU_VILLAGE_ARMOUR=0 leaves the villagers' own body. Recipe and
// findings: LEARNINGS.md (2026-12-19, armoured NPC hunters).
constexpr std::uint32_t kNpcModels = 0x1A0u;           // u16: the villager's model count (0: its bones are not posed; still drawn)
// A visit's bodies, about 190 KB each in mod memory (of 15 MB): room for everyone in Pokke and its hall
// (46 of them, 2026-12-28; with room for 40 the last ones went about as the old village hunter).
// PSPRECOMP_MHFU_VILLAGE_BODIES=<n>, a control: no more than that.
std::size_t max_bodies() {
    static const std::size_t most = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_BODIES"); return v != nullptr && *v != '\0' ? static_cast<std::size_t>(std::atoi(v)) : std::size_t{60}; }();
    return most;
}

// Clothes for those who are no hunters: guests, bathers, who keeps a stall.
// The game's own pieces that look like clothes, by model number (legs, body,
// head, chest, arms, waist; 0 is nothing worn there: the hair, and what a
// hunter has on under the armour; take_body gives each its own hair). PSPRECOMP_MHFU_VILLAGE_WARDROBE=1 lists
// every piece; =2 lines these up on the lane.
struct Outfit { const char *name; bool female; ArmourSet set; };
constexpr Outfit kOutfits[] = {
    {"bather", false, {{0, 0, 0, 0, 0, 0}}}, {"bather", true, {{0, 0, -4, 0, 0, 0}}},
    {"mafumofu", false, {{205, 0, 223, 236, 229, 208}}}, {"mafumofu", true, {{206, 0, 223, 235, 229, 208}}},
    {"t-shirt", false, {{205, 0, -3, 228, 0, 0}}}, {"t-shirt", true, {{206, 0, -7, 227, 0, 0}}},
    {"soul t-shirt", false, {{6, 0, -8, 249, 0, 208}}}, {"bistro", false, {{205, 0, 203, 216, 229, 192}}},
    {"bistro", true, {{206, 0, 203, 215, 229, 192}}}, {"maiden", true, {{120, 0, 212, 228, 222, 201}}},
    {"personal", true, {{123, 0, 0, 229, 223, 202}}}, {"healer", true, {{37, 0, 54, 50, 50, 38}}},
    {"melahoa", true, {{200, 0, 202, 214, 228, 193}}}, {"melahoa", false, {{199, 0, 202, 215, 228, 193}}},
    {"mizuha", false, {{149, 0, 165, 173, 169, 158}}}, {"mizuha", true, {{150, 0, 165, 172, 169, 158}}},
    {"obituary", false, {{210, 0, 228, 241, 234, 213}}}, {"butterfly", true, {{211, 0, 228, 240, 234, 213}}},
    {"haori", false, {{149, 0, 0, 197, 169, 158}}}, {"helper", true, {{36, 0, 53, 49, 49, 37}}},
    {"bather", false, {{0, 0, -5, 0, 0, 0}}}, {"bather", true, {{0, 0, -9, 0, 0, 0}}},
    {"warm coat", false, {{205, 0, 0, 236, 229, 208}}}, {"warm coat", true, {{206, 0, 0, 235, 229, 208}}},   // mafumofu, the hood off
};

constexpr int outfit_called(std::string_view name, bool female) {
    for (int k = 0; k < static_cast<int>(std::size(kOutfits)); ++k)
        if (kOutfits[k].name == name && kOutfits[k].female == female) return k;
    return -1;
}

bool armour_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_ARMOUR");
        return v == nullptr || *v != '0';
    }();
    return on;
}

using Body = HunterBody;
std::vector<Body> g_bodies;
psprecomp::Runtime *g_runtime = nullptr;
bool g_preload_bodies = false;   // build every hunter's body on the scene's first vblank
bool g_groups_freed = false;   // the game freed its objects (leaving the lobby): no body goes back in until a scene is built again

// The plain hunter inside the armour. The villager's model count (+0x1A0) at
// 0 was taken to hide its model; it only stops the game posing its bones. The
// model was still drawn, every bone collapsed on its feet: a hood and two arms
// flat on the ground inside every armoured hunter (play test 2026-12-20; run
// hpN: count 0 and no body shows it alone, hpK: count kept shows the plain
// hunter animated inside the armour). Posing its bones at zero size did not
// hide it (hz1). Its fade alpha (+0x230) at 0 or 1 did (ha1, ha2), but the
// game then treats it as faded out: no talk bubble, and the hunter can no
// longer be talked to (regression village: "stops to talk" missing). So its
// draw is skipped instead: the villager class's method +0x0C (0x09AB84B0, in
// lobby_task) reads the alpha, writes the draw state and draws the model.
// PSPRECOMP_MHFU_VILLAGE_HIDE=old leaves it drawn (the control).
constexpr std::uint32_t kVillagerDraw = 0x09AB84B0u;
std::unordered_set<std::uint32_t> g_dressed;   // villagers wearing a body this vblank
psprecomp::Runtime::RecompiledFunction g_villager_draw = nullptr;

// People the camera cannot see are not drawn. Every person costs the drawing
// about as much as the whole plaza (some 170 small draws, each decoded, skinned
// and lit on the CPU: GE 17 ms a vblank with Lively Pokke, 9 without, run
// bake_on), and the game draws each one wherever the camera looks. Its view
// is narrow (30 degrees high, about 25 to each side at 16:9); the cone kept
// here is 40 to each side plus a body's width, and anyone near the camera is
// always drawn. PSPRECOMP_MHFU_VILLAGE_CULL=0 draws everyone (the control).
struct View { bool ok = false; float ex = 0, ey = 0, ez = 0, fx = 0, fy = 0, fz = 0; };
View g_view;
bool cull_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_CULL");
        return v == nullptr || *v == 0 || *v != '0';
    }();
    return on;
}
void read_view(const GuestMemory &m) {
    g_view.ok = false;
    const std::uint32_t cam = m.load32(0x089CBD04u);   // the active camera block
    if (cam < 0x08800000u || cam >= 0x0A000000u) return;
    const float ex = loadf(m, cam + 0x20u), ey = loadf(m, cam + 0x24u), ez = loadf(m, cam + 0x28u);
    float fx = loadf(m, cam + 0x30u) - ex, fy = loadf(m, cam + 0x34u) - ey, fz = loadf(m, cam + 0x38u) - ez;
    const float len = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (!(len > 1.0f) || !std::isfinite(len)) return;
    g_view = View{true, ex, ey, ez, fx / len, fy / len, fz / len};
}
constexpr float kLaneFromX = 12800.0f, kLaneSight = 6000.0f;
bool in_view(float x, float y, float z) {
    if (!cull_enabled() || !g_view.ok) return true;
    // In the other room of the Guild Hall, and not to be seen through the door
    // or the windows (8 more hunters took the busiest view to 34 ms a frame).
    if (const float eye[3] = {g_view.ex, g_view.ey, g_view.ez}; canteen_on() && canteen_wall_hides(eye, x, y, z)) return false;
    const float vx = x - g_view.ex, vy = y + 80.0f - g_view.ey, vz = z - g_view.ez;   // the body's middle
    const float dist2 = vx * vx + vy * vy + vz * vz;
    if (dist2 < 350.0f * 350.0f) return true;
    const float d = vx * g_view.fx + vy * g_view.fy + vz * g_view.fz;
    if (d <= 0.0f) return false;
    const float side = std::sqrt(std::max(0.0f, dist2 - d * d));
    // The picture's own half width (44 degrees), and what a fast mouse turns it on by.
    static float turned = -1.0f, wide = 0.0f;
    if (const float t = camera_late_turn(); t != turned) {
        turned = t;
        wide = std::tan(std::min(0.775f + t, 1.35f));
    }
    if (side > d * wide + 150.0f) return false;
    // From the lower lane the cone holds half the village: 47 were drawn from
    // the hot springs' shelf, 36 to 39 ms a frame of the 33 there are (run
    // tr_ft). There, not those so far off that they are a few dots high, nor
    // those with a home of the lane's between: a line to the head, one to each
    // side of the body. The village's own views never get here.
    if (g_view.ex < kLaneFromX) return true;
    if (dist2 > kLaneSight * kLaneSight) return false;
    const float l = std::max(1.0f, std::hypot(vx, vz)), sx = -vz / l * 55.0f, sz = vx / l * 55.0f;
    return !(lane_house_between(g_view.ex, g_view.ey, g_view.ez, x, y + 200.0f, z) &&
             lane_house_between(g_view.ex, g_view.ey, g_view.ez, x + sx, y + 90.0f, z + sz) &&
             lane_house_between(g_view.ex, g_view.ey, g_view.ez, x - sx, y + 90.0f, z - sz));
}
int g_culled = 0;   // people not drawn, summed over the cost line's window

void villager_draw_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const GuestMemory &m = rt.memory();
    const std::uint32_t npc = ctx.gpr[4];
    if (g_dressed.count(npc) != 0u ||
        !in_view(loadf(m, npc + kNpcPosition), loadf(m, npc + kNpcPosition + 4u), loadf(m, npc + kNpcPosition + 8u))) {
        if (g_dressed.count(npc) == 0u) ++g_culled;
        ctx.gpr[2] = 0u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_villager_draw(rt, ctx);
}
// After every lobby_task load (its functions are registered again then).
void hook_villager_draw(psprecomp::Runtime &rt) {
    static const bool old_hide = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_HIDE");
        return v != nullptr && std::string(v) == "old";
    }();
    if (old_hide || !armour_enabled()) return;
    const psprecomp::Runtime::RecompiledFunction now = rt.function_at(kVillagerDraw);
    if (now == nullptr || now == &villager_draw_hook) return;
    g_villager_draw = now;
    rt.register_function(kVillagerDraw, &villager_draw_hook, "mhfu_villager_draw_hook");
    rt.set_guest_hook(kVillagerDraw, true);
    std::fprintf(stderr, "[village] villager draw hooked (0x%08X)\n", kVillagerDraw);
}

// A body for a hunter actor, in a random set of its sex and rank; -2 when
// none can be had (the villager's own body stays).
// The set a hunter wears is fixed by the seed and the hunter (its key), not
// drawn when it first shows: the order hunters show in moves with every change
// to how they walk, and a hunter kept its armour only until the next quest
// (bodies are freed on the way out). Run village_return, 2026-12-20: the walk
// changes alone gave its second hunter other armour.
std::uint32_t g_look_seed = 0u;
std::uint32_t look_pick(int key) {
    std::uint32_t h = g_look_seed ^ (static_cast<std::uint32_t>(key) * 0x9E3779B9u);
    h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
    return h;
}
// What the mod costs the game, on the host: the villager code each vblank and
// each armour load, printed every 600 vblanks ("[village] cost"). The owner
// heard sound lag in the village (third play test, 2026-12-20: audio stalls
// up to 0.5 s, 435 resyncs in two minutes against 13 in five before).
struct Cost {
    long long sum_us = 0, max_us = 0;
    int n = 0;
    void add(std::chrono::steady_clock::time_point t0) {
        const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        sum_us += us;
        max_us = std::max(max_us, us);
        ++n;
    }
};
Cost g_cost_frame, g_cost_body;

int take_body(psprecomp::Runtime &rt, Actor &a) {
    const Outfit *own = a.outfit >= 0 ? &kOutfits[a.outfit] : nullptr;
    const bool female = own != nullptr ? own->female : a.female;
    const auto t0 = std::chrono::steady_clock::now();
    struct Done { std::chrono::steady_clock::time_point t0; ~Done() { g_cost_body.add(t0); } } done{t0};
    const auto &sets = armour_sets(female, a.tier);
    if (g_bodies.size() >= max_bodies() || sets.empty() || !bodies_ready()) return -2;
    const bool known = a.guild > 0 || a.member > 0;
    const ArmourSet *called = known ? set_called(female, a.clothes.name, a.clothes.rank, a.clothes.gunner) : nullptr;
    ArmourSet set = own != nullptr ? own->set : called != nullptr ? *called : sets[look_pick(a.key) % sets.size()];
    const std::uint32_t look = known ? a.look : look_pick(a.key);
    if (own == nullptr)
        set = with_head(set, female, known ? a.clothes.head : guild_head(look, a.tier * 10 + 3, a.tier > 0, true, true), known ? a.clothes.rank : a.tier, a.clothes.gunner, look);
    else {   // plain clothes: twenty in a row have twenty hair styles and nine have nine colours, so who sits together differs
        const std::uint32_t turn = g_look_seed % 180u + static_cast<std::uint32_t>(record_of(a.key));
        if (set.model[2] <= 0) set.model[2] = -static_cast<int>(turn * 7u % static_cast<std::uint32_t>(kHairs));
        set.hair = hair_colour_in_turn(turn);
        std::fprintf(stderr, "[village] record %d in plain clothes, %s: hair %06X, style %d\n", record_of(a.key), own->name, set.hair, -set.model[2]);
    }
    if (a.try_hair >= 0) set.model[2] = -a.try_hair;
    a.wears = own != nullptr ? std::string() : talk_set_name(armour_name(rt.memory(), 3, set.chest));
    Body b;
    static const bool armed = [] { const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_ARMS"); return v == nullptr || *v != '0'; }();
    Arms arms;
    if (armed && own == nullptr) {
        arms = arms_of(rt.memory(), weapon_carried(a), known ? a.weapon_level : a.tier * 10 + 3, look);
        arms.carried = true;
        std::fprintf(stderr, "[village] record %d carries a weapon of class %d, model %d\n", record_of(a.key), arms.kind, arms.model);
    }
    if (!build_body(rt, set, female, b, arms)) return -2;
    g_bodies.push_back(std::move(b));
    return static_cast<int>(g_bodies.size()) - 1;
}

// Who of Pokke's own sits in the Guild Hall: a party at home, another every
// half hour. The places left over are for hunters passing through.
void hall_member(Actor &a) {
    const Guild *g = guild_live();
    a.member = 0;
    if (g == nullptr || a.hall_slot < 0) return;
    std::vector<int> home;
    const std::size_t n = g->parties.size(), first = static_cast<std::size_t>(g->time / 1800);
    for (std::size_t k = 0; k < n; ++k) {
        const GuildParty &p = g->parties[(first + k) % n];
        if (p.state == PartyState::Home)
            for (const GuildHunter &h : g->hunters) if (h.party == p.id && guild_fit(*g, h)) home.push_back(h.id);
    }
    if (a.hall_slot < static_cast<int>(home.size())) a.member = home[static_cast<std::size_t>(a.hall_slot)];
}

// What a background hunter wears from now on: as the guild has it at a load.
bool wear(Actor &a) {
    if (a.hall_slot >= 0) {
        const int before = a.member;
        hall_member(a);
        if (a.member == 0) {
            if (before != 0) a.gear = 0;
            return before != 0;
        }
    }
    static std::map<int, std::pair<int, std::uint32_t>> seen;   // hunter -> the armour it was last seen in
    const GuildHunter *h = guild_hunter(a);
    if (h == nullptr && a.guild > 0 && guild_live() != nullptr)   // gone: whoever has taken its place, if someone has
        for (const GuildHunter &o : guild_live()->hunters) {
            if (o.party != a.guild_party || std::any_of(g_actors.begin(), g_actors.end(), [&](const auto &e) { return e.second.guild == o.id; })) continue;
            std::fprintf(stderr, "[village] record %d is hunter %d now, %s, in the place of hunter %d\n", record_of(a.key), o.id, o.name.c_str(), a.guild);
            a.guild = o.id;
            h = &o;
            break;
        }
    if (h == nullptr) return false;
    const bool changed = a.gear != h->armour || a.look != h->look || a.weapon != guild_weapon(*h) || a.weapon_level / 3 != h->weapon / 3;
    a.weapon = guild_weapon(*h);
    a.weapon_level = h->weapon;
    a.gear = h->armour;
    a.look = h->look;
    a.clothes = guild_outfit(*h, true, true);
    a.tier = guild_rank(*h);
    a.female = h->female;
    if (a.hall_slot >= 0) {
        if (changed) std::fprintf(stderr, "[village] record %d in the hall is hunter %d, %s\n", record_of(a.key), h->id, h->name.c_str());
        return changed;
    }
    if (const auto it = seen.find(h->id); it == seen.end() || it->second != std::pair(h->armour, h->look)) {
        if (it == seen.end()) std::fprintf(stderr, "[village] hunter %d (record %d) wears armour of level %d, %s\n", h->id, record_of(a.key), h->armour, a.clothes.name.c_str());
        else std::fprintf(stderr, "[village] hunter %d (record %d) wears new armour: level %d, was %d, %s\n", h->id, record_of(a.key), h->armour, it->second.first, a.clothes.name.c_str());
        seen[h->id] = {h->armour, h->look};
    }
    return changed;
}

// One body gone; the last takes its place in the list.
void drop_body(GuestMemory &m, Actor &a) {
    if (a.body < 0) return;
    Body &b = g_bodies[static_cast<std::size_t>(a.body)];
    unlink_body(m, b.obj);
    for (const std::uint32_t at : b.memory) vcs::mod::mod_free(at);
    const int last = static_cast<int>(g_bodies.size()) - 1;
    if (a.body != last) {
        for (auto &[k, o] : g_actors) if (o.body == last) o.body = a.body;
        b = std::move(g_bodies.back());
    }
    g_bodies.pop_back();
    a.body = -1;
}

// Out of the group, and (unless mod memory was wiped already) freed.
void free_bodies(GuestMemory &m, bool free_memory) {
    if (!g_bodies.empty()) std::fprintf(stderr, "[village] armour: %zu bodies freed\n", g_bodies.size());
    for (Body &b : g_bodies) {
        unlink_body(m, b.obj);
        if (free_memory) for (const std::uint32_t at : b.memory) vcs::mod::mod_free(at);
    }
    g_bodies.clear();
}

// Each vblank, after the actors ran: every hunter wears its body where its
// villager is, in its motions; the body of a hunter away or in the other
// scene is out of the group (not updated, not drawn).
void dress_hunters(psprecomp::Runtime &rt) {
    g_dressed.clear();
    if (!armour_enabled() || g_groups_freed) return;
    GuestMemory &m = rt.memory();
    // Every hunter's body on the scene's first vblank, while it is still
    // loading, instead of one when each first walks into view (a 20-28 ms
    // hitch each, up to 106 ms for four in one vblank, mid-play).
    if (g_preload_bodies) {
        g_preload_bodies = false;
        for (auto &[k, a] : g_actors)
            if ((a.hunter || a.outfit >= 0) && a.body == -1) a.body = take_body(rt, a);
        int all = 0, dressed = 0;
        for (const auto &[k, a] : g_actors)
            if (a.hunter || a.outfit >= 0) { ++all; dressed += a.body >= 0; }
        std::fprintf(stderr, "[village] armour: %d of %d are dressed\n", dressed, all);
    }
    for (auto &[k, a] : g_actors) {
        if (!a.hunter && a.outfit < 0) continue;
        if (a.redress && a.npc != 0u && a.hidden) {   // the scene was built again
            a.redress = false;
            if (wear(a)) {
                drop_body(m, a);
                a.body = take_body(rt, a);
            }
        }
        if (a.npc == 0u || a.hidden) {
            if (a.body >= 0) {
                Body &b = g_bodies[static_cast<std::size_t>(a.body)];
                unlink_body(m, b.obj);
                b.motion[0] = b.motion[1] = 0u;
            }
            continue;
        }
        if (a.body == -1) a.body = take_body(rt, a);
        if (a.body < 0) {
            // No body to be had. The model it was made from is the old village hunter's, and his
            // alone (the owner, 2026-12-28): better no one there than one more of him.
            m.store16(a.npc + kNpcModels, 0u);
            g_dressed.insert(a.npc);
            continue;
        }
        Body &b = g_bodies[static_cast<std::size_t>(a.body)];
        if (!in_view(loadf(m, a.npc + kNpcPosition), loadf(m, a.npc + kNpcPosition + 4u), loadf(m, a.npc + kNpcPosition + 8u))) {
            // Out of the camera's view: neither its armour nor the plain
            // hunter drawn; its motions start again when it comes back.
            m.store16(a.npc + kNpcModels, 0u);
            g_dressed.insert(a.npc);
            unlink_body(m, b.obj);
            b.motion[0] = b.motion[1] = 0u;
            ++g_culled;
            continue;
        }
        // The villager's own model (the plain hunter) must not show: its
        // draw is skipped (villager_draw_hook). The model count at 0 stops the
        // game posing its bones, which no one sees now.
        m.store16(a.npc + kNpcModels, 0u);
        g_dressed.insert(a.npc);
        link_body(m, b.obj);
        keep_walk(rt, b.obj);
        for (std::uint32_t i = 0; i < 0x40u; i += 4u) m.store32(b.obj + 0x10u + i, m.load32(a.npc + 0x10u + i));
        for (const std::uint32_t at : {0x200u, 0x210u, 0x260u, 0x490u})
            for (std::uint32_t i = 0; i < 12u; i += 4u) m.store32(b.obj + at + i, m.load32(a.npc + kNpcPosition + i));
        // The body draws facing its own +0x1F4 (a hunter's body facing, the
        // same place as the villager's), not the matrix copied above: never
        // set, every body kept the facing it was built with, whichever way it
        // walked (run hf5 against hf5a: record 18 walking right, drawn facing
        // left without it).
        if (face_allowed()) m.store16(b.obj + kNpcFacing, m.load16(a.npc + kNpcFacing));
        for (std::uint32_t ch = 0; ch < 2u; ++ch) {
            const std::uint32_t id = m.load16(a.npc + kNpcMotion + ch * 2u);
            if (id == b.motion[ch]) continue;
            const bool first = b.motion[ch] == 0u;   // just put in the scene: nothing to blend from
            b.motion[ch] = id;
            if (const std::uint32_t data = call_game(rt, kMotionData, {b.obj, id})) {
                if (first || blend_frames() == 0) call_game(rt, kPlayChannel, {b.obj, id, data, ch});
                else call_game_f(rt, kBlendChannel, {b.obj, id, data, ch}, {static_cast<float>(blend_frames())});
            }
        }
        // the bones' world matrices from the body's matrix, as the villager
        // update does (0x09ABCAC0); without it the body stands in its bind pose
        call_game_f(rt, kComposeBones, {b.obj + 0x80u, b.obj + 0x10u}, {1.0f, 1.0f, 1.0f});
    }
}

// ---- Their shadows -------------------------------------------------------------
// Each villager has a shadow, an object of its own (class 0x089BDCB8: +4 and
// +8 the ones before and after it, +0xC whose, +0x10 where), drawn (0x09C57E08)
// as a dark spot under each foot: bones 5 and 8 of the villager's own model.
// Whoever wears a body of ours has those bones no longer posed, so the spots
// stayed where the villager was made: fifteen visitors' lay on one another in
// the lane's grass, two black feet with no one in them (run l4, 2026-12-24),
// and no hunter in armour had any. The feet are the body's now, and go away
// with their owner. PSPRECOMP_MHFU_VILLAGE_SHADOWS=0 leaves them (the control).
constexpr std::uint32_t kShadowClass = 0x089BDCB8u;
constexpr std::uint32_t kBones = 0x190u, kBoneSize = 0x250u, kBonePlace = 0x100u;   // an object's bones; where each is
constexpr std::uint32_t kFeet[2] = {5u, 8u};
constexpr float kFootHigh = 12.0f;   // the shadow is drawn this much under the bone
std::unordered_set<std::uint32_t> g_feet_set;   // villagers whose feet are a body's this vblank
std::uint32_t foot_at(const GuestMemory &m, std::uint32_t obj, std::size_t side) {
    const std::uint32_t bones = m.load32(obj + kBones);
    return bones < 0x08800000u || bones >= 0x0C000000u || (bones & 3u) != 0u ? 0u : bones + kFeet[side] * kBoneSize + kBonePlace;
}
std::uint32_t g_shadow_first = 0u;
std::uint64_t g_shadow_look = 0u;   // when to look for the list again
void move_shadows(GuestMemory &m) {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SHADOWS");
        return v == nullptr || *v != '0';
    }();
    if (!on || g_dressed.empty()) return;
    g_feet_set.clear();
    for (const auto &[k, a] : g_actors) {   // who is drawn in a body of ours
        if (a.npc == 0u || a.hidden || a.body < 0 || g_dressed.count(a.npc) == 0u) continue;
        const Body &b = g_bodies[static_cast<std::size_t>(a.body)];
        if (b.motion[0] == 0u) continue;   // not in view: not posed
        for (std::size_t side = 0; side < 2u; ++side) {
            const std::uint32_t to = foot_at(m, a.npc, side), from = foot_at(m, b.obj, side);
            if (to == 0u || from == 0u) continue;
            for (std::uint32_t j = 0; j < 12u; j += 4u) m.store32(to + j, m.load32(from + j));
            g_feet_set.insert(a.npc);
        }
    }
    const auto in_ram = [](std::uint32_t at) { return at >= 0x08800000u && at < 0x09FFFF80u && (at & 3u) == 0u; };
    const auto is_first = [&m](std::uint32_t at) { return m.load32(at) == kShadowClass && m.load32(at + 4u) == 0u; };
    if (g_shadow_first == 0u || !is_first(g_shadow_first)) {
        g_shadow_first = 0u;
        if (g_vblank < g_shadow_look) return;
        g_shadow_look = g_vblank + 60u;
        // The lobby's memory, where the list was in every dump (0x09CFC600).
        for (std::uint32_t at = 0x09C80000u; at < 0x09D80000u && g_shadow_first == 0u; at += 4u)
            if (is_first(at)) g_shadow_first = at;
        if (g_shadow_first == 0u) return;
        std::fprintf(stderr, "[village] shadows at 0x%08X\n", g_shadow_first);
    }
    std::uint32_t at = g_shadow_first;
    int moved = 0;
    for (int k = 0; k < 256 && in_ram(at); ++k, at = m.load32(at + 8u)) {
        if (m.load32(at) != kShadowClass) continue;
        const std::uint32_t npc = m.load32(at + 0xCu);
        if (!in_ram(npc)) continue;
        const float x = loadf(m, npc + kNpcPosition), y = loadf(m, npc + kNpcPosition + 4u), z = loadf(m, npc + kNpcPosition + 8u);
        if (g_dressed.count(npc) == 0u && y > 1000.0f - kHiddenDepth) continue;   // the game moves this one's
        const float sx = loadf(m, at + 0x10u), sy = loadf(m, at + 0x14u), sz = loadf(m, at + 0x18u);
        if (sx == x && sy == y && sz == z) continue;
        const float to[3] = {x, y, z};
        for (std::uint32_t j = 0; j < 3u; ++j) m.store32(at + 0x10u + 4u * j, std::bit_cast<std::uint32_t>(to[j]));
        if (g_feet_set.count(npc) == 0u)   // away, or out of the camera's view
            for (std::size_t side = 0; side < 2u; ++side)
                if (const std::uint32_t foot = foot_at(m, npc, side); foot != 0u)
                    for (std::uint32_t j = 0; j < 3u; ++j) m.store32(foot + 4u * j, std::bit_cast<std::uint32_t>(to[j] + (j == 1u ? kFootHigh : 0.0f)));
        ++moved;
    }
    static bool said = false;
    if (moved > 0 && !said) std::fprintf(stderr, "[village] shadows: %d put under their owners\n", moved);
    said = said || moved > 0;
}

// ---- Keeping apart -------------------------------------------------------------
// The rule after everyone has moved (the owner, 2026-12-22: "npcs have rules
// that they can't go inside each other"): no two people nearer than kTouch.
// Steering round others (Do::Walk) comes first and does most of it; this moves
// apart whoever still came too close. A walker gives way to someone standing
// and to anyone the mod does not move (the shopkeepers, the player's hunter);
// two walkers, or two standing, share it. The Felynes, which the game walks
// from point to point through whoever stands there, are moved aside too as
// they go. Never through a wall or off the floor. PSPRECOMP_MHFU_VILLAGE_APART=0 turns it off.
constexpr float kTouch = 56.0f;        // a body in armour is about 50 across
constexpr float kTouchFelyne = 42.0f;
constexpr std::uint32_t kFelyneClass = 2u;   // +0x1E8
std::map<std::uint32_t, std::array<float, 2>> g_felyne_at;   // where each was, to see it walk
constexpr float kPushMax = 6.0f;       // a vblank: two who walk share it, and each walks 2.8
constexpr std::uint32_t kWallHitsPointer = 0x09D19A90u;
int g_pushes = 0;
float g_nearest = 1e9f;                // the nearest two came, over the cost line's window

// How near the walls (x, z) is, of those as high as y.
// How far the nearest wall is, if it is within kWallsNear.
float wall_distance(const GuestMemory &m, float x, float y, float z) {
    constexpr float kWallsNear = 60.0f;
    static TriangleGrid grid(kWallsNear);
    float best = 1e9f;
    const std::uint32_t hits = m.load32(kWallHitsPointer) - 8u;
    if (hits < 0x08800000u || hits >= 0x0C000000u || (hits >= 0x0A000000u && hits < 0x0A400000u) || m.load32(hits) != 0x53544948u) return best;
    const std::uint32_t first = m.load32(hits + 0x24u), end = hits + m.load32(hits + 4u);
    if (first <= hits || end <= first || (end - first) / kTriangleSize > 20000u) return best;
    if (end - first < kTriangleSize) return best;
    for (const std::array<float, 9> &v : grid.near(m, first, end, x, z)) {
        if (std::max({v[1], v[4], v[7]}) < y + 5.0f || std::min({v[1], v[4], v[7]}) > y + 150.0f) continue;
        for (std::size_t e = 0; e < 3u; ++e) {
            const float ax = v[e * 3u], az = v[e * 3u + 2u], bx = v[(e + 1u) % 3u * 3u], bz = v[(e + 1u) % 3u * 3u + 2u];
            const float dx = bx - ax, dz = bz - az, len = dx * dx + dz * dz;
            const float u = len > 0.0f ? std::clamp(((x - ax) * dx + (z - az) * dz) / len, 0.0f, 1.0f) : 0.0f;
            best = std::min(best, std::hypot(x - ax - u * dx, z - az - u * dz));
        }
    }
    return best;
}

void keep_apart(GuestMemory &m) {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_APART");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    struct Body { std::uint32_t npc; Actor *actor; float x, y, z; bool walking, fixed, moved, felyne; };
    std::vector<Body> all;
    for (const std::uint32_t npc : village_people(m)) {
        Body b{npc, nullptr, loadf(m, npc + kNpcPosition), loadf(m, npc + kNpcPosition + 4u), loadf(m, npc + kNpcPosition + 8u), false, true, false, false};
        if (b.y < 1000.0f - kHiddenDepth) continue;   // away
        if (m.load8(npc + 0x1E8u) == kFelyneClass) {
            b.felyne = true;
            auto &at = g_felyne_at[npc];
            b.walking = std::fabs(at[0] - b.x) + std::fabs(at[1] - b.z) > 0.3f;
            b.fixed = !b.walking;
            at = {b.x, b.z};
        }
        for (auto &[k, a] : g_actors)
            if (a.npc == npc) {
                if (a.hidden) { b.npc = 0u; break; }
                b.actor = &a;
                b.walking = a.walking;
                b.fixed = !a.tasks.empty() && a.tasks.front().seat >= 0;   // at the table
                break;
            }
        if (b.npc != 0u) all.push_back(b);
    }
    if (g_player_known) all.push_back(Body{0u, nullptr, g_player_x, 0.0f, g_player_z, false, true, false, false});
    for (int pass = 0; pass < 2; ++pass)
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = i + 1; j < all.size(); ++j) {
                Body &a = all[i], &b = all[j];
                float dx = b.x - a.x, dz = b.z - a.z, d = std::hypot(dx, dz);
                const float touch = a.felyne || b.felyne ? kTouchFelyne : kTouch;
                if (d >= touch || (a.fixed && b.fixed)) continue;
                if (pass == 0) g_nearest = std::min(g_nearest, d);
                if (!on) continue;
                if (d < 1.0f) { dx = std::sin(static_cast<float>(i + j)); dz = std::cos(static_cast<float>(i + j)); d = 1.0f; }
                // Who moves: walkers; two standing both, but not for a passer-by.
                bool a_moves = !a.fixed && (a.walking || (!b.walking && !b.fixed)), b_moves = !b.fixed && (b.walking || (!a.walking && !a.fixed));
                // A Felyne gives way to any villager, sitting too: one sat so
                // that a walker stood wedged between it and a talker (run
                // sd_a, record 20 at vblank 11400).
                if (a.felyne != b.felyne && a.npc != 0u && b.npc != 0u) { a_moves = a.felyne; b_moves = b.felyne; }
                if (!a_moves && !b_moves) continue;
                const float push = std::min(touch - d, kPushMax) * (a_moves && b_moves ? 0.5f : 1.0f);
                const auto shift = [&](Body &p, float sign) {
                    float px = sign * dx / d * push, pz = sign * dz / d * push;
                    if (p.walking) {
                        // and on round it, to the side it is heading (straight at
                        // it: to its right), or a walker met head-on stood there
                        // walking on the spot until it gave up (run ap_a, record
                        // 19 at vblank 14818).
                        const float f = static_cast<float>(m.load16(p.npc + kNpcFacing)) * (3.14159265f / 32768.0f);
                        float tx = dz / d, tz = -dx / d;
                        const float along = tx * std::sin(f) + tz * std::cos(f);
                        if (along < -0.1f || (along < 0.1f && sign > 0.0f)) { tx = -tx; tz = -tz; }
                        px += tx * 1.2f;
                        pz += tz * 1.2f;
                    }
                    const float x = p.x + px, z = p.z + pz;
                    float y = p.y;
                    if (!floor_height(m, x, z, p.y, y) || std::fabs(y - p.y) > 40.0f) return;
                    const float wall = wall_distance(m, x, p.y, z);
                    if (wall < 22.0f && wall < wall_distance(m, p.x, p.y, p.z)) return;
                    p.x = x; p.y = y; p.z = z;
                    p.moved = true;
                };
                if (a_moves) shift(a, -1.0f);
                if (b_moves) shift(b, 1.0f);
            }
    for (const Body &b : all) {
        if (!b.moved) continue;
        put_villager(m, b.npc, b.x, b.y, b.z);
        if (b.actor != nullptr) { b.actor->last_x = b.x; b.actor->last_z = b.z; }
        else g_felyne_at[b.npc] = {b.x, b.z};
        ++g_pushes;
    }
}

void run_actors(psprecomp::Runtime &rt) {
    if (g_actors.empty()) return;
    GuestMemory &m = rt.memory();
    std::uint32_t taken = 0u;
    const std::vector<int> &by = g_stage[kHallScene].seat_by;
    for (std::size_t k = 0; k < by.size(); ++k) taken |= by[k] >= 0 ? 1u << k : 0u;
    canteen_taken(taken);
    // Which actor each live villager is: lobby_task's scenes share record
    // indices, the script step tells them apart (a person's never advances).
    std::map<int, std::uint32_t> live;
    for (const std::uint32_t npc : village_people(m)) {
        if (npc < 0x08800000u || npc >= 0x0A000000u || m.load8(npc + 0x1E8u) > 1u) continue;  // people only
        const int index = static_cast<int>(m.load16(npc + 0x1E6u));
        for (int scene = 0; scene < kScenes; ++scene) {
            if (index >= scene_count(m, scene) || g_actors.count(plan_key(scene, index)) == 0u) continue;
            const std::uint32_t record = scene_records(m, scene) + static_cast<std::uint32_t>(index) * kRecordSize;
            if (m.load32(npc + kNpcStep) == m.load32(record + kRecordScript)) live[plan_key(scene, index)] = npc;
        }
    }
    std::array<bool, kScenes> here{};
    for (auto &[k, a] : g_actors) {
        const auto it = live.find(k);
        if (it == live.end()) { a.npc = 0u; continue; }
        if (a.npc != it->second) {
            if (a.seen) reset_actor(a);   // a new object: the scene was built again
            else if (a.hall_slot >= 0 && wear(a)) {   // planned at the load: who is at home may have changed since
                drop_body(m, a);
                a.body = -1;
            }
            g_groups_freed = false;
            a.npc = it->second;
            a.seen = true;
            a.last_x = loadf(m, a.npc + kNpcPosition);
            a.last_z = loadf(m, a.npc + kNpcPosition + 8u);
        }
        here[static_cast<std::size_t>(scene_of(k))] = true;
    }
    turn_speakers();
    gather_others(m);
    read_view(m);
    for (int scene = 0; scene < kScenes; ++scene) if (here[static_cast<std::size_t>(scene)]) direct(m, scene);
    for (auto &[k, a] : g_actors) if (a.npc != 0u) run_actor(rt, a);
    keep_apart(m);
    if (face_allowed())
        for (auto &[k, a] : g_actors) if (a.npc != 0u && !a.hidden) face_matrix(m, a.npc);
    dress_hunters(rt);
    move_shadows(m);
    // Groups nobody has a task for any more.
    if (g_vblank % 600u == 0u)
        for (auto it = g_groups.begin(); it != g_groups.end();) {
            bool used = false;
            for (int k : it->second.members)
                for (const Task &t : g_actors[k].tasks) used = used || t.group == it->first;
            it = used ? std::next(it) : g_groups.erase(it);
        }
}

// ---- The plan (PSPRECOMP_MHFU_VILLAGE=1) ---------------------------------
// Village records (scene 1): 10 and 11 the two women who chat in the plaza,
// 8 the hunter (body kind 3, armoured), 12 a Felyne that walks by the game's
// own script, 1 the store (stays), 3 a man (kind 1), 0 the Elder.
// Past the Elder the departure zone ends at a wall (villagers collide with
// walls: one put beyond it at (9400, 8100) never got in, vplanA), so the
// hunters come in and go out at the zone's edge, (9640, 8300).
constexpr int kRecordHunter = 8, kRecordMan = 3, kRecordFelyne = 12;
// How a talk with one of ours runs: the women's, one page. Type 8, the retired
// hunter's own, is not for copies: his is the story's welcome, eight pages and
// more, with the gift of his old gear (run tk_i, 2026-12-22).

// The village's places. Nodes 0..6 are the main street from the departure
// zone's edge (0, where hunters come in and go out) up to the plaza; the
// rest are plaza spots and waypoints; a villager blocked on a link counts as
// there after 90 vblanks.
//
// The roads (2026-12-21; the owner: "make them use the road", "look at the
// visible map too? See where roads actually are"): a ground map, the hunter
// swept over the whole village with the camera looking down and the ground
// colour round its feet read as dirt, grass or snow (run groundsweep, 1,650
// pictures), shows the gate road as one straight dirt diagonal from 0 to the
// plaza's corner (6), and the way to the Training School as a wide dirt road
// along the cliff fence, joined to the gate road by the bonfire and to the
// plaza at 11. The street's points sat on the snow and grass east of it, the
// school route's on the snow by the houses. Every link of the street and the
// school road is now on dirt and keeps 45 from every wall (the wall dump,
// PSPRECOMP_MHFU_VILLAGE_WALL_DUMP); the plaza's snowy south part is open
// ground, not a road, and its links stay.
const Graph kVillage{
    {
        // 0-6 the gate road, evenly along it (it was 0, 1-3 on the snow and
        // grass east of the road along the wall north of it, which walkers
        // stepped into, run con1).
        {9640, 8300}, {9748, 8465}, {9855, 8630}, {9963, 8795}, {10070, 8960}, {10178, 9125}, {10285, 9290},
        // 7 and 12 stood behind the store's front wall (the wall from
        // 10279,9195 by 10501,9526 to 11166,9647): every walk to them went
        // through it (the owner's fourth play test: "Same with the market").
        // Now in front of it, 120 and 110 clear.
        {10380, 9540, 300, 900},    // 7 store front
        {10310, 9560},              // 8
        {10320, 9850, 200, 600},    // 9 plaza middle
        {10330, 10250, 200, 500},   // 10 below the house path
        {10000, 9500, 150, 400},    // 11
        {10750, 9680, 100, 300},    // 12 before the counter
        {10700, 10100, 200, 500},   // 13
        {9909, 9873, 200, 600},     // 14 where the women chat
        {10300, 10150, 150, 400},   // 15
        {10550, 9900},              // 16
        {10250, 9650, 150, 300},    // 17
        {10089, 9873, 200, 500},    // 18 where the women chat
        {11050, 10150, 250, 600},   // 19 by the farm path
        {10700, 10230},             // 20
        {10450, 9650, 200, 500},    // 21
        // 22-28: the school road, from the gate road by the bonfire (4) to the
        // Training School sign (8314, 9748). The hunter's own walk there
        // (test/route_school.txt) hugged the houses and went through four
        // walls (the owner: they "walk thru walls like the guild school to
        // the guildhall to get thru the gate"); the first fix kept off the
        // walls but still walked the snow by the houses.
        {9881, 9156}, {9693, 9359}, {9450, 9520}, {9200, 9620}, {8912, 9676}, {8650, 9690}, {8400, 9700},
        // 29: the smithy, 62 in front of its counter (the wall from 11036,9739
        // to 11702,10168; the smith, record 3, stands behind it).
        {11180, 9905},
        // 30: before the Elder, where the hunter stands to talk to him
        // (test/elderquest_walk.txt). From 3, on the road, he is 550 away: a
        // party taking its quest there talked to the air (the owner, 2026-12-22).
        {10180, 8605},
        // 31-46: the sides (the owner, 2026-12-22: "most people hang around the
        // sides and not the middle street unless it's already packed"). Every
        // spot above but 7, 12 and 21 is 130 to 500 from the nearest wall.
        // 31-35, where a group meets: 130 to 160 from the wall (a circle of
        // four is 84 across the middle).
        {9590, 9855},               // 31 below the school road
        {9945, 10205},              // 32 the corner by the steps
        {10245, 10230},             // 33 under the house path
        {11340, 10330},             // 34 the east fence
        {9655, 8965},               // 35 across the gate road
        // 36-45, where someone stands alone, the wall behind: 60 to 80 from it.
        {9682, 9972}, {9835, 10110}, {10110, 10300}, {11435, 10190}, {11362, 10430},
        {10570, 9617}, {10955, 9740}, {10405, 9520}, {11352, 10031}, {9540, 9925},
        // 46-52, the hunters' yard before the Guild Hall (the owner, 2026-12-22:
        // "most hunters being near the shops and guild"): two meeting places
        // 158 and 177 from the wall, the hall's door, four places by the wall.
        {9280, 9060}, {9150, 9400}, {9126, 9130}, {9060, 9280}, {9430, 8925}, {9030, 9450}, {9150, 9005},
        // 53-55, the villagers' along the school road's south wall.
        {9330, 9840}, {8980, 9850}, {8750, 9850},
    },
    {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 6}, {6, 7}, {6, 8}, {7, 12}, {7, 21}, {8, 9}, {9, 10}, {11, 12}, {12, 13},
     {13, 14}, {14, 11}, {15, 16}, {16, 17}, {17, 18}, {18, 15}, {19, 20}, {20, 10}, {10, 21}, {21, 19}, {14, 18}, {10, 15},
     {13, 20}, {13, 16}, {17, 21}, {17, 8}, {9, 17}, {9, 18}, {11, 8}, {12, 21},
     {4, 22}, {22, 23}, {23, 24}, {24, 25}, {25, 26}, {26, 27}, {27, 28}, {11, 23}, {19, 29}, {13, 29}, {3, 30}, {4, 30},
     // The sides: ends, not ways through.
     {31, 14}, {32, 14}, {32, 18}, {33, 15}, {34, 19}, {35, 3}, {35, 22}, {36, 14}, {37, 14}, {38, 15}, {38, 18}, {39, 19}, {40, 19}, {41, 16}, {42, 16}, {43, 7},
     {44, 19}, {45, 31},
     {46, 22}, {46, 23}, {46, 47}, {47, 24}, {47, 25}, {48, 46}, {48, 47}, {49, 47}, {50, 46}, {50, 35}, {51, 47}, {52, 46}, {53, 24}, {53, 25}, {54, 26}, {55, 27}},
};
const std::vector<int> kVillageSpots = {7, 9, 10, 11, 13, 14, 15, 17, 18, 19, 21};
// Taken first, by the crowd; the ones in the open when no side is free.
// Hunters keep to the Guild Hall, the store and the smithy, the villagers to
// the rest (the owner, 2026-12-22: "more villagers should be roaming and less
// hunters? And most hunters being near the shops and guild? Only a few
// somewhere else").
const std::vector<int> kVillageSideGather = {31, 32, 33, 35, 53};
const std::vector<int> kVillageSideSpots = {36, 37, 38, 39, 40, 45, 54, 55};
const std::vector<int> kHunterGather = {21, 34, 46, 47};
const std::vector<int> kHunterSpots = {41, 42, 43, 44, 49, 50, 51, 52};
constexpr int kGuildDoor = 48;
constexpr int kVillageGate = 0;
constexpr int kVillageSchool = 28;

// A Felyne walk the game itself runs: go + pause pairs at each point.
void felyne_route(GuestMemory &m, int record, const std::vector<std::array<float, 3>> &points, int scene = kVillageScene) {
    if (record < 0) return;
    const std::uint32_t start = g_add_script;
    for (const auto &p : points) {
        put_step(m, g_add_script, p[0], p[1], p[2], kActionGo, 0u); g_add_script += kStepSize;
        put_step(m, g_add_script, p[0], p[1], p[2], kActionPause, 0u); g_add_script += kStepSize;
    }
    put_step(m, g_add_script, 0.0f, 0.0f, 0.0f, kScriptEnd, kScriptEnd); g_add_script += kStepSize;
    const std::uint32_t rec = scene_records(m, scene) + static_cast<std::uint32_t>(record) * kRecordSize;
    m.store32(rec + kRecordScript, start);
    m.store8(rec + 3u, static_cast<std::uint8_t>(m.load8(rec + 3u) & ~0x04u));
}

bool plan_enabled();
bool people_in_mod_memory() { return crowd() && plan_enabled() && lobby_resident(); }
bool plan_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE");
        return v != nullptr && *v != 0 && *v != '0';
    }();
    return on;
}

// The Guild Hall (scene 4, stage085). Type 8 (the village's "Hunter") does
// not spawn here (0x09ADC578 allows it in area 0x8B only), and the hall's
// other types open the Guild Manager's, the shop's or Treshi's menus; 0x13
// is the rival hunter's talk, the one that fits a hunter (vhallT13 against
// vhallT0E, vhallT11, vhallN). The hall's camera looks -z.
constexpr unsigned kTypeRival = 0x13u;
// Not village record 5 (another body): its villager is behaviour class 1,
// whose own motion bank is not loaded in the hall: the game crashed in its
// motion player there (vhallPlan, guest_pc 0x088637C4). All use record 8.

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

// The table's benches run north-south at x 4800 (west, facing +x) and x 5025
// (east, facing -x), z 5260 and 5460 (vhallSeat2); the west ones are reached
// from node 1, the east ones from node 7 round the table's north end.
const std::vector<Seat> kSeats = {
    {4800, 5260, 0x4000, 4700, 5260, 1}, {4800, 5460, 0x4000, 4700, 5460, 1},
    {5025, 5260, 0xC000, 5130, 5260, 7}, {5025, 5460, 0xC000, 5130, 5460, 7},
};

// With the dining room (mhfu_canteen.cpp): the way through it, its door, the
// kitchen's counter, and its tables. They come in and go out by the new door.
constexpr int kHallNodes = 9, kRoomDoor = kHallNodes + 2, kRoomCounter = kHallNodes + 8;
const Graph &hall_graph() {
    static const Graph with_room = [] {
        Graph g = kHall;
        constexpr int n = kHallNodes;
        for (const Node &k : std::initializer_list<Node>{{4332, 6200}, {4332, 6895}, {4332, kCanteenTo - 80.0f}, {5255, 6230}, {5255, 6895}, {5255, 7500}, {5490, 6720, 400, 1100, 0x6000}, {5800, 6920, 200, 500, 0x4000},
                                                         {4150, 6795, 300, 600, 0xC000},
                                                         // out of the way of the walkers: the corner by the hall, beside the first
                                                         // table, before the kitchen, and off the hearth
                                                         {3960, 6380}, {4600, 6520}, {4580, 7260}, {5440, 6430},
                                                         // from the door along the back wall: round the fire bowl, then past the table's end
                                                         {4600, 7430}, {4800, 7500}})
            g.nodes.push_back(k);
        g.links.resize(g.nodes.size());
        for (const auto &[a, b] : std::initializer_list<std::pair<int, int>>{{0, n}, {n, n + 1}, {n + 1, n + 2}, {n, n + 3}, {n + 3, n + 4}, {n + 4, n + 5}, {n + 2, n + 13}, {n + 13, n + 14}, {n + 14, n + 5}, {n + 1, n + 4},
                                                                            {n + 3, n + 6}, {n + 6, n + 7}, {n + 4, n + 7}, {n + 1, n + 8}, {n, n + 8},
                                                                            {n, n + 9}, {n, n + 10}, {n + 1, n + 10}, {n + 1, n + 11}, {n + 2, n + 11}, {n + 3, n + 12}, {n + 6, n + 12}})
            g.links[static_cast<std::size_t>(a)].push_back(b), g.links[static_cast<std::size_t>(b)].push_back(a);
        if (hall_more() > 0) {
            // To the item box behind the readers' backs: the way through them,
            // 3 to 6 to 7, held one up behind three for 7 s (run hc2).
            std::erase(g.links[6], 7);
            std::erase(g.links[7], 6);
            const int behind = static_cast<int>(g.nodes.size());
            g.nodes.push_back({4880, 4980});
            g.links.emplace_back();
            for (const int k : {1, 3, 4, 6, 7}) g.links[static_cast<std::size_t>(k)].push_back(behind), g.links.back().push_back(k);
        }
        return g;
    }();
    return canteen_on() ? with_room : kHall;
}
std::vector<Seat> hall_seats() {
    std::vector<Seat> out = kSeats;
    if (canteen_on())
        for (const CanteenTable &t : kCanteenTables) {
            const bool first = t.x < 5255.0f;
            const int middle = kHallNodes + 4;
            for (const float dz : {-110.0f, 90.0f}) out.push_back({t.x - 108.0f, t.z + dz, 0x4000, t.x - 180.0f, t.z + dz, first ? kHallNodes + 1 : middle});
            for (const float dz : {-110.0f, 90.0f}) out.push_back({t.x + 117.0f, t.z + dz, 0xC000, t.x + 180.0f, t.z + dz, first ? middle : kHallNodes + 7});
        }
    return out;
}

void setup_stages() {
    for (Stage &s : g_stage) s = Stage{};
    Stage &v = g_stage[kVillageScene];
    static const Graph with_lane = lane_graph(kVillage);
    v.lane = stage_edit_lane();
    v.graph = v.lane ? &with_lane : &kVillage;
    v.spots = kVillageSpots;
    v.gate = kVillageGate;
    v.gates = {kVillageGate, kVillageSchool};
    v.gather = {9, 10, 13, 14, 15, 17, 18, 21};
    if (crowd()) {
        v.side_spots = kVillageSideSpots; v.side_gather = kVillageSideGather;
        v.hunter_spots = kHunterSpots; v.hunter_gather = kHunterGather;
        v.guild = kGuildDoor;
    }
    if (crowd()) { v.gather.push_back(11); v.gather.push_back(19); v.gather.push_back(24); }   // and off the plaza
    v.shop = 7; v.shop_x = 10813.0f; v.shop_z = 9451.0f;     // the store (record 1)
    // Node 7 is by the fence, 380 units from the shopkeeper (she stands at
    // 10813, 9451 facing +z): customers there talked to the fence (run
    // auth0). They stand in front of her, reached from node 12.
    // In front of the counter (its front wall runs at z 9583 here); 9560
    // was 23 inside it.
    v.counter_node = 12; v.counter_x = 10813.0f; v.counter_z = 9630.0f;
    if (crowd()) {
        v.smith_node = 29; v.smith_x = 11180.0f; v.smith_z = 9905.0f;
        v.smith_face = face_to(v.smith_x, v.smith_z, 11293.0f, 9732.0f);
    }
    v.quest = 3; v.quest_x = 10394.0f; v.quest_z = 8487.0f;  // the Elder (record 0)
    if (crowd()) v.quest = 30;
    v.away_min = 1200; v.away_max = 3600;
    Stage &h = g_stage[kHallScene];
    h.graph = &hall_graph();
    h.spots = kHallSpots;
    h.gate = canteen_on() ? kRoomDoor : 0;
    h.gather = {1, 4, 7, 8};
    if (canteen_on()) {
        h.spots.push_back(kRoomCounter);
        h.spots.push_back(kHallNodes + 6);   // by the hearth
        if (hall_more() > 0) {   // not in the walkways, nor before the item box
            h.gather = {4, 8, kHallNodes + 9, kHallNodes + 10, kHallNodes + 11, kHallNodes + 12};
            h.spots.push_back(kHallNodes + 7);
        } else {
            h.gather.push_back(kHallNodes + 1);
            h.gather.push_back(kHallNodes + 4);
        }
    }
    h.shop = 5; h.quest = 3;
    h.pack_node = 7; h.pack_x = 5150.0f; h.pack_z = 4655.0f; h.door_x = 5412.0f; h.door_z = 4440.0f;
    h.seats = hall_seats();
    h.seat_by.assign(h.seats.size(), -1);
    h.away_min = 900; h.away_max = 2700;
}

// A hunter for scene: a copy of the village's record 8 (type: the talk) at
// x, y, z, a little taller or shorter than the others.
Actor *add_hunter(GuestMemory &m, int scene, unsigned type, float x, float y, float z) {
    const int r = append_record(m, scene, kVillageScene, kRecordHunter, type, x, y, z);
    if (r < 0) return nullptr;
    const std::uint32_t rec = scene_records(m, scene) + static_cast<std::uint32_t>(r) * kRecordSize;
    m.store32(rec + 8u, std::bit_cast<std::uint32_t>(static_cast<float>(rand_in(94, 106)) / 100.0f));
    Actor &a = g_actors[plan_key(scene, r)];
    a.key = plan_key(scene, r);
    a.hunter = true;
    const int rank = rand_look(0, 99);
    // Most hunters are still in low rank gear, a quarter in high rank and
    // a few masters in G rank (the owner, 2026-12-20; it was 35/40/25).
    a.tier = rank < 70 ? 0 : rank < 95 ? 1 : 2;
    a.female = rand_look(0, 99) < 35;
    return &a;
}

Actor &add_actor(int scene, int record) {
    Actor &a = g_actors[plan_key(scene, record)];
    a.key = plan_key(scene, record);
    return a;
}

constexpr int kHomeKitchen = 90;   // the cook, and the waiter after it (talking_actor)
constexpr float kStoveX = 4142.0f, kStoveZ = 7335.0f;   // where the cook stands

void apply_hall_plan(GuestMemory &m) {
    Stage &s = g_stage[kHallScene];
    // Two or three at the table, eating and talking together.
    std::vector<int> seats = {0, 1, 2, 3};
    std::shuffle(seats.begin(), seats.end(), g_rng);
    const int sitting = rand_in(2, 3);
    int slot = 0;   // of the village's own hunters who are at home (hall_member)
    const auto eat = [&](const std::vector<int> &at, int people, bool own = true) {
        std::vector<int> table;
        for (int k = 0; k < people; ++k) {
            const Seat &seat = s.seats[static_cast<std::size_t>(at[static_cast<std::size_t>(k)])];
            if (Actor *a = add_hunter(m, kHallScene, kTypeRival, seat.x, 4.0f, seat.z)) {
                s.seat_by[static_cast<std::size_t>(at[static_cast<std::size_t>(k)])] = a->key;
                if (own) {
                    a->hall_slot = slot++;
                    wear(*a);
                }
                table.push_back(a->key);
            }
        }
        const int group = new_group(table);
        for (std::size_t i = 0; i < table.size(); ++i) {
            Actor &a = g_actors[table[i]];
            const int seat = at[i];
            const Seat &st = s.seats[static_cast<std::size_t>(seat)];
            talk(a, group, Mood::Seated, meal_length(), st.x, st.z, st.face, seat);
            get_up(a, *s.graph, st);
            walk_path(a, *s.graph, s.gate);
            leave(a);
        }
        return static_cast<int>(table.size());
    };
    const int at_table = eat(seats, sitting);
    // Maybe one reading the quest board already.
    int reading = 0;
    if (rand_in(0, 1) == 1) {
        const Node &b = s.graph->nodes[3];
        if (Actor *a = add_hunter(m, kHallScene, kTypeRival, b.x + 40.0f, 4.0f, b.z)) {
            a->node = 3;
            talk(*a, -1, Mood::Alone, visit_length(), b.x, b.z, 0x8000);
            reading = 1;
        }
    }
    // The rest come in through the door, as parties: visiting hunters
    // travel together (the owner's lower-lane plan: "one to three visiting
    // parties"). The first two come together; each later one joins the one
    // before half the time. Ready on the same vblank, direct() sends them in
    // as one party.
    // The dining room's Felynes: one cooks at the stove, one carries the food
    // to the tables. The game shows 20 people at most, eight of them its own.
    const bool room = canteen_on();
    const int coming = 6 - sitting - reading - (room ? 2 : 0);
    if (room) {
        append_record(m, kHallScene, kVillageScene, kRecordFelyne, kTypeRival, kStoveX, 4.0f, kStoveZ, kActionPause);
        const int waiter = append_record(m, kHallScene, kVillageScene, kRecordFelyne, kTypeRival, 4150.0f, 4.0f, 7170.0f);
        felyne_route(m, waiter, {{4150.0f, 4.0f, 7170.0f}, {4215.0f, 4.0f, 6895.0f}, {4730.0f, 4.0f, 6895.0f}, {4215.0f, 4.0f, 6895.0f}}, kHallScene);
    }
    const Node door = canteen_on() ? s.graph->nodes[static_cast<std::size_t>(s.gate)] : Node{4500, 5700};
    std::uint64_t party_at = 0;
    for (int k = 0; k < coming; ++k)
        if (Actor *a = add_hunter(m, kHallScene, kTypeRival, door.x, 4.0f, door.z)) {
            a->hidden = true;
            a->node = s.gate;
            if (party_at == 0 || (k > 1 && rand_in(0, 99) >= 50)) party_at = g_vblank + static_cast<std::uint64_t>(rand_in(100, 2500));
            a->ready_at = party_at;
        }
    std::fprintf(stderr, "[village] hall plan: %d at the table, %d at the quest board, %d coming in; Guild Hall has %d records\n",
                 at_table, reading, coming, scene_count(m, kHallScene));
    // Two tables of the dining room are taken too.
    std::vector<int> tables = {1, 2, 3};
    if (canteen_on()) {
        std::shuffle(tables.begin(), tables.end(), g_rng);
        int more = 0;
        for (int t = 0; t < 2; ++t) {
            std::vector<int> at;
            for (int k = 0; k < 4; ++k) at.push_back(tables[static_cast<std::size_t>(t)] * 4 + k);
            std::shuffle(at.begin(), at.end(), g_rng);
            more += eat(at, rand_in(2, 3));
        }
        std::fprintf(stderr, "[village] dining room: %d at two of its tables\n", more);
    }
    // More hunters passing through than the game's list holds (mhfu_people.cpp):
    // one party stands about and talks, the second sits at the table left over (with
    // a place free for the player), the others come in by the door later, together.
    if (int left = hall_more(); left > 0) {
        // The dice as they were afterwards: how many are here must not change
        // what everyone in the village does.
        const auto dice = g_rng;
        const auto looks = g_looks;
        const int all = left;
        std::vector<int> places = s.gather;
        std::shuffle(places.begin(), places.end(), g_rng);
        int standing = 0, sitting_too = 0;
        for (int party = 0; left > 0; ++party) {
            const int n = left <= 3 ? left : left == 4 ? 2 : rand_in(2, 3);
            left -= n;
            if (party == 1) {
                std::vector<int> at;
                for (int k = 0; k < 4; ++k) at.push_back(tables.back() * 4 + k);
                std::shuffle(at.begin(), at.end() - 1, g_rng);   // the last, by the way between the tables, stays the player's
                sitting_too = eat(at, n, false);
                continue;
            }
            const bool here = party == 0 && n > 1;
            const Node &at = here ? s.graph->nodes[static_cast<std::size_t>(places[static_cast<std::size_t>(party)])] : door;
            const Spots spots = here ? ring(at.x, at.z, n, true) : Spots(static_cast<std::size_t>(n), {door.x, door.z});
            const std::uint64_t due = g_vblank + static_cast<std::uint64_t>(rand_in(600, 3600));
            std::vector<int> keys;
            for (const auto &spot : spots)
                if (Actor *a = add_hunter(m, kHallScene, kTypeRival, spot[0], 4.0f, spot[1])) {
                    a->hidden = !here;
                    a->node = here ? places[static_cast<std::size_t>(party)] : s.gate;
                    if (!here) a->ready_at = due;
                    keys.push_back(a->key);
                }
            if (!here || keys.empty()) continue;
            standing += static_cast<int>(keys.size());
            const int group = new_group(keys);
            for (int k : keys) talk(g_actors[k], group, Mood::Chat, visit_length(), at.x, at.z);
        }
        std::fprintf(stderr, "[village] hall: %d more hunters, %d standing about, %d at the last table; %d records\n", all, standing, sitting_too, scene_count(m, kHallScene));
        g_rng = dice;
        g_looks = looks;
    }
}

// The background hunters as the guild has them now: a party at home stands
// about the plaza (one with a cottage may be there), one out hunting is away, one that
// is back comes in with its news, and who is laid up is not to be seen.
void guild_plan(GuestMemory &m, Stage &s, const Guild &g, std::vector<std::array<float, 2>> &taken) {
    for (const GuildParty &p : g.parties) {
        const bool cottage = s.lane && p.id == 2;
        const int lodge = s.lane ? lodge_of(p.id) : -1;
        const bool lodged = lodge >= 0 && p.state == PartyState::Home && lodge_first(g, lodge);   // at its own cottage now
        std::vector<const GuildHunter *> members;
        for (const GuildHunter &h : g.hunters) if (h.party == p.id) members.push_back(&h);
        const int fit = static_cast<int>(std::count_if(members.begin(), members.end(), [&](const GuildHunter *h) { return guild_fit(g, *h); }));
        int at = -1;
        if (p.state == PartyState::Home && !cottage && fit > 0)
            for (int tries = 0; tries < 60 && at < 0; ++tries) {
                const std::vector<int> &from = !s.side_gather.empty() && tries >= 30 ? s.side_gather : s.hunter_gather;
                const int node = from[static_cast<std::size_t>(rand_in(0, static_cast<int>(from.size()) - 1))];
                const Node &n = kVillage.nodes[static_cast<std::size_t>(node)];
                if (std::none_of(taken.begin(), taken.end(), [&](const auto &q) { return std::hypot(q[0] - n.x, q[1] - n.z) < 290.0f; })) at = node;
            }
        const Node *c = at >= 0 ? &kVillage.nodes[static_cast<std::size_t>(at)] : nullptr;
        const bool wide = std::any_of(members.begin(), members.end(), [&](const GuildHunter *h) { return guild_fit(g, *h) && big_weapon(guild_weapon(*h)); });
        const Spots places = c != nullptr ? ring(c->x, c->z, fit, wide) : Spots{};
        if (c != nullptr) taken.push_back({c->x, c->z});
        std::vector<int> here;
        for (const GuildHunter *h : members) {
            const bool stands = c != nullptr && !lodged && guild_fit(g, *h);
            const auto spot = stands ? places[here.size()] : Spots::value_type{9640.0f, 8300.0f};
            Actor *a = add_hunter(m, kVillageScene, kTypeHunter, spot[0], stands ? -704.0f : -959.0f, spot[1]);
            if (a == nullptr) continue;
            a->guild = h->id;
            a->guild_party = p.id;
            wear(*a);
            if (cottage) a->home = 2;
            else a->party = p.id;
            a->node = stands ? at : kVillageGate;
            a->hidden = !stands;
            a->ready_at = g_vblank + 200u;
            a->lodge = lodge;
            a->indoors = lodged;
            a->out = p.state != PartyState::Home;
            if (stands) here.push_back(a->key);
        }
        if (!here.empty()) {
            const int group = new_group(here);
            for (int k : here) talk(g_actors[k], group, Mood::Chat, chat_length(), c->x, c->z);
        } else if (c != nullptr) {   // at its cottage: the dice fall all the same, so that whoever is planned next, and the hall, stay as they are
            for (int k = 0; k < fit; ++k) chat_length();
        }
        std::fprintf(stderr, "[village] party %d: %s, %d of %zu fit\n", p.id, lodged ? "home, at its cottage" : p.state == PartyState::Home ? "home" : p.state == PartyState::Out ? "out hunting" : p.won ? "back, won" : "back, lost", fit, members.size());
    }
}

// The hollow under the lane: three who live there, two hunters passing through
// who sleep at the bunkhouse, and the Felynes of its small homes. Last of all,
// with the dice put back, so that nobody else does anything different for them.
void hollow_plan(GuestMemory &m) {
    const auto dice = g_rng;
    const auto looks = g_looks;
    const LanePlace p = lane_hollow(13820.0f, 12900.0f);
    static constexpr int who[] = {11, kRecordMan, 10};
    int people = 0;
    for (int k = 0; k < 3; ++k) {
        const int r = append_record(m, kVillageScene, kVillageScene, who[k], kTypeChat, p.x, p.y, p.z);
        if (r < 0) break;
        Actor &a = add_actor(kVillageScene, r);
        a.home = 30 + k;
        a.hidden = true;
        a.ready_at = g_vblank + static_cast<std::uint64_t>(150 + 330 * k);
        ++people;
    }
    int hunters = 0;
    for (int k = 0; k < 2; ++k)
        if (Actor *a = add_hunter(m, kVillageScene, kTypeHunter, p.x, p.y, p.z)) {
            a->home = 24;
            a->hidden = true;
            a->ready_at = g_vblank + 240u;
            ++hunters;
        }
    // Felynes: one about the upper terrace, one about the lower, one at its door.
    const auto round = [&](const std::vector<std::array<float, 2>> &way) {
        std::vector<std::array<float, 3>> points;
        for (const auto &q : way) points.push_back({q[0], lane_hollow(q[0], q[1]).y, q[1]});
        const int r = append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, points[0][0], points[0][1], points[0][2]);
        felyne_route(m, r, points);
        return r >= 0 ? 1 : 0;
    };
    int cats = round({{13480.0f, 12095.0f}, {13700.0f, 12115.0f}, {13920.0f, 12190.0f}, {13940.0f, 12960.0f}, {13740.0f, 12620.0f}, {13700.0f, 12115.0f}});
    cats += round({{14010.0f, 14590.0f}, {13880.0f, 14400.0f}, {13700.0f, 14380.0f}, {13720.0f, 13760.0f}, {13560.0f, 13480.0f}, {13720.0f, 13760.0f}, {13700.0f, 14380.0f}, {13880.0f, 14400.0f}});
    const LanePlace step = lane_door(kLaneHollowHome + 5, 46.0f);
    if (append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, step.x, step.y, step.z, kActionPause) >= 0) ++cats;
    // The top street's: one from each home, and a Felyne up and down the slope.
    int above = 0;
    static constexpr int them[] = {10, kRecordMan};
    for (int k = 0; k < 2; ++k) {
        const LanePlace at = lane_top(3250.0f, 170.0f);
        const int r = append_record(m, kVillageScene, kVillageScene, them[k], kTypeChat, at.x, at.y, at.z);
        if (r < 0) break;
        Actor &a = add_actor(kVillageScene, r);
        a.home = 35 + k;
        a.hidden = true;
        a.ready_at = g_vblank + static_cast<std::uint64_t>(180 + 420 * k);
        ++above;
    }
    std::vector<std::array<float, 3>> slope;
    for (const float s : {1050.0f, 1500.0f, 2000.0f, 2500.0f, 3300.0f, 3900.0f}) { const LanePlace q = lane_top(s, 200.0f); slope.push_back({q.x, q.y, q.z}); }
    const int up = append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, slope[0][0], slope[0][1], slope[0][2]);
    for (std::size_t k = slope.size() - 1u; k-- > 1u;) slope.push_back(slope[k]);
    felyne_route(m, up, slope);
    std::fprintf(stderr, "[village] the top street: %d who live there, %d Felyne\n", above, up >= 0 ? 1 : 0);
    g_rng = dice;
    g_looks = looks;
    std::fprintf(stderr, "[village] the hollow: %d who live there, %d hunters at the bunkhouse, %d Felynes; village has %d records\n", people, hunters, cats, scene_count(m, kVillageScene));
}

// One who sits in a great pool all day: which pool, the clothes, and where in it.
struct Soaker { int pool, outfit; float along, across; };
bool add_soaker(GuestMemory &m, const Soaker &q) {
    const LanePlace p = lane_in_pool(q.pool, q.along, q.across);
    const int r = append_record(m, kVillageScene, kVillageScene, kRecordHunter, kTypeChat, p.x, p.y, p.z);
    if (r < 0) return false;
    Actor &a = add_actor(kVillageScene, r);
    a.home = 9;
    a.outfit = q.outfit;
    a.post_pose = kPoseSit;
    a.post = p;
    a.post_look = lane_in_pool(q.pool, 0.0f, 0.0f);
    return true;
}

void apply_plan(GuestMemory &m) {
    if (!plan_enabled()) return;
    std::uint32_t seed = 0u;
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_SEED"); v != nullptr && *v != 0) seed = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 0));
    else seed = std::random_device{}();
    g_rng.seed(seed);
    g_looks.seed(seed ^ 0x5EEDu);
    g_look_seed = seed ^ 0xA2A0u;
    g_style.seed(seed ^ 0x57A1Eu);
    g_lanes = 0;
    std::fprintf(stderr, "[village] seed %u\n", seed);
    setup_stages();
    g_opening = 0;
    g_opening_pair.clear();
    g_opening_at = 0u;
    g_meet_at = -1;
    g_party_due.clear();
    g_felyne_at.clear();
    Stage &s = g_stage[kVillageScene];
    // The two women start where the game puts them, chatting.
    {
        Actor &a = add_actor(kVillageScene, 10), &b = add_actor(kVillageScene, 11);
        a.node = 14; b.node = 18;
        const int group = new_group({a.key, b.key});
        const int time = chat_length();
        if (crowd()) {   // 180 apart, where the game puts them, each seemed to talk to no one
            const int barrier = new_barrier(group);
            walk_to(a, 9999.0f - 58.0f, 9873.0f, false, true);
            walk_to(b, 9999.0f + 58.0f, 9873.0f, false, true);
            sync(a, group, barrier);
            sync(b, group, barrier);
        }
        talk(a, group, Mood::Chat, time, 9999.0f, 9873.0f);
        talk(b, group, Mood::Chat, time, 9999.0f, 9873.0f);
    }
    // Five hunters: two already talking in the plaza, three out on quests
    // who come back in by the gate, alone or as a party.
    const std::vector<int> &meet_at = crowd() ? s.hunter_gather : s.gather;
    int at = meet_at[static_cast<std::size_t>(rand_in(0, static_cast<int>(meet_at.size()) - 1))];
    // Not on top of the two women, and no one of the crowd on top of another
    // (three started on one spot, and two hunters 57 from the women: lp_a, lp_b).
    Spots taken = {{9999.0f, 9873.0f}, {10813.0f, 9451.0f}};
    const auto clear_of = [&taken](const Node &n, float apart) {
        return std::none_of(taken.begin(), taken.end(), [&](const auto &p) { return (p[0] - n.x) * (p[0] - n.x) + (p[1] - n.z) * (p[1] - n.z) < apart * apart; });
    };
    if (crowd())
        for (int tries = 0; tries < 50 && !clear_of(kVillage.nodes[static_cast<std::size_t>(at)], 290.0f); ++tries)
            at = meet_at[static_cast<std::size_t>(rand_in(0, static_cast<int>(meet_at.size()) - 1))];
    taken.push_back({kVillage.nodes[static_cast<std::size_t>(at)].x, kVillage.nodes[static_cast<std::size_t>(at)].z});
    const Node &c = kVillage.nodes[static_cast<std::size_t>(at)];
    const Spots places = ring(c.x, c.z, 2);
    std::vector<int> pair;
    Guild *g = crowd() ? guild_live() : nullptr;
    if (g != nullptr) guild_plan(m, s, *g, taken);
    else for (const auto &p : places)
        if (Actor *a = add_hunter(m, kVillageScene, kTypeHunter, p[0], -704.0f, p[1])) { a->node = at; pair.push_back(a->key); }
    // PSPRECOMP_MHFU_VILLAGE_OPENING="argue@9/4700" (or chat): how the two
    // start, where, and not before which vblank (a test switch: an argument
    // before the camera). Until then they stand.
    const char *opening = std::getenv("PSPRECOMP_MHFU_VILLAGE_OPENING");
    if (opening != nullptr && pair.size() == 2) {
        if (const char *at_node = std::strchr(opening, '@')) g_meet_at = std::atoi(at_node + 1);
        if (const char *when = std::strchr(opening, '/')) g_opening_at = std::strtoull(when + 1, nullptr, 10);
        g_opening = std::strncmp(opening, "argue", 5) == 0 ? 2 : std::strncmp(opening, "shop", 4) == 0 ? 3 : 1;
        g_opening_pair = pair;
    } else if (!pair.empty()) {
        const int group = new_group(pair);
        for (int k : pair) talk(g_actors[k], group, Mood::Chat, chat_length(), c.x, c.z);
    }
    // With the lower lane: one who lives in the family home has the place of the
    // first of the three, and the other two live in the cottage. (Written when
    // the village held 20 people and the five hunters filled it: run lr1.
    // mhfu_people.cpp has made room since.)
    if (s.lane) {
        const int r = append_record(m, kVillageScene, kVillageScene, rand_in(0, 1) == 0 ? 10 : kRecordMan, kTypeChat, 9640.0f, -959.0f, 8300.0f);
        if (r >= 0) {
            Actor &a = add_actor(kVillageScene, r);
            a.home = 1;
            a.hidden = true;
            a.ready_at = g_vblank + static_cast<std::uint64_t>(rand_in(60, 900));
        }
    }
    for (int k = g != nullptr ? 3 : s.lane ? 1 : crowd() ? 2 : 0; k < 3; ++k)
        if (Actor *a = add_hunter(m, kVillageScene, kTypeHunter, 9640.0f, -959.0f, 8300.0f)) {
            a->hidden = true;
            a->node = kVillageGate;
            a->ready_at = g_vblank + static_cast<std::uint64_t>(rand_in(60, 2000));
            if (s.lane) { a->home = 2; a->ready_at = g_vblank + 300u; }
        }
    // Two parties besides, of two or three and of two, out on quests
    // that end one after the other: they stay together from quest to quest.
    int parties = 0, in_parties = 0;
    if (crowd() && g == nullptr) {
        std::uint64_t back = g_vblank + static_cast<std::uint64_t>(rand_in(200, 900));
        for (const int size : {rand_in(2, 3), 2}) {
            for (int k = 0; k < size; ++k)
                if (Actor *a = add_hunter(m, kVillageScene, kTypeHunter, 9640.0f, -959.0f, 8300.0f)) {
                    a->hidden = true;
                    a->node = kVillageGate;
                    a->party = parties;
                    a->quest = true;
                    a->ready_at = back;
                    ++in_parties;
                }
            ++parties;
            back += static_cast<std::uint64_t>(rand_in(1500, 4000));
        }
    }
    // One or two more people about the plaza: copies of the man (record 3)
    // or of the women (10, 11), with the women's talk. In the crowd more of
    // them than hunters.
    // The man (3) and one of the two who chat (10) are one model in two colours, and
    // with looks by dice alone four of him stood about at once. So whoever is
    // about the plaza comes by turns, most in Pokke's warm clothes, each with its own hair.
    struct Townsman { int record, outfit; };
    static constexpr Townsman town[] = {{kRecordHunter, outfit_called("warm coat", true)}, {kRecordHunter, outfit_called("warm coat", false)}, {11, -1}, {kRecordHunter, outfit_called("mafumofu", true)}, {kRecordMan, -1}};
    int townsmen = 0;
    const int people = crowd() ? rand_in(7, 9) : rand_in(1, 2);
    for (int k = 0; k < people; ++k) {
        const int looks[] = {kRecordMan, 10, 11};
        const int look = looks[rand_in(0, 2)];
        std::vector<int> from = crowd() ? s.side_spots : kVillageSpots;
        if (crowd()) from.insert(from.end(), s.side_gather.begin(), s.side_gather.end());
        int start = random_spot(from, -1);
        if (crowd()) {
            for (int tries = 0; tries < 50 && !clear_of(kVillage.nodes[static_cast<std::size_t>(start)], 170.0f); ++tries) start = random_spot(from, start);
            taken.push_back({kVillage.nodes[static_cast<std::size_t>(start)].x, kVillage.nodes[static_cast<std::size_t>(start)].z});
        }
        const Node &n = kVillage.nodes[static_cast<std::size_t>(start)];
        const Townsman *in = crowd() && !(s.lane && k < 4) ? &town[static_cast<std::size_t>(townsmen++) % std::size(town)] : nullptr;
        const int r = append_record(m, kVillageScene, kVillageScene, in != nullptr ? in->record : s.lane && (k == 2 || k == 3) && people > 6 ? kRecordHunter : look, kTypeChat, n.x, -704.0f, n.z);
        if (r < 0) continue;
        Actor &a = add_actor(kVillageScene, r);
        a.node = start;
        if (in != nullptr) a.outfit = in->outfit;
        if (s.lane && (k == 2 || k == 3) && people > 6) {   // and two are guests of the bathhouse
            a.home = 3 + k;
            a.outfit = k == 2 ? 0 : 1;
            a.hidden = true;
            a.ready_at = g_vblank + (k == 2 ? 0u : 420u);
        }
        if (s.lane && k < 2 && people > 4) {   // two of them live on the lane's upper street
            a.home = 3 + k;
            a.hidden = true;
            a.ready_at = g_vblank + (k == 0 ? 240u : 900u);
        }
    }
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_WARDROBE"); s.lane && v != nullptr && *v == '2')
        for (int k = 0; k < static_cast<int>(std::size(kOutfits)); ++k) {
            const float at = 1880.0f + 95.0f * static_cast<float>(k % 10), off = k < 10 ? 20.0f : 160.0f;
            const LanePlace p = lane_place(at, off);
            const int r = append_record(m, kVillageScene, kVillageScene, kRecordHunter, kTypeChat, p.x, p.y, p.z);
            if (r < 0) continue;
            Actor &a = add_actor(kVillageScene, r);
            a.home = 9;
            a.outfit = k;
            a.post = p;
            a.post_look = lane_place(at, off - 200.0f);
        }
    // "=3" and "=3,20": hunters with their weapons and the hairs from that
    // number on, the men in front and the women behind them.
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_WARDROBE"); s.lane && v != nullptr && *v == '3')
        for (int k = 0; k < 20; ++k) {
            const float at = 1880.0f + 95.0f * static_cast<float>(k % 10), off = k < 10 ? 20.0f : 160.0f;
            const LanePlace p = lane_place(at, off);
            const int r = append_record(m, kVillageScene, kVillageScene, kRecordHunter, kTypeChat, p.x, p.y, p.z);
            if (r < 0) continue;
            Actor &a = add_actor(kVillageScene, r);
            a.home = 9;
            a.hunter = true;
            a.female = k >= 10;
            a.try_hair = (v[1] == ',' ? std::atoi(v + 2) : 0) + k % 10;
            a.post = p;
            a.post_look = lane_place(at, k % 2 == 0 ? off - 200.0f : off + 200.0f);
        }
    // Two more bathers, and five who came to see the place (the owner: "a
    // proper tourist area", its tourists in the hunters' pieces that look like
    // clothes).
    struct Visitor { int home, outfit; unsigned ready; };
    static constexpr Visitor visitors[] = {{7, outfit_called("helper", true) + 1, 640}, {8, outfit_called("helper", true) + 2, 900}, {10, outfit_called("t-shirt", false), 260},
                                           {11, outfit_called("maiden", true), 340}, {12, outfit_called("warm coat", false), 700}, {13, outfit_called("healer", true), 980},
                                           {14, outfit_called("mafumofu", true), 1300}, {15, outfit_called("t-shirt", true), 160}, {16, outfit_called("mafumofu", true), 520},
                                           {20, outfit_called("maiden", true), 120}, {20, outfit_called("t-shirt", false), 120}, {21, outfit_called("warm coat", true), 420}};
    for (const Visitor &v : visitors) {
        if (!s.lane || !crowd()) break;
        const LanePlace p = lane_place(4200.0f, -200.0f);
        const int r = append_record(m, kVillageScene, kVillageScene, kRecordHunter, kTypeChat, p.x, p.y, p.z);
        if (r < 0) break;
        Actor &a = add_actor(kVillageScene, r);
        a.home = v.home;
        a.outfit = v.outfit;
        a.hidden = true;
        // Who begins out in the open is there from the start, or one sees them appear.
        const bool out = v.home == 7 || (v.home >= 10 && v.home <= 15) || v.home == 20;
        a.ready_at = g_vblank + (out ? 0u : v.ready);
    }
    // Townspeople in pairs, who talk by the springs.
    for (int k = 0; s.lane && crowd() && k < 5; ++k) {
        static constexpr int looks[] = {kRecordMan, 10, 11, kRecordMan, 11};
        const LanePlace p = lane_place(4200.0f, -200.0f);
        const int r = append_record(m, kVillageScene, kVillageScene, looks[k], kTypeChat, p.x, p.y, p.z);
        if (r < 0) break;
        Actor &a = add_actor(kVillageScene, r);
        a.home = k == 0 ? 21 : k < 3 ? 22 : 23;
        a.hidden = true;
        a.ready_at = g_vblank + (k == 0 ? 420u : k < 3 ? 0u : 900u);
    }
    for (int k = 0; s.lane && crowd() && k < kLaneStalls; ++k) {   // who keep the lane's stalls
        const int looks[] = {10, kRecordMan, 11};
        const LanePlace p = lane_stall(k, -46.0f, -26.0f);
        const int r = append_record(m, kVillageScene, kVillageScene, looks[k % 3], kTypeChat, p.x, p.y, p.z);
        if (r < 0) continue;
        Actor &a = add_actor(kVillageScene, r);
        a.home = 9;
        if (k == 2) a.outfit = outfit_called("bistro", true);   // the cook
        a.post = p;
        a.post_look = lane_stall(k, 154.0f, -26.0f);
        a.seat = lane_stall(k, -55.0f, 44.0f);
        a.stall = k;
        a.post_pose = kPoseSit;
    }
    // Who sits in the great pools all day: which one, and where in it.
    static constexpr Soaker soakers[] = {{3, outfit_called("helper", true) + 2, 0.1f, -0.72f}, {4, 0, -0.42f, -0.7f}, {4, outfit_called("helper", true) + 1, 0.42f, -0.7f}, {5, 1, 0.0f, -0.74f}};
    for (const Soaker &q : soakers) if (!s.lane || !crowd() || !add_soaker(m, q)) break;
    // The basins by the stairs are the Felynes' (the owner: "could just be for
    // the cats lol"): which one, how far along it.
    struct Bathing { int cascade, tier; float aside; };
    static constexpr Bathing cats[] = {{0, 1, -40}, {0, 2, 34}, {0, 4, -18}, {1, 1, 38}, {1, 3, -34}, {1, 3, 36}};
    for (const Bathing &q : cats) {
        if (!s.lane || !crowd()) break;
        const LanePool c = lane_cascade(q.cascade, q.tier);
        const LanePlace p = lane_place(c.at + q.aside, c.off);
        if (append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, p.x, lane_cascade_floor(q.cascade, q.tier), p.z, kActionPause) < 0) break;
    }
    // More Felynes, walked by the game round three random plaza spots each.
    for (int f = 0; f < (crowd() ? 2 : 1); ++f) {
        const int felyne = append_record(m, kVillageScene, kVillageScene, kRecordFelyne, 0x100u, 10450.0f - 350.0f * static_cast<float>(f), -704.0f, 9650.0f);
        std::vector<std::array<float, 3>> cat;
        for (int k = 0, spot = -1; k < 3; ++k) {
            spot = random_spot(kVillageSpots, spot);
            const Node &n = kVillage.nodes[static_cast<std::size_t>(spot)];
            cat.push_back({n.x, -704.0f, n.z});
        }
        felyne_route(m, felyne, cat);
    }
    if (s.lane && crowd()) {   // the smith by the bridge; last, so that all the others keep their numbers
        const LanePlace p = lane_stall(kLaneSmithy, -46.0f, -26.0f);
        if (const int r = append_record(m, kVillageScene, kVillageScene, kRecordMan, kTypeChat, p.x, p.y, p.z); r >= 0) {
            Actor &a = add_actor(kVillageScene, r);
            a.home = 9;
            a.post = p;
            a.post_look = lane_stall(kLaneSmithy, 154.0f, -26.0f);
            a.seat = lane_stall(kLaneSmithy, -55.0f, 44.0f);
            a.stall = kLaneSmithy;
            a.post_pose = kPoseSit;
        }
    }
    std::fprintf(stderr, "[village] plan: %d hunters (2 in the plaza, %d in %d parties), %d more people; village has %d records%s\n", (s.lane ? 4 : crowd() ? 3 : 5) + in_parties, in_parties, parties, people,
                 scene_count(m, kVillageScene), s.lane ? "; two of the hunters and one more live on the lower lane" : "");
    apply_hall_plan(m);
    if (s.lane && crowd()) hollow_plan(m);
    // Company for them, across the water too; last, for the others' numbers.
    static constexpr Soaker more[] = {{3, 0, -0.4f, -0.72f}, {4, 1, 0.05f, 0.7f}, {5, 0, -0.42f, -0.72f}, {5, 1, 0.3f, 0.7f}};
    for (const Soaker &q : more) if (!s.lane || !crowd() || !add_soaker(m, q)) break;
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
        if (!route.empty()) add_actor(scene, record).loop = route;
    }
}

} // namespace

std::string village_people_note(const GuestMemory &m, const float at[3]) {
    if (!lobby_resident()) return {};
    static const char *const kDo[] = {"walk", "stand", "talk", "sync", "leave", "enter"};
    std::string out;
    char line[160];
    for (const std::uint32_t npc : village_people(m)) {
        const float x = loadf(m, npc + kNpcPosition), y = loadf(m, npc + kNpcPosition + 4u), z = loadf(m, npc + kNpcPosition + 8u);
        const float far = std::hypot(x - at[0], z - at[2]);
        if (far > 1500.0f) continue;
        std::string who = "the game's own";
        for (const auto &[k, a] : g_actors)
            if (a.npc == npc) who = "ours " + std::to_string(scene_of(k)) + "." + std::to_string(record_of(k)) + (a.hidden ? " hidden" : a.tasks.empty() ? " idle" : std::string(" ") + kDo[static_cast<int>(a.tasks.front().what)]);
        std::snprintf(line, sizeof line, "  person %u: %.0f, %.0f, %.0f, %.0f away, facing %X, %s\n", m.load8(npc + kNpcRecord), x, y, z, far, m.load16(npc + kNpcFacing), who.c_str());
        out += line;
    }
    return out.empty() ? out : "people within 1500:\n" + out;
}

std::vector<HallName> village_hall_names(const GuestMemory &m) {
    std::vector<HallName> out;
    for (const auto &[key, a] : g_actors) {
        if (scene_of(key) != kHallScene || !a.hunter || a.npc == 0u || a.hidden) continue;
        const GuildHunter *h = guild_hunter(a);
        const auto &seats = g_stage[kHallScene].seat_by;
        const bool sits = !a.walking && std::find(seats.begin(), seats.end(), key) != seats.end();
        out.push_back({h != nullptr ? h->name : guild_visitor_name(look_pick(key), a.female), loadf(m, a.npc + kNpcPosition), loadf(m, a.npc + kNpcPosition + 4u), loadf(m, a.npc + kNpcPosition + 8u), sits ? 130.0f : 190.0f});
    }
    return out;
}

void hook_line_kind(psprecomp::Runtime &rt);   // the talk's, below
void hook_stalls(psprecomp::Runtime &rt);
void village_overlay_loaded(GuestMemory &memory, std::uint32_t base) {
    if (base != kTaskBase || !lobby_resident()) return;
    std::fprintf(stderr, "[village] lobby_task loaded: village has %d records at 0x%08X\n",
                 scene_count(memory, kVillageScene), scene_records(memory, kVillageScene));
    free_bodies(memory, true);
    if (const std::size_t left = free_people_memory(); left > 0u)   // the heap was wiped without freeing them
        std::fprintf(stderr, "[village] people: %zu blocks of mod memory left over, freed\n", left);
    g_groups_freed = false;
    g_dressed.clear();
    if (g_runtime != nullptr) {
        hook_villager_draw(*g_runtime);
        hook_line_kind(*g_runtime);
        hook_stalls(*g_runtime);
        village_people_loaded(*g_runtime);
    }
    if (armour_enabled()) scan_armour(memory);
    g_actors.clear();
    g_groups.clear();
    g_packing.clear();
    g_notes.clear();
    reset_records();
    parse_people();
    apply_plan(memory);
    apply_adds(memory);
    apply_test(memory);
    apply_routes(memory);
    g_preload_bodies = true;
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
    for (const std::uint32_t npc : village_people(m)) {
        if (npc < 0x08800000u || npc >= 0x0A000000u) continue;
        for (const auto &e : list)
            if (m.load16(npc + 0x1E6u) == e[1] && npc_scene(m, npc) == e[0]) m.store8(npc + 0x480u, static_cast<std::uint8_t>(e[2]));
    }
}

// PSPRECOMP_MHFU_VILLAGE_WALL_DUMP=file: once the village is up, its floor
// triangles ("f flags x0 z0 y0 x1 z1 y1 x2 z2 y2") and walls ("w ...", the
// same), for checking the walks against (a debugging aid; the village's
// graph was checked with it: every link keeps 45 from the walls but the
// gate's own, which run beside the wall at the departure zone's edge).
void dump_collision(const GuestMemory &m) {
    static bool done = false;
    static const char *path = std::getenv("PSPRECOMP_MHFU_VILLAGE_WALL_DUMP");
    if (done || path == nullptr || *path == 0 || g_vblank < 4000u) return;
    const auto there = [&](std::uint32_t pointer) {
        const std::uint32_t hits = m.load32(pointer) - 8u;
        return hits >= 0x08800000u && hits < 0x0C000000u && m.load32(hits) == 0x53544948u;
    };
    if (!there(0x09D19A94u) || !there(0x09D19A90u)) return;   // not up yet
    std::FILE *fp = std::fopen(path, "w");
    if (fp == nullptr) return;
    done = true;
    for (const auto &[pointer, tag] : {std::pair{0x09D19A94u, 'f'}, std::pair{0x09D19A90u, 'w'}}) {
        const std::uint32_t hits = m.load32(pointer) - 8u;
        const std::uint32_t t0 = m.load32(hits + 0x24u), end = hits + m.load32(hits + 4u);
        for (std::uint32_t tri = t0; tri + kTriangleSize <= end; tri += kTriangleSize) {
            std::fprintf(fp, "%c %X", tag, m.load32(tri));
            for (int k = 0; k < 3; ++k) std::fprintf(fp, " %.0f %.0f %.0f", loadf(m, tri + 4u + 12u * k), loadf(m, tri + 12u + 12u * k), loadf(m, tri + 8u + 12u * k));
            std::fprintf(fp, "\n");
        }
    }
    std::fclose(fp);
    std::fprintf(stderr, "[village] collision dumped to %s\n", path);
}

void village_vblank(psprecomp::Runtime &runtime) {
    GuestMemory &memory = runtime.memory();
    ++g_vblank;
    if (lobby_resident()) {
        dump_collision(memory);
        const auto t0 = std::chrono::steady_clock::now();
        motion_sweep(runtime, g_vblank);
        run_actors(runtime);
        apply_retype(memory);
        g_cost_frame.add(t0);
    }
    if (g_vblank % 600u == 0u && g_cost_frame.n > 0) {
        std::fprintf(stderr, "[village] cost: %d vblanks, villager code avg %lld us, max %lld us; armour loads %d, max %lld us, total %lld us; out of view %.1f a vblank; nearest two %.0f, %d moved apart\n",
                     g_cost_frame.n, g_cost_frame.sum_us / g_cost_frame.n, g_cost_frame.max_us, g_cost_body.n, g_cost_body.max_us, g_cost_body.sum_us,
                     static_cast<double>(g_culled) / g_cost_frame.n, g_nearest > 1e8f ? kTouch : g_nearest, g_pushes);
        g_culled = 0;
        g_pushes = 0;
        g_nearest = 1e9f;
        g_cost_frame = Cost{};
        g_cost_body = Cost{};
    }
    static const int log_every = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_LOG");
        return v ? std::atoi(v) : 0;
    }();
    if (log_every <= 0 || g_vblank % static_cast<std::uint64_t>(log_every) != 0u || !lobby_resident()) return;
    const std::vector<std::uint32_t> everyone = village_people(memory);
    if (everyone.empty()) return;
    std::string line;
    char buf[96];
    for (const std::uint32_t npc : everyone) {
        std::snprintf(buf, sizeof buf, " %u/%u/%u:%.0f,%.0f,%.0f@%X/%X/%X", memory.load8(npc + kNpcNumber), memory.load8(npc + kNpcRecord), memory.load8(npc + 0x1E8u),
                      loadf(memory, npc + kNpcPosition), loadf(memory, npc + kNpcPosition + 4u),
                      loadf(memory, npc + kNpcPosition + 8u),
                      memory.load32(npc + kNpcStep) & 0xFFFFu, memory.load16(npc + 0x1F4u), memory.load8(npc + 0x4ECu));
        line += buf;
    }
    std::fprintf(stderr, "[village] vblank=%llu n=%zu (%zu on our list)%s\n", static_cast<unsigned long long>(g_vblank), everyone.size(), village_people_more(), line.c_str());
    // The actors: record, where, facing, and the task in hand with its point.
    line.clear();
    for (const auto &[k, a] : g_actors) {
        if (a.npc == 0u || a.hidden) continue;
        static const char *const kDo[] = {"walk", "stand", "talk", "sync", "leave", "enter"};
        const char *what = a.tasks.empty() ? "idle" : kDo[static_cast<int>(a.tasks.front().what)];
        // the facing drawn: the matrix's z row (+0x30, +0x38), as a facing value
        const int drawn = static_cast<int>(std::lround(std::atan2(loadf(memory, a.npc + 0x30u), loadf(memory, a.npc + 0x38u)) * (32768.0f / 3.14159265f))) & 0xFFFF;
        std::snprintf(buf, sizeof buf, " %d.%d:%.0f,%.0f/%X~%X/%s", scene_of(k), record_of(k), loadf(memory, a.npc + kNpcPosition),
                      loadf(memory, a.npc + kNpcPosition + 8u), memory.load16(a.npc + kNpcFacing), drawn, what);
        line += buf;
        if (!a.tasks.empty() && a.tasks.front().what == Do::Walk) {
            std::snprintf(buf, sizeof buf, ">%.0f,%.0f%s", a.tasks.front().x, a.tasks.front().z, a.tasks.size() > 1 && a.tasks[1].what == Do::Walk ? "" : "!");
            line += buf;
        }
        // the motions playing on its two channels (a hunter's body copies them)
        std::snprintf(buf, sizeof buf, "#%u.%u", memory.load16(a.npc + kNpcMotion), memory.load16(a.npc + kNpcMotion + 2u));
        line += buf;
        // How far it is from the floor, when it is: "sunk" or "above".
        const float ax = loadf(memory, a.npc + kNpcPosition), ay = loadf(memory, a.npc + kNpcPosition + 4u), az = loadf(memory, a.npc + kNpcPosition + 8u);
        float top = ay;
        if (floor_height(memory, ax, az, ay, top) && std::fabs(top - ay) > 25.0f) {
            std::snprintf(buf, sizeof buf, "/%s%.0f", ay < top ? "sunk" : "above", std::fabs(top - ay));
            line += buf;
        }
    }
    std::fprintf(stderr, "[village] actors vblank=%llu%s\n", static_cast<unsigned long long>(g_vblank), line.c_str());
}

// What our own people say (mhfu_talk.hpp). The talk's routine looks a line up,
// keeps its address at 0x09B100F0 and hands it to the message window with each
// vblank it is shown; the window goes on printing while the address stays the
// same. In between, one of our people's words take the place of the game's.
// PSPRECOMP_MHFU_VILLAGE_TALK=0 leaves the game's own (a control).
constexpr std::uint32_t kShowText = 0x0883095Cu, kTalkText = 0x09B100F0u;
constexpr std::uint32_t kTalk = 0x09B22E70u;   // points at the talk; the number of its line is the u16 at +0x3C
constexpr unsigned kLineSmithGoodbye = 3u;
constexpr unsigned kLineGoodbye = 2u;          // the store's, once its list is closed (set at 0x09A7E7FC)
constexpr std::uint32_t kLineRoom = 256u, kLines = 4u;   // by turns, so each new line has a new address
psprecomp::Runtime::RecompiledFunction g_show_text = nullptr;
std::uint32_t g_line_memory = 0u;

Talker talker(const Actor &a) {
    using Role = Talker::Role;
    Talker t;
    t.role = a.hunter ? Role::Hunter : a.home == 1 ? Role::Family : a.home >= 5 && a.home <= 8 ? Role::Bather : a.home == 9 ? Role::Keeper : a.home == kHomeKitchen ? Role::Cook : a.home == kHomeKitchen + 1 ? Role::Waiter : a.home >= 30 && a.home < kHomeKitchen ? Role::Resident : a.home >= 10 ? Role::Guest : Role::Resident;
    t.cottage = a.home == 2 ? 1 : a.lodge >= 0 ? a.lodge + 2 : 0;
    t.top = a.home == 35 || a.home == 36;
    t.hollow = !a.hunter && ((a.home >= 30 && a.home < 35) || (a.home >= 10 && a.home < 20 && a.home % 2 == 0) || a.home == 21 || a.home == 23);
    t.hunter = a.guild > 0 ? a.guild : a.member;
    t.armour = a.wears;
    t.gear = a.gear;
    t.look = a.look;
    t.wares = a.home == 9 && a.stall >= 0 ? lane_wares(a.stall) : -1;
    t.stall = t.wares >= 0 ? a.stall : -1;
    t.sells = t.wares >= 0 && stalls_sell();
    t.shelf = t.sells && a.stall == kShelfStall;
    t.soaked = a.been;
    t.lane = stage_edit_lane();
    return t;
}

// The dining room's two Felynes are walked by the game and are nobody of the
// director's: only what they said last is kept.
Actor g_kitchen[2];

// Our own person who is being talked to; its key in `at`.
Actor *talking_actor(GuestMemory &m, std::uint32_t *at) {
    const std::uint32_t npc = talk_target(m);
    if (npc == 0u) return nullptr;
    for (auto &[key, a] : g_actors) {
        if (a.npc != npc || record_of(key) < (scene_of(key) == kVillageScene ? kOwnVillage : kOwnHall)) continue;
        *at = static_cast<std::uint32_t>(key);
        return &a;
    }
    // A Felyne does not keep its record's number where the people do. These two
    // are the only ones south of the hall (the village lies at x 7000 and more).
    const float x = loadf(m, npc + kNpcPosition), z = loadf(m, npc + kNpcPosition + 8u);
    if (canteen_on() && m.load8(npc + 0x1E8u) == kFelyneClass && x > 3700.0f && x < 6200.0f && z > kCanteenFrom && z < kCanteenTo) {
        const int which = std::hypot(x - kStoveX, z - kStoveZ) < 80.0f ? 0 : 1;
        Actor &a = g_kitchen[which];
        a.npc = npc;
        a.home = kHomeKitchen + which;
        *at = static_cast<std::uint32_t>(kHomeKitchen + which);
        return &a;
    }
    return nullptr;
}

// The other word of a line's entry (talk, line): 2 = "Next", 1 = a yes or no
// follows, 0 = the talk ends here. The game's stories run to eight pages and
// more; ours say two things (where the game has a next page) and stop.
constexpr std::uint32_t kLineKind = 0x09A9F580u;

// Runs the game's function to its end, for a hook that works on what it leaves:
// called plainly, it can come back at a call into another piece of code, half
// done (the runtime then goes on with that call). False: this is that run's own
// call, and the function has been started; the hook does nothing more.
bool run_whole(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t at, psprecomp::Runtime::RecompiledFunction original) {
    static std::uint32_t running = 0u;
    if (running == at) {
        original(rt, ctx);
        return false;
    }
    vcs::GuestCallNow call;
    call.function = at;
    for (int i = 0; i < 8; ++i) call.args[i] = ctx.gpr[4 + i];
    struct Back {
        std::uint32_t was;
        psprecomp::AllegrexContext *base;
        ~Back() { running = was; vcs::set_host_call_base(base); }
    } back{running, vcs::host_call_base()};
    running = at;
    vcs::set_host_call_base(&ctx);
    const vcs::GuestCallResult result = vcs::call_guest_now(rt, call);
    ctx.gpr[2] = result.v0;
    ctx.gpr[3] = result.v1;
    ctx.pc = ctx.gpr[31];
    return true;
}
psprecomp::Runtime::RecompiledFunction g_line_kind = nullptr;
void line_kind_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    static std::uint32_t first = 0u, whom = 0u;
    static std::uint64_t asked = 0u;
    GuestMemory &m = rt.memory();
    const std::uint32_t line = ctx.gpr[5] & 0xFFFFu;
    if (!run_whole(rt, ctx, kLineKind, g_line_kind)) return;
    std::uint32_t key = 0u;
    const Actor *a = talking_actor(m, &key);
    if (a == nullptr) return;
    if (a->npc != whom || g_vblank > asked + 10u) { whom = a->npc; first = line; }
    asked = g_vblank;
    const Talker t = talker(*a);
    const bool more = !t.sells && ctx.gpr[2] == 2u && line == first && talk_lines(t, guild_live(), world_words()).size() > 1u;   // a seller: a word, and the list
    ctx.gpr[2] = more ? 2u : 0u;
}

bool talk_enabled() {
    const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_TALK");
    return plan_enabled() && (v == nullptr || *v != '0');
}

// After every lobby_task load, like the villager draw above.
void hook_line_kind(psprecomp::Runtime &rt) {
    const psprecomp::Runtime::RecompiledFunction now = rt.function_at(kLineKind);
    if (g_show_text == nullptr || now == nullptr || now == &line_kind_hook) return;
    g_line_kind = now;
    rt.register_function(kLineKind, &line_kind_hook, "mhfu_line_kind_hook");
    rt.set_guest_hook(kLineKind, true);
}

// The store's list. Its object holds the villager talked to (+4) and, after the
// routine at 0x09A7FD50, the list it sells from (+0x14): u16 item numbers up to
// 0xFFFF, which list by the player's progress; prices are the items' own. The
// trader's five lists go by the day (the byte at +0x44BD of the game's data).
constexpr std::uint32_t kStoreList = 0x09A7FD50u, kStoreStory = 0x09A98F20u, kSmithStory = 0x09A99D28u, kTraderLists = 0x09B070D0u;
constexpr unsigned kTypeTrader = 4u;
constexpr std::size_t kStockRoom = 128u;   // items; the store's longest list has 86
psprecomp::Runtime::RecompiledFunction g_store_list = nullptr, g_store_story = nullptr, g_smith_story = nullptr;
std::uint32_t g_smith_greets = 0u;   // the smith whose talk has just been opened
std::uint32_t g_stock_memory = 0u;

const Actor *stall_keeper(std::uint32_t npc) {
    for (const auto &[key, a] : g_actors)
        if (npc != 0u && a.npc == npc && scene_of(key) == kVillageScene && a.home == 9 && a.stall >= 0) return &a;
    return nullptr;
}

void read_stock(const GuestMemory &m, std::uint32_t at, std::vector<std::uint16_t> &out) {
    if (at < 0x08800000u || at >= 0x0A000000u) return;
    for (std::size_t i = 0; i < kStockRoom; ++i) {
        const std::uint16_t item = m.load16(at + static_cast<std::uint32_t>(i) * 2u);
        if (item == 0xFFFFu) return;
        out.push_back(item);
    }
}

void store_list_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t shop = ctx.gpr[4];
    if (!run_whole(rt, ctx, kStoreList, g_store_list)) return;
    const Actor *a = stall_keeper(m.load32(shop + 4u));
    std::vector<std::uint16_t> goods;   // the hunters'
    shelf_opens(rt, shop, a == nullptr ? -1 : a->stall, goods);
    if (a == nullptr) return;
    std::vector<std::uint16_t> offer, half;   // half: at half price today, with the trader (0x09A7FDD8)
    read_stock(m, m.load32(shop + 0x14u), offer);
    const std::vector<std::uint32_t> people = village_people(m);
    if (std::any_of(people.begin(), people.end(), [&](std::uint32_t npc) { return m.load8(npc + kNpcNumber) == kTypeTrader; })) {
        const std::uint32_t day = m.load8(m.load32(0x089CC558u) + 0x44BDu);
        std::vector<std::uint16_t> hers;
        read_stock(m, m.load32(kTraderLists + 4u * (day < 5u ? day : 1u)), hers);
        offer.insert(offer.end(), hers.begin(), hers.end());
        if (day == 3u || day == 4u) half = hers;
    }
    const int wares = lane_wares(a->stall);
    std::vector<std::uint16_t> stock = stall_stock(wares, offer);
    stock.insert(stock.begin(), goods.begin(), goods.end());
    if (stock.empty() || stock.size() >= kStockRoom) return;   // the store's own list, then
    if (g_stock_memory == 0u) g_stock_memory = vcs::mod::mod_alloc(rt, static_cast<std::uint32_t>(kStockRoom) * 2u);
    if (g_stock_memory == 0u) return;
    std::string items;
    for (std::size_t i = 0; i <= stock.size(); ++i) {
        m.store16(g_stock_memory + static_cast<std::uint32_t>(i) * 2u, i < stock.size() ? stock[i] : 0xFFFFu);
        if (i < stock.size()) items += " " + std::to_string(stock[i]);
    }
    m.store32(shop + 0x14u, g_stock_memory);
    shelf_shown(m, g_stock_memory, a->stall, stock, half);
    std::fprintf(stderr, "[village] vblank=%llu stall %d (wares %d) sells %zu of %zu:%s\n", static_cast<unsigned long long>(g_vblank), a->stall, wares, stock.size(), offer.size(), items.c_str());
}

// What the shopkeeper has to tell (talk, villager, only looking): it marks each
// piece of news as told in the player's save. At a stall it only looks, so she
// still tells it herself; and no keeper wears her "!" for it.
void only_look(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t at, psprecomp::Runtime::RecompiledFunction story) {
    const std::uint32_t npc = ctx.gpr[5];
    const Actor *ours = stall_keeper(npc);
    if (ours != nullptr && ours->stall == kLaneSmithy && ctx.gpr[6] == 0u) g_smith_greets = npc;
    if (ours != nullptr) ctx.gpr[6] = 1u;
    if (ours == nullptr) { story(rt, ctx); return; }
    if (run_whole(rt, ctx, at, story)) rt.memory().store8(npc + 0x484u, 0u);
}
void store_story_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { only_look(rt, ctx, kStoreStory, g_store_story); }
// The village smith's, the same way: his first meeting is bit 0x51.
void smith_story_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { only_look(rt, ctx, kSmithStory, g_smith_story); }

// Whom the player would talk to: lobby_task goes through the people and asks
// this one for each (the talk, the player's hunter, the person, the best so
// far; f12: how near), and takes who is most in front, then who is nearest. A
// passer-by between the player and a counter was asked instead of the keeper.
// While the player stands before a stall and faces its keeper, the keeper is
// asked and nobody else of ours, walking or a customer beside the player (who
// can be asked from a little further off, or from the side). PSPRECOMP_MHFU_VILLAGE_COUNTER=0: as it was.
constexpr std::uint32_t kAskable = 0x09A79EF0u;
psprecomp::Runtime::RecompiledFunction g_askable = nullptr;
bool before_keeper(const GuestMemory &m, std::uint32_t hunter) {
    static std::uint64_t at = ~0ull;
    static bool is = false;
    if (at == g_vblank) return is;
    at = g_vblank;
    is = false;
    const float x = loadf(m, hunter + 0x200u), z = loadf(m, hunter + 0x208u);
    for (const auto &[key, a] : g_actors) {
        if (a.npc == 0u || a.hidden || a.home != 9 || a.stall < 0 || scene_of(key) != kVillageScene) continue;
        const LanePlace front = lane_stall(a.stall, 100.0f);
        const float dx = loadf(m, a.npc + kNpcPosition) - x, dz = loadf(m, a.npc + kNpcPosition + 8u) - z;
        if (std::hypot(x - front.x, z - front.z) > 150.0f || std::hypot(dx, dz) >= 400.0f) continue;
        const int off = static_cast<std::int16_t>(static_cast<int>(std::lround(std::atan2(-dz, dx) * 10430.378f)) + 0x4000 - static_cast<int>(m.load32(hunter + 0x1F4u)));
        if (std::abs(off) < 0x2AAB) is = true;   // the game's own: 60 degrees to each side
    }
    return is;
}
void askable_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t npc = ctx.gpr[6];
    if (before_keeper(m, ctx.gpr[5]))
        for (const auto &[key, a] : g_actors) {
            if (a.npc != npc || a.home == 9 || scene_of(key) != kVillageScene || record_of(key) < kOwnVillage) continue;
            m.store32(npc + 0x2F4u, 0u);   // what it leaves for someone out of reach
            m.store8(npc + 0x2FEu, 0u);
            m.store16(npc + 0x2FCu, 0xFFFFu);
            ctx.gpr[2] = 0u;
            ctx.pc = ctx.gpr[31];
            return;
        }
    g_askable(rt, ctx);
}

// After every lobby_task load, like the line's above.
void hook_stalls(psprecomp::Runtime &rt) {
    if (!plan_enabled() || !stalls_sell()) return;
    const auto put = [&](std::uint32_t at, psprecomp::Runtime::RecompiledFunction ours, psprecomp::Runtime::RecompiledFunction &was, const char *name) {
        const psprecomp::Runtime::RecompiledFunction now = rt.function_at(at);
        if (now == nullptr || now == ours) return;
        was = now;
        rt.register_function(at, ours, name);
        rt.set_guest_hook(at, true);
    };
    put(kStoreList, &store_list_hook, g_store_list, "mhfu_store_list_hook");
    put(kStoreStory, &store_story_hook, g_store_story, "mhfu_store_story_hook");
    put(kSmithStory, &smith_story_hook, g_smith_story, "mhfu_smith_story_hook");
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_COUNTER"); v == nullptr || *v != '0') put(kAskable, &askable_hook, g_askable, "mhfu_askable_hook");
    shelf_overlay_loaded(rt);
}

void show_text_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    static std::uint32_t from = 0u, with = 0u, whom = 0u, turn = 0u;
    static std::uint64_t shown = 0u;
    const std::uint32_t text = ctx.gpr[5];
    if (text != 0u && m.load32(kTalkOpen) != 0u && m.load32(kTalkText) == text) {
        const std::uint32_t npc = talk_target(m);
        if (npc != whom || text != from || g_vblank > shown + 10u) {
            whom = npc;
            from = text;
            with = 0u;
            std::uint32_t key = 0u;
            Actor *own = talking_actor(m, &key);
            while (own != nullptr) {
                Actor &a = *own;
                const Talker t = talker(a);
                // At the forge the game has much to say itself: only the greeting and the goodbye are ours.
                const bool forge = t.sells && a.stall == kLaneSmithy;
                const unsigned line = m.load16(m.load32(kTalk) + 0x3Cu);
                if (forge && std::exchange(g_smith_greets, 0u) != npc && line != kLineSmithGoodbye) {
                    std::fprintf(stderr, "[village] vblank=%llu the smith's own line %u\n", static_cast<unsigned long long>(g_vblank), line);
                    break;
                }
                const std::vector<std::string> lines = talk_lines(t, guild_live(), world_words());
                if (lines.empty()) break;
                // The next after what it said last; the first if that is no longer true.
                const auto last = std::find(lines.begin(), lines.end(), a.told);
                const bool leaving = t.sells && line == (forge ? kLineSmithGoodbye : kLineGoodbye);
                if (!leaving) a.told = last == lines.end() || last + 1 == lines.end() ? lines.front() : *(last + 1);
                const std::string words = leaving ? talk_goodbye(t, guild_live(), t.sells && !forge ? shelf_closes() : MarketTrade::None) : a.told;
                if (g_line_memory == 0u) g_line_memory = vcs::mod::mod_alloc(rt, kLineRoom * kLines);
                if (g_line_memory == 0u) break;
                with = g_line_memory + kLineRoom * (++turn % kLines);
                const std::string rows = talk_rows(words).substr(0, kLineRoom - 1u);
                for (std::uint32_t i = 0; i <= rows.size(); ++i) m.store8(with + i, i < rows.size() ? static_cast<std::uint8_t>(rows[i]) : 0u);
                std::fprintf(stderr, "[village] vblank=%llu record %d says: %s\n", static_cast<unsigned long long>(g_vblank), record_of(key), words.c_str());
                break;
            }
        }
        shown = g_vblank;
        if (with != 0u) ctx.gpr[5] = with;
    }
    g_show_text(rt, ctx);
}

void install_talk_hook(psprecomp::Runtime &rt) {
    if (!talk_enabled() || g_show_text != nullptr) return;
    g_show_text = rt.function_at(kShowText);
    if (g_show_text == nullptr) { std::fprintf(stderr, "[village] no talk: the message window is not where it was\n"); return; }
    rt.register_function(kShowText, &show_text_hook, "mhfu_show_text_hook");
    rt.set_guest_hook(kShowText, true);
    vcs::lua_console_on_reset([] { g_line_memory = 0u; g_stock_memory = 0u; shelf_memory_gone(); });   // a console reset frees mod memory
}

void install_village_hooks(psprecomp::Runtime &rt) {
    install_talk_hook(rt);
    if (!plan_enabled() || !armour_enabled() || g_runtime != nullptr) return;
    if (!install_body_hooks(rt)) return;
    people_from_mod_memory(&people_in_mod_memory);
    before_objects_are_freed([](GuestMemory &m) {
        for (const Body &b : g_bodies) unlink_body(m, b.obj);
        village_people_forget();
        g_groups_freed = true;
    });
    g_runtime = &rt;
    // A console reset frees mod memory, and the bodies in it.
    vcs::lua_console_on_reset([] {
        if (g_runtime != nullptr) free_bodies(g_runtime->memory(), false);
        for (auto &[k, a] : g_actors) a.body = -1;
    });
}

bool run_game_whole(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t at, psprecomp::Runtime::RecompiledFunction original) { return run_whole(rt, ctx, at, original); }

} // namespace mhfu
