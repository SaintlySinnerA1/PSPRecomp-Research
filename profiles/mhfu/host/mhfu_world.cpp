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
// The regions are kept on disk between quests in their own file
// (SAVEDATA/LivingWorld/world.txt, beside the game's saves; never the
// character save). At a quest's start a region's surviving large monster is
// matched to the game's monster of that kind and its wounds are put back.
// Not yet (later milestones): background change, small-monster populations
// that the game's spawns obey, NPC hunters.

#include "mhfu_world.hpp"

#include "mhfu_controls.hpp"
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
#include <fstream>
#include <sstream>
#include <map>
#include <set>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

// Game layout (the same values as mhfu_adapter.cpp; LEARNINGS 2026-12-10).
constexpr std::uint32_t kMonsterHp = 0x2E4u;        // int16
constexpr std::uint32_t kMonsterPosition = 0x40u;   // x, y, z floats in the monster's area
constexpr std::uint32_t kMonsterKind = 0x1E8u;      // byte
constexpr std::uint32_t kMonsterArea = 0x29Au;      // byte: stage numbering
constexpr std::uint32_t kHunterPosition = 0x80u;    // x, y, z floats
constexpr std::uint32_t kSlainCounts = 0x09A0619Cu; // u16 per kind, this quest
constexpr std::uint32_t kQuestTimerObject = 0x08A62D9Cu;  // -> +0x10: frames left at 30/s
constexpr std::uint32_t kQuestTimer = 0x10u;

// Small monsters and things in the monster list that are not monsters
// (LEARNINGS: 29 is a breakable ice block). Anything else with a big HP at
// first sight counts as a large monster.
constexpr std::array<int, 12> kSmallKinds{5, 19, 29, 35, 61, 69, 70, 3, 4, 6, 18, 36};
constexpr int kLargeMinHp = 100;  // the training Giadrome has 240
// A monster whose area byte holds an area no hunter can be in is out of the
// field: not drawn, not hit, not found (runs hide2A/hide3A against controls,
// LEARNINGS 2026-12-19 "Living World, milestone 02"). Written every vblank.
constexpr std::uint8_t kOutOfField = 255;
constexpr int kIceBlock = 29;           // in the monster list, not an animal
constexpr std::uint64_t kCensusVblanks = 150;  // counting a newly seen area's animals

// Snowy Mountains: day 92..100 (camp 98), night 101..109 (camp 107).
bool snowy_area(int area) { return area >= 92 && area <= 109; }
bool camp_area(int area) { return area == 98 || area == 107; }
bool night_area(int area) { return area >= 101 && area <= 109; }

const char *kind_name(int kind) {
    switch (kind) {
    case 77: return "Giadrome";
    case 70: return "Popo";
    case 69: return "Anteka";
    case 35: return "Giaprey";
    case 61: return "Blango";
    case 5: return "Bullfango";
    case 19: return "Vespoid";
    default: return nullptr;
    }
}

struct Individual {
    int id{0};
    int kind{0};
    int hp{0}, max_hp{0};
    int area{-1};
    float pos[3]{};
    bool alive{true};
};

struct Region {
    const char *key;
    const char *name;
    std::vector<Individual> roster;
    std::map<int, int> slain;  // small monsters by kind
    std::set<int> areas;
    int visits{0};
    // Small monsters living here: (area, kind) -> how many. Set by the first
    // count of an area, lowered by kills; the game's spawns beyond it are
    // kept out of the field (no free respawn; renewal is milestone 03).
    std::map<std::pair<int, int>, int> population;
};

struct SpawnPoint {  // where the quest first put a large monster of a kind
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
    std::array<std::uint16_t, 128> slain_seen{};
    std::deque<std::string> journal;
    bool have_arrival{false};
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
    i.area = m.aot_load8(object + kMonsterArea);
    for (int k = 0; k < 3; ++k) i.pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
}

void write_object(GuestMemory &m, std::uint32_t object, const Individual &i) {
    m.aot_store16(object + kMonsterHp, static_cast<std::uint16_t>(static_cast<std::int16_t>(i.hp)));
    m.aot_store8(object + kMonsterArea, static_cast<std::uint8_t>(i.area));
    for (int k = 0; k < 3; ++k) store_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k), i.pos[k]);
}

// ---- The world save ------------------------------------------------------
// A text file, one record a line, versioned by its first line. Written to a
// temporary file and renamed over the old one, so a crash mid-write leaves the
// last good save.
constexpr int kSaveVersion = 1;
constexpr const char *kSaveMagic = "mhfu-living-world";

std::filesystem::path save_path() {
    std::filesystem::path root;
    if (const char *dir = std::getenv("PSPRECOMP_SAVEDATA_DIR"); dir != nullptr && *dir != '\0') {
        root = dir;
    } else {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        root = std::filesystem::path(exe).parent_path() / "SAVEDATA";
    }
    return root / "LivingWorld" / "world.txt";
}

void save_world() {
    World &w = world();
    std::ostringstream out;
    out << kSaveMagic << ' ' << kSaveVersion << '\n';
    out << "next_id " << w.next_id << '\n';
    for (const Region &r : w.regions) {
        out << "region " << r.key << ' ' << r.visits << '\n';
        for (const Individual &i : r.roster)
            out << "monster " << i.id << ' ' << i.kind << ' ' << i.hp << ' ' << i.max_hp << ' ' << i.area << ' '
                << i.pos[0] << ' ' << i.pos[1] << ' ' << i.pos[2] << ' ' << (i.alive ? 1 : 0) << '\n';
        for (const auto &[kind, count] : r.slain) out << "slain " << kind << ' ' << count << '\n';
        for (const auto &[key, count] : r.population) out << "pop " << key.first << ' ' << key.second << ' ' << count << '\n';
        out << "areas";
        for (const int a : r.areas) out << ' ' << a;
        out << '\n';
    }
    for (const std::string &line : w.journal) out << "journal " << line << '\n';
    const std::filesystem::path path = save_path();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::filesystem::path temp = path.string() + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << out.str();
        if (!file) {
            std::fprintf(stderr, "[world] could not write %s\n", temp.string().c_str());
            return;
        }
    }
    std::filesystem::rename(temp, path, ec);
    if (ec) std::fprintf(stderr, "[world] could not replace %s: %s\n", path.string().c_str(), ec.message().c_str());
}

// Reads the save into the fresh regions. Returns what happened, for the log.
std::string load_world() {
    World &w = world();
    const std::filesystem::path path = save_path();
    if (const char *fresh = std::getenv("PSPRECOMP_MHFU_WORLD_FRESH"); fresh != nullptr && *fresh == '1')
        return "fresh world (PSPRECOMP_MHFU_WORLD_FRESH)";
    std::ifstream file(path, std::ios::binary);
    if (!file) return "fresh world (no save yet)";
    std::string magic;
    int version = 0;
    file >> magic >> version;
    if (magic != kSaveMagic || version != kSaveVersion) {
        // Not ours, or a version this build does not read: kept aside, never lost.
        file.close();
        std::error_code ec;
        const std::filesystem::path aside = path.string() + ".v" + std::to_string(version) + ".bak";
        std::filesystem::rename(path, aside, ec);
        return "fresh world (save of another version kept as " + aside.filename().string() + ")";
    }
    std::string line;
    std::getline(file, line);
    Region *region = nullptr;
    int monsters = 0;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream in(line);
        std::string tag;
        in >> tag;
        if (tag == "next_id") {
            in >> w.next_id;
        } else if (tag == "region") {
            std::string key;
            int visits = 0;
            in >> key >> visits;
            region = nullptr;
            for (Region &r : w.regions)
                if (key == r.key) region = &r;
            if (region != nullptr) region->visits = visits;
        } else if (tag == "monster" && region != nullptr) {
            Individual i;
            int alive = 1;
            in >> i.id >> i.kind >> i.hp >> i.max_hp >> i.area >> i.pos[0] >> i.pos[1] >> i.pos[2] >> alive;
            if (!in) continue;
            i.alive = alive != 0;
            region->roster.push_back(i);
            w.next_id = std::max(w.next_id, i.id + 1);
            ++monsters;
        } else if (tag == "slain" && region != nullptr) {
            int kind = 0, count = 0;
            in >> kind >> count;
            region->slain[kind] = count;
        } else if (tag == "pop" && region != nullptr) {
            int area = 0, kind = 0, count = 0;
            in >> area >> kind >> count;
            if (in) region->population[{area, kind}] = count;
        } else if (tag == "areas" && region != nullptr) {
            int a = 0;
            while (in >> a) region->areas.insert(a);
        } else if (tag == "journal") {
            w.journal.push_back(line.size() > 8u ? line.substr(8) : std::string());
        }
    }
    while (w.journal.size() > 40u) w.journal.pop_front();
    return "world save loaded (" + std::to_string(monsters) + " monsters)";
}

void reset(GuestMemory &m) {
    World &w = world();
    const bool inspector = w.inspector;
    w = World{};
    w.inspector = inspector;
    // Four regions on the Snowy Mountains map (milestone 01: two, then four).
    w.regions = {Region{"north", "Snowy Mountains North", {}, {}, {}, 0},
                 Region{"south", "Snowy Mountains South", {}, {}, {}, 0},
                 Region{"east", "Snowy Mountains East", {}, {}, {}, 0},
                 Region{"west", "Snowy Mountains West", {}, {}, {}, 0}};
    w.save_note = load_world();
    std::fprintf(stderr, "[world] %s: %s\n", w.save_note.c_str(), save_path().string().c_str());
    ++w.regions[0].visits;  // the expedition starts in the first region
    for (std::size_t k = 0; k < w.slain_seen.size(); ++k)
        w.slain_seen[k] = m.aot_load16(kSlainCounts + static_cast<std::uint32_t>(k) * 2u);
    w.banner_timer = 300;
    note(m, std::string("expedition starts in ") + w.regions[0].name);
}

// The live large monsters: bind new ones to the current region's roster
// (adopting them on first sight), and keep each bound individual's record up
// to date from the game.
void track(GuestMemory &m, const std::vector<std::uint32_t> &monsters) {
    World &w = world();
    Region &here = w.regions[static_cast<std::size_t>(w.current)];
    for (auto it = w.bound.begin(); it != w.bound.end();) {
        if (std::find(monsters.begin(), monsters.end(), it->first) == monsters.end()) {
            // Left the game's list with HP to spare (the quest ending, or a
            // capture): still alive in the region's record. A kill is seen
            // before this, as HP 0.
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
        if (small_kind(kind)) continue;
        if (w.kept_out.count(object)) {
            m.aot_store8(object + kMonsterArea, kOutOfField);
            continue;
        }
        auto bound = w.bound.find(object);
        if (bound == w.bound.end()) {
            const int hp = static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp));
            if (hp < kLargeMinHp) continue;
            if (!w.spawns.count(kind)) {
                SpawnPoint s;
                s.area = m.aot_load8(object + kMonsterArea);
                for (int k = 0; k < 3; ++k) s.pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
                w.spawns[kind] = s;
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
                const int game_area = m.aot_load8(object + kMonsterArea);
                if (known->max_hp > 0 && known->max_hp != hp) known->hp = std::max(1, hp * known->hp / known->max_hp);
                known->max_hp = hp;
                if (known->area < 0 || night_area(known->area) != night_area(game_area)) {
                    known->area = game_area;
                    for (int k = 0; k < 3; ++k) known->pos[k] = load_float(m, object + kMonsterPosition + 4u * static_cast<std::uint32_t>(k));
                }
                write_object(m, object, *known);
                w.bound[object] = known->id;
                char text[96];
                std::snprintf(text, sizeof text, " is back in %s (HP %d/%d, area %d)", here.name, known->hp, known->max_hp, known->area);
                note(m, label(*known) + text);
                continue;
            }
            if (has_dead(here, kind)) {
                // This region's animal of that kind died: the game's new one
                // does not come in (no free respawn).
                w.kept_out[object] = kind;
                m.aot_store8(object + kMonsterArea, kOutOfField);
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
                note(m, label(*i) + " was slain in " + here.name);
                save_world();
            } else if (was - i->hp >= 100) {
                char text[64];
                std::snprintf(text, sizeof text, " wounded: HP %d -> %d", was, i->hp);
                note(m, label(*i) + text);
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
            if (pop != here.population.end()) pop->second = std::max(0, pop->second - killed);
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
    track(m, f.monsters);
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
    for (const auto &[object, kind] : kinds) {
        const Individual *was = nullptr;
        for (const auto &[o, i] : objects)
            if (o == object) was = i;
        Individual *pick = nullptr;
        for (Individual &i : dest.roster)
            if (i.kind == kind && i.alive && !used.count(i.id)) { pick = &i; break; }
        if (pick == nullptr && has_dead(dest, kind)) {
            kept_out[object] = kind;
            m.aot_store8(object + kMonsterArea, kOutOfField);
            const char *name = kind_name(kind);
            note(m, std::string(name != nullptr ? name : "kind " + std::to_string(kind)) + " of " + dest.name +
                        " is dead: none in the field here");
            continue;
        }
        if (pick == nullptr) {
            int max_hp = was != nullptr ? was->max_hp : 0;
            for (const Region &r : w.regions)
                for (const Individual &i : r.roster)
                    if (i.kind == kind) max_hp = std::max(max_hp, i.max_hp);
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
        write_object(m, object, *pick);
        bound[object] = pick->id;
        used.insert(pick->id);
        char text[96];
        std::snprintf(text, sizeof text, ": HP %d, area %d", pick->hp, pick->area);
        note(m, "in the game now: " + label(*pick) + text);
    }
    w.bound = bound;
    w.kept_out = kept_out;
    w.census_area = -1;  // count the hunter's area again under the new region's rules
    if (w.have_arrival && f.teleport != nullptr) f.teleport(w.arrival[0], w.arrival[1], w.arrival[2]);
    note(m, std::string("travelled from ") + from.name + " to " + dest.name);
    save_world();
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
        const int area = m.aot_load8(object + kMonsterArea);
        if (area == f.area) visible[kind].push_back(object);
        else if (area == kOutOfField && w.held_small.count(object)) held[kind].push_back(object);
    }
    const bool counting = vblank - w.census_start < kCensusVblanks;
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
            here.population[key] = std::max(0, most - w.census_kills[kind]);
            continue;
        }
        const int allowed = pop->second;
        int out = 0;
        for (int k = allowed; k < seen; ++k) {
            const std::uint32_t object = visible[kind][static_cast<std::size_t>(k)];
            m.aot_store8(object + kMonsterArea, kOutOfField);
            w.held_small.insert(object);
            ++out;
        }
        for (int k = 0; k < allowed - seen && k < static_cast<int>(held[kind].size()); ++k) {
            const std::uint32_t object = held[kind][static_cast<std::size_t>(k)];
            m.aot_store8(object + kMonsterArea, static_cast<std::uint8_t>(f.area));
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
void test_actions(GuestMemory &m, const std::vector<std::uint32_t> &monsters, std::uint64_t vblank) {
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
                    if (m.aot_load8(object + kMonsterKind) == value && m.aot_load8(object + kMonsterArea) != kOutOfField &&
                        static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)) > 0) {
                        m.aot_store16(object + kMonsterHp, 0u);
                        std::fprintf(stderr, "[world] test: a kind %d monster's HP set to 0\n", value);
                        break;
                    }
            } else if (std::strcmp(what, "show") == 0) {
                hidden.erase(value);
                std::fprintf(stderr, "[world] test: kind %d no longer hidden\n", value);
            }
        }
        p += used;
        if (*p == ';') ++p;
    }
    for (const std::uint32_t object : monsters)
        if (hidden.count(m.aot_load8(object + kMonsterKind))) m.aot_store8(object + kMonsterArea, static_cast<std::uint8_t>(hide_area));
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
    const float h = 34.0f + rowh * static_cast<float>(w.regions.size()) + 16.0f;
    vcs::mod::hud_rect(x, y, 220.0f, h, vcs::mod::pack_rgba(0.05f, 0.06f, 0.08f, 0.85f));
    vcs::mod::hud_text(x + 110.0f, y + 8.0f, "Travel from camp", 12.0f, vcs::mod::pack_rgba(1.0f, 0.9f, 0.5f, 1.0f), 1);
    for (std::size_t r = 0; r < w.regions.size(); ++r) {
        const float ry = y + 30.0f + rowh * static_cast<float>(r);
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
    for (std::size_t r = 0; r < w.regions.size(); ++r) {
        const Region &region = w.regions[r];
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
        for (const auto &[key, count] : region.population) {
            const char *name = kind_name(key.second);
            pops += "  " + std::to_string(key.first) + ":" + (name != nullptr ? name : std::to_string(key.second)) + " " + std::to_string(count);
        }
        if (!pops.empty()) line("    living:" + pops.substr(0, 70), white);
    }
    line("Journal", gold);
    const std::size_t from = w.journal.size() > 8u ? w.journal.size() - 8u : 0u;
    for (std::size_t k = from; k < w.journal.size(); ++k) line(" " + w.journal[k], white);
}

}  // namespace

bool world_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_LIVING_WORLD");
        return v != nullptr && *v == '1';
    }();
    return on;
}

void world_vblank(const WorldFrame &f) {
    if (!world_enabled() || f.memory == nullptr) return;
    GuestMemory &m = *f.memory;
    World &w = world();
    static std::uint64_t vblank = 0u;
    ++vblank;
    static bool in_world = false;
    const bool here = f.hunt && snowy_area(f.area) && f.hunter != 0u;
    vcs::mod::render_begin_frame();  // this module owns the HUD list in MHFU
    if (!here) {
        if (in_world) {
            note(m, "expedition over");
            save_world();
            if (w.phase == Phase::Menu) modern_controls_capture_keys(false);
            w.phase = Phase::Idle;
        }
        in_world = false;
        return;
    }
    if (!in_world) {
        in_world = true;
        reset(m);
    }
    // Where the quest put the hunter at camp: the arrival point. Taken once
    // the field has run in camp for 5 s with no menu (the first camp frames
    // come while the quest still loads, before the hunter is placed: run lw5
    // put him off the map).
    static int camp_frames = 0;
    camp_frames = camp_area(f.area) && !f.menu_open ? camp_frames + 1 : 0;
    if (!w.have_arrival && camp_frames >= 300) {
        for (int k = 0; k < 3; ++k) w.arrival[k] = load_float(m, f.hunter + kHunterPosition + 4u * static_cast<std::uint32_t>(k));
        w.have_arrival = true;
        char text[96];
        std::snprintf(text, sizeof text, "camp arrival point (%.0f, %.0f, %.0f)", w.arrival[0], w.arrival[1], w.arrival[2]);
        note(m, text);
    }
    w.regions[static_cast<std::size_t>(w.current)].areas.insert(f.area);
    if (vblank % 3600u == 0u) save_world();  // once a minute, so a crash loses little
    // PSPRECOMP_MHFU_WORLD_LOG=N: every monster in the list each N vblanks.
    static const unsigned log_every = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_LOG"); return v ? static_cast<unsigned>(std::atoi(v)) : 0u; }();
    track(m, f.monsters);
    test_actions(m, f.monsters, vblank);
    census(m, f, vblank);
    if (log_every != 0u && vblank % log_every == 0u)
        for (const std::uint32_t object : f.monsters)
            std::fprintf(stderr, "[world] monster %08X kind %d hp %d area %d at (%.0f, %.0f) (hunter in %d at %.0f, %.0f)\n", object,
                         m.aot_load8(object + kMonsterKind), static_cast<std::int16_t>(m.aot_load16(object + kMonsterHp)),
                         m.aot_load8(object + kMonsterArea), load_float(m, object + kMonsterPosition), load_float(m, object + kMonsterPosition + 8u),
                         f.area, load_float(m, f.hunter + kHunterPosition), load_float(m, f.hunter + kHunterPosition + 8u));

    if (pressed(VK_F7)) w.inspector = !w.inspector;
    const bool at_camp = camp_area(f.area) && !f.menu_open;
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
            w.menu_row = (w.current + 1) % static_cast<int>(w.regions.size());
            modern_controls_capture_keys(true);
        }
        break;
    case Phase::Menu: {
        const int n = static_cast<int>(w.regions.size());
        if (pressed('W') || pressed(VK_UP)) w.menu_row = (w.menu_row + n - 1) % n;
        if (pressed('S') || pressed(VK_DOWN)) w.menu_row = (w.menu_row + 1) % n;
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
