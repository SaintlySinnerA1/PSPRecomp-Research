// Living World mode, milestone 01: regions on one map, travel from camp.
// See mhfu_world.hpp and LEARNINGS (2026-12-19, "Living World").
//
// The map's scenery is shared; a region is its own record of what lives
// there. The region the hunter is in runs in the game itself (the live
// monster objects carry its state); on travel the departing region's state is
// read back out of the game and the arriving region's is written in:
//   - large monsters: one individual each (id, kind, HP, area, position),
//     bound to the game's monster object of that kind while the region is
//     current;
//   - small monsters: slain counts per kind (from the quest's own tally);
//   - the areas the hunter has been in.
// The Snowy Mountains have four regions; each other hunting map is one (2027-01-01),
// with no travel. There a monster's wounds are put back, its place is the quest's own.
// A quest whose monster is dead there brings a new one, and the herds are only
// kept small on a trip without a quest: with one region, a quest could not be done otherwise.
// The regions are kept on disk between quests in their own file
// (SAVEDATA/LivingWorld, beside the game's saves; never the
// character save). At a quest's start a region's surviving large monster is
// matched to the game's monster of that kind and its wounds are put back.
// What changes in a region while the hunter is elsewhere is in mhfu_ecology.cpp
// (milestone 03), run here on the quest clock.
// The village's hunters and their quests (milestone 04) are in mhfu_guild.cpp;
// they hunt the animals kept here (milestone 12).

#include "mhfu_world.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_ecology.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_roam.hpp"
#include "mod_render.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

// Game layout (the same values as mhfu_adapter.cpp; LEARNINGS 2026-12-10).
constexpr std::uint32_t kMonsterHp = 0x2E4u;        // int16
constexpr std::uint32_t kMonsterPosition = 0x40u;   // x, y, z floats in the monster's area
constexpr std::uint32_t kMonsterKind = 0x1E8u;      // byte
constexpr std::uint32_t kMonsterArea = 0x29Au;      // halfword: stage numbering
constexpr std::uint32_t kHunterPosition = 0x80u;    // x, y, z floats
constexpr std::uint32_t kSlainCounts = 0x09A0619Cu; // u16 per kind, this quest
constexpr std::size_t kKinds = 90u;                 // of them
constexpr std::uint32_t kCaughtCounts = 0x09A06250u; // the same for captures, right behind
constexpr std::uint32_t kMonsterAction = 0x324u;    // u16: group and move
constexpr std::uint16_t kActionCaught = 0x0414u;    // falls asleep, caught (a Giadrome's)
constexpr std::uint32_t kQuestTimerObject = 0x08A62D9Cu;  // -> +0x10: frames left at 30/s
constexpr std::uint32_t kQuestTimer = 0x10u;

// Herds (a count by area) and the large monsters that are somebody (kind numbers: MHFU by
// Pokee's table, and seen in quests here). In neither: Felynes, what is in the list and no
// animal (29 is a breakable ice block), and the elder dragons and others of which there
// is one: the game keeps their wounds from quest to quest itself.
constexpr std::array<int, 21> kSmallKinds{3, 4, 5, 12, 13, 16, 19, 24, 25, 30, 34, 35, 57, 61, 62, 63, 66, 69, 70, 73, 29};
constexpr std::array<int, 42> kLargeKinds{1, 6, 8, 11, 14, 15, 17, 20, 21, 22, 26, 27, 28, 31, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49,
                                          51, 52, 53, 67, 68, 75, 77, 78, 81, 82, 83, 84, 85, 86, 87};
constexpr int kLargeMinHp = 100;  // the training Giadrome has 240
// A monster whose area byte holds an area no hunter can be in is out of the
// field: not drawn, not hit, not found (runs hide2A/hide3A against controls,
// LEARNINGS 2026-12-19 "Living World, milestone 02"). Written every vblank.
constexpr int kIceBlock = 29;           // in the monster list, not an animal
constexpr std::uint64_t kCensusVblanks = 150;  // counting a newly seen area's animals

int g_map = 0;   // the one the hunter is on, or was last (hunt_maps())
bool on_map(int area) { return map_of(area) == g_map; }
bool camp_area(int area) { const int map = map_of(area); return map >= 0 && map_by_day(area) == hunt_maps()[static_cast<std::size_t>(map)].camp; }
bool night_area(int area) { return map_by_day(area) != area; }
// (255 is a place in the Great Forest, so there it is the Snowy Mountains' camp.)
std::uint16_t out_of_field() { return g_map == 6 ? 98u : 255u; }

// PSPRECOMP_MHFU_WORLD_MAPS=0 (a control): the Snowy Mountains only, as until 2027.
bool has_regions(int map) {
    static const bool all = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_MAPS"); return v == nullptr || *v != '0'; }();
    return map == 0 || (all && map > 0);
}

const char *kind_name(int kind) {
    static const std::map<int, const char *> names = {
        {1, "Rathian"}, {3, "Kelbi"}, {4, "Mosswine"}, {5, "Bullfango"}, {6, "Yian Kut-Ku"}, {8, "Cephadrome"}, {11, "Rathalos"}, {12, "Aptonoth"},
        {13, "Genprey"}, {14, "Diablos"}, {15, "Khezu"}, {16, "Velociprey"}, {17, "Gravios"}, {19, "Vespoid"}, {20, "Gypceros"}, {21, "Plesioth"},
        {22, "Basarios"}, {24, "Hornetaur"}, {25, "Apceros"}, {26, "Monoblos"}, {27, "Velocidrome"}, {28, "Gendrome"}, {30, "Ioprey"}, {31, "Iodrome"},
        {34, "Cephalos"}, {35, "Giaprey"}, {37, "Pink Rathian"}, {38, "Blue Yian Kut-Ku"}, {39, "Purple Gypceros"}, {40, "One-Eared Yian Garuga"},
        {41, "Silver Rathalos"}, {42, "Gold Rathian"}, {43, "Black Diablos"}, {44, "White Monoblos"}, {45, "Red Khezu"}, {46, "Green Plesioth"},
        {47, "Black Gravios"}, {48, "Daimyo Hermitaur"}, {49, "Azure Rathalos"}, {51, "Blangonga"}, {52, "Congalala"}, {53, "Rajang"}, {57, "Shakalaka"},
        {61, "Blango"}, {62, "Conga"}, {63, "Remobra"}, {66, "Hermitaur"}, {67, "Shogun Ceanataur"}, {68, "Bulldrome"}, {69, "Anteka"}, {70, "Popo"},
        {73, "Ceanataur"}, {75, "Tigrex"}, {77, "Giadrome"}, {78, "Yian Garuga"}, {81, "Nargacuga"}, {82, "Hypnocatrice"}, {83, "Lavasioth"},
        {84, "Copper Blangonga"}, {85, "Emerald Congalala"}, {86, "Plum Daimyo Hermitaur"}, {87, "Terra Shogun Ceanataur"}};
    const auto it = names.find(kind);
    return it != names.end() ? it->second : nullptr;
}

struct SpawnPoint {  // where the quest first put a large monster of a kind, and with what health
    int hp{0};
    int area{-1};
    float pos[3]{};
};

enum class Phase { Idle, Menu, FadeOut, FadeIn };

struct World {
    std::vector<Region> regions;
    std::string save_note;  // what happened to the world save at the start
    int current{0};
    int next_id{1};
    std::map<std::uint32_t, int> bound;  // monster object -> individual id (current region)
    std::map<std::uint32_t, int> kept_out;  // large monster object -> kind: this region's one is dead
    std::set<std::uint32_t> held_small;     // small monsters this module put out of the field
    // The census of the area the hunter is in.
    int census_area{-1};
    std::uint64_t census_start{0};
    std::map<int, int> census_max, census_kills;  // kind -> during the count
    std::map<int, int> last_held;                 // kind -> held, for the journal
    std::map<int, SpawnPoint> spawns;     // kind -> first sighting this quest
    std::array<std::uint16_t, kKinds> slain_seen{};
    std::vector<std::uint32_t> captured;         // as the frame has them
    Ecology eco;
    std::uint32_t clock_seen{0u};  // the quest clock at the last look (frames left)
    int frames{0};                 // of it, not yet a whole second
    struct Still { float x{0.0f}, z{0.0f}; int area{-1}, vblanks{0}; };
    std::map<std::uint32_t, Still> still;  // large monster object -> how long it has stood there
    std::deque<std::string> journal;
    bool have_arrival{false};
    std::set<int> met;   // animals a party is at before the player, since he came to this region
    float arrival[3]{};
    // On screen.
    Phase phase{Phase::Idle};
    int phase_timer{0};
    int menu_row{0};
    int travel_to{-1};
    int banner_timer{0};
    bool inspector{false};
    std::array<bool, 256> was_down{};
};

World &world() {
    static World w;
    return w;
}

float load_float(GuestMemory &m, std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); }
void store_float(GuestMemory &m, std::uint32_t a, float v) { m.aot_store32(a, std::bit_cast<std::uint32_t>(v)); }

std::uint32_t quest_frames_left(GuestMemory &m) {
    const std::uint32_t t = m.aot_load32(kQuestTimerObject);
    return t >= 0x08800000u && t < 0x0A000000u ? m.aot_load32(t + kQuestTimer) : 0u;
}

std::string clock(GuestMemory &m) {
    const std::uint32_t s = quest_frames_left(m) / 30u;
    char text[16];
    std::snprintf(text, sizeof text, "%u:%02u", s / 60u, s % 60u);
    return text;
}

std::string label(const Individual &i) {
    char text[48];
    const char *name = kind_name(i.kind);
    if (name != nullptr) std::snprintf(text, sizeof text, "%s #%d", name, i.id);
    else std::snprintf(text, sizeof text, "kind %d #%d", i.kind, i.id);
    return text;
}

void note(GuestMemory &m, const std::string &text) {
    World &w = world();
    const std::string line = "[" + clock(m) + " left] " + text;
    std::fprintf(stderr, "[world] %s\n", line.c_str());
    w.journal.push_back(line);
    while (w.journal.size() > 40u) w.journal.pop_front();
}

bool small_kind(int kind) { return std::find(kSmallKinds.begin(), kSmallKinds.end(), kind) != kSmallKinds.end(); }
bool large_kind(int kind) { return std::find(kLargeKinds.begin(), kLargeKinds.end(), kind) != kLargeKinds.end(); }
// The regions of a map lie together: where they begin, and how many.
int first_region(const World &w, int map) {
    for (std::size_t k = 0; k < w.regions.size(); ++k) if (w.regions[k].map == map) return static_cast<int>(k);
    return 0;
}
int region_count(const World &w, int map) {
    return static_cast<int>(std::count_if(w.regions.begin(), w.regions.end(), [map](const Region &r) { return r.map == map; }));
}

Individual *find_individual(Region &r, int id) {
    for (Individual &i : r.roster)
        if (i.id == id) return &i;
    return nullptr;
}

bool has_dead(const Region &r, int kind) {
    for (const Individual &i : r.roster)
        if (i.kind == kind && !i.alive) return true;
    return false;
}

void read_object(GuestMemory &m, std::uint32_t object, Individual &i) {
    i.hp = static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp));
    i.area = m.aot_load16(object + kMonsterArea);
    for (int k = 0; k < 3; ++k) i.pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
}

void write_object(GuestMemory &m, std::uint32_t object, const Individual &i) {
    m.aot_store16(object + kMonsterHp, static_cast<std::uint16_t>(static_cast<std::int16_t>(i.hp)));
    m.aot_store16(object + kMonsterArea, static_cast<std::uint16_t>(i.area));
    for (int k = 0; k < 3; ++k) store_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k), i.pos[k]);
}

// ---- The world save ------------------------------------------------------
// A text, one record a line, versioned by its first line: the monsters' part of
// the character's world (mhfu_slots.hpp). Read when a character is loaded and
// written when the game saves; in between it is only here. Milestone 03 added lines (time, spot) and numbers at the
// ends of others, which an older build skips and an older save lacks.
constexpr int kSaveVersion = 1;
constexpr const char *kSaveMagic = "mhfu-living-world";

bool g_in_world = false;   // an expedition is on
int g_camp_frames = 0;

std::string save_text() {
    World &w = world();
    std::ostringstream out;
    out << kSaveMagic << ' ' << kSaveVersion << '\n';
    out << "next_id " << w.next_id << '\n';
    out << "time " << w.eco.time << ' ' << w.eco.dice << '\n';
    // (the other maps' under a name of their own: a build that knows one map only would send its monsters there)
    for (const Spot &s : w.eco.spots)
        out << (map_of(s.area) == 0 ? "spot " : "spot_on ") << s.kind << ' ' << s.area << ' ' << s.pos[0] << ' ' << s.pos[1] << ' ' << s.pos[2] << '\n';
    for (const Region &r : w.regions) {
        // The game saves on the quest's last pages, when the hunter is still out for us: this region is left now.
        const bool here = g_in_world && &r == &w.regions[static_cast<std::size_t>(w.current)];
        out << "region " << r.key << ' ' << r.visits << ' ' << (here ? w.eco.time : r.left_at) << '\n';
        for (const Individual &i : r.roster)
            out << "monster " << i.id << ' ' << i.kind << ' ' << i.hp << ' ' << i.max_hp << ' ' << i.area << ' '
                << i.pos[0] << ' ' << i.pos[1] << ' ' << i.pos[2] << ' ' << (i.alive ? 1 : 0) << ' ' << i.died << ' ' << i.next_move << ' ' << i.fed << ' ' << i.came << ' ' << (i.shared ? 1 : 0) << ' ' << i.hunted << ' ' << i.came_play << '\n';
        for (const auto &[kind, count] : r.slain) out << "slain " << kind << ' ' << count << '\n';
        for (const auto &[key, herd] : r.population)
            out << "pop " << key.first << ' ' << key.second << ' ' << herd.count << ' ' << herd.most << ' ' << herd.since << '\n';
        out << "areas";
        for (const int a : r.areas) out << ' ' << a;
        out << '\n';
    }
    for (const std::string &line : w.journal) out << "journal " << line << '\n';
    return out.str();
}

// The save's text into the fresh regions; false if it is not ours or of a version
// this build does not read.
bool read_world(const std::string &text, int &monsters) {
    World &w = world();
    std::istringstream file(text);
    std::string magic;
    int version = 0;
    file >> magic >> version;
    if (magic != kSaveMagic || version != kSaveVersion) return false;
    std::string line;
    std::getline(file, line);
    Region *region = nullptr;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream in(line);
        std::string tag;
        in >> tag;
        if (tag == "next_id") {
            in >> w.next_id;
        } else if (tag == "time") {
            long long time = 0;
            std::uint32_t dice = 0u;
            if (in >> time >> dice) {
                w.eco.time = time;
                w.eco.dice = dice;
            }
        } else if (tag == "spot" || tag == "spot_on") {
            Spot s;
            if (in >> s.kind >> s.area >> s.pos[0] >> s.pos[1] >> s.pos[2] && large_kind(s.kind)) w.eco.spots.push_back(s);
        } else if (tag == "region") {
            std::string key;
            int visits = 0;
            in >> key >> visits;
            region = nullptr;
            for (Region &r : w.regions)
                if (key == r.key) region = &r;
            if (region != nullptr) region->visits = visits;
            if (long long left = -1; region != nullptr && in >> left) region->left_at = left;
        } else if (tag == "monster" && region != nullptr) {
            Individual i;
            int alive = 1;
            in >> i.id >> i.kind >> i.hp >> i.max_hp >> i.area >> i.pos[0] >> i.pos[1] >> i.pos[2] >> alive;
            if (!in) continue;
            i.alive = alive != 0;
            if (long long died = -1, move = -1, fed = -1; in >> died >> move >> fed) {
                i.died = died;
                i.next_move = move;
                i.fed = fed;
                if (long long came = -1; in >> came) i.came = came;
                if (int shared = 0; in >> shared) i.shared = shared != 0;
                if (long long hunted = -1; in >> hunted) i.hunted = hunted;
                if (long long came = -1; in >> came) i.came_play = came;
            }
            w.next_id = std::max(w.next_id, i.id + 1);
            if (!large_kind(i.kind)) continue;   // until 2027 a Felyne or an elder dragon could be in here
            region->roster.push_back(i);
            ++monsters;
        } else if (tag == "slain" && region != nullptr) {
            int kind = 0, count = 0;
            in >> kind >> count;
            region->slain[kind] = count;
        } else if (tag == "pop" && region != nullptr) {
            int area = 0, kind = 0, count = 0;
            in >> area >> kind >> count;
            if (!in) continue;
            Herd herd{count, count, w.eco.time};  // an older save: the game's own number is seen on the next visit
            if (int most = 0; in >> most) herd.most = std::max(count, most);
            if (long long since = 0; in >> since) herd.since = since;
            region->population[{area, kind}] = herd;
        } else if (tag == "areas" && region != nullptr) {
            int a = 0;
            while (in >> a) region->areas.insert(a);
        } else if (tag == "journal") {
            w.journal.push_back(line.size() > 8u ? line.substr(8) : std::string());
        }
    }
    while (w.journal.size() > 40u) w.journal.pop_front();
    return true;
}
// Four regions on the Snowy Mountains map (milestone 01: two, then four), one on each of the others.
void name_regions(World &w) {
    w.regions.clear();
    const auto add = [&w](const char *key, const char *name, int map) {
        Region r;
        r.key = key;
        r.name = name;
        r.map = map;
        w.regions.push_back(std::move(r));
    };
    add("north", "Snowy Mountains North", 0);
    add("south", "Snowy Mountains South", 0);
    add("east", "Snowy Mountains East", 0);
    add("west", "Snowy Mountains West", 0);
    constexpr const char *keys[] = {"", "desert", "jungle", "swamp", "volcano", "forest", "greatforest"};
    for (int map = 1; map < static_cast<int>(hunt_maps().size()); ++map) add(keys[map], hunt_maps()[static_cast<std::size_t>(map)].name, map);
}

void reset(GuestMemory &m) {
    World &w = world();
    const bool inspector = w.inspector;
    World before = std::move(w);
    w = World{};
    w.inspector = inspector;
    // What lives in the regions goes on; the rest is this quest's.
    if (before.regions.empty()) name_regions(w);
    else w.regions = std::move(before.regions);
    w.eco = std::move(before.eco);
    w.next_id = before.next_id;
    w.journal = std::move(before.journal);
    w.save_note = before.save_note;
    w.current = first_region(w, g_map);   // the expedition starts in the map's first region
    ++w.regions[static_cast<std::size_t>(w.current)].visits;
    for (std::size_t k = 0; k < w.slain_seen.size(); ++k)
        w.slain_seen[k] = m.aot_load16(kSlainCounts + static_cast<std::uint32_t>(k) * 2u);
    w.banner_timer = region_count(w, g_map) > 1 ? 300 : 0;
    note(m, std::string("expedition starts in ") + w.regions[static_cast<std::size_t>(w.current)].name);
}

// The live large monsters: bind new ones to the current region's roster
// (adopting them on first sight), and keep each bound individual's record up
// to date from the game.
void track(GuestMemory &m, const std::vector<std::uint32_t> &monsters, int hunter_area) {
    World &w = world();
    const auto caught = [&](std::uint32_t o) { return std::find(w.captured.begin(), w.captured.end(), o) != w.captured.end(); };
    Region &here = w.regions[static_cast<std::size_t>(w.current)];
    for (auto it = w.bound.begin(); it != w.bound.end();) {
        if (std::find(monsters.begin(), monsters.end(), it->first) == monsters.end()) {
            // Left the game's list with HP to spare (the quest ending): still
            // alive in the region's record. A kill is seen before this, as
            // HP 0, and so is a capture.
            if (Individual *i = find_individual(here, it->second); i != nullptr && i->alive)
                note(m, label(*i) + " left the game's monster list (HP " + std::to_string(i->hp) + ")");
            it = w.bound.erase(it);
        } else {
            ++it;
        }
    }
    const auto listed = [&](std::uint32_t o) { return std::find(monsters.begin(), monsters.end(), o) != monsters.end(); };
    for (auto it = w.kept_out.begin(); it != w.kept_out.end();) it = listed(it->first) ? std::next(it) : w.kept_out.erase(it);
    for (auto it = w.held_small.begin(); it != w.held_small.end();) it = listed(*it) ? std::next(it) : w.held_small.erase(it);
    for (const std::uint32_t object : monsters) {
        const int kind = m.aot_load8(object + kMonsterKind);
        if (!large_kind(kind)) continue;
        if (w.kept_out.count(object)) {
            // Out of the field, unless another of its kind has moved into the
            // region meanwhile (somewhere the hunter is not looking).
            Individual *newcomer = nullptr;
            for (Individual &i : here.roster)   // (not the living one of a pair, which the game has already)
                if (i.kind == kind && i.alive && std::none_of(w.bound.begin(), w.bound.end(), [&](const auto &b) { return b.second == i.id; })) newcomer = &i;
            const auto spawn = w.spawns.find(kind);
            const int hp = static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp));
            if (newcomer != nullptr && hp > 0 && spawn != w.spawns.end()) {
                newcomer->hp = newcomer->max_hp = hp;
                if (g_map != 0 || newcomer->area < 0 || night_area(newcomer->area) != night_area(spawn->second.area)) {
                    newcomer->area = spawn->second.area;
                    std::copy(std::begin(spawn->second.pos), std::end(spawn->second.pos), newcomer->pos);
                }
                if (newcomer->area != hunter_area) {
                    write_object(m, object, *newcomer);
                    w.bound[object] = newcomer->id;
                    newcomer->hunted = -1;
                    newcomer->shared = false;
                    w.kept_out.erase(object);
                    note(m, "in the game now: " + label(*newcomer) + ": HP " + std::to_string(newcomer->hp) + ", area " + std::to_string(newcomer->area));
                    continue;
                }
            }
            m.aot_store16(object + kMonsterArea, out_of_field());
            continue;
        }
        auto bound = w.bound.find(object);
        if (bound == w.bound.end()) {
            if (caught(object)) continue;   // another region's, asleep
            const int hp = static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp));
            if (hp < kLargeMinHp) continue;
            if (g_map != 0 && !on_map(m.aot_load16(object + kMonsterArea))) continue;   // the quest has not let it in yet
            if (!w.spawns.count(kind)) {
                SpawnPoint s;
                s.hp = hp;
                s.area = m.aot_load16(object + kMonsterArea);
                for (int k = 0; k < 3; ++k) s.pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
                w.spawns[kind] = s;
                if (!camp_area(s.area) && on_map(s.area)) ecology_learn(w.eco, kind, s.area, s.pos);
            }
            // A survivor of this kind from an earlier quest: the same animal,
            // its wounds put back (scaled if this quest's monster is stronger
            // or weaker); where it was only if that area is in this quest's
            // map (day and night use different area numbers).
            Individual *known = nullptr;
            for (Individual &i : here.roster) {
                if (i.kind != kind || !i.alive) continue;
                bool taken = false;
                for (const auto &[o, id] : w.bound) taken = taken || id == i.id;
                if (!taken) { known = &i; break; }
            }
            if (known != nullptr) {
                const int game_area = m.aot_load16(object + kMonsterArea);
                if (known->max_hp > 0 && known->max_hp != hp) known->hp = std::max(1, hp * known->hp / known->max_hp);
                known->max_hp = hp;
                if (g_map != 0 || known->area < 0 || night_area(known->area) != night_area(game_area)) {
                    known->area = game_area;
                    for (int k = 0; k < 3; ++k) known->pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
                }
                write_object(m, object, *known);
                w.bound[object] = known->id;
                known->shared = false;
                known->hunted = -1;   // from here on it is the player's too
                char text[96];
                std::snprintf(text, sizeof text, " is back in %s (HP %d/%d, area %d)", here.name, known->hp, known->max_hp, known->area);
                note(m, label(*known) + text);
                continue;
            }
            if (!roaming() && (g_map != 0 || (w.current == first_region(w, g_map) && !ecology_players_kill(here, kind)))) {
                // The Guild has sent the hunter after this kind: if the last one is dead, here is the one that came after it.
                // (In the Snowy Mountains only after one the village's hunters slew: there are three more regions to go to.)
                std::erase_if(here.roster, [kind](const Individual &i) { return i.kind == kind && !i.alive; });
            } else if (has_dead(here, kind)) {
                // This region's animal of that kind died: the game's new one
                // does not come in (no free respawn).
                w.kept_out[object] = kind;
                m.aot_store16(object + kMonsterArea, out_of_field());
                const char *name = kind_name(kind);
                note(m, std::string(name != nullptr ? name : "kind " + std::to_string(kind)) + " of " + here.name +
                            " is dead: none in the field here");
                continue;
            }
            Individual i;
            i.id = w.next_id++;
            i.kind = kind;
            read_object(m, object, i);
            i.max_hp = i.hp;
            here.roster.push_back(i);
            w.bound[object] = i.id;
            char text[96];
            std::snprintf(text, sizeof text, " lives in %s (HP %d, area %d)", here.name, i.hp, i.area);
            note(m, label(i) + text);
            continue;
        }
        if (Individual *i = find_individual(here, bound->second)) {
            const int was = i->hp;
            read_object(m, object, *i);
            if (i->hp <= 0 && i->alive) {
                i->alive = false;
                i->died = w.eco.time;
                note(m, label(*i) + " was slain in " + here.name);
            } else if (i->alive && caught(object)) {   // taken away: gone from the region, as a slain one is
                i->alive = false;
                i->died = w.eco.time;
                note(m, label(*i) + " was captured in " + here.name + " (HP " + std::to_string(i->hp) + ")");
            } else if (was - i->hp >= 100) {
                char text[64];
                std::snprintf(text, sizeof text, " wounded: HP %d -> %d", was, i->hp);
                note(m, label(*i) + text);
            }
            // Stood in one place for a second: somewhere its kind can be.
            World::Still &still = w.still[object];
            if (i->alive && on_map(i->area) && !camp_area(i->area) && still.area == i->area && std::fabs(still.x - i->pos[0]) < 1.0f &&
                std::fabs(still.z - i->pos[2]) < 1.0f) {
                if (++still.vblanks == 60) ecology_learn(w.eco, kind, i->area, i->pos);
            } else {
                still = {i->pos[0], i->pos[2], i->area, 0};
            }
        }
    }
    // Small monsters slain here (the quest's tally rises).
    for (std::size_t k = 0; k < w.slain_seen.size(); ++k) {
        const std::uint16_t now = m.aot_load16(kSlainCounts + static_cast<std::uint32_t>(k) * 2u);
        if (now > w.slain_seen[k] && small_kind(static_cast<int>(k))) {
            const int kind = static_cast<int>(k), killed = now - w.slain_seen[k];
            here.slain[kind] += killed;
            if (w.census_kills.count(kind) || w.census_max.count(kind)) w.census_kills[kind] += killed;
            auto pop = here.population.find({w.census_area, kind});
            if (pop != here.population.end()) {
                pop->second.count = std::max(0, pop->second.count - killed);
                pop->second.since = w.eco.time;
            }
        }
        w.slain_seen[k] = now;
    }
}

// The hunter leaves the current region for `to`: the departing state was
// kept up to date by track(); the arriving region's individuals go into the
// game's monster objects (a new individual for a kind the region has never
// had: full HP, at the quest's own spawn point for that kind).
void travel(const WorldFrame &f, int to) {
    GuestMemory &m = *f.memory;
    World &w = world();
    Region &from = w.regions[static_cast<std::size_t>(w.current)];
    track(m, f.monsters, f.area);
    from.left_at = w.eco.time;
    w.current = to;
    Region &dest = w.regions[static_cast<std::size_t>(to)];
    ++dest.visits;
    std::map<std::uint32_t, int> bound;
    std::map<std::uint32_t, int> kept_out;
    std::set<int> used;
    // Every large monster object in the game this quest, with its kind and
    // (for one in the departing region's field) the individual it was.
    std::vector<std::pair<std::uint32_t, const Individual *>> objects;
    for (const auto &[object, id] : w.bound)
        if (const Individual *was = find_individual(from, id)) objects.push_back({object, was});
    std::map<std::uint32_t, int> kinds = w.kept_out;
    for (const auto &[object, was] : objects) kinds[object] = was->kind;
    // A carcass, or one caught that sleeps on, stays behind: no other can be it.
    std::vector<std::uint32_t> spent = w.captured;
    for (const auto &[object, id] : w.bound)
        if (static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)) <= 0) spent.push_back(object);
    for (const std::uint32_t object : spent) {
        if (std::find(f.monsters.begin(), f.monsters.end(), object) == f.monsters.end()) continue;
        m.aot_store16(object + kMonsterArea, out_of_field());
        kinds.erase(object);
        std::fprintf(stderr, "[world] object 0x%08X is dead or caught: it stays behind\n", object);
    }
    for (const auto &[object, kind] : kinds) {
        const Individual *was = nullptr;
        for (const auto &[o, i] : objects)
            if (o == object) was = i;
        Individual *pick = nullptr;
        for (Individual &i : dest.roster)
            if (i.kind == kind && i.alive && !used.count(i.id)) { pick = &i; break; }
        if (pick == nullptr)   // brought down while the player was in another region: it lies where he last saw it, for the quest too
            for (Individual &i : dest.roster)
                if (i.kind == kind && std::exchange(i.lies, false)) {
                    write_object(m, object, i);
                    bound[object] = i.id;
                    used.insert(i.id);
                    pick = &i;
                    note(m, label(i) + " lies in area " + std::to_string(i.area) + " of " + dest.name + ", slain by the village's hunters");
                    break;
                }
        if (pick != nullptr && !pick->alive) continue;
        if (pick == nullptr && has_dead(dest, kind)) {
            kept_out[object] = kind;
            m.aot_store16(object + kMonsterArea, out_of_field());
            const char *name = kind_name(kind);
            note(m, std::string(name != nullptr ? name : "kind " + std::to_string(kind)) + " of " + dest.name +
                        " is dead: none in the field here");
            continue;
        }
        if (pick == nullptr) {
            // As strong as this quest's.
            const auto quests = w.spawns.find(kind);
            const int max_hp = quests != w.spawns.end() ? quests->second.hp : was != nullptr ? was->max_hp : 0;
            Individual i;
            i.id = w.next_id++;
            i.kind = kind;
            i.max_hp = max_hp;
            i.hp = max_hp;
            const auto spawn = w.spawns.find(kind);
            if (spawn != w.spawns.end()) {
                i.area = spawn->second.area;
                std::copy(std::begin(spawn->second.pos), std::end(spawn->second.pos), i.pos);
            } else if (was != nullptr) {
                i.area = was->area;
                std::copy(std::begin(was->pos), std::end(was->pos), i.pos);
            }
            dest.roster.push_back(i);
            pick = &dest.roster.back();
            char text[96];
            std::snprintf(text, sizeof text, " first seen in %s (HP %d, area %d)", dest.name, i.hp, i.area);
            note(m, label(i) + text);
        }
        // As strong as this quest's, as in track().
        if (const auto spawn = w.spawns.find(kind); spawn != w.spawns.end() && pick->max_hp > 0 && pick->max_hp != spawn->second.hp) {
            pick->hp = std::max(1, static_cast<int>(static_cast<long long>(spawn->second.hp) * pick->hp / pick->max_hp));
            pick->max_hp = spawn->second.hp;
        }
        // Last seen by night, and this is a quest by day (other area numbers): where the quest had its own.
        if (const auto spawn = w.spawns.find(kind); spawn != w.spawns.end() && (pick->area < 0 || night_area(pick->area) != night_area(f.area))) {
            pick->area = spawn->second.area;
            std::copy(std::begin(spawn->second.pos), std::end(spawn->second.pos), pick->pos);
        }
        pick->hunted = -1;
        write_object(m, object, *pick);
        bound[object] = pick->id;
        used.insert(pick->id);
        char text[96];
        std::snprintf(text, sizeof text, ": HP %d, area %d", pick->hp, pick->area);
        note(m, "in the game now: " + label(*pick) + text);
    }
    w.bound = bound;
    w.kept_out = kept_out;
    w.met.clear();
    w.still.clear();
    w.census_area = -1;  // count the hunter's area again under the new region's rules
    if (w.have_arrival && f.teleport != nullptr) f.teleport(w.arrival[0], w.arrival[1], w.arrival[2]);
    note(m, std::string("travelled from ") + from.name + " to " + dest.name);
}

// Small-monster populations in the hunter's area. A region's first visit
// to an area counts what the game put there (the most seen in the first
// kCensusVblanks, less kills meanwhile); after that the game's animals beyond
// the population are kept out of the field, and ones this module kept out
// come back if the population is larger (another region's count).
// PSPRECOMP_MHFU_WORLD_POPULATIONS=0 turns this off (a control for tests).
void census(GuestMemory &m, const WorldFrame &f, std::uint64_t vblank) {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_POPULATIONS"); return v == nullptr || *v != '0'; }();
    if (!on || camp_area(f.area)) return;
    World &w = world();
    Region &here = w.regions[static_cast<std::size_t>(w.current)];
    if (f.area != w.census_area) {
        w.census_area = f.area;
        w.census_start = vblank;
        w.census_max.clear();
        w.census_kills.clear();
        w.last_held.clear();
    }
    std::map<int, std::vector<std::uint32_t>> visible, held;
    for (const std::uint32_t object : f.monsters) {
        const int kind = m.aot_load8(object + kMonsterKind);
        if (!small_kind(kind) || kind == kIceBlock) continue;
        if (static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)) <= 0) continue;
        const int area = m.aot_load16(object + kMonsterArea);
        if (area == f.area) visible[kind].push_back(object);
        else if (area == out_of_field() && w.held_small.count(object)) held[kind].push_back(object);
    }
    const bool counting = vblank - w.census_start < kCensusVblanks;
    const bool keeps_out = g_map == 0 || roaming();   // on a quest, as many as it takes
    if (vblank - w.census_start == kCensusVblanks) {
        std::string herds;
        for (const auto &[key, herd] : here.population)
            if (const char *name = kind_name(key.second); key.first == f.area) herds += std::string(", ") + (name != nullptr ? name : "kind " + std::to_string(key.second)) + " " + std::to_string(herd.count) + " of " + std::to_string(herd.most);
        std::fprintf(stderr, "[world] area %d of %s%s\n", f.area, here.name, herds.empty() ? ": no herds" : herds.c_str());
    }
    std::set<int> kinds;
    for (const auto &[k, v] : visible) kinds.insert(k);
    for (const auto &[k, v] : held) kinds.insert(k);
    for (const int kind : kinds) {
        const std::pair<int, int> key{f.area, kind};
        const int seen = static_cast<int>(visible[kind].size());
        auto pop = here.population.find(key);
        if (pop == here.population.end() || (counting && w.census_max.count(kind))) {
            if (!counting) continue;  // first met after the count (a late spawn): counted on the next visit
            int &most = w.census_max[kind];
            most = std::max(most, seen);
            Herd &herd = here.population[key];
            herd.count = std::max(0, most - w.census_kills[kind]);
            herd.most = std::max(herd.most, most);
            herd.since = w.eco.time;
            continue;
        }
        const int allowed = keeps_out ? pop->second.count : 1000;
        if (counting) pop->second.most = std::max(pop->second.most, seen + static_cast<int>(held[kind].size()));  // what the game puts here
        int out = 0;
        for (int k = allowed; k < seen; ++k) {
            const std::uint32_t object = visible[kind][static_cast<std::size_t>(k)];
            m.aot_store16(object + kMonsterArea, out_of_field());
            w.held_small.insert(object);
            ++out;
        }
        for (int k = 0; k < allowed - seen && k < static_cast<int>(held[kind].size()); ++k) {
            const std::uint32_t object = held[kind][static_cast<std::size_t>(k)];
            m.aot_store16(object + kMonsterArea, static_cast<std::uint16_t>(f.area));
            w.held_small.erase(object);
        }
        const int now_held = static_cast<int>(held[kind].size()) + out - std::min(std::max(0, allowed - seen), static_cast<int>(held[kind].size()));
        if (out > 0 && now_held != w.last_held[kind]) {
            const char *name = kind_name(kind);
            char text[128];
            std::snprintf(text, sizeof text, "%s in area %d of %s: %d live here, %d kept out of the field", name != nullptr ? name : std::to_string(kind).c_str(),
                          f.area, here.name, allowed, now_held);
            note(m, text);
        }
        w.last_held[kind] = now_held;
    }
}

std::string kind_called(int kind) {
    const char *name = kind_name(kind);
    return name != nullptr ? std::string(name) : "kind " + std::to_string(kind);
}
bool same_time_of_day(int from, int to) { return night_area(from) == night_area(to); }
// What the game has in hand now, which the rules leave alone.
EcologyView in_hand(const World &w, int hunter_area) {
    EcologyView v;
    if (!g_in_world) return v;
    v.region = w.current;
    v.area = hunter_area;
    for (const auto &[object, id] : w.bound) v.in_game.insert(id);
    return v;
}

// Expedition time goes by for the regions (mhfu_ecology.cpp).
// PSPRECOMP_MHFU_WORLD_ECOLOGY=0: the regions stand still while the hunter is elsewhere (as before 2026-12-22; a control).
void pass_time(GuestMemory &m, int seconds, int hunter_area) {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_ECOLOGY"); return v == nullptr || *v != '0'; }();
    if (!on || seconds <= 0) return;
    World &w = world();
    ecology_pass(w.eco, w.regions, w.next_id, seconds, in_hand(w, hunter_area), same_time_of_day, kind_called,
                 [&m](const std::string &text, bool loud) {
                     if (loud) note(m, text);
                     else std::fprintf(stderr, "[world] unseen, at %lld s: %s\n", world().eco.time, text.c_str());
                 });
}

// The quest clock's own seconds: menus that stop it stop the regions too.
void run_clock(GuestMemory &m, int hunter_area) {
    World &w = world();
    const std::uint32_t now = quest_frames_left(m);
    if (now < w.clock_seen && w.clock_seen - now <= 300u) w.frames += static_cast<int>(w.clock_seen - now);
    w.clock_seen = now;
    if (w.frames < 30) return;
    pass_time(m, w.frames / 30, hunter_area);
    w.frames %= 30;
}

// Key edges from the gameplay key snapshot.
bool pressed(int vk) {
    World &w = world();
    const bool down = modern_controls_vk_down(vk);
    const bool edge = down && !w.was_down[static_cast<std::size_t>(vk)];
    w.was_down[static_cast<std::size_t>(vk)] = down;
    return edge;
}

// PSPRECOMP_MHFU_WORLD_TEST="vblank:hp=N;..." sets the large monsters' HP at
// a vblank (a stand-in for a fight, to test that regions keep their own).
void test_actions(GuestMemory &m, const std::vector<std::uint32_t> &monsters, std::uint64_t vblank, int area) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_WORLD_TEST");
    if (text == nullptr) return;
    // "V:hide=K": from vblank V on, every monster of kind K gets the area
    // PSPRECOMP_MHFU_WORLD_HIDE_AREA (default 255) written each vblank, with
    // an experiment on keeping a monster out of the field.
    static std::set<int> hidden;
    static const int hide_area = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_HIDE_AREA"); return v ? std::atoi(v) : 255; }();
    for (const char *p = text; *p != '\0';) {
        unsigned long long when = 0;
        int value = 0, used = 0;
        char what[8]{};
        if (std::sscanf(p, "%llu:%7[a-z]=%d%n", &when, what, &value, &used) != 3) break;
        if (when == vblank) {
            if (std::strcmp(what, "hp") == 0) {
                for (const std::uint32_t object : monsters)
                    if (world().bound.count(object)) {
                        m.aot_store16(object + kMonsterHp, static_cast<std::uint16_t>(static_cast<std::int16_t>(value)));
                        std::fprintf(stderr, "[world] test: large monster HP set to %d\n", value);
                    }
            } else if (std::strcmp(what, "hide") == 0) {
                hidden.insert(value);
                std::fprintf(stderr, "[world] test: kind %d hidden from now on (area %d)\n", value, hide_area);
            } else if (std::strcmp(what, "kill") == 0) {
                // One live monster of kind K in the hunter's field gets HP 0.
                for (const std::uint32_t object : monsters)
                    if (m.aot_load8(object + kMonsterKind) == value && m.aot_load16(object + kMonsterArea) != out_of_field() &&
                        static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)) > 0) {
                        m.aot_store16(object + kMonsterHp, 0u);
                        std::fprintf(stderr, "[world] test: a kind %d monster's HP set to 0\n", value);
                        break;
                    }
            } else if (std::strcmp(what, "pass") == 0) {
                // N seconds of expedition time at once.
                std::fprintf(stderr, "[world] test: %d s pass\n", value);
                pass_time(m, value, area);
            } else if (std::strcmp(what, "show") == 0) {
                hidden.erase(value);
                std::fprintf(stderr, "[world] test: kind %d no longer hidden\n", value);
            }
        }
        p += used;
        if (*p == ';') ++p;
    }
    for (const std::uint32_t object : monsters)
        if (hidden.count(m.aot_load8(object + kMonsterKind))) m.aot_store16(object + kMonsterArea, static_cast<std::uint16_t>(hide_area));
}

constexpr float kW = 480.0f, kH = 272.0f;

void draw_banner() {
    World &w = world();
    if (w.banner_timer <= 0) return;
    const float a = std::min(1.0f, static_cast<float>(w.banner_timer) / 60.0f);
    const char *name = w.regions[static_cast<std::size_t>(w.current)].name;
    vcs::mod::hud_rect(kW * 0.5f - 120.0f, 34.0f, 240.0f, 26.0f, vcs::mod::pack_rgba(0.0f, 0.0f, 0.0f, 0.55f * a));
    vcs::mod::hud_text(kW * 0.5f, 40.0f, name, 14.0f, vcs::mod::pack_rgba(1.0f, 0.95f, 0.8f, a), 1);
}

void draw_menu() {
    World &w = world();
    const float x = kW * 0.5f - 110.0f, y = 80.0f, rowh = 18.0f;
    const int first = first_region(w, g_map), rows = region_count(w, g_map);
    const float h = 34.0f + rowh * static_cast<float>(rows) + 16.0f;
    vcs::mod::hud_rect(x, y, 220.0f, h, vcs::mod::pack_rgba(0.05f, 0.06f, 0.08f, 0.85f));
    vcs::mod::hud_text(x + 110.0f, y + 8.0f, "Travel from camp", 12.0f, vcs::mod::pack_rgba(1.0f, 0.9f, 0.5f, 1.0f), 1);
    for (std::size_t r = static_cast<std::size_t>(first); r < static_cast<std::size_t>(first + rows); ++r) {
        const float ry = y + 30.0f + rowh * static_cast<float>(static_cast<int>(r) - first);
        const bool here = static_cast<int>(r) == w.current;
        if (static_cast<int>(r) == w.menu_row)
            vcs::mod::hud_rect(x + 8.0f, ry - 2.0f, 204.0f, rowh - 2.0f, vcs::mod::pack_rgba(0.1f, 0.5f, 0.25f, 0.9f));
        std::string text = w.regions[r].name;
        if (here) text += "  (here)";
        vcs::mod::hud_text(x + 16.0f, ry, text, 11.0f,
                      here ? vcs::mod::pack_rgba(0.6f, 0.6f, 0.6f, 1.0f) : vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 1.0f));
    }
    vcs::mod::hud_text(x + 110.0f, y + h - 14.0f, "W/S choose   Enter go   Esc back", 8.0f,
                  vcs::mod::pack_rgba(0.8f, 0.8f, 0.8f, 1.0f), 1);
}

void draw_inspector(GuestMemory &m) {
    World &w = world();
    float y = 8.0f;
    const auto line = [&](const std::string &text, std::uint32_t rgba) {
        vcs::mod::hud_text(8.0f, y, text, 8.0f, rgba);
        y += 9.0f;
    };
    const std::uint32_t white = vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), gold = vcs::mod::pack_rgba(1.0f, 0.85f, 0.4f, 1.0f);
    vcs::mod::hud_rect(4.0f, 4.0f, 236.0f, 264.0f, vcs::mod::pack_rgba(0.0f, 0.0f, 0.0f, 0.7f));
    line("Living World  (F7)   time left " + clock(m), gold);
    line(w.save_note, white);
    {
        char text[96];
        std::snprintf(text, sizeof text, "expedition time %lld:%02lld:%02lld   places known %zu", w.eco.time / 3600, w.eco.time / 60 % 60, w.eco.time % 60,
                      w.eco.spots.size());
        line(text, white);
    }
    for (std::size_t r = 0; r < w.regions.size(); ++r) {
        const Region &region = w.regions[r];
        if (region.map != g_map) continue;
        char text[96];
        std::snprintf(text, sizeof text, "%s%s  visits %d", static_cast<int>(r) == w.current ? "> " : "  ", region.name,
                      region.visits);
        line(text, gold);
        for (const Individual &i : region.roster) {
            std::snprintf(text, sizeof text, "    %s  HP %d/%d  area %d%s", label(i).c_str(), i.hp, i.max_hp, i.area,
                          i.alive ? "" : "  (dead)");
            line(text, white);
        }
        std::string slain;
        for (const auto &[kind, count] : region.slain) {
            const char *name = kind_name(kind);
            slain += "  " + std::string(name != nullptr ? name : std::to_string(kind)) + " x" + std::to_string(count);
        }
        if (!slain.empty()) line("    slain:" + slain, white);
        std::string pops;
        for (const auto &[key, herd] : region.population) {
            const char *name = kind_name(key.second);
            pops += "  " + std::to_string(key.first) + ":" + (name != nullptr ? name : std::to_string(key.second)) + " " + std::to_string(herd.count) + "/" + std::to_string(herd.most);
        }
        if (!pops.empty()) line("    living:" + pops.substr(0, 70), white);
    }
    line("Journal", gold);
    const std::size_t from = w.journal.size() > 8u ? w.journal.size() - 8u : 0u;
    for (std::size_t k = from; k < w.journal.size(); ++k) line(" " + w.journal[k], white);
}

}  // namespace

std::string world_save_text() {
    if (world().regions.empty()) name_regions(world());
    return save_text();
}
bool world_can_read(const std::string &text) {
    std::istringstream file(text);
    std::string magic;
    int version = 0;
    return file >> magic >> version && magic == kSaveMagic && version == kSaveVersion;
}
void world_take(const std::string *text, const std::string &from) {
    World &w = world();
    const bool inspector = w.inspector;
    if (w.phase == Phase::Menu) modern_controls_capture_keys(false);
    w = World{};
    w.inspector = inspector;
    name_regions(w);
    g_in_world = false;
    g_camp_frames = 0;
    int monsters = 0;
    w.save_note = text != nullptr && read_world(*text, monsters) ? "world save loaded (" + std::to_string(monsters) + " monsters)" + from : "fresh world";
    std::fprintf(stderr, "[world] %s\n", w.save_note.c_str());
}

bool world_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_LIVING_WORLD");
        return v != nullptr && *v == '1';
    }();
    return on;
}

std::filesystem::path world_save_folder() {
    std::filesystem::path root;
    if (const char *dir = std::getenv("PSPRECOMP_SAVEDATA_DIR"); dir != nullptr && *dir != '\0') {
        root = dir;
    } else {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        root = std::filesystem::path(exe).parent_path() / "SAVEDATA";
    }
    return root / "LivingWorld";
}

bool captures_on() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CAPTURES"); return v == nullptr || v[0] != '0'; }();
    return on;
}

std::vector<std::uint32_t> captured_monsters(GuestMemory &m, const std::vector<std::uint32_t> &monsters) {
    static std::array<std::uint16_t, kKinds> seen{};
    static std::array<int, kKinds> open{};      // counted, its monster not known yet
    static std::vector<std::uint32_t> caught;
    if (!captures_on()) return {};
    if (monsters.empty()) { caught.clear(); open.fill(0); }
    std::erase_if(caught, [&](std::uint32_t o) { return std::find(monsters.begin(), monsters.end(), o) == monsters.end(); });
    for (std::size_t k = 0; k < kKinds; ++k) {
        // Only a rise counts: what an earlier quest left there does not.
        const std::uint16_t now = m.aot_load16(kCaughtCounts + static_cast<std::uint32_t>(k) * 2u);
        if (now > seen[k] && now - seen[k] <= 4 && !monsters.empty()) open[k] += now - seen[k];
        if (now < seen[k]) open[k] = 0;
        seen[k] = now;
        if (open[k] == 0) continue;
        // The one going to sleep, or the only one of its kind.
        std::uint32_t it = 0u;
        int others = 0;
        bool asleep = false;
        for (const std::uint32_t o : monsters) {
            if (m.aot_load8(o + kMonsterKind) != k || static_cast<std::int16_t>(m.aot_load16(o + kMonsterHp)) <= 0) continue;
            if (std::find(caught.begin(), caught.end(), o) != caught.end()) continue;
            const bool sleeps = m.aot_load16(o + kMonsterAction) == kActionCaught;
            if (it == 0u || (sleeps && !asleep)) it = o;
            asleep = asleep || sleeps;
            ++others;
        }
        if (it == 0u || (others > 1 && !asleep)) continue;
        --open[k];
        caught.push_back(it);
        std::fprintf(stderr, "[world] monster %08X (kind %d) is captured, health %d, action %X\n", it, static_cast<int>(k),
                     static_cast<std::int16_t>(m.aot_load16(it + kMonsterHp)), m.aot_load16(it + kMonsterAction));
    }
    return caught;
}

int world_region() {
    const World &w = world();
    return w.regions.empty() ? 0 : w.current - first_region(w, w.regions[static_cast<std::size_t>(w.current)].map);
}
bool world_out_of_field(int area) { return g_in_world && area == out_of_field(); }
int world_animal(std::uint32_t monster) {
    const World &w = world();
    const auto b = w.bound.find(monster);
    return g_in_world && b != w.bound.end() ? b->second : 0;
}
int world_shared(std::uint32_t monster) {
    World &w = world();
    const int id = world_animal(monster);
    if (id != 0)
        if (Individual *i = find_individual(w.regions[static_cast<std::size_t>(w.current)], id)) { i->shared = true; w.met.insert(id); }
    return id;
}
void world_kinds(int map, std::vector<int> &alive, std::vector<int> &dead) {
    World &w = world();
    if (w.regions.empty() || !has_regions(map)) return;
    for (const Individual &i : w.regions[static_cast<std::size_t>(first_region(w, map))].roster) (i.alive ? alive : dead).push_back(i.kind);
    std::erase_if(dead, [&](int kind) { return std::find(alive.begin(), alive.end(), kind) != alive.end(); });
}
bool world_hunted_on() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_HUNTED"); return world_enabled() && (v == nullptr || *v != '0'); }();
    return on;
}
void world_play(long long play) {
    World &w = world();
    if (!world_hunted_on() || w.regions.empty()) return;
    ecology_play(w.eco, w.regions, w.next_id, play, in_hand(w, w.census_area), same_time_of_day, kind_called,
                 [play](const std::string &text, bool) { std::fprintf(stderr, "[world] at %lld s played: %s\n", play, text.c_str()); });
}
int world_prey(int map, int kind, long long play) {
    World &w = world();
    if (!world_hunted_on() || w.regions.empty() || !has_regions(map)) return ecology::kHealth;
    world_play(play);   // who has come meanwhile
    return ecology_prey(w.regions, map, kind);
}
void world_hunted(int map, int kind, bool won, int health, bool in_game, bool helped, long long play) {
    World &w = world();
    if (!world_hunted_on() || w.regions.empty() || !has_regions(map)) return;
    world_play(play);
    const EcologyView view = in_hand(w, w.census_area);
    // (A party can be before the player without its monster; and he can be back at it, and they not yet.)
    const bool back = !in_game && std::any_of(w.regions.begin(), w.regions.end(), [&](const Region &r) {
        return r.map == map && std::any_of(r.roster.begin(), r.roster.end(), [&](const Individual &i) { return i.kind == kind && i.shared && view.in_game.count(i.id) != 0u && w.met.count(i.id) == 0u; });
    });
    if ((in_game || back) && ecology_parted(w.regions, map, kind, won && (back || !helped), play, view)) return;
    const bool changed = ecology_hunted(w.eco, w.regions, w.next_id, map, kind, won, health, play, view);
    const std::string what = !changed ? "nothing changes by it" : won ? "it is gone from there" : std::to_string(health / 10) + "% of its health left";
    std::fprintf(stderr, "[world] at %lld s played: the village's hunters and a %s of the %s: %s\n", play, kind_called(kind).c_str(), hunt_maps()[static_cast<std::size_t>(map)].name, what.c_str());
}
bool world_quest_gone(int map, int kind) { return has_regions(map) && ecology_quest_gone(world().regions, map, kind); }
std::vector<WildKnown> world_known(int map, const std::set<int> &untold) { return has_regions(map) ? ecology_known(world().regions, map, untold) : std::vector<WildKnown>{}; }
std::string world_kind_name(int kind) { const char *name = kind_name(kind); return name != nullptr ? name : ""; }
std::vector<WildWord> world_words() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_WORDS"); return world_enabled() && (v == nullptr || *v != '0'); }();
    const World &w = world();
    std::vector<WildWord> out = on ? ecology_words(w.eco, w.regions, [](int kind) { const char *name = kind_name(kind); return std::string(name != nullptr ? name : ""); }) : std::vector<WildWord>{};
    std::erase_if(out, [](const WildWord &o) { return o.name.empty() || !has_regions(o.map); });
    return out;
}
int world_monster_max(std::uint32_t monster) {
    World &w = world();
    const auto it = w.bound.find(monster);
    if (it == w.bound.end() || w.current < 0 || w.current >= static_cast<int>(w.regions.size())) return 0;
    const Individual *i = find_individual(w.regions[static_cast<std::size_t>(w.current)], it->second);
    return i != nullptr ? i->max_hp : 0;
}

void world_vblank(const WorldFrame &f) {
    if (!world_enabled() || f.memory == nullptr) return;
    GuestMemory &m = *f.memory;
    World &w = world();
    w.captured = f.captured;
    static std::uint64_t vblank = 0u;
    ++vblank;
    const int map = f.hunt && f.hunter != 0u ? map_of(f.area) : -1;
    const bool here = has_regions(map) && (!g_in_world || map == g_map);
    if (!here) {
        if (g_in_world) {
            note(m, "expedition over");
            w.regions[static_cast<std::size_t>(w.current)].left_at = w.eco.time;
            for (Region &r : w.regions) for (Individual &i : r.roster) i.lies = false;
            w.current = 0;     // at home the first region counts again (packs, mhfu_pack_host.cpp)
            if (w.phase == Phase::Menu) modern_controls_capture_keys(false);
            w.phase = Phase::Idle;
            w.bound.clear();   // the next map's monsters may lie at the same places
            w.met.clear();
        }
        g_in_world = false;
        return;
    }
    if (!g_in_world) {
        g_in_world = true;
        g_map = map;
        reset(m);
    }
    // Where the quest put the hunter at camp: the arrival point. Taken once
    // the field has run in camp for 5 s with no menu (the first camp frames
    // come while the quest still loads, before the hunter is placed: run lw5
    // put him off the map).
    g_camp_frames = camp_area(f.area) && !f.menu_open ? g_camp_frames + 1 : 0;
    if (!w.have_arrival && g_camp_frames >= 300) {
        for (int k = 0; k < 3; ++k) w.arrival[k] = load_float(m, f.hunter + kHunterPosition + 4u * static_cast<std::uint32_t>(k));
        w.have_arrival = true;
        char text[96];
        std::snprintf(text, sizeof text, "camp arrival point (%.0f, %.0f, %.0f)", w.arrival[0], w.arrival[1], w.arrival[2]);
        note(m, text);
    }
    w.regions[static_cast<std::size_t>(w.current)].areas.insert(f.area);
    // PSPRECOMP_MHFU_WORLD_LOG=N: every monster in the list each N vblanks.
    static const unsigned log_every = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_LOG"); return v ? static_cast<unsigned>(std::atoi(v)) : 0u; }();
    track(m, f.monsters, f.area);
    run_clock(m, f.area);
    test_actions(m, f.monsters, vblank, f.area);
    census(m, f, vblank);
    if (log_every != 0u && vblank % log_every == 0u)
        for (const std::uint32_t object : f.monsters)
            std::fprintf(stderr, "[world] monster %08X kind %d hp %d area %d at (%.0f, %.0f) (hunter in %d at %.0f, %.0f)\n", object,
                         m.aot_load8(object + kMonsterKind), static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)),
                         m.aot_load16(object + kMonsterArea), load_float(m, object + kMonsterPosition), load_float(m, object + kMonsterPosition + 8u),
                         f.area, load_float(m, f.hunter + kHunterPosition), load_float(m, f.hunter + kHunterPosition + 8u));

    if (pressed(VK_F7)) w.inspector = !w.inspector;
    const int regions = region_count(w, g_map), first = first_region(w, g_map);
    const bool at_camp = regions > 1 && camp_area(f.area) && !f.menu_open;
    if (log_every != 0u) {
        static int last = -1;
        const int state = static_cast<int>(w.phase) * 4 + (at_camp ? 1 : 0) + (modern_controls_vk_down('T') ? 2 : 0);
        if (state != last) {
            last = state;
            std::fprintf(stderr, "[world] vblank %llu phase %d at camp %d (area %d, menu %d) T %d\n",
                         static_cast<unsigned long long>(vblank), static_cast<int>(w.phase), at_camp ? 1 : 0, f.area,
                         f.menu_open ? 1 : 0, modern_controls_vk_down('T') ? 1 : 0);
        }
    }
    switch (w.phase) {
    case Phase::Idle:
        if (at_camp && pressed('T')) {
            w.phase = Phase::Menu;
            w.menu_row = first + (w.current - first + 1) % regions;
            modern_controls_capture_keys(true);
        }
        break;
    case Phase::Menu: {
        if (pressed('W') || pressed(VK_UP)) w.menu_row = first + (w.menu_row - first + regions - 1) % regions;
        if (pressed('S') || pressed(VK_DOWN)) w.menu_row = first + (w.menu_row - first + 1) % regions;
        const bool go = pressed(VK_RETURN) || pressed(VK_SPACE) || pressed('F');
        const bool back = pressed(VK_ESCAPE) || pressed('T');
        if (back || !at_camp) {
            w.phase = Phase::Idle;
            modern_controls_capture_keys(false);
        } else if (go && w.menu_row != w.current) {
            w.travel_to = w.menu_row;
            w.phase = Phase::FadeOut;
            w.phase_timer = 0;
        }
        break;
    }
    case Phase::FadeOut:
        if (++w.phase_timer >= 40) {
            travel(f, w.travel_to);
            w.phase = Phase::FadeIn;
            w.phase_timer = 0;
            w.banner_timer = 300;
        }
        break;
    case Phase::FadeIn:
        if (++w.phase_timer >= 40) {
            w.phase = Phase::Idle;
            modern_controls_capture_keys(false);
        }
        break;
    }

    // On screen.
    if (w.phase == Phase::Idle && at_camp)
        vcs::mod::hud_text(kW * 0.5f, kH - 26.0f, "T  Travel", 9.0f, vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 0.85f), 1);
    if (w.phase == Phase::Menu) draw_menu();
    if (w.phase == Phase::FadeOut || w.phase == Phase::FadeIn) {
        const float t = static_cast<float>(w.phase_timer) / 40.0f;
        const float a = w.phase == Phase::FadeOut ? t : 1.0f - t;
        vcs::mod::hud_rect(0.0f, 0.0f, kW, kH, vcs::mod::pack_rgba(0.0f, 0.0f, 0.0f, a));
    }
    if (w.phase != Phase::FadeOut && w.banner_timer > 0) {
        draw_banner();
        --w.banner_timer;
    }
    if (w.inspector) draw_inspector(m);
}

}  // namespace mhfu
