#include "mhfu_roam.hpp"
#include "mhfu_asks_host.hpp"
#include "mhfu_bodies.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_roam_page.hpp"
#include "mhfu_world.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kGame = 0x089CC558u, kQuest = 0x08A62D9Cu, kResults = 0x08A62DD4u, kHunters = 0x09A4F204u;  // pointers
// The game object.
constexpr std::uint32_t kPlayer = 0x28u, kState = 0x2Eu, kHomePouch = 0x43C8u, kPoints = 0x696E8u, kMoney = 0x696F0u,
                        kMeal = 0x69942u, kAbandoned = 0x6A5EAu, kPouch = 0x6AEA6u;
// The quest's: frames left, the step of its program.
constexpr std::uint32_t kLeft = 0x10u, kStep = 0x1Cu;
// The hunter's: the pouch as it was at the start. The results': money and points likewise,
// and the items that are sold on return, as they were taken out of the pouch.
constexpr std::uint32_t kStartPouch = 0x568u, kStartMoney = 0x104u, kStartPoints = 0x108u, kSoldCount = 0x24u, kSold = 0x28u;
constexpr std::uint32_t kItems = 0x0899D2B8u, kItemSize = 24u, kItemFlags = 4u, kItemPrice = 0x10u, kItemCount = 0x4EDu;
constexpr std::uint8_t kSupplied = 4u;      // lent for the quest, not the hunter's
constexpr std::uint8_t kSellsWell = 0x20u;  // the meal's skill: half as many points again
constexpr std::uint32_t kSlots = 24u, kMost = 9999999u;
constexpr std::uint8_t kRunning = 2u, kGivenUp = 7u;

// Setting out. The quest's number, its place's name and the fee paid (given back when
// it is abandoned); the area and the kind of session; the village's own work: the byte
// "a quest is accepted".
constexpr std::uint32_t kQuestId = 0x6AF12u, kName = 0x428u, kFeePaid = 0x47Cu, kArea = 0x6AF0Eu, kSession = 0x6AF14u;
constexpr std::uint32_t kSystem = 0x08A632C0u, kLanguage = 0xF7A574u, kNetwork = 0xF7A57Cu;
constexpr std::uint32_t kAcceptedByte = 0x12D91u;
constexpr int kVillageArea = 139;
// The places, and the village's own quests there, one of which is underneath: the
// gathering quest, or the one that brings a large monster that is about (by day or
// by night, as that quest is). Only a monster whose quest the player has done: a
// first meeting is the game's. No elder dragons, and nothing of which there is one.
struct Bringer { int kind; std::uint16_t quest; };
struct Place {
    int map;                    // in hunt_maps(), 0 the Snowy Mountains
    const char *title;          // on the quest's page
    std::uint16_t gathering;    // (none in the Great Forest: the first quest there, whose monster is always about)
    std::vector<Bringer> bringers;
    std::vector<std::uint16_t> also;   // the village's other quests there: done, they open the place too
};
const std::vector<Place> &places() {
    static const std::vector<Place> all = {
        {0, "Out in the Snowy Mountains", 10101u, {{77, 10104u}, {68, 10105u}, {15, 10203u}, {51, 10302u}, {75, 10401u}}, {}},   // always open
        {2, "Out in the Jungle", 10102u, {{27, 10109u}, {6, 10110u}, {52, 10111u}, {48, 10206u}, {46, 10207u}, {39, 10209u}, {78, 10304u}, {37, 10503u}},
         {10112u, 10113u, 10114u, 10208u, 10305u, 10306u, 10318u, 10404u, 10502u}},
        {1, "Out in the Desert", 10103u, {{28, 10115u}, {8, 10116u}, {48, 10210u}, {21, 10211u}, {26, 10307u}, {44, 10308u}, {75, 10405u}, {14, 10406u}, {43, 10407u}},
         {10117u, 10118u, 10212u, 10408u, 10504u, 10505u}},
        {3, "Out in the Swamp", 10201u, {{52, 10215u}, {31, 10216u}, {20, 10213u}, {38, 10214u}, {45, 10303u}, {67, 10309u}, {47, 10409u}, {15, 10417u}},
         {10310u, 10416u, 10418u}},
        {5, "Out in Forest and Hills", 10202u, {{6, 10217u}, {38, 10410u}, {1, 10501u}, {11, 10501u}, {49, 10508u}},
         {10218u, 10415u}},
        {4, "Out in the Volcano", 10301u, {{31, 10311u}, {22, 10312u}, {67, 10316u}, {17, 10411u}},
         {10313u, 10314u, 10315u, 10413u, 10506u, 10507u}},
        // Nekoht's, all of them.
        {6, "Out in the Great Forest", 11005u, {{82, 11005u}, {82, 11102u}, {81, 11201u}}, {}},   // 11102 by night, two of them
    };
    return all;
}
constexpr std::uint32_t kKnownQuests = 0x0899C1C8u, kQuestsDone = 0x4428u; // u16 numbers up to 60000; a bit each in the game object
constexpr std::uint32_t kPrograms = 0x09A5F300u;  // where the village's and the field's programs load
// In the village's program: is a quest accepted (asked for the gate's prompt, and by the gate), and off to it.
constexpr std::uint32_t kAccepted = 0x09A7C0A8u, kPromptAsks = 0x08836900u, kGateAsks = 0x09AADAB4u;
constexpr std::uint32_t kLeave = 0x09A7B910u;
// The quest's file is in memory and about to be read; its size at most.
constexpr std::uint32_t kSetUp = 0x08869904u, kFile = 0x08A5C560u, kFileRoom = 0x6800u, kOwnText = 0x6400u;
constexpr std::uint16_t kTicket = 927u;       // delivered, it ends a gathering quest
// Steps of the quest's program: to where time over leads, with "Time limit" on the screen or without.
constexpr std::uint16_t kUntilGoal = 3u, kForEver = 0x27u, kLimitSaid = 0x1Bu, kLimit = 0x2Fu;
constexpr std::uint32_t kSecond = 30u, kFullClock = 50u * 60u * kSecond, kLowClock = 45u * 60u * kSecond;
constexpr std::uint32_t kScreenClock = 0x089CBD0Cu, kScreenLeft = 0x558u;  // the copy the picture shows

// Asked for every ending, after those items are out of the pouch and before anything is put back.
constexpr std::uint32_t kPutAside = 0x08855410u, kPutAsideFrom = 0x08874DA0u;
// A hunter fainted: takes the cost off the reward; 0 while some of it is left. At none
// the quest's program goes on at its failure.
constexpr std::uint32_t kFainted = 0x0886B064u;
constexpr std::uint32_t kFaintSaid = 0x0886D28Cu;   // "Reward decreased by", after it
// What was slain and caught on this quest and in all, u16 each by kind; the hundreds of hours the log has told of.
constexpr std::uint32_t kSlainNow = 0x29Cu, kCaughtNow = 0x350u, kSlainEver = 0x46E8u, kCaughtEver = 0x44CCu, kKinds = 90u, kHundreds = 0x6ADD0u;
// The largest and the smallest of each kind, on this quest and ever; 0 none.
constexpr std::uint32_t kLargestNow = 0x134u, kSmallestNow = 0x1E8u, kLargestEver = 0x4580u, kSmallestEver = 0x4634u;
// Writes the quest into the hunting log, the last thing the results do.
constexpr std::uint32_t kLog = 0x08858904u, kLogFrom = 0x0887F44Cu;

psprecomp::Runtime *g_runtime = nullptr;
bool g_next = false;   // through the gate, the field still to come
bool g_on = false, g_refreshed = false;
std::uint8_t g_abandoned = 0, g_hundreds = 0;
std::uint16_t g_quest = 0u;
const Place *g_place = nullptr;                      // where to
std::uint32_t g_lobby = 0u, g_zone = 0u;             // the gate, pressed: the village's work and the exit's number
bool g_asked = false, g_go = false;
using Function = psprecomp::Runtime::RecompiledFunction;
Function g_put_aside = nullptr, g_log = nullptr, g_set_up = nullptr, g_fainted = nullptr, g_faint_said = nullptr, g_accepted = nullptr, g_leave = nullptr;

bool in_ram(std::uint32_t p) { return p >= 0x08800000u && p < 0x0A000000u; }

// PSPRECOMP_MHFU_QUEST_HOLD=1 (test): every quest is such a trip.
bool every_quest() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_QUEST_HOLD"); return v != nullptr && *v == '1'; }();
    return on;
}
// PSPRECOMP_MHFU_ROAM_KEEP=0 (a control): abandoning is the game's own, and takes everything back.
bool keeps() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_ROAM_KEEP"); return v == nullptr || *v != '0'; }();
    return on;
}

// PSPRECOMP_MHFU_ROAM=0: the gate stays shut without a quest, as in the game.
bool gate_open() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_ROAM"); return world_enabled() && (v == nullptr || *v != '0'); }();
    return on;
}

std::string pouch(const GuestMemory &m, std::uint32_t at) {
    std::string out;
    for (std::uint32_t i = 0; i < kSlots; ++i)
        if (const std::uint32_t id = m.load16(at + i * 4u); id != 0u) out += " " + std::to_string(id) + "x" + std::to_string(m.load16(at + i * 4u + 2u));
    return out.empty() ? " empty" : out;
}
void note(const GuestMemory &m, const char *when) {
    const std::uint32_t g = m.load32(kGame);
    if (!in_ram(g)) return;
    std::fprintf(stderr, "[roam] %s: pouch%s; at home%s; %u z, %u points, %u quests abandoned\n", when, pouch(m, g + kPouch).c_str(),
                 pouch(m, g + kHomePouch).c_str(), m.load32(g + kMoney), m.load32(g + kPoints), m.load8(g + kAbandoned));
}

// The copies the game is about to put back, made anew. False: something is not as
// it should be, nothing was touched, and the game does what it always did.
bool refresh(GuestMemory &m) {
    const std::uint32_t g = m.load32(kGame), results = m.load32(kResults), hunters = m.load32(kHunters);
    if (!in_ram(g) || !in_ram(results) || !in_ram(hunters)) return false;
    const std::uint32_t index = m.load8(g + kPlayer), hunter = index < 6u ? m.load32(hunters + 0xCu + index * 4u) : 0u;
    const std::uint32_t sold = m.load32(results + kSoldCount);
    if (!in_ram(hunter) || sold > kSlots) return false;
    std::array<std::uint32_t, kSlots> now{};
    for (std::uint32_t i = 0; i < kSlots; ++i) {
        const std::uint32_t id = m.load16(g + kPouch + i * 4u);
        if (id >= kItemCount) return false;
        if (id != 0u && (m.load8(kItems + id * kItemSize + kItemFlags) & kSupplied) == 0u) now[i] = id | (static_cast<std::uint32_t>(m.load16(g + kPouch + i * 4u + 2u)) << 16u);
    }
    // What is sold on return is out of the pouch already; for an abandoned quest the
    // game never pays it. Here it does, as after any other: its price, and that in points.
    std::uint32_t worth = 0;
    for (std::uint32_t i = 0; i < sold; ++i) {
        const std::uint32_t id = m.load16(results + kSold + i * 4u);
        if (id >= kItemCount) return false;
        worth += m.load32(kItems + id * kItemSize + kItemPrice) * m.load16(results + kSold + i * 4u + 2u);
    }
    std::uint32_t points = worth;
    for (std::uint32_t i = 0; i < 5u; ++i)
        if (m.load8(g + kMeal + i) == kSellsWell) { points = worth * 150u / 100u; break; }
    for (std::uint32_t i = 0; i < kSlots; ++i) m.store32(hunter + kStartPouch + i * 4u, now[i]);
    m.store32(results + kStartMoney, std::min(m.load32(g + kMoney) + worth, kMost));
    m.store32(results + kStartPoints, std::min(m.load32(g + kPoints) + points, kMost));
    g_abandoned = m.load8(g + kAbandoned);
    g_hundreds = m.load8(g + kHundreds);
    // The hunter's records: counted for every ending but an abandoned quest's.
    if (const std::uint32_t quest = m.load32(kQuest); in_ram(quest))
        for (std::uint32_t k = 0; k < kKinds; ++k) {
            for (const auto &[now_at, ever_at] : {std::pair{kSlainNow, kSlainEver}, std::pair{kCaughtNow, kCaughtEver}})
                if (const std::uint32_t more = m.load16(quest + now_at + k * 2u); more != 0u) {
                    m.store16(g + ever_at + k * 2u, static_cast<std::uint16_t>(std::min(m.load16(g + ever_at + k * 2u) + more, 9999u)));
                    std::fprintf(stderr, "[roam] %u of kind %u %s, on record\n", more, k, now_at == kSlainNow ? "slain" : "caught");
                }
            const std::uint32_t large = m.load16(quest + kLargestNow + k * 2u), small = m.load16(quest + kSmallestNow + k * 2u);
            const std::uint32_t large_ever = m.load16(g + kLargestEver + k * 2u), small_ever = m.load16(g + kSmallestEver + k * 2u);
            if (large > large_ever) m.store16(g + kLargestEver + k * 2u, static_cast<std::uint16_t>(large));
            if (small != 0u && (small_ever == 0u || small < small_ever)) m.store16(g + kSmallestEver + k * 2u, static_cast<std::uint16_t>(small));
            if (large > large_ever || (small != 0u && (small_ever == 0u || small < small_ever)))
                std::fprintf(stderr, "[roam] kind %u: sizes %u and %u on record (%u and %u before)\n", k, large, small, large_ever, small_ever);
        }
    guild_player_trip(m);
    std::fprintf(stderr, "[roam] kept:%s; %u z and %u points for what is sold on return\n", pouch(m, hunter + kStartPouch).c_str(), worth, points);
    return true;
}

// In the village, alone, with no quest accepted and none of the school's. In English
// (0 and 1) only: our words are, and the game's own would say all is taken back.
bool may_leave(const GuestMemory &m, std::uint32_t lobby) {
    const std::uint32_t g = m.load32(kGame), system = m.load32(kSystem);
    return gate_open() && g_set_up != nullptr && in_ram(g) && in_ram(system) && in_ram(lobby) && m.load16(g + kArea) == kVillageArea &&
           m.load32(system + kLanguage) < 2u && (m.load32(g + kSession) & 4u) == 0u && (m.load32(system + kNetwork) & 1u) == 0u && m.load8(lobby + kAcceptedByte) == 0u;
}

void write_text(GuestMemory &m, std::uint32_t at, std::string_view text);

// The gate's prompt, in the game's text: the same length, so it can be either.
void gate_words(GuestMemory &m, bool out) {
    constexpr std::string_view kWords[2] = {"Depart on a Quest", "Leave the Village"};
    static_assert(kWords[0].size() == kWords[1].size());
    static std::uint32_t at = 0u;
    static int looks = 0;
    const auto reads = [&](std::string_view text) {
        const std::uint8_t *is = at == 0u ? nullptr : m.raw_pointer(at, text.size() + 1u);
        return is != nullptr && is[text.size()] == 0u && std::string_view(reinterpret_cast<const char *>(is), text.size()) == text;
    };
    const std::string_view want = kWords[out ? 1 : 0];
    if (reads(want)) return;
    if (!reads(kWords[0]) && !reads(kWords[1])) {
        constexpr std::uint32_t kFrom = 0x09000000u, kLength = 0x00C00000u;
        const std::uint8_t *ram = out && looks < 8 ? m.raw_pointer(kFrom, kLength) : nullptr;
        if (ram == nullptr) return;
        ++looks;
        const std::size_t found = std::string_view(reinterpret_cast<const char *>(ram), kLength).find(std::string_view("Depart on a Quest", 18));
        if (found == std::string_view::npos) return;
        at = kFrom + static_cast<std::uint32_t>(found);
    }
    write_text(m, at, want);
}

// The gate is asked as the button goes down, by the hunter's own work (s2: the zone he
// stands in, its exit's number at +0x16). The answer is no: it opens the page.
void accepted_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t from = ctx.gpr[31], lobby = ctx.gpr[4];
    const bool open = (from == kPromptAsks || from == kGateAsks) && may_leave(rt.memory(), lobby);
    if (from == kPromptAsks) gate_words(rt.memory(), open);
    if (open) {
        ctx.gpr[2] = from == kPromptAsks ? 1u : 0u;
        if (const std::uint32_t zone = ctx.gpr[18]; from == kGateAsks && in_ram(zone)) {
            g_asked = true;
            g_lobby = lobby;
            g_zone = rt.memory().load16(zone + 0x16u);
        }
        ctx.pc = from;
        return;
    }
    g_accepted(rt, ctx);
}

void write_text(GuestMemory &m, std::uint32_t at, std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) m.store8(at + static_cast<std::uint32_t>(i), static_cast<std::uint8_t>(text[i]));
    m.store8(at + static_cast<std::uint32_t>(text.size()), 0u);
}

bool quest_done(const GuestMemory &m, std::uint32_t g, std::uint16_t quest) {
    for (std::uint32_t i = 0; i < 1024u; ++i) {
        const std::uint16_t id = m.load16(kKnownQuests + i * 2u);
        if (id == 60000u) break;
        if (id == quest) return (m.load8(g + kQuestsDone + i / 8u) & (1u << (i % 8u))) != 0u;
    }
    return false;
}

// Which quest is underneath: the monster a party from the village is after there,
// else one that lives in the region, else perhaps another that is passing through.
// Not one whose kind has died there with none come since. Some days, none.
std::uint16_t choose_quest(const GuestMemory &m, std::uint32_t g, const Place &place) {
    static const char *test = std::getenv("PSPRECOMP_MHFU_ROAM_QUEST");
    if (test != nullptr && *test != '\0') return static_cast<std::uint16_t>(std::strtoul(test, nullptr, 10));
    std::uint64_t dice = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) * 0x9E3779B97F4A7C15ull;
    const auto roll = [&dice](std::size_t sides) { dice ^= dice >> 29; dice *= 0xBF58476D1CE4E5B9ull; return static_cast<std::size_t>((dice >> 33) % sides); };
    std::vector<int> alive, dead;
    world_kinds(place.map, alive, dead);
    const auto has = [](const std::vector<int> &kinds, int kind) { return std::find(kinds.begin(), kinds.end(), kind) != kinds.end(); };
    std::vector<Bringer> living, others;
    for (const Bringer &b : place.bringers) {
        if (!quest_done(m, g, b.quest) || has(dead, b.kind)) continue;
        if (const Guild *guild = guild_live())
            for (const GuildParty &p : guild->parties)
                if (p.state == PartyState::Out && guild_hunt_map(p.hunt) == place.map && guild_targets()[static_cast<std::size_t>(p.hunt.target)].kind == b.kind) return b.quest;
        (has(alive, b.kind) ? living : others).push_back(b);
    }
    if (!living.empty() && roll(4) != 0) return living[roll(living.size())].quest;
    if (!others.empty() && roll(2) != 0) return others[roll(others.size())].quest;
    return place.gathering;
}

// The places the player knows: the Snowy Mountains at the door, and wherever a quest of
// the village's has been done. PSPRECOMP_MHFU_ROAM_PLACES (test): 1 all, 0 the first only.
std::vector<const Place *> known_places(const GuestMemory &m, std::uint32_t g) {
    static const char test = [] { const char *v = std::getenv("PSPRECOMP_MHFU_ROAM_PLACES"); return v != nullptr ? *v : '\0'; }();
    std::vector<const Place *> out;
    for (const Place &p : places())
        if (p.map == 0 || test == '1') out.push_back(&p);
        else if (test != '0' && (quest_done(m, g, p.gathering) || std::any_of(p.bringers.begin(), p.bringers.end(), [&](const Bringer &b) { return quest_done(m, g, b.quest); }) ||
                                 std::any_of(p.also.begin(), p.also.end(), [&](std::uint16_t q) { return quest_done(m, g, q); }))) out.push_back(&p);
    return out;
}

// What the village knows of the animals there. Not of one a party is just back from, until the Elder has heard.
void know(const GuestMemory &m, const Place &p, RoamRow &row) {
    const Guild *guild = guild_live();
    std::set<int> untold;
    if (guild != nullptr)
        for (const GuildParty &party : guild->parties)
            if (party.state == PartyState::Back && guild_hunt_map(party.hunt) == p.map) untold.insert(guild_targets()[static_cast<std::size_t>(party.hunt.target)].kind);
    for (const WildKnown &k : world_known(p.map, untold)) {
        const auto target = std::find_if(guild_targets().begin(), guild_targets().end(), [&](const GuildTarget &t) { return t.kind == k.kind; });
        const std::string name = target != guild_targets().end() ? target->brief : world_kind_name(k.kind);
        // What lives there only if a trip can bring it (choose_quest); what is gone also if its quest is not done yet.
        const bool gone = k.how == WildKnown::How::Gone;
        const bool met = std::any_of(p.bringers.begin(), p.bringers.end(), [&](const Bringer &b) { return b.kind == k.kind && (gone || quest_done(m, m.load32(kGame), b.quest)); });
        if (!name.empty() && met) (gone ? row.gone : row.lives).push_back(name + (k.how == WildKnown::How::Hurt ? " (hurt)" : ""));
    }
}

void ask_where(const GuestMemory &m) {
    std::vector<RoamRow> rows;
    const std::uint32_t g = m.load32(kGame);
    for (const Place *p : known_places(m, g)) {
        rows.push_back({hunt_maps()[static_cast<std::size_t>(p->map)].name, "", {}, {}});
        know(m, *p, rows.back());
        int many = 0, parties = 0;
        std::vector<int> alive, dead;
        world_kinds(p->map, alive, dead);
        if (const Guild *guild = guild_live())
            for (const GuildParty &party : guild->parties) {
                if (party.state != PartyState::Out || guild_hunt_map(party.hunt) != p->map) continue;
                many += static_cast<int>(std::count_if(guild->hunters.begin(), guild->hunters.end(), [&](const GuildHunter &h) { return h.party == party.id && h.along; }));
                const GuildTarget &target = guild_targets()[static_cast<std::size_t>(party.hunt.target)];
                // What they are after is said only if it would be there (choose_quest).
                const bool there = std::any_of(p->bringers.begin(), p->bringers.end(), [&](const Bringer &b) { return b.kind == target.kind && quest_done(m, g, b.quest); }) && std::find(dead.begin(), dead.end(), target.kind) == dead.end();
                rows.back().there = std::to_string(many) + (++parties > 1 ? ", " + std::to_string(parties) + " parties" : there ? std::string(", ") + target.brief : "");
            }
    }
    roam_page_show(rows, 0);
}

// The gate's own way out, as if it had been told that a quest is accepted.
void go(GuestMemory &m, int row) {
    const auto known = known_places(m, m.load32(kGame));
    if (row < 0 || row >= static_cast<int>(known.size()) || !may_leave(m, g_lobby) || g_leave == nullptr) return;
    g_place = known[static_cast<std::size_t>(row)];
    g_go = true;
    call_game(*g_runtime, kLeave, {g_lobby, g_zone});
    g_go = false;
}

void leave_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    g_next = g_go && g_place != nullptr;
    if (g_next) {
        const std::uint32_t g = m.load32(kGame);
        g_quest = choose_quest(m, g, *g_place);
        m.store16(g + kQuestId, g_quest);
        m.store32(g + kFeePaid, 0u);
        const char *name = hunt_maps()[static_cast<std::size_t>(g_place->map)].name;
        write_text(m, g + kName, name);
        std::fprintf(stderr, "[roam] out of the gate with no quest: %s (quest %u underneath)\n", name, g_quest);
    } else asks_at_gate(m, ctx.gpr[4]);
    g_leave(rt, ctx);
}

// The quest's file, before the game reads it. False: it is not what it should be, and stays as it is.
bool change_file(GuestMemory &m, bool own_words) {
    const std::uint32_t card = m.load32(kFile), program = m.load32(kFile + 0x10u), supplies = m.load32(kFile + 8u);
    if (card >= kFileRoom || program >= kFileRoom || supplies >= kFileRoom) return false;
    std::uint32_t wait = 0, limit = 0;
    for (std::uint32_t i = 0; i < 32u && wait == 0u; ++i) {
        const std::uint32_t step = kFile + program + i * 8u;
        if (m.load16(step) == kUntilGoal) wait = step;
        if (m.load16(step) == kLimitSaid) limit = step;
    }
    if (wait == 0u) return false;
    if (limit != 0u) m.store16(limit, kLimit);
    m.store16(wait, kForEver);
    const std::uint32_t c = kFile + card;
    m.store32(c + 0x04u, 0u);   // the fee
    m.store32(c + 0x08u, 0u);   // the reward
    m.store32(c + 0x0Cu, 0u);   // what a faint costs of it
    m.store32(c + 0x10u, kFullClock);
    m.store32(c + 0x20u, 0u);   // the two goals
    m.store32(c + 0x28u, 0u);
    // No ticket to deliver among the supplies.
    if (supplies != 0u) {
        std::uint32_t to = kFile + supplies;
        for (std::uint32_t i = 0; i < 32u; ++i) {
            const std::uint32_t item = m.load32(kFile + supplies + i * 4u);
            if ((item & 0xFFFFu) == 0u) break;
            if ((item & 0xFFFFu) == kTicket) continue;
            m.store32(to, item);
            to += 4u;
        }
        m.store32(to, 0u);
    }
    if (!own_words) return true;
    // Title, goal, failure, what it is, monsters, client.
    const std::string_view kWords[6] = {g_place->title, "None. Go where you like", "None",
                                                   "No quest and no hurry.\nTo go back to the village,\nchoose Return Home in the\nmenu. What you found is\nyours to keep.",
                                                   "Whatever lives there", "Nobody"};
    const std::uint32_t language = m.load32(m.load32(kSystem) + kLanguage), tables = m.load32(c + 0x14u);
    if (language >= 8u || tables >= kFileRoom) return true;
    std::uint32_t at = kOwnText + 0x20u;
    m.store32(kFile + tables + language * 4u, kOwnText);
    for (std::uint32_t i = 0; i < 6u; ++i) {
        m.store32(kFile + kOwnText + i * 4u, at);
        write_text(m, kFile + at, kWords[i]);
        at += static_cast<std::uint32_t>(kWords[i].size() + 4u) & ~3u;
    }
    return true;
}

void set_up_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t g = m.load32(kGame);
    const bool out = g_next && g_place != nullptr && in_ram(g) && m.load16(g + kQuestId) == g_quest;
    g_next = g_on = g_refreshed = false;
    if (out || every_quest()) {
        g_on = change_file(m, out);
        std::fprintf(stderr, "[roam] quest %u: %s\n", in_ram(g) ? m.load16(g + kQuestId) : 0u, g_on ? "no goal, no end" : "not a file we know, left as it is");
    } else asks_set_up(m);
    g_set_up(rt, ctx);
}

void fainted_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (!g_on) { g_fainted(rt, ctx); return; }
    std::fprintf(stderr, "[roam] fainted: back to the camp, and nothing lost\n");
    ctx.gpr[2] = 0u;
    ctx.pc = ctx.gpr[31];
}

// "Reward decreased by 0z."
void faint_said_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (!g_on) { g_faint_said(rt, ctx); return; }
    ctx.pc = ctx.gpr[31];
}

// The menu's words for the way home. They come with the field's program, a moment after
// the hunter does; found once, they are put back when the trip is over.
// `find`: how each begins; the game's own is kept from memory, to its end.
struct Words { std::string_view find, now; std::uint32_t at{0u}; std::string was{}; };
Words g_words[] = {
    {std::string_view("Abandon Quest\0-", 15), "Return Home"},
    {"Abandon Quest\xE3\x80\x8B~C00\n\n",
     "Return Home\xE3\x80\x8B~C00\n\n You go back to the village.\n What you have found is\n yours to keep. Supplies are\n left behind.\n Is this OK?"},
};
bool g_worded = false;
unsigned g_looks = 0;

void put_words(GuestMemory &m) {
    constexpr std::uint32_t kFrom = 0x09000000u, kLength = 0x00C00000u;
    const std::uint8_t *ram = m.raw_pointer(kFrom, kLength);
    if (g_worded || g_looks >= 30u || ram == nullptr) return;
    ++g_looks;
    const std::string_view all(reinterpret_cast<const char *>(ram), kLength);
    for (Words &w : g_words) {
        const std::size_t at = all.find(w.find);
        w.at = at == all.npos ? 0u : kFrom + static_cast<std::uint32_t>(at);
        w.was = at == all.npos ? std::string() : std::string(all.substr(at, std::min(all.find('\0', at), at + 400u) - at));
        if (w.was.size() < w.now.size()) w.at = 0u;   // ours would not fit
        if (w.at == 0u) {
            if (g_looks == 30u) std::fprintf(stderr, "[roam] the menu's words were not found: they stay\n");
            return;
        }
    }
    for (const Words &w : g_words) write_text(m, w.at, w.now);
    g_worded = true;
    std::fprintf(stderr, "[roam] the menu says Return Home\n");
}
void words_back(GuestMemory &m) {
    g_looks = 0;
    if (!g_worded) return;
    g_worded = false;
    for (Words &w : g_words) {
        const std::uint8_t *is = w.at == 0u ? nullptr : m.raw_pointer(w.at, w.now.size() + 1u);
        if (is == nullptr || std::string_view(reinterpret_cast<const char *>(is), w.now.size()) != w.now || is[w.now.size()] != 0u) continue;
        write_text(m, w.at, w.was);
    }
}

void hook(psprecomp::Runtime &rt, std::uint32_t at, Function with, Function &original, const char *name) {
    const Function now = rt.function_at(at);
    if (now == nullptr || now == with) return;
    original = now;
    rt.register_function(at, with, name);
    rt.set_guest_hook(at, true);
}

} // namespace

void roam_overlay_loaded(std::uint32_t base) {
    if (base != kPrograms || g_runtime == nullptr || std::strstr(resident_overlay(0), "lobby_task") == nullptr) return;
    g_next = g_asked = false;
    roam_page_close();
    if (!gate_open()) return;
    hook(*g_runtime, kAccepted, accepted_hook, g_accepted, "mhfu_roam_accepted");
    hook(*g_runtime, kLeave, leave_hook, g_leave, "mhfu_roam_leave");
}

bool roaming() { return g_on; }
std::uint32_t roam_language(const GuestMemory &m) {
    const std::uint32_t system = m.load32(kSystem);
    return in_ram(system) ? std::min(m.load32(system + kLanguage), 8u) : 8u;
}
bool roam_gate_holds(const GuestMemory &m) { return gate_open() && g_leave != nullptr && g_set_up != nullptr && roam_language(m) < 2u && (m.load32(m.load32(kSystem) + kNetwork) & 1u) == 0u; }
std::set<int> roam_known_maps(const GuestMemory &m) {
    std::set<int> out;
    if (const std::uint32_t g = m.load32(kGame); in_ram(g)) for (const Place *p : known_places(m, g)) out.insert(p->map);
    return out;
}

bool village_quest_done(const GuestMemory &m, std::uint16_t quest) {
    const std::uint32_t g = m.load32(kGame);
    return in_ram(g) && quest_done(m, g, quest);
}
bool roam_kept() { return g_refreshed; }

void install_roam_hooks(psprecomp::Runtime &rt) {
    if (g_put_aside != nullptr) return;
    const auto put_aside = rt.function_at(kPutAside), log = rt.function_at(kLog);
    if (put_aside == nullptr || log == nullptr) { std::fprintf(stderr, "[roam] the game's code is not where it was: no roaming\n"); return; }
    g_runtime = &rt;
    g_put_aside = put_aside;
    g_log = log;
    rt.register_function(kPutAside, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
        if (g_on && ctx.gpr[31] == kPutAsideFrom) {
            GuestMemory &m = r.memory();
            const std::uint32_t g = m.load32(kGame);
            if (in_ram(g) && m.load8(g + kState) == kGivenUp) {
                note(m, "going home");
                g_refreshed = keeps() && refresh(m);
            }
        }
        g_put_aside(r, ctx);
    }, "mhfu_roam_put_aside");
    rt.set_guest_hook(kPutAside, true);
    rt.register_function(kLog, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
        if (g_on && g_refreshed && ctx.gpr[31] == kLogFrom) {
            GuestMemory &m = r.memory();
            m.store8(m.load32(kGame) + kAbandoned, g_abandoned);
            m.store8(m.load32(kGame) + kHundreds, g_hundreds);   // told by the next one that is written
            std::fprintf(stderr, "[roam] not counted as an abandoned quest, not in the hunting log\n");
            ctx.pc = ctx.gpr[31];
            return;
        }
        g_log(r, ctx);
    }, "mhfu_roam_log");
    rt.set_guest_hook(kLog, true);
    hook(rt, kSetUp, set_up_hook, g_set_up, "mhfu_roam_set_up");
    hook(rt, kFainted, fainted_hook, g_fainted, "mhfu_roam_fainted");
    hook(rt, kFaintSaid, faint_said_hook, g_faint_said, "mhfu_roam_faint_said");
}

void roam_gate_vblank(GuestMemory &m, bool hunt, std::uint32_t hunter) {
    const bool asked = std::exchange(g_asked, false);
    if (asked && !hunt && hunter != 0u && may_leave(m, g_lobby)) ask_where(m);
    if (hunt || (roam_page_open() && !may_leave(m, g_lobby))) roam_page_close();
    if (const int row = roam_page_vblank(m); row >= 0) go(m, row);
}

void roam_vblank(GuestMemory &m, bool hunt, std::uint32_t hunter, const std::vector<std::uint32_t> &monsters, unsigned long long vblank) {
    if (!g_on) return;
    const std::uint32_t quest = m.load32(kQuest), g = m.load32(kGame);
    if (hunter == 0u || !in_ram(quest) || !in_ram(g)) return;
    static bool out = false;
    if (!hunt) {
        note(m, "home");
        words_back(m);
        g_on = out = false;
        return;
    }
    const std::uint8_t state = m.load8(g + kState);
    if (!out) {
        out = true;
        note(m, "setting out");
    }
    if (vblank % 60 == 0) put_words(m);
    if (state == kRunning) {
        // The clock runs (the wild and the other hunters live by it), but never out.
        const std::uint32_t left = m.load32(quest + kLeft), screen = m.load32(kScreenClock);
        if (left < kLowClock) {
            m.store32(quest + kLeft, left + (kFullClock - kLowClock));
            if (in_ram(screen)) m.store32(screen + kScreenLeft, left + (kFullClock - kLowClock));
        }
    }
    static std::uint32_t was = 0xFFu;
    if (state != was || vblank % 600 == 0) {
        std::string about;   // kind@area of each monster
        for (const std::uint32_t o : monsters) about += " " + std::to_string(m.load8(o + 0x1E8u)) + "@" + std::to_string(m.load16(o + 0x29Au));
        std::fprintf(stderr, "[roam] vblank %llu: quest state %u, step %d, %u s left; about:%s\n", vblank, state, static_cast<std::int16_t>(m.load16(quest + kStep)),
                     m.load32(quest + kLeft) / kSecond, about.c_str());
    }
    was = state;
}

} // namespace mhfu
