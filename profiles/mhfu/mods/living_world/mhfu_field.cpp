// Hunters met on a quest. See mhfu_field.hpp.

#include "mhfu_field.hpp"

#include "mhfu_bodies.hpp"
#include "mhfu_fishing.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_maps.hpp"
#include "mhfu_answers.hpp"
#include "mhfu_moves.hpp"
#include "mhfu_world.hpp"
#include "mod_hooks.hpp"
#include "nav/nav_grid.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"
#include "safe_file.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <map>
#include <set>
#include <sstream>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;
using By = GuildHunt::By;

// The game's hunters by number (list, 0 to 5), 0 where there is none. A monster
// asks it for four every step: how far, at what angle, seen or not (its own
// +0x658, +0x698 and +0x6D8, written at 0x09ACCBF8); so does the loop over the
// live attacks (0x09C41F58). Only the monsters' code gets our hunters from it:
// to the quest, the screen and the party they are not there.
constexpr std::uint32_t kHunterAt = 0x088DCEBCu, kMonsterCode = 0x09AA0000u, kMonsterCodeEnd = 0x09C00000u, kAttackLoop = 0x09C421C4u;
// (attack, its owner, who is hit, where): the blow is booked with both; and
// (_, attack, owner, who is hit): what the one hit does about it.
constexpr std::uint32_t kBlowLands = 0x09C43000u, kBlowAnswer = 0x09C2C370u;
// (attack, owner, monster, where, place record, point): the same for a monster.
constexpr std::uint32_t kShotLands = 0x09C43558u;
// The live attacks: [kAttacks] + 0x502C the first, +4 the next. An arrow or a
// bullet is one of them, flying: whose it is, its place, and its speed a game
// frame (two vblanks), pulled down by +0xB4 each time.
constexpr std::uint32_t kAttacks = 0x09C190D0u, kFirstAttack = 0x502Cu;
constexpr std::uint32_t kShotKind = 0xCu, kShotOwnerKind = 0xFu, kShotOwner = 0x10u, kShotShape = 0x34u, kShotAt = 0x40u, kShotSpeed = 0xA0u, kShotPull = 0xB4u;
// The game's own: the bow is let go (_, hunter), a gun fires (attacks, hunter,
// ammunition, muzzle bone, 0; f12 1.0). The arrow's or bullet's looks, sound
// and flight are theirs.
constexpr std::uint32_t kBowShoots = 0x09B652F8u, kGunShoots = 0x09B63810u, kMuzzleBone = 0xEu;
// An arrow asks for its owner by number as it sets off (the caller has it in s3);
// ours have the player's.
constexpr std::uint32_t kArrowOwner = 0x09B8D138u;
constexpr std::uint32_t kObjGun = 0x4EAu, kObjAmmo = 0x55Cu, kObjCharge = 0x60Eu, kObjAimHeading = 0x320u, kObjAimPitch = 0x67Eu;
constexpr std::uint32_t kGunTable = 0x08960CBCu, kGunTableEnd = 0x08963374u, kGunRecord = 28u;

constexpr std::uint32_t kObjAt = 0x40u, kObjKind = 0x1E8u, kObjFacing = 0x1F4u, kObjArea = 0x29Au, kObjHp = 0x2E4u;
constexpr std::uint32_t kObjBlows = 0x33Eu, kObjBlowNext = 0x398u;   // the attacks that hit it, 16 numbers in turn
constexpr std::uint32_t kObjUnhurt = 0x35Eu;                          // no attack touches it while this is not 0
constexpr std::uint32_t kObjState = 0x410u, kDrawnBit = 0x8u;
// A bomb of the player's adds 80 to how drugged a monster is; at the limit its
// condition turns to 1 (asleep), and if it is in a trap then and weak enough,
// it is caught some seconds later. A blow in between wakes it.
constexpr std::uint32_t kObjTrapped = 0x5F2u, kObjPit = 0x5F0u;          // u8, not 0: in a shock trap; a pitfall
constexpr std::uint32_t kObjDrugged = 0x44Cu, kObjDrugLimit = 0x450u;    // u16
constexpr std::uint32_t kObjCondition = 0x521u, kObjConditionDue = 0x522u;
constexpr std::uint32_t kObjBalls = 0x4A0u;                           // two balls attacks are tested against: x y z _ r
constexpr float kTurn = 6.2831853f;
// Where a monster can be hit: 40 bytes a place (s16 bone, 1 = not a ball, s16
// how hard it is there, s16 part; then its radius and two points on the bone),
// a list for each kind. The bones: 592 bytes each, the matrix at +0xD0.
constexpr std::uint32_t kPlaces = 0x09BB8AB0u, kPlacesPerKind = 464u, kPlaceSize = 0x28u;
constexpr std::uint32_t kObjMotion = 0x324u;
constexpr std::uint32_t kObjBones = 0x190u, kBoneSize = 592u, kBoneMatrix = 0xD0u;
// What a hunter's blow leaves on a monster (0x09C43558). Its own step (0x09A82CA0)
// then takes the parts' damage off its health, and flinches or breaks by it.
constexpr std::uint32_t kObjPartDamage = 0x3B8u, kObjHitBy = 0x3CAu, kObjWasHit = 0x285u, kObjHitPart = 0x286u, kObjLastBlow = 0x2F0u;
// (hunter, 0, which, bone, 0; f12 its size): the light round one who has drunk; 0 is the potion's green.
constexpr std::uint32_t kDrinkGlow = 0x09C60DA0u;
constexpr std::uint32_t kBloodAt = 0x09C7BCA8u, kBloodFrom = 0x09C7B688u;   // (monster, place, 2 or 5, how much, kind, 1, size); (monster, bone, 0, how much, place, 1, size)

float loadf(const GuestMemory &m, std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); }
void storef(GuestMemory &m, std::uint32_t a, float v) { m.store32(a, std::bit_cast<std::uint32_t>(v)); }

// The common motions, as filmed one by one (LEARNINGS, 2026-12-22).
// (2 is the village's walk: kept_walk. A hunt has only 49, the crouched one.)
constexpr int kIdle = 1, kWalk = 2, kRun = 3, kGather = 405, kMine = 415, kNet = 418, kDrink = 406, kDrunk = 407, kCheers = 622;
constexpr int kReady = 1001, kRunDrawn = 1004;
// A vblank: the player's run; a walk, as much ground as the motion's planted foot covers (measured on the
// bones, 2026-12-29; at 1.9 with legs for 1.5 the feet slipped back under them); at 4 one becomes the other.
constexpr float kRunPace = 8.0f, kStroll = 2.6f, kWalkSteps = 2.6f, kBreaksIntoRun = 4.0f;
constexpr std::uint32_t kChannels = 0x80u, kChannelStep = 0x14u;   // 64 bytes each: its time at +0x10, what it gains a frame at +0x14 (+0x18: where a motion that repeats begins again)
constexpr float kPlayStep = 2.0f, kToolStep = 2.2f;   // what it gains when played (0x08864274); with a pickaxe or a net in hand (0x09AA0FCC)
// What a hunter's motion sounds and looks like, at its moments (hunter), once a frame of the game: the
// swing, what it wears (0x09C4B2D4 on for 415). The game calls it for its own hunters only.
// It first goes through the record of the weapon at rest (+0x7F4), which ours have only once
// carry_weapon() has been at work: an empty one until then.
constexpr std::uint32_t kMotionHeard = 0x09C48C78u, kObjMoments = 0x7F4u;
// The sparks and chips where a pickaxe lands: (place, 7, facing), 120 before the hunter, when the motion is at 48.
constexpr std::uint32_t kSparks = 0x09C59358u;
constexpr float kPickLands = 48.0f, kPickReach = 120.0f;
constexpr int kWaitsFor = 2400;   // the others, while one fishes
constexpr int kGatherFor = 248, kMineFor = 148, kNetFor = 168, kDrinkFor = 82, kDrunkFor = 130;   // as the player's potion (402 is a meal, and the hand on the belly)

struct Swing { int motion, length; };
struct Weapon { int kind; float reach; std::array<Swing, 4> swings; int clip = 0; };   // clip: how many shots before it reloads (a bow: before it moves)
constexpr int kBow = 10;
constexpr int kBowDraw = 1405, kBowDrawFor = 42, kReload = 1404, kReloadFor = 124, kGunShotAt = 8;
constexpr float kTooClose = 260.0f;   // from its skin: an archer steps back
// Reach from the hunter's middle; an archer's or gunner's is how far it shoots.
const Weapon kWeapons[] = {
    {0, 170.0f, {{{1401, 106}, {1404, 112}, {1411, 52}, {1415, 104}}}},
    {2, 130.0f, {{{1401, 124}, {1402, 174}, {1405, 138}, {1408, 114}}}},
    {3, 210.0f, {{{1401, 60}, {1403, 82}, {1404, 86}, {1411, 82}}}},
    {4, 100.0f, {{{1401, 60}, {1402, 56}, {1403, 112}, {1404, 86}}}},
    {6, 100.0f, {{{1401, 56}, {1402, 72}, {1403, 144}, {1405, 72}}}},
    {7, 170.0f, {{{1401, 150}, {1402, 160}, {1403, 98}, {1405, 130}}}},
    {8, 150.0f, {{{1401, 104}, {1402, 104}, {1404, 76}, {1410, 120}}}},
    {9, 200.0f, {{{1401, 84}, {1402, 88}, {1403, 94}, {1405, 106}}}},
    {kBow, 1000.0f, {{{1415, 32}, {1415, 32}, {1415, 32}, {1415, 32}}}, 4},
    {1, 1000.0f, {{{1405, 54}, {1405, 54}, {1405, 54}, {1405, 54}}}, 6},
    {5, 1100.0f, {{{1405, 54}, {1405, 54}, {1405, 54}, {1405, 54}}}, 4},
};
// Of an attack: how hard (0: it wounds nobody), what it does (mhfu_answers.hpp), its weight.
constexpr std::uint32_t kShotPower = 0x1Eu, kShotDoes = 0x1Fu, kShotWeight = 0x24u;
// PSPRECOMP_MHFU_FIELD_ANSWERS=0 (the control): every blow is a wound, roars too.
bool answers_on() {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_ANSWERS"); return v != nullptr && *v == '0'; }();
    return !off;
}
// What they know of the monsters' moves (mhfu_moves.hpp): what came with the
// program, and all that has been seen since.
MoveBook g_book;
// The player's ways out: a roll (62 vblanks, 480 units) or, with a lance, a hop
// back (44, 233); nothing hits for the first 12 of either. The guards: up, held,
// down. Not every weapon has one.
constexpr int kRoll = 28, kRollFor = 62, kHop = 1016, kHopFor = 44, kUntouched = 12;
struct Guard { int kind, up, up_for, held, down, down_for; };
const Guard kGuards[] = {{0, 1412, 20, 1412, 1414, 36}, {3, 1005, 26, 1006, 1007, 30}, {4, 1005, 20, 1006, 1007, 20}, {9, 1005, 26, 1006, 1007, 30}};
const Guard *guard_of(int kind) {
    for (const Guard &g : kGuards) if (g.kind == kind) return &g;
    return nullptr;
}
// Taking the weapon out and putting it away, standing, by class (0 to 10):
// vblanks, as recorded of the player with each (runs dr_c0 to dr_c10).
constexpr int kTakeOut = 1002, kPutAway = 1003;
constexpr int kTakeOutFor[] = {48, 126, 82, 90, 24, 44, 34, 74, 92, 94, 78}, kPutAwayFor[] = {62, 122, 76, 94, 48, 68, 54, 68, 80, 94, 86};
// Putting it away on the run is another motion for most.
constexpr int kPutAwayRun[] = {1017, 1009, 1009, 1009, 1009, 1009, 1009, 1005, 1003, 1009, 1005}, kPutAwayRunFor[] = {78, 110, 80, 102, 62, 62, 62, 78, 74, 102, 112};
constexpr float kStep = 75.0f, kStepRun = 187.0f;   // how far on it goes meanwhile
// As near as this to the monster they take it out; further than that, away.
constexpr float kTakeOutAt = 600.0f, kPutAwayAt = 1000.0f;
constexpr int kGuardCounts = 4;   // vblanks until a raised guard holds
bool lance(int kind) { return kind == 3 || kind == 9; }
// How far from a monster's middle its body reaches, about.
float girth(int kind) {
    switch (kind) {
        case 77: return 170.0f;
        case 48: return 260.0f;
        case 51: return 220.0f;
        case 15: return 220.0f;
        case 26: return 330.0f;
        case 75: return 330.0f;
        case 27: case 28: case 31: return 170.0f;
        case 6: return 230.0f;
        case 22: return 260.0f;
        case 1: case 11: return 280.0f;
        case 17: return 340.0f;
        case 52: return 240.0f;
        case 82: return 230.0f;
        case 81: return 320.0f;
        default: return 200.0f;
    }
}

struct Place { float x, y, z, r; int bone, part; };
// The body of a monster as it stands now. The list of a big one is in its own
// overlay (Khezu 0x09D2F970, Tigrex 0x09D58DD0). Without a list: one ball.
void places_of(const GuestMemory &m, std::uint32_t monster, std::vector<Place> &out) {
    const std::uint32_t bones = m.load32(monster + kObjBones);
    std::uint32_t at = m.load32(kPlaces + m.load8(monster + kObjKind) * kPlacesPerKind + 0x50u);
    if (at < 0x09A00000u || at >= 0x0A000000u || bones < 0x08800000u || bones >= 0x0C000000u) return;
    for (int n = 0; n < 40 && static_cast<std::int16_t>(m.load16(at)) >= 0; ++n, at += kPlaceSize) {
        const int bone = m.load16(at);
        if (bone >= 0x7D || m.load16(at + 2u) != 0u || !(loadf(m, at + 0xCu) > 0.0f)) continue;
        const std::uint32_t mat = bones + static_cast<std::uint32_t>(bone) * kBoneSize + kBoneMatrix;
        for (std::uint32_t p = 0x10u; p <= 0x1Cu; p += 0xCu) {
            const float px = loadf(m, at + p), py = loadf(m, at + p + 4u), pz = loadf(m, at + p + 8u);
            if (p != 0x10u && px == 0.0f && py == 0.0f && pz == 0.0f) continue;   // one point only
            const auto on = [&](std::uint32_t k) { return px * loadf(m, mat + k) + py * loadf(m, mat + 0x10u + k) + pz * loadf(m, mat + 0x20u + k) + loadf(m, mat + 0x30u + k); };
            out.push_back({on(0u), on(4u), on(8u), loadf(m, at + 0xCu), bone, m.load16(at + 6u) & 7});
        }
    }
}
// The shape of one of its live attacks as it stands now: such a list too, but
// with 1 at +2 for a thick line between the two points. Bone 0x7D joins two
// entries; 0x7E and 0x7F are no bone but the attack's own spot.
void shape_of(const GuestMemory &m, std::uint32_t monster, std::uint32_t attack, std::vector<Place> &out) {
    const std::uint32_t bones = m.load32(monster + kObjBones);
    std::uint32_t at = m.load32(attack + kShotShape);
    if (at < 0x09A00000u || at >= 0x0A000000u || at % 4u != 0u || bones < 0x08800000u || bones >= 0x0C000000u) return;
    for (int n = 0; n < 24 && static_cast<std::int16_t>(m.load16(at)) >= 0; ++n, at += kPlaceSize) {
        const int bone = m.load16(at);
        const float r = loadf(m, at + 0xCu);
        if (bone == 0x7D || bone > 0x7F || !(r > 0.0f) || r > 1500.0f) continue;
        const float a[3] = {loadf(m, at + 0x10u), loadf(m, at + 0x14u), loadf(m, at + 0x18u)}, b[3] = {loadf(m, at + 0x1Cu), loadf(m, at + 0x20u), loadf(m, at + 0x24u)};
        const int parts = m.load16(at + 2u) == 1u ? 4 : 0;
        for (int k = 0; k <= parts; ++k) {
            const float s = parts == 0 ? 0.0f : static_cast<float>(k) / static_cast<float>(parts), p[3] = {a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, a[2] + (b[2] - a[2]) * s};
            if (bone >= 0x7E) {
                const bool own = loadf(m, attack + kShotAt) != 0.0f || loadf(m, attack + kShotAt + 8u) != 0.0f;
                const std::uint32_t from = own ? attack + kShotAt : monster + kObjAt;
                out.push_back({loadf(m, from) + p[0], loadf(m, from + 4u) + p[1], loadf(m, from + 8u) + p[2], r, bone, 0});
                continue;
            }
            const std::uint32_t mat = bones + static_cast<std::uint32_t>(bone) * kBoneSize + kBoneMatrix;
            const auto on = [&](std::uint32_t c) { return p[0] * loadf(m, mat + c) + p[1] * loadf(m, mat + 0x10u + c) + p[2] * loadf(m, mat + 0x20u + c) + loadf(m, mat + 0x30u + c); };
            out.push_back({on(0u), on(4u), on(8u), r, bone, 0});
        }
    }
}
void body_of(const GuestMemory &m, std::uint32_t monster, std::vector<Place> &out) {
    out.clear();
    places_of(m, monster, out);
    if (!out.empty()) return;
    const float r = girth(m.load8(monster + kObjKind)) * 0.5f;
    out.push_back({loadf(m, monster + kObjAt), loadf(m, monster + kObjAt + 4u) + r, loadf(m, monster + kObjAt + 8u), r, 0, 0});
}
// The place nearest to a point, and how far off its skin is.
const Place *nearest(const std::vector<Place> &body, float x, float y, float z, float &gap) {
    const Place *best = nullptr;
    for (const Place &p : body) {
        const float d = std::sqrt((p.x - x) * (p.x - x) + (p.y - y) * (p.y - y) + (p.z - z) * (p.z - z)) - p.r;
        if (best == nullptr || d < gap) { best = &p; gap = d; }
    }
    return best;
}
// How far the body reaches from its middle that way.
float extent(const std::vector<Place> &body, float x, float z, float angle, float least) {
    const float ux = std::sin(angle), uz = std::cos(angle);
    float far = least;
    for (const Place &p : body) {
        const float dx = p.x - x, dz = p.z - z;
        if (std::fabs(dx * uz - dz * ux) < p.r + 40.0f) far = std::max(far, dx * ux + dz * uz + p.r);
    }
    return far;
}

enum class Do { Away, Come, TakeOut, PutAway, Ready, Draw, Swing, Reload, Dodge, Guard, Lower, Stagger, Thrown, Cower, Retreat, Drink, Fallen, Cheer, Leave, Pose, Gather };

// On a ledge: up it (a hop onto a low one; a leap, the hands on its edge, and
// the pull up) or down (the jump and the landing).
struct Ledge {
    enum class Move { None, Hop, Leap, Hang, Pull, Jump, Land } move = Move::None;
    int t = 0;
    float in_x = 0, in_z = 0;     // the way on
    float from = 0, to = 0, fall = 0;
    float at_x = 0, at_z = 0;     // the edge
};
// What it has seen the monster begin, and what it makes of it.
struct Reading {
    enum class Plan { None, Dodge, Guard } plan = Plan::None;
    const Move *move = nullptr;
    long long since = -1;         // when the move began
    int sees = 0, off = 0;        // vblanks into it when seen; how far off its timing is
    int alarm = -1;               // a new one's false alarm: then, whether it comes here or not
    bool wrong = false;           // the wrong way
    long long again = 0;          // it did not come here: when to look again (0: decided)
};
struct FieldHunter {
    HunterBody body;
    int guild = 0, party = -1;    // its number in the guild
    const Weapon *weapon = nullptr;
    float x = 0, y = 0, z = 0, facing = 0;
    int motion = kIdle;
    Do doing = Do::Away;
    int t = 0;                    // vblanks at it
    int wait = 0, swings = 0;     // until the next swing; how many before it moves on
    int loaded = 0, missed = 0;   // shots left in the gun; shots in a row that hit nothing
    float stand = 0;              // how far from its skin an archer or gunner stands
    const Swing *swing = nullptr;
    float angle = 0;              // its side of the monster
    float push_x = 0, push_z = 0; // thrown that way
    int pushed = 0;               // Guard: slides back for so long
    Answer answer;                // Stagger, Thrown, Cower, Fallen: to the blow
    float lift = 0;               // so high over the ground, flung up
    float to_x = 0, to_y = 0, to_z = 0;   // Retreat, Leave
    struct Stop { host::Vec3 place, plant, look; int motion; };   // where it stands, the floor there, what it looks at, how it takes it
    std::vector<Stop> stops;      // Leave: what grows by the way, to look at first
    int picks = 0;                // Gather: so many more times
    // Leave: with the others of its party.
    bool calm = false;            // nobody is after them, nor they after anything
    float pace = 0, heading = 0;  // how fast; which way the party goes (it turns slower than the hunter)
    float squeeze = 1.0f;         // how far to the side there is room, of its own place; 0: none, behind the first
    int looked = 0;               // vblanks since it looked
    bool leads = false;           // the others keep to it
    int around = 0;               // something is in its way to its place: so long along a path
    int hold = 0;                 // lets the others come by: so long yet
    int alone = 0;                // found no way to the first of them: by itself so long
    int below = 0;                // waits below a ledge that another climbs
    bool catches_up = false;
    int gathers = 0;              // Gather: with this motion
    Fishing line;                 // ... and that with a rod
    float heard = -1.0f;          // the motion's time when its sounds were last asked for
    int told_motion = 0;          // (the log's)
    int safe = 0;                 // no blow touches it for so long
    long long blow_at = 0;        // when it last hurt the monster
    double owed = 0;              // parts of a point of its health
    std::vector<host::Vec3> path;
    std::size_t step = 0;
    int path_age = 1000, lost = 0;
    Ledge ledge;
    Reading reading;
    float way_x = 0, way_z = 0;   // Dodge: that way
    bool in_hand = false;         // the weapon: in its hand, or on its back
    bool seen_in_hand = false;    // where the game draws it: half way through taking it out it changes over
    bool told = false;            // struck with it on its back (never, a check)
    Do then = Do::Come;           // TakeOut, PutAway: what comes after
    int far = 0;                  // vblanks it has been far from the monster
    int hands_free = 0;           // a ledge ahead: it stays away for so long
    int eye = 0;                  // how well it reads this monster, 0 to 100
    bool counters = false;        // it got away: straight back at it
    int no_way = 0;               // tries in a row that found no way
    int gone = 0;                 // looks since its party went home, and it out of sight
    int play_every = 0;           // Pose: the next motion every so many vblanks
};

struct BackWay { int to; host::Vec3 at; };   // an exit to come in and leave by
struct PartyHere {
    int party = -1;
    std::uint32_t monster = 0;    // the game's, when the quest has the one they hunt
    int full = 0;                 // its health at the start, all of it
    int area = -1;                // where the game last had it
    int health = 0;               // the guild's figure when last compared
    int left = 0;                 // the game's figure, as we last saw or set it
    int part = 0;                 // of the player's share, not yet a thousandth
    int coming = 0;               // of the party's blows, not yet off its health
    long long struck = 0;         // when the last of them landed
    std::vector<Place> body;
    int motion = -1, before = -1; // the move it is in, the one before; since when, from where, looking where
    long long motion_at = 0;
    float from_x = 0, from_z = 0, from_facing = 0;
    float pace = 1.0f;            // 1 its slowest, less in a rage
    bool on_screen = false;
    bool crossing = false;        // seen looking for it, theirs is not on this quest
    int waits = -1;               // on this visit of the player's (g_visit) it waits to come in by one of `backs`
    std::vector<BackWay> backs;
    // A small monster that struck one of them on their way: they fight it, and go on (skirmish).
    std::uint32_t foe = 0, hit_by = 0;
    long long foe_since = 0, beaten = -100000;
    int tired = -1;               // on this visit they had enough of it: they run
    // Which hunt of theirs this is, and in which of the world's regions.
    long long started = -1;
    int target = -1, region = 0;
    bool left_behind = false;     // the player went to another region, and their monster stayed in this one
    int animal = 0;               // which of the world's animals it was
};

// What they fight now, 0 nothing.
std::uint32_t prey(const PartyHere &here) { return here.foe != 0u ? here.foe : here.monster; }

struct Blow { std::uint32_t victim, owner, attack; float x, z; };
struct Shot { std::uint32_t attack, id, owner, monster; bool aimed, hit; long long at; };

std::vector<FieldHunter> g_here;
std::vector<PartyHere> g_parties;
std::vector<Blow> g_blows;
std::vector<Shot> g_shots;                // theirs, in the air
std::vector<std::uint32_t> g_seen;        // who the monsters see beside the player, three at most
std::map<std::uint32_t, int> g_known;     // monsters: vblanks since first seen alive
std::map<std::uint32_t, int> g_most;      // and the most health each has had
int g_region = -1;
bool g_torn = false;                      // the quest's objects are freed, though its program still runs
bool g_watching = false;                  // the camera is on one of them (test)
float g_watch_yaw = 0;
long long g_vblank = 0;                   // on this quest
std::uint32_t g_player = 0;               // the player's hunter
int g_area = -1, g_area_for = 0, g_visit = 0;
std::uint32_t g_dice = 0x9E3779B9u;
bool g_soon = false;                      // test: the party follows at once

int between(int least, int most) {
    g_dice ^= g_dice << 13;
    g_dice ^= g_dice >> 17;
    g_dice ^= g_dice << 5;
    return least + static_cast<int>((g_dice >> 8) % static_cast<std::uint32_t>(most - least + 1));
}

// The guild counts areas by day (the exits are the same to the unit).
int by_day(int area) { return map_by_day(area); }

// The area the player is in: its floor, to stand on, and a grid of where one
// can walk (the test autopilot's own).
struct Ground {
    std::vector<host::CollisionTriangle> floor, solid;
    // Whether something solid stands between two points.
    bool blocked(const host::Vec3 &a, const host::Vec3 &b) const {
        const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        for (const host::CollisionTriangle &t : solid) {
            const host::Vec3 &p = t.v[0];
            const float e1x = t.v[1].x - p.x, e1y = t.v[1].y - p.y, e1z = t.v[1].z - p.z, e2x = t.v[2].x - p.x, e2y = t.v[2].y - p.y, e2z = t.v[2].z - p.z;
            const float qx = dy * e2z - dz * e2y, qy = dz * e2x - dx * e2z, qz = dx * e2y - dy * e2x, det = e1x * qx + e1y * qy + e1z * qz;
            if (std::fabs(det) < 1e-3f) continue;
            const float sx = a.x - p.x, sy = a.y - p.y, sz = a.z - p.z, u = (sx * qx + sy * qy + sz * qz) / det;
            if (u < 0.0f || u > 1.0f) continue;
            const float rx = sy * e1z - sz * e1y, ry = sz * e1x - sx * e1z, rz = sx * e1y - sy * e1x, v = (dx * rx + dy * ry + dz * rz) / det;
            if (v < 0.0f || u + v > 1.0f) continue;
            const float s = (e2x * rx + e2y * ry + e2z * rz) / det;
            if (s > 0.0f && s < 1.0f) return true;
        }
        return false;
    }
    host::nav::NavGrid grid;
    std::uint64_t revision = 0;
    // The floor nearest to `near` at (x, z).
    bool height(float x, float z, float near, float &y) const {
        bool found = false;
        for (const host::CollisionTriangle &t : floor) {
            const host::Vec3 &a = t.v[0], &b = t.v[1], &c = t.v[2];
            if ((a.x < x && b.x < x && c.x < x) || (a.x > x && b.x > x && c.x > x) || (a.z < z && b.z < z && c.z < z) || (a.z > z && b.z > z && c.z > z)) continue;
            const float d0x = b.x - a.x, d0z = b.z - a.z, d1x = c.x - a.x, d1z = c.z - a.z, den = d0x * d1z - d1x * d0z;
            if (std::fabs(den) < 1e-3f) continue;
            const float px = x - a.x, pz = z - a.z, s = (px * d1z - d1x * pz) / den, u = (d0x * pz - px * d0z) / den;
            if (s < -0.001f || u < -0.001f || s + u > 1.001f) continue;
            const float h = a.y + s * (b.y - a.y) + u * (c.y - a.y);
            if (!found || std::fabs(h - near) < std::fabs(y - near)) y = h;
            found = true;
        }
        return found;
    }
};
Ground g_ground;

// The grid takes 10 to 100 ms: made beside the game, and used once it is there.
std::future<Ground> g_next;

bool look_at_ground(const WorldFrame &f) {
    static int wait = 0;
    if (g_next.valid()) {
        if (g_next.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        g_ground = g_next.get();
        std::fprintf(stderr, "[field] area %d: %zu floor triangles, %s\n", f.area, g_ground.floor.size(), g_ground.grid.describe().c_str());
        wait = 0;   // the area may be another by now
    }
    if (wait > 0) { --wait; return g_ground.revision != 0u; }
    wait = 20;
    std::vector<host::CollisionTriangle> triangles;
    std::uint64_t revision = 0;
    if (f.collision == nullptr || !f.collision(triangles, revision)) return g_ground.revision != 0u;
    if (revision == g_ground.revision) return true;
    g_next = std::async(std::launch::async, [triangles = std::move(triangles), revision] {
        Ground ground;
        ground.revision = revision;
        host::nav::Settings how;   // as the adapter's movement_limits: what a hunter climbs, and drops from
        how.agent_radius = 40.0f;
        how.climb = 320.0f;
        how.drop = 1500.0f;
        ground.grid.build(triangles, how);
        for (const host::CollisionTriangle &t : triangles) {
            if (t.kind != host::CollisionTriangle::Kind::Solid) continue;
            ground.solid.push_back(t);
            if (t.normal.y > 0.5f) ground.floor.push_back(t);
        }
        return ground;
    });
    return false;
}

float turned(float from, float to, float most) {
    const float d = std::remainder(to - from, kTurn);
    return from + std::clamp(d, -most, most);
}

// PSPRECOMP_MHFU_FIELD_GROUP=0 (the control): in a file and at a run, as before 2026-12-29.
bool group_on() {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_GROUP"); return v != nullptr && *v == '0'; }();
    return !off;
}
void show(psprecomp::Runtime &rt, FieldHunter &h, int area) {
    GuestMemory &m = rt.memory();
    const std::uint32_t obj = h.body.obj;
    link_body(m, obj);
    m.store32(obj + kObjState, (m.load32(obj + kObjState) & ~kDrawnBit) | (h.in_hand ? kDrawnBit : 0u));
    m.store16(obj + kObjArea, static_cast<std::uint16_t>(area));
    const std::uint32_t at[3] = {std::bit_cast<std::uint32_t>(h.x), std::bit_cast<std::uint32_t>(h.y + h.lift), std::bit_cast<std::uint32_t>(h.z)};
    for (const std::uint32_t copy : {kObjAt, 0x200u, 0x210u, 0x260u, 0x490u})
        for (std::uint32_t k = 0; k < 3u; ++k) m.store32(obj + copy + 4u * k, at[k]);
    m.store16(obj + kObjFacing, static_cast<std::uint16_t>(static_cast<int>(h.facing * 65536.0f / kTurn)));
    for (std::uint32_t k = 0; k < 2u; ++k) {   // where the game has the player's
        storef(m, obj + kObjBalls + k * 0x20u, h.x);
        storef(m, obj + kObjBalls + k * 0x20u + 4u, h.y + h.lift + 70.0f + 27.0f * static_cast<float>(k));
        storef(m, obj + kObjBalls + k * 0x20u + 8u, h.z);
        storef(m, obj + kObjBalls + k * 0x20u + 16u, 40.0f);
    }
    m.store16(obj + kObjUnhurt, h.safe > 0 ? 1u : 0u);
    for (std::uint32_t ch = 0; ch < 2u; ++ch) {
        const std::uint32_t id = static_cast<std::uint32_t>(h.motion) + ch * 100u;
        if (id == h.body.motion[ch]) continue;
        const bool first = h.body.motion[ch] == 0u;
        h.body.motion[ch] = id;
        const std::uint32_t data = h.motion == kWalk ? kept_walk(ch) : call_game(rt, kMotionData, {obj, id});
        if (data == 0u) { std::fprintf(stderr, "[field] vblank %lld: hunter %d has no motion %u\n", g_vblank, h.guild, id); continue; }
        if (first) call_game(rt, kPlayChannel, {obj, id, data, ch});
        else call_game_f(rt, kBlendChannel, {obj, id, data, ch}, {8.0f});
    }
    // The feet go as fast as the hunter does. (Always set: easing into the next motion keeps the last one's step.)
    if (group_on()) {
        const bool feet = h.doing == Do::Leave && h.pace > 0.0f && (h.motion == kWalk || h.motion == kRun);
        const float by = feet ? std::clamp(h.pace / (h.motion == kWalk ? kWalkSteps : kRunPace), 0.55f, 2.2f) : 1.0f;
        for (std::uint32_t ch = 0; ch < 2u; ++ch) storef(m, obj + kChannels + ch * 64u + kChannelStep, kPlayStep * by);
    }
    const bool tool = h.motion == kMine || h.motion == kNet;
    if (!tool && loadf(m, obj + kChannels + kChannelStep) == kToolStep)
        for (std::uint32_t ch = 0; ch < 2u; ++ch) storef(m, obj + kChannels + ch * 64u + kChannelStep, kPlayStep);
    if (tool || (with_rod(h.motion) && h.motion != kLineOut)) {
        for (std::uint32_t ch = 0; tool && ch < 2u; ++ch) storef(m, obj + kChannels + ch * 64u + kChannelStep, kToolStep);
        if (const float now = loadf(m, obj + kChannels + 0x10u); now != h.heard && rt.function_at(kMotionHeard) != nullptr && m.load32(kMotionHeard) == 0x27BDFFF0u) {
            const bool lands = h.motion == kMine && h.heard < kPickLands && now >= kPickLands;
            h.heard = now;
            m.store16(obj + kObjMotion, static_cast<std::uint16_t>(h.motion));
            static const std::uint32_t none = vcs::mod::mod_alloc(rt, 32u);
            for (std::uint32_t k = 0; k < 32u && none != 0u; k += 4u) m.store32(none + k, 0u);
            const std::uint32_t before = m.load32(obj + kObjMoments);
            if (before == 0u) m.store32(obj + kObjMoments, none);
            if (m.load32(obj + kObjMoments) != 0u) call_game(rt, kMotionHeard, {obj});
            m.store32(obj + kObjMoments, before);
            if (lands && none != 0u && rt.function_at(kSparks) != nullptr && m.load32(kSparks) == 0x27BDFFE0u) {
                storef(m, none, h.x + std::sin(h.facing) * kPickReach);
                storef(m, none + 4u, h.y + h.lift);
                storef(m, none + 8u, h.z + std::cos(h.facing) * kPickReach);
                const std::uint32_t made = call_game(rt, kSparks, {none, 7u, m.load16(obj + kObjFacing)});
                std::fprintf(stderr, "[field] vblank %lld: hunter %d's pickaxe lands, sparks %s\n", g_vblank, h.guild, made != 0u ? "fly" : "do not");
            }
        }
    }
    static const bool log = std::getenv("PSPRECOMP_MHFU_FIELD_LOG") != nullptr;
    if (log && h.doing == Do::Leave && h.motion != h.told_motion)
        std::fprintf(stderr, "[field] vblank %lld: hunter %d's feet %d to %d\n", g_vblank, h.guild, h.told_motion, h.motion);
    h.told_motion = h.motion;
    const bool strikes = h.doing == Do::Swing || (h.doing == Do::Pose && h.motion >= 1400), seen = carry_weapon(rt, h.body, h.motion, strikes);
    if (seen != h.seen_in_hand && log)
        std::fprintf(stderr, "[field] vblank %lld: hunter %d has the weapon %s (class %d, motion %d)\n", g_vblank, h.guild, seen ? "in the hand" : "on the back", m.load8(obj + kObjKind), h.motion);
    h.seen_in_hand = seen;
    if (strikes && !seen && !h.told) {
        h.told = true;
        std::fprintf(stderr, "[field] vblank %lld: hunter %d strikes with the weapon on the back (class %d, motion %d)\n", g_vblank, h.guild, m.load8(obj + kObjKind), h.motion);
    }
    call_game_f(rt, kComposeBones, {obj + 0x80u, obj + 0x10u}, {1.0f, 1.0f, 1.0f});
}

// The same motion from its start again.
void play(FieldHunter &h, int motion) {
    h.motion = motion;
    h.body.motion[0] = h.body.motion[1] = 1u;
}
void start(FieldHunter &h, Do what) { h.doing = what; h.t = 0; h.path_age = 1000; h.lift = 0.0f; h.ledge.move = Ledge::Move::None; }
// Hit: thrown the blow's way, facing where it came from, or turned from it.
void struck(FieldHunter &h, Do what, const Answer &answer, bool front) {
    start(h, what);
    h.answer = answer;
    h.facing = front ? std::atan2(-h.push_x, -h.push_z) : std::atan2(h.push_x, h.push_z);
    if (answer.phases[0].motion == 26) h.in_hand = false;   // a tremor: as the game, 0x09A90238
    play(h, answer.phases[0].motion);
}
bool ground_for(const host::Vec3 &from, float x, float z, float room = 0.0f);
float walk_pace() { return kept_walk(1) != 0u ? kStroll : kRunPace; }
bool walled(const FieldHunter &h, float x, float z) { return g_ground.blocked({h.x, h.y + 60.0f, h.z}, {x, h.y + 60.0f, z}); }
// Walk or run at this pace: not one and the other by turns where they meet.
int gait(const FieldHunter &h, float pace) { return kept_walk(1) != 0u && pace < kBreaksIntoRun + (h.motion == kRun ? -0.6f : 0.4f) ? kWalk : kRun; }
// A vblank of that; true when it is over.
bool answered(FieldHunter &h) {
    int t = h.t;
    std::size_t k = 0;
    while (k < h.answer.phases.size() && t > h.answer.phases[k].length) t -= h.answer.phases[k++].length;
    if (k == h.answer.phases.size() || h.answer.phases[k].length == 0) { h.lift = 0.0f; return true; }
    const Phase &p = h.answer.phases[k];
    if (t == 1 && k > 0) play(h, p.motion);
    if (const float speed = p.from + (p.to - p.from) * static_cast<float>(t) / static_cast<float>(p.length); speed > 0.0f) {
        const host::Vec3 to{h.x + h.push_x * speed, h.y, h.z + h.push_z * speed};
        if (ground_for({h.x, h.y, h.z}, to.x, to.z, 40.0f)) { h.x = to.x; h.z = to.z; }   // against a wall it stays
    }
    if (h.answer.high > 0.0f) {
        const float s = static_cast<float>(h.t) / static_cast<float>(h.answer.phases[0].length + h.answer.phases[1].length);
        h.lift = s < 1.0f ? 4.0f * h.answer.high * s * (1.0f - s) : 0.0f;
    }
    return false;
}

// PSPRECOMP_MHFU_FIELD_HANDS=0 (the control): in the hand, or not, at once.
bool hands_on() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_HANDS"); return v == nullptr || *v != '0'; }();
    return on;
}
// The weapon out, or away, and then on with `then`. False: it is so already.
bool weapon(FieldHunter &h, bool out, Do then) {
    if (h.in_hand == out) return false;
    h.in_hand = out;   // the game's own is so from the first vblank of either
    if (!hands_on()) return false;
    const bool runs = !out && h.motion == kRunDrawn;
    start(h, out ? Do::TakeOut : Do::PutAway);
    h.then = then;
    const std::size_t k = static_cast<std::size_t>(h.weapon->kind);
    h.wait = out ? kTakeOutFor[k] : runs ? kPutAwayRunFor[k] : kPutAwayFor[k];
    h.way_x = h.way_z = (runs ? kStepRun : kStep) / static_cast<float>(h.wait);
    play(h, out ? kTakeOut : runs ? kPutAwayRun[k] : kPutAway);
    std::fprintf(stderr, "[field] vblank %lld: hunter %d %s\n", g_vblank, h.guild, out ? "takes the weapon out" : "puts the weapon away");
    return true;
}

// ---- Getting about -------------------------------------------------------
// A way to (x, y, z) into h.path. The place on the paths nearest to the hunter
// can be behind a wall: then from the nearest one on this side.
bool way_to(FieldHunter &h, float x, float y, float z) {
    const host::Vec3 to{x, y, z};
    host::Vec3 on{}, here{};
    if (h.doing == Do::Leave && group_on() && g_ground.grid.snap({h.x, h.y, h.z}, 160.0f, on) && walled(h, on.x, on.z)) {
        float best = 1000.0f;
        for (int k = 0; k < 24; ++k) {
            const float far = 40.0f * static_cast<float>(k / 8 + 1), a = kTurn * static_cast<float>(k % 8) / 8.0f;
            if (!g_ground.grid.snap({h.x + std::sin(a) * far, h.y, h.z + std::cos(a) * far}, 40.0f, on) || std::fabs(on.y - h.y) > 60.0f || walled(h, on.x, on.z)) continue;
            if (const float d = std::hypot(on.x - h.x, on.z - h.z); d < best) { best = d; here = on; }
        }
        if (best < 1000.0f && g_ground.grid.find_path(here, to, h.path)) { h.path.insert(h.path.begin(), here); return true; }
    }
    if (g_ground.grid.find_path({h.x, h.y, h.z}, to, h.path)) return true;
    h.path.clear();
    return false;
}
constexpr float kOverEdge = 100.0f;
// One vblank toward (x, z), round what is in the way. True once within `near`.
bool go(FieldHunter &h, float x, float y, float z, float near) {
    const bool drawn = h.in_hand;
    const float dx = x - h.x, dz = z - h.z, d = std::hypot(dx, dz);
    if (d <= near) return true;
    const int moving = drawn ? kRunDrawn : kRun;
    // On the way over an edge the next place is far below or above, and at a walk that takes more than 40:
    // a new way would begin behind the hunter again, where one jumps off, and it would turn round for ever.
    const bool over = h.doing == Do::Leave && group_on() && h.step < h.path.size() && std::fabs(h.path[h.step].y - h.y) > kOverEdge && h.path_age < 240;
    // Without a way, look again three times a second, not at every vblank.
    if ((++h.path_age > 40 && !over) || (h.step >= h.path.size() && (!h.path.empty() || h.path_age > 20))) {
        h.path_age = between(0, 10);
        h.step = 0;
        way_to(h, x, y, z);
        h.lost = h.path.empty() ? h.lost + 1 : 0;
        h.no_way = h.path.empty() ? h.no_way + 1 : 0;
    }
    const auto skip = [&] { while (h.step < h.path.size() && std::hypot(h.path[h.step].x - h.x, h.path[h.step].z - h.z) < 30.0f) ++h.step; };
    skip();
    if (h.doing == Do::Leave && group_on() && !h.path.empty()) {
        // Where they go moves on: at the end of an old way there is a new one at once, not a halt.
        if (h.step >= h.path.size() && h.path_age > 0) {
            h.path_age = 0;
            h.step = 0;
            way_to(h, x, y, z);
            skip();
            if (h.step >= h.path.size() && !h.path.empty()) { h.path.assign(1, {x, y, z}); h.step = 0; }
        }
    }
    if (h.step >= h.path.size()) { h.motion = drawn ? kReady : kIdle; return false; }
    const float px = h.path[h.step].x - h.x, pz = h.path[h.step].z - h.z, pd = std::hypot(px, pz);
    float speed = drawn ? 5.0f : 8.0f;   // the player's: 8.0 a vblank with the weapon away
    if (h.doing == Do::Leave && group_on()) { if (!drawn) speed = h.pace; }
    else if (h.doing == Do::Leave)   // in a file, with room for what they carry: a little slower behind another
        for (const FieldHunter &o : g_here)
            if (&o != &h && o.party == h.party && o.doing == Do::Leave && std::hypot(o.x - h.x, o.z - h.z) < 170.0f && (o.x - h.x) * px + (o.z - h.z) * pz > 0.0f) speed = 6.0f;
    h.facing = turned(h.facing, std::atan2(px, pz), 0.18f);
    h.x += px / pd * std::min(speed, pd);
    h.z += pz / pd * std::min(speed, pd);
    h.motion = drawn ? moving : gait(h, speed);
    return false;
}

// ---- Ledges ---------------------------------------------------------------
// As the player takes them (runs led_a, led_b): the hands on the edge (motion
// 17: the hunter's place is on top at once, the body hangs 200 below it), the
// pull up (18, 130 vblanks, 30 units on at its end); down, a jump (15) that
// falls 5.5 a vblank and 0.17 more each, and a landing (62; 13 from high up).
constexpr int kHang = 17, kPull = 18, kJump = 15, kFalling = 12, kLand = 62, kLandHard = 13;
constexpr float kLedge = 60.0f, kLow = 140.0f, kHangs = 200.0f;

// Where the paths go: not every floor is (the bed of a lake, a slope too steep).
bool walkable(float x, float y, float z) {
    host::Vec3 on{};
    return g_ground.grid.snap({x, y, z}, 60.0f, on) && std::fabs(on.y - y) < 60.0f;
}
// Whether one can go from `from` straight to (x, z), with so much room after it
// (a step of a roll, a hop, a lunge). From a place off the paths: as far as the floor goes.
// PSPRECOMP_MHFU_FIELD_SAFE=0: any floor will do, as before 2026-12-26 (a control).
bool ground_for(const host::Vec3 &from, float x, float z, float room) {
    static const bool safe = [] { const char *e = std::getenv("PSPRECOMP_MHFU_FIELD_SAFE"); return !(e != nullptr && *e == '0'); }();
    const float d = std::hypot(x - from.x, z - from.z), more = d > 0.0f ? room / d : 0.0f;
    float y = 0;
    if (!g_ground.height(x, z, from.y, y) || std::fabs(y - from.y) >= kLedge) return false;
    if (g_ground.blocked({from.x, from.y + 60.0f, from.z}, {x + (x - from.x) * more, from.y + 60.0f, z + (z - from.z) * more})) return false;
    return !safe || walkable(x, y, z) || !walkable(from.x, from.y, from.z);
}


void ledge_move(FieldHunter &h, Ledge::Move what, int motion) {
    h.ledge.move = what;
    h.ledge.t = 0;
    play(h, motion);
    // At once, not eased into: the body is 200 lower in it than in a run.
    if (motion == kHang) h.body.motion[0] = h.body.motion[1] = 0u;
}

// PSPRECOMP_MHFU_FIELD_LEDGE=0 (the control): they slide up and down.
// The hunter has come to where the floor is `floor`, more than a step away.
void to_ledge(FieldHunter &h, float floor) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_LEDGE"); return v != nullptr && *v == '0'; }();
    const float rise = floor - h.y;
    if (off) { h.y += std::clamp(rise, -30.0f, 16.0f); return; }
    // One at a time at one place: the next waits below until it is free.
    if (rise > 0.0f)
        for (const FieldHunter &o : g_here)
            if (&o != &h && o.doing != Do::Away && o.ledge.move != Ledge::Move::None && std::hypot(o.x - h.x, o.z - h.z) < 80.0f) {
                h.x -= std::sin(h.facing) * 8.0f;
                h.z -= std::cos(h.facing) * 8.0f;
                h.motion = kIdle;
                h.below = 20;
                return;
            }
    Ledge &l = h.ledge;
    l = {};
    l.in_x = std::sin(h.facing);
    l.in_z = std::cos(h.facing);
    l.from = h.y;
    l.to = floor;
    if (h.in_hand) { h.hands_free = 300; if (weapon(h, false, h.doing)) return; }
    std::fprintf(stderr, "[field] vblank %lld: hunter %d %s a ledge of %.0f at (%.0f, %.0f)\n", g_vblank, h.guild, rise > 0.0f ? "climbs" : "jumps down", std::fabs(rise), h.x, h.z);
    if (rise < 0.0f) {
        l.fall = 5.5f;
        ledge_move(h, Ledge::Move::Jump, kJump);
        return;
    }
    // Straight at it: the way on is where the top is, all round.
    const auto top = [&](float x, float z) { float y = floor; return g_ground.height(x, z, floor, y) && std::fabs(y - floor) < kLedge; };
    float sx = 0, sz = 0;
    for (int k = 0; k < 16; ++k) {
        const float a = kTurn * static_cast<float>(k) / 16.0f;
        if (top(h.x + std::sin(a) * 40.0f, h.z + std::cos(a) * 40.0f)) { sx += std::sin(a); sz += std::cos(a); }
    }
    if (const float d = std::hypot(sx, sz); d > 0.5f && (sx * l.in_x + sz * l.in_z) > 0.0f) { l.in_x = sx / d; l.in_z = sz / d; }
    l.at_x = h.x;
    l.at_z = h.z;
    for (float s = 2.0f; s < 80.0f && top(h.x - l.in_x * s, h.z - l.in_z * s); s += 2.0f) { l.at_x = h.x - l.in_x * s; l.at_z = h.z - l.in_z * s; }
    if (rise < kLow) ledge_move(h, Ledge::Move::Hop, kJump);
    else if (rise > kHangs + 20.0f) ledge_move(h, Ledge::Move::Leap, kJump);
    else { h.x = l.at_x; h.z = l.at_z; h.y = floor; ledge_move(h, Ledge::Move::Hang, kHang); }
}

void on_ledge(FieldHunter &h) {
    Ledge &l = h.ledge;
    ++l.t;
    h.facing = turned(h.facing, std::atan2(l.in_x, l.in_z), 0.25f);
    const auto done = [&] { l.move = Ledge::Move::None; h.path_age = 1000; };
    switch (l.move) {
        case Ledge::Move::None: break;
        case Ledge::Move::Hop: {   // an arc onto it
            const float k = std::min(1.0f, static_cast<float>(l.t) / 20.0f);
            h.y = l.from + (l.to - l.from) * k + 40.0f * std::sin(k * kTurn * 0.5f);
            h.x += l.in_x * 2.0f;
            h.z += l.in_z * 2.0f;
            if (k >= 1.0f) { h.y = l.to; ledge_move(h, Ledge::Move::Land, kLand); }
            break;
        }
        case Ledge::Move::Leap:    // until the hands reach it
            h.y = l.from + (l.to - kHangs - l.from) * static_cast<float>(l.t) / 10.0f;
            if (l.t >= 10) { h.x = l.at_x; h.z = l.at_z; h.y = l.to; ledge_move(h, Ledge::Move::Hang, kHang); }
            break;
        case Ledge::Move::Hang:
            if (l.t >= 24) ledge_move(h, Ledge::Move::Pull, kPull);
            break;
        case Ledge::Move::Pull:
            if (l.t > 98 && l.t <= 128) { h.x += l.in_x; h.z += l.in_z; }
            if (l.t >= 130) done();
            break;
        case Ledge::Move::Jump: {
            const float x = h.x + l.in_x * 5.0f, z = h.z + l.in_z * 5.0f;
            float y = 0;
            if (g_ground.height(x, z, l.to, y) && y <= h.y + 10.0f && !g_ground.blocked({h.x, h.y + 60.0f, h.z}, {x + l.in_x * 30.0f, h.y + 60.0f, z + l.in_z * 30.0f})) { h.x = x; h.z = z; }
            if (g_ground.height(h.x, h.z, h.y, y) && y <= h.y + 10.0f) l.to = y;   // the floor under it now
            h.y -= l.fall;
            l.fall += 0.17f;
            if (l.t == 40) play(h, kFalling);
            if (h.y <= l.to) { h.y = l.to; ledge_move(h, Ledge::Move::Land, l.from - l.to > 300.0f ? kLandHard : kLand); }
            break;
        }
        case Ledge::Move::Land:
            if (l.t >= (h.motion == kLandHard ? 26 : 20)) done();
            break;
    }
}

// Up a cliff (or down): to the ground nearest to the hunter from where one can
// walk to (x, y, z). The way in can end below the monster's ground: the snowy
// peak (97, 106) is climbed to from both sides. They are not seen climbing.
void climb(FieldHunter &h, float x, float y, float z) {
    h.no_way = 0;
    host::Vec3 goal{};
    if (!g_ground.grid.snap({x, y, z}, 600.0f, goal)) return;
    for (int k = 20; k >= 1; --k) {
        const float s = static_cast<float>(k) / 20.0f;
        host::Vec3 on{};
        std::vector<host::Vec3> path;
        if (!g_ground.grid.snap({goal.x + (h.x - goal.x) * s, goal.y, goal.z + (h.z - goal.z) * s}, 150.0f, on) || !g_ground.grid.find_path(on, goal, path)) continue;
        std::fprintf(stderr, "[field] vblank %lld: hunter %d climbs from (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f)\n", g_vblank, h.guild, h.x, h.y, h.z, on.x, on.y, on.z);
        h.x = on.x; h.y = on.y; h.z = on.z;
        h.angle = std::atan2(h.x - x, h.z - z);
        h.path_age = 1000;
        return;
    }
}

// Not into one another, the player or the monster.
void keep_apart(const GuestMemory &m, std::uint32_t player) {
    const auto shift = [](FieldHunter &h, float by_x, float by_z) {
        const host::Vec3 to{h.x + by_x, h.y, h.z + by_z};
        const float by = std::hypot(by_x, by_z);
        host::Vec3 on{};
        if (!g_ground.grid.snap(to, 60.0f, on) || std::fabs(on.y - h.y) > 60.0f) return;
        if (group_on() && by > 0.0f && walled(h, to.x + by_x / by * 30.0f, to.z + by_z / by * 30.0f)) return;
        h.x = to.x;
        h.z = to.z;
        // It makes way on its feet.
        if (group_on() && by > 1.0f && h.doing == Do::Leave && h.motion == kIdle && kept_walk(1) != 0u) { h.motion = kWalk; h.facing = turned(h.facing, std::atan2(by_x, by_z), 0.12f); }
    };
    // On their way: aside, out of the other's way; and the first of them for nobody.
    const auto aside = [&](FieldHunter &h, const FieldHunter &o) {
        const float dx = h.x - o.x, dz = h.z - o.z, d = std::hypot(dx, dz);
        if (h.leads || d >= 75.0f) return;
        const float lx = std::cos(o.facing), lz = -std::sin(o.facing), by = std::min(6.0f, 75.0f - d) * (dx * lx + dz * lz >= 0.0f ? 1.0f : -1.0f);
        shift(h, lx * by, lz * by);
    };
    const auto off = [&](FieldHunter &h, float x, float z, float room) {
        const float dx = h.x - x, dz = h.z - z, d = std::hypot(dx, dz);
        if (d >= room) return;
        const float k = std::min(6.0f, room - d) / std::max(d, 1.0f);
        shift(h, d < 1.0f ? 6.0f : dx * k, dz * k);
    };
    for (FieldHunter &h : g_here) {
        if (h.doing == Do::Away || h.doing == Do::Fallen || h.doing == Do::Pose || h.ledge.move != Ledge::Move::None) continue;
        for (const FieldHunter &o : g_here)
            if (&o != &h && o.doing != Do::Away && std::fabs(o.y - h.y) < 200.0f) {
                if (h.doing == Do::Gather && o.party == h.party && o.doing == Do::Leave) continue;   // who walks by goes round who kneels, or pushes them on to the plant
                if (group_on() && o.party == h.party && h.doing == Do::Leave && o.doing == Do::Leave) aside(h, o);
                else off(h, o.x, o.z, 75.0f);
            }
        off(h, loadf(m, player + 0x80u), loadf(m, player + 0x88u), 70.0f);
        for (const PartyHere &p : g_parties)
            if (const std::uint32_t o = prey(p); p.on_screen && o != 0u) off(h, loadf(m, o + kObjAt), loadf(m, o + kObjAt + 8u), girth(m.load8(o + kObjKind)) * (o == p.foe ? 0.3f : 0.6f));
    }
}

// Each blade has a side of the monster to themselves: two who struck from the
// same one stood in each other (run d_bla).
void own_side(FieldHunter &h, float mx, float mz) {
    if (h.weapon->clip > 0) return;
    for (const FieldHunter &o : g_here) {
        if (&o == &h || o.party != h.party || o.weapon->clip > 0 || o.doing == Do::Away || o.doing == Do::Pose || std::hypot(o.x - mx, o.z - mz) > 900.0f) continue;
        const float theirs = o.doing == Do::Come ? o.angle : std::atan2(o.x - mx, o.z - mz), off = std::remainder(h.angle - theirs, kTurn);
        if (std::fabs(off) < 0.75f) h.angle = theirs + (off < 0.0f ? -0.85f : 0.85f);
    }
}

// An exit of this area: the one leading to `to` (any number of the map's), or
// the one farthest from the player (but never a secret place no hunt goes to).
bool exit_to(const WorldFrame &f, int to, host::Vec3 &at) {
    std::vector<host::Landmark> marks;
    if (f.landmarks == nullptr || !f.landmarks(marks)) return false;
    const float px = loadf(*f.memory, f.hunter + 0x80u), pz = loadf(*f.memory, f.hunter + 0x88u);
    float best = -1.0f;
    const int map = map_of(f.area);
    const std::vector<int> none, &secret = map < 0 ? none : hunt_maps()[static_cast<std::size_t>(map)].others;
    for (const host::Landmark &l : marks) {
        if (l.kind != host::Landmark::Kind::Exit || std::find(secret.begin(), secret.end(), by_day(l.to_area)) != secret.end()) continue;
        host::Vec3 on{};
        if (!g_ground.grid.snap_main(l.position, 700.0f, 400.0f, on)) continue;
        const float d = by_day(l.to_area) == to ? 1e9f : std::hypot(l.position.x - px, l.position.z - pz);
        if (d > best) { best = d; at = on; }
    }
    return best >= 0.0f;
}

// Of those areas, the ones this one leads to as it is now: a few ways are there by day only.
std::vector<int> open_ways(const WorldFrame &f, const std::vector<int> &links) {
    std::vector<host::Landmark> marks;
    std::vector<int> open;
    if (f.landmarks != nullptr && f.landmarks(marks))
        for (const int to : links)
            if (std::any_of(marks.begin(), marks.end(), [&](const host::Landmark &l) { return l.kind == host::Landmark::Kind::Exit && by_day(l.to_area) == to; })) open.push_back(to);
    return open.empty() ? links : open;
}
// A way through for those who only pass: in at one exit (`door`, as far from the
// player as may be), out to one of those areas by another, and a path between.
// With no such way (one exit, or a cliff between): `backs`, to come in and leave by
// the same one, for those who come for what is there.
bool way_through(const WorldFrame &f, const std::vector<int> &links, int &next, host::Vec3 &door, std::vector<BackWay> &backs) {
    static const bool one_way = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_BACK"); return v != nullptr && *v == '0'; }();   // the control
    backs.clear();
    std::vector<host::Landmark> marks;
    if (f.landmarks == nullptr || !f.landmarks(marks)) return false;
    const float px = loadf(*f.memory, f.hunter + 0x80u), pz = loadf(*f.memory, f.hunter + 0x88u);
    struct Way { int to; host::Vec3 at; float d; };
    std::vector<Way> ways;
    for (const host::Landmark &l : marks) {
        host::Vec3 on{};
        const int to = by_day(l.to_area);
        if (l.kind != host::Landmark::Kind::Exit || (to != hunt_maps()[static_cast<std::size_t>(std::max(0, map_of(f.area)))].camp && std::find(links.begin(), links.end(), to) == links.end())) continue;
        if (g_ground.grid.snap_main(l.position, 700.0f, 400.0f, on)) ways.push_back({to, on, std::hypot(l.position.x - px, l.position.z - pz)});
    }
    std::sort(ways.begin(), ways.end(), [](const Way &a, const Way &b) { return a.d > b.d; });
    const std::size_t first = static_cast<std::size_t>(between(0, static_cast<int>(links.size()) - 1));
    std::vector<host::Vec3> path;
    for (std::size_t k = 0; k < links.size(); ++k) {
        next = links[(first + k) % links.size()];
        host::Vec3 out{};
        if (!exit_to(f, next, out)) continue;
        for (const Way &w : ways)
            if (w.to != next && g_ground.grid.find_path(w.at, out, path)) { door = w.at; return true; }
    }
    for (const Way &w : ways)
        if (!one_way && std::find(links.begin(), links.end(), w.to) != links.end()) backs.push_back({w.to, w.at});
    next = links[first];
    return false;
}

// ---- Bodies --------------------------------------------------------------
GuildHunter *guild_hunter(Guild &g, int id) {
    for (GuildHunter &h : g.hunters) if (h.id == id) return &h;
    return nullptr;
}
void out_of_sight(Guild &g, PartyHere &here);
GuildParty *guild_party(Guild &g, int id) {
    for (GuildParty &p : g.parties) if (p.id == id) return &p;
    return nullptr;
}

// One hunter at a time, from the quest's start: a body is 420 KB and some 20 ms.
void build_bodies(psprecomp::Runtime &rt, Guild &g, int map) {
    constexpr std::size_t kMost = 8;
    constexpr int kGoneFor = 60;   // ten vblanks each: nothing of the game's looks at it any more
    if (g_vblank < 20 || g_vblank % 10 != 0) return;
    GuestMemory &m = rt.memory();
    // On a trip without end parties come and go: who is home makes room, and comes
    // back in what it wears then.
    for (auto it = g_here.begin(); it != g_here.end();) {
        FieldHunter &h = *it;
        const GuildHunter *o = guild_hunter(g, h.guild);
        const GuildParty *p = guild_party(g, h.party);
        const bool out = h.guild == 0 || (o != nullptr && o->along && p != nullptr && p->state == PartyState::Out && guild_hunt_map(p->hunt) == map);
        h.gone = out || h.doing != Do::Away ? 0 : h.gone + 1;
        if (h.gone < kGoneFor) { ++it; continue; }
        for (const std::uint32_t at : h.body.memory) vcs::mod::mod_free(at);
        std::fprintf(stderr, "[field] hunter %d has gone home: its body is freed\n", h.guild);
        it = g_here.erase(it);
    }
    if (g_here.size() >= kMost) return;
    scan_armour(m);
    for (const GuildParty &p : g.parties) {
        if (p.state != PartyState::Out || guild_hunt_map(p.hunt) != map) continue;
        for (const GuildHunter &o : g.hunters) {
            if (o.party != p.id || !o.along || std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &h) { return h.guild == o.id; })) continue;
            const GuildOutfit outfit = guild_outfit(o, hunt_maps()[static_cast<std::size_t>(map)].cold);
            const ArmourSet *set = set_called(o.female, outfit.name, outfit.rank, outfit.gunner);
            if (set == nullptr) continue;
            const auto began = std::chrono::steady_clock::now();
            FieldHunter h;
            h.guild = o.id;
            h.party = p.id;
            h.weapon = &kWeapons[0];
            for (const Weapon &w : kWeapons) if (w.kind == guild_weapon(o)) h.weapon = &w;
            // PSPRECOMP_MHFU_FIELD_CLASS="10,1,5" (test): these classes in turn.
            if (static const char *classes = std::getenv("PSPRECOMP_MHFU_FIELD_CLASS"); classes != nullptr) {
                std::vector<int> each;
                for (const char *c = classes; *c != '\0'; c += *c == ',') each.push_back(static_cast<int>(std::strtol(c, const_cast<char **>(&c), 10)));
                for (const Weapon &w : kWeapons) if (!each.empty() && w.kind == each[g_here.size() % each.size()]) h.weapon = &w;
            }
            const Arms arms = arms_of(m, h.weapon->kind, o.weapon, o.look);
            if (!build_body(rt, with_head(*set, o.female, outfit.head, outfit.rank, outfit.gunner, o.look), o.female, h.body, arms)) continue;
            std::fprintf(stderr, "[field] hunter %d wears %s (%s rank)\n", o.id, armour_name(m, 3, set->chest).c_str(), outfit.rank == 0 ? "low" : outfit.rank == 1 ? "high" : "G");
            h.angle = kTurn * static_cast<float>(g_here.size()) * 0.382f;
            h.play_every = 0;
            if (h.weapon->clip > 0) {
                h.loaded = h.weapon->clip;
                h.stand = static_cast<float>(420 + (o.look >> 17) % 160u);
                // Its bow or gun in the game's table: what kind of arrows it shoots.
                for (std::uint32_t k = 1; kGunTable + k * kGunRecord < kGunTableEnd; ++k)
                    if (m.load16(kGunTable + k * kGunRecord) == static_cast<std::uint16_t>(arms.model)) { m.store16(h.body.obj + kObjGun, static_cast<std::uint16_t>(k)); break; }
                m.store8(h.body.obj + kObjAmmo, 0u);   // the first: normal shots
            }
            g_here.push_back(std::move(h));
            std::fprintf(stderr, "[field] hunter %d of party %d is on this map: armour level %d, weapon class %d level %d (%.1f ms)\n", o.id, p.id, o.armour, arms.kind, o.weapon,
                         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
            return;
        }
    }
}

void away(GuestMemory &m, FieldHunter &h) {
    fishing_ends(m, h.body.obj, h.line);
    if (h.doing != Do::Away) unlink_body(m, h.body.obj);
    h.doing = Do::Away;
    h.in_hand = false;
    h.safe = 0;
    h.lost = 0;
    h.stops.clear();
    h.picks = 0;
}

void save_book();
void quest_over(GuestMemory &m) {
    save_book();
    g_watching = false;
    if (Guild *g = guild_live())
        for (const PartyHere &p : g_parties) guild_release(*g, p.party);
    if (!g_here.empty()) std::fprintf(stderr, "[field] the quest is over: %zu bodies freed\n", g_here.size());
    for (FieldHunter &h : g_here) {
        h.line = Fishing{};   // the game has cleared its floats away by now, and its list with them
        away(m, h);
        for (const std::uint32_t at : h.body.memory) vcs::mod::mod_free(at);
    }
    g_here.clear();
    g_parties.clear();
    g_blows.clear();
    g_shots.clear();
    g_seen.clear();
    g_known.clear();
    g_most.clear();
    g_region = -1;
    g_ground.revision = 0u;
    g_vblank = 0;
    g_area = -1;
}

// ---- The hunt, shared with the guild --------------------------------------
int health_of(const GuestMemory &m, std::uint32_t monster) { return static_cast<std::int16_t>(m.load16(monster + kObjHp)); }

// PSPRECOMP_MHFU_FIELD_HUNTS=0 (a control, as it was before 2026-12-25): a party
// keeps the monster it first had, whatever it hunts now and wherever the player
// has gone, and a wounded monster's health counts as all it has.
bool hunts_kept_apart() {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_HUNTS"); return v != nullptr && *v == '0'; }();
    return !off;
}
// Another region: other animals in the same objects. The parties and theirs
// stay behind; the background goes on with their hunts.
void region_left(GuestMemory &m, Guild &g) {
    for (PartyHere &here : g_parties) {
        out_of_sight(g, here);
        if (here.monster == 0u) continue;
        here.left_behind = here.health > 0;   // not if it is dead or caught already
        here.monster = 0u;
        here.area = -1;
        here.coming = here.part = 0;
        guild_release(g, here.party);
        std::fprintf(stderr, "[field] vblank %lld: party %d and its monster stay in the region the player left\n", g_vblank, here.party);
    }
    for (FieldHunter &h : g_here) if (h.doing != Do::Pose) away(m, h);
    g_most.clear();
    g_known.clear();
}
int all_health(const GuestMemory &m, std::uint32_t o) {
    return hunts_kept_apart() ? std::max({world_monster_max(o), g_most[o], health_of(m, o), 1}) : std::max(1, health_of(m, o));
}

// Which parties are on this map, and whose monster this quest has.
void meet_parties(GuestMemory &m, const WorldFrame &f, Guild &g, int map) {
    const auto gone = [&](const auto &e) { return std::find(f.monsters.begin(), f.monsters.end(), e.first) == f.monsters.end(); };
    std::erase_if(g_most, gone);   // another one may come to lie at the same place
    std::erase_if(g_known, gone);
    for (const std::uint32_t o : f.monsters)
        if (const int hp = health_of(m, o); hp > 0) {
            ++g_known[o];
            g_most[o] = std::max(g_most[o], hp);
        }
    if (const int region = world_region(); hunts_kept_apart() && region != g_region) {
        if (g_region >= 0) region_left(m, g);
        g_region = region;
    }
    // Home since, and out again: another hunt, and not the monster of the last.
    for (PartyHere &here : g_parties) {
        const GuildParty *p = guild_party(g, here.party);
        if (!hunts_kept_apart() || p == nullptr || p->state != PartyState::Out || (here.started == p->hunt.started && here.target == p->hunt.target)) continue;
        std::fprintf(stderr, "[field] vblank %lld: party %d is on another hunt now, after %s\n", g_vblank, here.party, guild_hunt_text(p->hunt).c_str());
        const int party = here.party;
        here = PartyHere{};
        here.party = party;
        here.started = p->hunt.started;
        here.target = p->hunt.target;
        here.region = g_region;
    }
    for (const GuildParty &p : g.parties) {
        if (p.state != PartyState::Out || guild_hunt_map(p.hunt) != map) continue;
        if (std::none_of(g_parties.begin(), g_parties.end(), [&](const PartyHere &o) { return o.party == p.id; })) {
            PartyHere here;
            here.party = p.id;
            here.started = p.hunt.started;
            here.target = p.hunt.target;
            here.region = g_region;
            g_parties.push_back(here);
            std::fprintf(stderr, "[field] party %d is on this map, after %s, in area %d\n", p.id, guild_hunt_text(p.hunt).c_str(), p.hunt.area);
        }
    }
    for (PartyHere &here : g_parties) {
        GuildParty *p = guild_party(g, here.party);
        if (p == nullptr || here.monster != 0u || here.region != g_region) continue;
        // Slain by them while the player was in another region: so it is on the way back.
        const GuildTarget &target = guild_targets()[static_cast<std::size_t>(std::max(0, p->hunt.target))];
        const bool slain = here.left_behind && p->state != PartyState::Out && p->won && here.started == p->hunt.started;
        if ((p->state != PartyState::Out && !slain) || guild_hunt_map(p->hunt) != map) continue;
        const int kind = target.kind;
        // The one they were at, if it stands here. Once it is slain no other will do: a second of a pair, or one that has come since.
        const bool same = here.left_behind && (slain || std::any_of(f.monsters.begin(), f.monsters.end(), [&](std::uint32_t o) { return world_animal(o) == here.animal && health_of(m, o) > 0; }));
        for (const std::uint32_t o : f.monsters) {
            if (same && world_animal(o) != here.animal) continue;
            if (m.load8(o + kObjKind) != kind || g_known[o] < 120 || health_of(m, o) <= 0) continue;
            if (std::find(f.captured.begin(), f.captured.end(), o) != f.captured.end()) continue;
            if (hunts_kept_apart() && world_out_of_field(m.load16(o + kObjArea))) continue;   // this region's is dead
            if (std::any_of(g_parties.begin(), g_parties.end(), [&](const PartyHere &q) { return q.monster == o; })) continue;
            here.monster = o;
            here.full = all_health(m, o);
            here.area = -1;
            here.left_behind = false;
            if (slain) { here.health = 1; break; }   // share_hunt does the rest
            // One animal: it has the wounds of both, not the one's on top of the other's.
            if (hunts_kept_apart()) p->hunt.health = std::clamp(health_of(m, o) * guild::kFull / here.full, 1, p->hunt.health);
            here.health = p->hunt.health;
            const int now = std::max(1, here.full * p->hunt.health / guild::kFull);
            m.store16(o + kObjHp, static_cast<std::uint16_t>(now));
            here.left = now;
            p->hunt.by = By::Both;
            here.animal = world_shared(o);
            std::fprintf(stderr, "[field] this quest's monster is party %d's: health %d of %d\n", here.party, now, here.full);
            break;
        }
    }
}

// The one state of the hunt: health and area as the game has them, what the
// party does out of sight taken off there.
void share_hunt(GuestMemory &m, const WorldFrame &f, Guild &g) {
    for (PartyHere &here : g_parties) {
        GuildParty *p = guild_party(g, here.party);
        if (p == nullptr || here.monster == 0u) continue;
        if (std::find(f.monsters.begin(), f.monsters.end(), here.monster) == f.monsters.end()) { here.monster = 0u; guild_release(g, here.party); continue; }
        if (p->state != PartyState::Out) {
            // Slain by them while the player was elsewhere: so it is here too.
            if (p->won && here.health > 0) { m.store16(here.monster + kObjHp, 0u); here.health = 0; }
            continue;
        }
        GuildHunt &h = p->hunt;
        int hp = health_of(m, here.monster);
        // Under a fifth of its health a monster gets 15% back as it picks its next
        // move (the game's own; the player alone sees it too). At a party's pace
        // it would never fall: with them at it, it finds no time for that.
        if (hp > here.left && here.left > 0 && g.time >= h.found_at) {
            std::fprintf(stderr, "[field] vblank %lld: party %d gives its monster no rest: %d, not %d\n", g_vblank, here.party, here.left, hp);
            hp = here.left;
            m.store16(here.monster + kObjHp, static_cast<std::uint16_t>(hp));
        }
        // What neither they nor the background took off, where the player is, is the player's.
        const int gone = here.left - std::max(0, hp), theirs = std::clamp(gone, 0, here.coming);
        here.coming = g_vblank - here.struck > 30 ? 0 : here.coming - theirs;
        if (const int off = gone - theirs; off > 0 && m.load16(here.monster + kObjArea) == f.area) {
            here.part += off * guild::kFull;
            h.helped += here.part / here.full;
            here.part %= here.full;
        }
        h.player_here = here.on_screen;
        if (here.on_screen && g_vblank % 60 == 0) ++h.beside;
        here.left = hp;
        // Caught: over, with health left. What it has stays, it is not to be slain now.
        if (hp > 0 && std::find(f.captured.begin(), f.captured.end(), here.monster) != f.captured.end()) {
            here.health = 0;
            guild_end(g, here.party, true, here.on_screen ? "caught by the player, with them there" : "caught by the player", guild_note(), true);
            continue;
        }
        if (h.health < here.health) {
            hp = std::max(1, hp - std::max(1, (here.health - h.health) * here.full / guild::kFull));
            m.store16(here.monster + kObjHp, static_cast<std::uint16_t>(hp));
            here.left = hp;
        }
        if (hp <= 0) {
            here.health = 0;
            guild_end(g, here.party, true, here.on_screen ? "slain, with another hunter there" : "slain by another hunter", guild_note());
            continue;
        }
        h.health = here.health = std::clamp((hp * guild::kFull + here.full - 1) / here.full, 1, guild::kFull);
        const int area = m.load16(here.monster + kObjArea);
        if (map_of(area) < 0 || map_of(area) != map_of(f.area) || area == here.area) continue;   // (255: kept out of the field, but an area of the Great Forest)
        if (here.area >= 0) {
            h.found_at = g.time + (g_soon ? 3 : between(15, 45));
            std::fprintf(stderr, "[field] party %d: its monster goes from area %d to %d\n", here.party, here.area, area);
        }
        here.area = area;
        h.area = by_day(area);
    }
}

// ---- What each of them does -----------------------------------------------
// Onto the ground `far` from there, with a way there. False if there is none.
bool place_near(FieldHunter &h, float x, float y, float z, float far) {
    host::Vec3 there{};
    if (!g_ground.grid.snap({x, y, z}, 300.0f, there)) return false;
    for (int k = 0; k < 13; ++k) {
        const float a = h.angle + 0.5f * static_cast<float>((k + 1) / 2 * (k % 2 ? 1 : -1));
        host::Vec3 on{};
        std::vector<host::Vec3> path;
        if (!g_ground.grid.snap({x + std::sin(a) * far, there.y, z + std::cos(a) * far}, 200.0f, on) || !g_ground.grid.find_path(on, there, path)) continue;
        h.x = on.x; h.y = on.y; h.z = on.z; h.angle = a;
        h.facing = std::atan2(x - h.x, z - h.z);
        return true;
    }
    return false;
}

void leave(const WorldFrame &f, FieldHunter &h, int to, bool calm = false) {
    host::Vec3 at{};
    start(h, Do::Leave);
    h.calm = calm;
    h.wait = 0;
    h.pace = calm ? walk_pace() : kRunPace;
    h.squeeze = 1.0f;
    h.leads = false;
    h.around = h.hold = h.alone = h.below = 0;
    h.catches_up = false;
    h.looked = 100;
    h.lost = 0;
    h.stops.clear();
    if (exit_to(f, to, at)) { h.to_x = at.x; h.to_y = at.y; h.to_z = at.z; }
    else { h.to_x = h.x; h.to_z = h.z; }
    // One who comes later goes where the others do: what the exit is chosen by may have changed.
    if (group_on())
        for (const FieldHunter &o : g_here)
            if (&o != &h && o.party == h.party && o.doing == Do::Leave) { h.to_x = o.to_x; h.to_y = o.to_y; h.to_z = o.to_z; break; }
    h.heading = std::atan2(h.to_x - h.x, h.to_z - h.z);
}

// ---- On their way together ------------------------------------------------
// The one of them who is nearest to where they go leads, as long as it is under
// way; the others keep to its left and right, a little behind, each drifting a
// bit. Where there is no room beside it they draw in, and where there is none at
// all they follow.
// (To the plant they are bound for, or the exit.)
float still_to_go(const FieldHunter &h, const FieldHunter &with) {
    return with.stops.empty() ? std::hypot(with.to_x - h.x, with.to_z - h.z) : std::hypot(with.stops.front().place.x - h.x, with.stops.front().place.z - h.z);
}
FieldHunter &first_of(FieldHunter &h) {
    FieldHunter *best = nullptr;
    for (FieldHunter &o : g_here) {
        if (o.party != h.party || o.doing != Do::Leave) continue;
        if (o.leads) return o;
        if (best == nullptr || still_to_go(o, o) < still_to_go(*best, *best)) best = &o;
    }
    if (best == nullptr) return h;
    for (FieldHunter &o : g_here) if (o.party == h.party) o.leads = &o == best;   // (one who stopped to gather led before)
    return *best;
}
void at_pace(FieldHunter &h, float want) { h.pace += std::clamp(want - h.pace, -0.3f, 0.3f); }
// How the first of them goes, with so far still to go: at a walk when nobody
// is after them, but for a long stretch; and not away from the others.
void set_pace(FieldHunter &h, float left) {
    if (!h.calm) { at_pace(h, kRunPace); return; }
    const bool runs = h.pace >= kBreaksIntoRun;
    float want = left > (runs ? 1200.0f : 5200.0f) && (runs || h.t > 240) ? kRunPace : walk_pace();
    for (const FieldHunter &o : g_here)
        if (&o != &h && o.party == h.party && o.doing == Do::Leave && std::hypot(o.x - h.x, o.z - h.z) > 420.0f) want = std::min(want, walk_pace() * 0.8f);
    at_pace(h, want);
}
// One vblank beside the first. False: it goes on by itself.
bool beside_first(FieldHunter &h, const FieldHunter &first) {
    int n = 0;
    for (const FieldHunter &o : g_here) {
        if (&o == &h) break;
        if (&o != &first && o.party == h.party && o.doing == Do::Leave) ++n;
    }
    static constexpr float kSide[3] = {145.0f, -150.0f, 60.0f}, kBack[3] = {25.0f, 75.0f, 215.0f};
    const int k = std::min(n, 2);
    const float fx = std::sin(first.heading), fz = std::cos(first.heading), when = static_cast<float>(g_vblank);
    const float side = (h.party % 2 != 0 ? -1.0f : 1.0f) * (kSide[k] + 22.0f * std::sin(when / 170.0f + static_cast<float>(h.guild)));
    const float back = kBack[k] + 30.0f * std::sin(when / 230.0f + 2.0f * static_cast<float>(h.guild));
    const auto place = [&](float part) {
        const float s = side * part, b = back + (1.0f - part) * 150.0f * static_cast<float>(k + 1);
        return host::Vec3{first.x + fz * s - fx * b, first.y, first.z - fx * s - fz * b};
    };
    if (++h.looked > 12) {
        h.looked = 0;
        h.squeeze = 0.0f;
        for (const float part : {1.0f, 0.65f, 0.35f}) {
            const host::Vec3 at = place(part);
            host::Vec3 on{};
            if (!g_ground.grid.snap(at, 40.0f, on) || std::fabs(on.y - first.y) > 110.0f || g_ground.blocked({first.x, first.y + 60.0f, first.z}, {on.x, on.y + 60.0f, on.z})) continue;
            h.squeeze = part;
            break;
        }
    }
    const host::Vec3 at = h.squeeze > 0.0f ? place(h.squeeze) : host::Vec3{first.x, first.y, first.z};
    const float dx = at.x - h.x, dz = at.z - h.z, ahead = dx * fx + dz * fz, d = std::hypot(dx, dz);   // ahead: of the hunter
    const float pace = first.motion == kIdle ? 0.0f : first.pace;
    const bool stood = h.motion == kIdle;
    const auto stands = [&] { h.motion = kIdle; h.pace = 0.0f; return true; };
    // No way to the first (it is up a cliff, say): by itself for a while.
    const auto found_way = [&] { if (h.lost < 3) return true; h.alone = 300; return false; };
    if (h.alone > 0) { if (--h.alone == 0) h.path_age = 1000; return false; }
    // It is in front of them: it lets them come, or, with something after them, runs on. Never back.
    if (h.calm && h.hold > 0) { --h.hold; return stands(); }
    const auto lets_them_come = [&] { if (!h.calm) return false; h.hold = 40; return stands(); };
    const float mine = still_to_go(h, first), theirs = still_to_go(first, first);
    if (ahead < (stood ? -40.0f : -130.0f) && mine < theirs - 60.0f) return lets_them_come();
    // Setting off: once the first of them has turned to where it goes, and is past.
    if (stood && h.calm && ((d < 330.0f && ahead < 40.0f) || std::fabs(std::remainder(first.facing - first.heading, kTurn)) > 0.35f)) return stands();
    if (h.around > 0) --h.around;
    // No room, or something in the way: after the first of them itself, by the paths.
    if ((h.squeeze <= 0.0f || h.around > 0) && d <= 450.0f) {
        if ((h.x - first.x) * fx + (h.z - first.z) * fz > (stood ? 0.0f : 40.0f) && mine < theirs) return lets_them_come();
        const float to = std::hypot(first.x - h.x, first.z - h.z), room = 150.0f * static_cast<float>(k + 1);
        if (pace <= 0.0f && to < room + 60.0f) return stands();
        at_pace(h, std::clamp(pace + (to - room) * 0.02f, pace * 0.6f, kRunPace * 1.25f));
        if (h.pace < 0.3f || to < 80.0f || go(h, first.x, first.y, first.z, 60.0f)) return stands();
        return found_way();
    }
    if (h.squeeze <= 0.0f || d > 450.0f || h.around > 0) {
        const float room = h.squeeze > 0.0f ? 40.0f : 150.0f * static_cast<float>(k + 1), over = d - room;
        if (stood && over < 60.0f) return stands();
        at_pace(h, std::clamp(pace + over * 0.02f, 0.0f, kRunPace * 1.25f));
        if (h.pace < 0.3f || go(h, at.x, at.y, at.z, std::max(60.0f, room * 0.5f))) return stands();
        return found_way();
    }
    if (stood && pace <= 0.0f && d < 120.0f) return stands();
    h.catches_up = ahead > -60.0f && d > (h.catches_up ? 90.0f : 300.0f);
    at_pace(h, h.catches_up ? std::max(kRunPace, pace * 1.25f) : pace <= 0.0f ? (d > 60.0f ? walk_pace() : 0.0f) : std::clamp(pace + ahead * 0.02f, pace * 0.6f, pace * 1.3f));
    if (h.pace < 0.3f) return stands();
    // To its place, and on the way they go: but never backwards.
    const float on = pace > 0.0f ? std::max(ahead + 130.0f, 40.0f) : ahead;
    const float tx = dx + fx * (on - ahead), tz = dz + fz * (on - ahead), td = std::max(1.0f, std::hypot(tx, tz));
    const host::Vec3 to{h.x + tx / td * h.pace, h.y, h.z + tz / td * h.pace};
    if (!ground_for({h.x, h.y, h.z}, to.x, to.z, 30.0f)) {
        h.around = 40;
        if (std::hypot(first.x - h.x, first.z - h.z) < 80.0f || go(h, first.x, first.y, first.z, 60.0f)) return stands();
        return found_way();
    }
    h.facing = turned(h.facing, std::atan2(tx, tz), 0.09f);
    h.x = to.x;
    h.z = to.z;
    h.path_age = 1000;
    h.lost = 0;
    h.motion = gait(h, h.pace);
    return true;
}
// For the checks: how wide they go, and how long the file is.
void tell_group(const FieldHunter &first) {
    static const bool log = std::getenv("PSPRECOMP_MHFU_FIELD_LOG") != nullptr;
    if (!log || g_vblank % 120 != 0) return;
    const float fx = std::sin(first.heading), fz = std::cos(first.heading);
    float l = 0, r = 0, a = 0, b = 0;
    int n = 0;
    for (const FieldHunter &o : g_here) {
        if (o.party != first.party || o.doing != Do::Leave) continue;
        const float dx = o.x - first.x, dz = o.z - first.z, s = dx * fz - dz * fx, w = dx * fx + dz * fz;
        l = std::min(l, s); r = std::max(r, s); a = std::min(a, w); b = std::max(b, w);
        ++n;
    }
    std::fprintf(stderr, "[field] vblank %lld: party %d %s, %d of them, %.0f wide, %.0f deep\n", g_vblank, first.party, first.motion == kWalk ? "walks" : first.motion == kRun ? "runs" : "stands", n, r - l, b - a);
}

// What grows, lies and flies in an area, from the quest's own list of what is gathered where
// (as mhfu_adapter.cpp reads it): what the player picks by hand, mines and nets.
// PSPRECOMP_MHFU_FIELD_TOOLS=0 (the control): plants only. 2 (test): insects, however far they are, and nothing else.
bool insects_only() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_TOOLS"); return v != nullptr && *v == '2'; }();
    return on;
}
struct Growth { host::Vec3 at; int motion; float wide; };
std::vector<Growth> plants_in(const GuestMemory &m, int area) {
    static const bool tools = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_TOOLS"); return v == nullptr || *v != '0'; }();
    std::vector<Growth> out;
    const auto ram = [](std::uint32_t a) { return a >= 0x08800000u && a < 0x0C000000u; };
    const std::uint32_t game = m.load32(0x089CC558u), quest = m.load32(0x08A62D9Cu);
    if (!ram(game) || !ram(quest)) return out;
    const std::uint32_t entry = 0x09CE4808u + 8u * m.load8(game + 0x6AF10u), count = m.load32(entry), ids = m.load32(entry + 4u), areas = m.load32(quest + 0x60u);
    if (count == 0u || count > 32u || !ram(ids) || !ram(areas)) return out;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (m.load16(ids + 2u * i) != area || m.load32(areas + 4u * i) == 0u) continue;
        std::uint32_t at = m.load32(areas + 4u * i) + m.load32(quest + 0x50u);
        if (!ram(at) && at < vcs::mod::kModMemoryBase) return out;
        if (at >= vcs::mod::kModMemoryBase) at += 24u;   // the first is the lost pack's (mhfu_pack_host.cpp)
        for (int n = 0; n < 24 && loadf(m, at) != -1.0f; ++n, at += 24u)
        {
            const int kind = m.load16(at + 20u);
            if (m.load16(at + 22u) == 0xFFu) continue;   // not on this quest
            if (insects_only() ? kind != 4 : kind != 0 && !(tools && (kind == 3 || kind == 4))) continue;
            if (kind != 4 && loadf(m, at + 12u) > (kind == 0 ? 250.0f : 500.0f)) continue;   // (insects are caught anywhere in their meadow, however wide)
            out.push_back({{loadf(m, at), loadf(m, at + 4u), loadf(m, at + 8u)}, kind == 3 ? kMine : kind == 4 ? kNet : kGather, loadf(m, at + 12u)});
        }
        break;
    }
    return out;
}
// (By its kind alone: the game's own list has every one of them, whatever health is left.)
bool is_large(const GuestMemory &m, std::uint32_t o) { return large_kind(m.load8(o + kObjKind)); }
// A large monster is about: no time for flowers.
bool danger(const GuestMemory &m, const WorldFrame &f) {
    return std::any_of(f.monsters.begin(), f.monsters.end(), [&](std::uint32_t o) {
        if (m.load16(o + kObjArea) != f.area || health_of(m, o) <= 0) return false;
        if (std::find(f.captured.begin(), f.captured.end(), o) != f.captured.end()) return false;   // it sleeps on
        return is_large(m, o);
    });
}
// Nobody chases them: the party stops at one or two plants by the way, all of
// them round it, and goes on together. What they find is not counted, and the player's plants stay whole.
// PSPRECOMP_MHFU_FIELD_STOPS=0 (the control): straight through.
// PSPRECOMP_MHFU_FIELD_FISH=0 (the control): no water, only plants, ore and insects. 2 (test): however far it is, and nothing else.
constexpr float kLookAhead = 300.0f;
// Where the nth of them stands to fish at a spot: as near the water as one can walk, side by side,
// all turned the way the game turns the player there (the float goes some 300 to 450 that way).
// `from` there, and from there to `out`: a lake may lie below a ledge nobody climbs back up.
bool shore(int area, const host::Landmark &spot, int nth, const host::Vec3 &from, const host::Vec3 &out, host::Vec3 &on) {
    std::vector<host::Vec3> path;
    // Walls the grid does not know hold the player back from the middle of these.
    const int day = by_day(area);
    const float behind = day == 144 ? 180.0f : day == 154 ? 270.0f : day == 42 ? 300.0f : day == 251 ? 240.0f : 0.0f;
    int failed = 0;
    const float dx = std::sin(spot.facing), dz = std::cos(spot.facing), side = nth == 0 ? 0.0f : nth % 2 != 0 ? 150.0f : -150.0f;
    for (float back = behind; back * back + side * side < spot.radius * spot.radius; back += 30.0f) {
        const float x = spot.position.x - dx * back + dz * side, z = spot.position.z - dz * back - dx * side;
        if (!g_ground.grid.snap({x, spot.position.y, z}, 25.0f, on) || std::fabs(on.y - spot.position.y) > 52.0f) continue;   // (the game asks for 50, and one shore lies just at that)
        if (std::hypot(on.x - spot.position.x, on.z - spot.position.z) > spot.radius) continue;
        if (!g_ground.grid.find_path(on, out, path)) continue;   // (from there first: out on the water that is soon answered)
        if (g_ground.grid.find_path(from, on, path)) return true;
        if (++failed == 3) return false;   // (each of these went through all the ground there is)
    }
    return false;
}
std::vector<host::Landmark> waters(const WorldFrame &f) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_FISH"); return v != nullptr && *v == '0'; }();
    std::vector<host::Landmark> marks;
    if (off || f.landmarks == nullptr || f.area == 50 || !f.landmarks(marks)) return {};   // (50, the desert by night: a floor lies over that lake)
    std::erase_if(marks, [](const host::Landmark &l) { return l.kind != host::Landmark::Kind::Spot || l.game_type != kFishingSpot; });
    return marks;
}
// The place of a meadow nearest to the way from a to b, well inside it.
host::Vec3 meadow(const host::Vec3 &middle, float wide, const host::Vec3 &a, const host::Vec3 &b) {
    const float dx = b.x - a.x, dz = b.z - a.z, all = dx * dx + dz * dz;
    const float t = all < 1.0f ? 0.0f : std::clamp(((middle.x - a.x) * dx + (middle.z - a.z) * dz) / all, 0.0f, 1.0f);
    const float x = a.x + dx * t - middle.x, z = a.z + dz * t - middle.z, off = std::hypot(x, z), most = wide * 0.7f;
    const float s = off <= most ? 1.0f : most / off;
    return {middle.x + x * s, middle.y, middle.z + z * s};
}
void look_about(const GuestMemory &m, const WorldFrame &f, FieldHunter &h, int nth) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_STOPS"); return v != nullptr && *v == '0'; }();
    h.stops.clear();
    if (off) return;
    std::vector<host::Vec3> path;
    const auto leads = [&](const host::Vec3 &a, const host::Vec3 &b) { return g_ground.grid.find_path(a, b, path); };
    const auto both_ways = [&](const host::Vec3 &a, const host::Vec3 &b) { return leads(a, b) && leads(b, a); };
    // Each a place of its own round it, looking at it.
    const auto beside = [&](const host::Vec3 &plant, const host::Vec3 &look, int motion) {
        // Two of them fish; the look tells which way. A third keeps watch.
        const bool fishes = motion == kCast;
        if (fishes && nth < 2) {
            for (const host::Landmark &spot : waters(f)) {
                host::Vec3 on{};
                if (std::hypot(spot.position.x - plant.x, spot.position.z - plant.z) > spot.radius + 1.0f || !shore(f.area, spot, nth, plant, plant, on)) continue;
                h.stops.push_back({on, plant, {on.x + std::sin(spot.facing) * kLookAhead, on.y, on.z + std::cos(spot.facing) * kLookAhead}, motion});
                return;
            }
        }
        const bool tool = motion != kGather && !fishes;   // a pickaxe lands 120 before the hunter: so far from the ore itself, not from the floor by it
        const host::Vec3 round = tool ? look : plant;
        const float way = std::atan2(h.x - round.x, h.z - round.z);
        // (who kneels needs 140 to the next, or they are inside each other; the last two rings are for who only watches)
        for (const float far : {tool ? 150.0f : 125.0f, tool ? 125.0f : 90.0f, tool ? 180.0f : 60.0f, 240.0f, 320.0f})
        for (const float turn : {0.0f, 0.12f, -0.12f, 0.24f, -0.24f, 0.4f}) {
            const bool watches = far > 200.0f;
            if (watches ? nth == 0 : fishes || (!tool && far < 80.0f && nth > 0)) continue;
            const float a = way + (static_cast<float>((nth + 1) / 2) * (nth % 2 != 0 ? 0.25f : -0.25f) + turn) * kTurn;
            host::Vec3 on{};
            if (!g_ground.grid.snap({round.x + std::sin(a) * far, plant.y, round.z + std::cos(a) * far}, 40.0f, on) || std::fabs(on.y - plant.y) > 120.0f || !both_ways(plant, on)) continue;
            if (fishes && ((on.x - plant.x) * (look.x - plant.x) + (on.z - plant.z) * (look.z - plant.z)) / kLookAhead > 60.0f) continue;   // not out before the lines
            if (std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &o) { return &o != &h && std::any_of(o.stops.begin(), o.stops.end(), [&](const FieldHunter::Stop &s) { return std::hypot(s.place.x - on.x, s.place.z - on.z) < (tool ? 130.0f : 140.0f); }); })) continue;
            if (watches) h.stops.push_back({on, plant, {2.0f * on.x - plant.x, on.y, 2.0f * on.z - plant.z}, kIdle});   // no room at it: it keeps watch, its back to them
            else h.stops.push_back({on, plant, look, motion});
            return;
        }
        h.stops.push_back({plant, plant, look, motion});   // no room: passes by it
    };
    for (const FieldHunter &o : g_here)
        if (&o != &h && o.party == h.party && o.doing == Do::Leave && !o.stops.empty() &&
            std::none_of(o.stops.begin(), o.stops.end(), [](const FieldHunter::Stop &s) { return s.motion == kIdle; })) {   // where the first of them goes (one who watches does not tell what is there)
            const std::vector<FieldHunter::Stop> theirs = o.stops;
            for (const FieldHunter::Stop &s : theirs) beside(s.plant, s.look, s.motion);
            return;
        }
    if (nth > 0) return;
    const float whole = std::hypot(h.to_x - h.x, h.to_z - h.z), most_further = whole < 400.0f ? 7000.0f : 3500.0f;   // (in and out the same way: it is what they came for)
    struct Near { float first; host::Vec3 second, look; int motion; };
    std::vector<Near> near;   // by how much further it is
    const host::Vec3 start_at{h.x, h.y, h.z};
    static const bool any = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_FISH"); return v != nullptr && *v == '2'; }();
    for (const host::Landmark &spot : insects_only() ? std::vector<host::Landmark>{} : waters(f)) {
        host::Vec3 on{};
        const float more = std::hypot(spot.position.x - h.x, spot.position.z - h.z) + std::hypot(h.to_x - spot.position.x, h.to_z - spot.position.z) - whole;
        if ((more > most_further && !any) || !shore(f.area, spot, 0, start_at, {h.to_x, h.to_y, h.to_z}, on)) continue;
        near.push_back({more - 1000.0f, on, {on.x + std::sin(spot.facing) * kLookAhead, on.y, on.z + std::cos(spot.facing) * kLookAhead}, kCast});   // (rather than one more plant)
        break;
    }
    for (const auto &[middle, motion, wide] : plants_in(m, f.area)) {
        if (any) break;
        host::Vec3 on{}, p = middle;
        if (motion == kNet) {
            p = meadow(middle, wide, start_at, {h.to_x, h.to_y, h.to_z});
            if (!g_ground.grid.snap(p, 150.0f, on) || std::fabs(on.y - p.y) > 150.0f || !leads(start_at, on)) p = middle;
        }
        const float more = std::hypot(p.x - h.x, p.z - h.z) + std::hypot(h.to_x - p.x, h.to_z - p.z) - whole;
        if ((more > most_further && !insects_only()) || !g_ground.grid.snap(p, 150.0f, on) || std::fabs(on.y - p.y) > 150.0f) continue;
        if (std::any_of(near.begin(), near.end(), [&](const auto &n) { return std::hypot(n.second.x - on.x, n.second.z - on.z) < 400.0f; })) continue;   // the same patch
        near.push_back({more, on, p, motion});
    }
    std::sort(near.begin(), near.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    // Only what one can walk to, and on from to the way out.
    const host::Vec3 &here = start_at, out{h.to_x, h.to_y, h.to_z};
    const std::size_t most = static_cast<std::size_t>(between(1, 2));
    std::size_t kept = 0;
    const auto take = [&](bool other) {
        for (std::size_t k = kept; k < near.size();) {
            if (other && near[k].motion == near[0].motion) { ++k; continue; }
            if (!leads(here, near[k].second) || !leads(near[k].second, out)) { near.erase(near.begin() + static_cast<std::ptrdiff_t>(k)); continue; }
            std::rotate(near.begin() + static_cast<std::ptrdiff_t>(kept), near.begin() + static_cast<std::ptrdiff_t>(k), near.begin() + static_cast<std::ptrdiff_t>(k) + 1);
            ++kept;
            return true;
        }
        return false;
    };
    if (take(false) && most > 1 && !take(true)) take(false);   // who stops twice does two different things, if there are
    static const bool log = std::getenv("PSPRECOMP_MHFU_FIELD_LOG") != nullptr;
    for (std::size_t k = 0; log && k < near.size(); ++k)
        std::fprintf(stderr, "[field] by their way: %d at (%.0f, %.0f), %.0f further%s\n", near[k].motion, near[k].second.x, near[k].second.z, near[k].first, k < kept ? ", they stop there" : "");
    near.resize(kept);
    std::sort(near.begin(), near.end(), [&](const auto &a, const auto &b) { return std::hypot(a.second.x - h.x, a.second.z - h.z) < std::hypot(b.second.x - h.x, b.second.z - h.z); });
    if (near.size() == 2 && !leads(near[0].second, near[1].second)) near.pop_back();
    for (const auto &n : near) beside(n.second, n.look, n.motion);
}

// PSPRECOMP_MHFU_FIELD_READ=0 (the control): they do not read the monster.
bool reading_on() {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_READ"); return v != nullptr && *v == '0'; }();
    return !off;
}

void learn_from_blow(const GuestMemory &m, std::uint32_t monster, float x, float z);
// How hard a blow is, in hundredths of a large monster's: a hornet or a boar only scratches.
int force_of(const GuestMemory &m, const Blow &b) { return b.owner != 0u && !is_large(m, b.owner) ? 25 : 100; }
// Carted for the third time: their pack lies where that one fell.
void leave_pack(Guild &g, const FieldHunter &h) {
    const GuildParty *p = guild_party(g, h.party);
    if (p == nullptr || p->state != PartyState::Back) return;
    if (world_region() != 0) { pack_drop(g, h.party, g.time); return; }   // a pack is found in the first region only (mhfu_pack_host.cpp)
    if (!walkable(h.x, h.y, h.z)) return;
    if (pack_place(g, h.party, g.time, g_area, static_cast<int>(h.x), static_cast<int>(h.y), static_cast<int>(h.z)))
        std::fprintf(stderr, "[field] vblank %lld: party %d leaves its pack at (%.0f, %.0f, %.0f)\n", g_vblank, h.party, h.x, h.y, h.z);
}

void take_blows(GuestMemory &m, Guild &g) {
    for (const Blow &b : g_blows)
        for (FieldHunter &h : g_here) {
            if (h.body.obj != b.victim || h.safe > 0 || h.doing == Do::Away || h.doing == Do::Fallen || h.doing == Do::Pose ||
                h.ledge.move != Ledge::Move::None) continue;   // (not between two floors)
            GuildHunter *o = guild_hunter(g, h.guild);
            if (o == nullptr) continue;
            const float dx = h.x - b.x, dz = h.z - b.z, d = std::max(1.0f, std::hypot(dx, dz));
            const int does = answers_on() ? m.load8(b.attack + kShotDoes) : between(0, 99) < 55 ? 2 : 1;
            if (no_answer(does)) continue;
            if (b.owner != 0u && !is_large(m, b.owner)) for (PartyHere &q : g_parties) if (q.party == h.party) q.hit_by = b.owner;
            learn_from_blow(m, b.owner, h.x, h.z);
            const bool front = std::fabs(std::remainder(std::atan2(-dx, -dz) - h.facing, kTurn)) < kTurn * 0.25f;
            Answer answer = answer_to(does, answers_on() ? m.load8(b.attack + kShotWeight) : 0, front);
            if (answers_on() && m.load8(b.attack + kShotPower) == 0u) answer.wounds = false;
            // On the shield, if it is up and that way: pushed back, a scratch.
            if (h.doing == Do::Guard && h.t >= kGuardCounts && std::fabs(std::remainder(std::atan2(-dx, -dz) - h.facing, kTurn)) < 1.4f) {
                const int before = o->health;
                const bool out = answer.wounds && !lance(h.weapon->kind) && guild_hurt(g, h.guild, force_of(m, b) / 8, guild_note());
                std::fprintf(stderr, "[field] vblank %lld: hunter %d blocks (attack %04X), health %d to %d\n", g_vblank, h.guild, m.load16(b.attack + 0x1Au), before, out ? 0 : o->health);
                if (out) leave_pack(g, h);
                h.push_x = dx / d;
                h.push_z = dz / d;
                h.pushed = lance(h.weapon->kind) ? 6 : 14;
                h.safe = 40;
                h.counters = true;
                if (out) {   // too much for it: carted, once
                    h.pushed = 0;
                    h.counters = false;
                    struck(h, Do::Fallen, answer_to(2, 0, true), true);
                    h.safe = 1000;
                }
                continue;
            }
            // A glancing one leaves no wound: the better the hunter, the more of
            // them, but for a monster it can read (then it is up to its feet).
            const PartyHere *from = nullptr;
            for (const PartyHere &q : g_parties) if (prey(q) == b.owner && b.owner != 0u) from = &q;
            const bool glancing = answer.wounds && between(0, 99) < 15 + (from != nullptr && reading_on() && g_book.knows(m.load8(b.owner + kObjKind)) ? 0 : o->skill / 2);
            const int before = o->health, carts = o->carts;
            const bool out = answer.wounds && !glancing && guild_hurt(g, h.guild, force_of(m, b), guild_note());
            if (glancing) answer = answer_to(1, 0, front);
            std::fprintf(stderr, "[field] vblank %lld: hunter %d %s (attack %04X): %s (%02X), health %d to %d\n", g_vblank, h.guild, answer.wounds ? "is hit" : "is not hurt", m.load16(b.attack + 0x1Au),
                         out ? "carted" : glancing ? "glancing" : answer.what, does, before, o->carts != carts ? 0 : o->health);
            if (from != nullptr) {
                const float mx = loadf(m, b.owner + kObjAt), mz = loadf(m, b.owner + kObjAt + 8u);
                std::fprintf(stderr, "[field]    in %d at %lld, doing %d for %d (blow %d), %.0f away at %.2f, planned %d at %d\n", from->motion, g_vblank - from->motion_at, static_cast<int>(h.doing), h.t,
                             h.doing == Do::Swing ? h.swing->length : 0, std::hypot(h.x - mx, h.z - mz),
                             std::remainder(std::atan2(h.x - mx, h.z - mz) - static_cast<float>(m.load16(b.owner + kObjFacing)) * kTurn / 65536.0f, kTurn), static_cast<int>(h.reading.plan), h.reading.sees);
            }
            if (out) leave_pack(g, h);
            h.push_x = dx / d;
            h.push_z = dz / d;
            if (out) answer = answer_to(2, 0, front);
            struck(h, out ? Do::Fallen : !answer.wounds ? Do::Cower : glancing || answer.phases[1].length == 0 ? Do::Stagger : Do::Thrown, answer, front);
            h.safe = out ? 1000 : answer.safe;
        }
    g_blows.clear();
}

// What a blow of its takes off: as much as the guild gives it for the time since
// its last one.
int worth(FieldHunter &h, PartyHere &here, const GuildHunter &o, const GuildHunt &hunt, double least) {
    const double seconds = std::clamp(static_cast<double>(g_vblank - h.blow_at) / 60.0, least, 9.0);
    h.blow_at = g_vblank;
    if (here.foe != 0u) return (20 + 8 * o.weapon) * between(60, 140) / 100;   // a small one: as a player's middling blow, and no part of their hunt
    h.owed += guild_might(o, hunt) * seconds * here.full / guild::kFull * between(60, 140) / 100.0;
    const int off = static_cast<int>(h.owed);
    h.owed -= off;
    here.coming += off;
    here.struck = g_vblank;
    return off;
}

// ---- Arrows and bullets ---------------------------------------------------
// The game makes the shot, from the weapon as it is held; its way is set right
// once it is in the air (aim_shots).
void shoot(psprecomp::Runtime &rt, FieldHunter &h, const PartyHere &here) {
    GuestMemory &m = rt.memory();
    const bool bow = h.weapon->kind == kBow;
    const std::uint32_t obj = h.body.obj, code = bow ? kBowShoots : kGunShoots;
    if (rt.function_at(code) == nullptr) return;
    m.store16(obj + kObjAimHeading, static_cast<std::uint16_t>(static_cast<int>(h.facing * 65536.0f / kTurn)));
    m.store8(obj + kObjAimPitch, 0u);
    m.store8(obj + kObjCharge, 1u);
    m.store16(obj + 0x322u, static_cast<std::uint16_t>(between(0, 32767)));   // the game's dice for this blow
    const std::uint32_t list = m.load32(kAttacks);
    if (list == 0u) return;
    if (bow) call_game(rt, code, {list, obj});
    else call_game_f(rt, code, {list, obj, 0u, kMuzzleBone, 0u}, {1.0f});
    int made = 0;
    std::uint32_t at = m.load32(list + kFirstAttack);
    for (int n = 0; at >= 0x08800000u && at < 0x0C000000u && n < 64; at = m.load32(at + 4u), ++n) {
        if (m.load32(at + kShotOwner) != obj || std::any_of(g_shots.begin(), g_shots.end(), [&](const Shot &s) { return s.attack == at; })) continue;
        g_shots.push_back({at, 0u, obj, prey(here), false, false, g_vblank});
        ++made;
    }
    ++h.missed;   // until it hits
    std::fprintf(stderr, "[field] vblank %lld: hunter %d shoots, %d in the air\n", g_vblank, h.guild, made);
}

// A shot flies where its hunter looks: at the nearest part of the monster.
void aim_shots(GuestMemory &m) {
    std::vector<std::uint32_t> live;
    std::uint32_t at = m.load32(m.load32(kAttacks) + kFirstAttack);
    for (int n = 0; at >= 0x08800000u && at < 0x0C000000u && n < 64; at = m.load32(at + 4u), ++n) live.push_back(at);
    std::erase_if(g_shots, [&](const Shot &s) { return std::find(live.begin(), live.end(), s.attack) == live.end() || m.load32(s.attack + kShotOwner) != s.owner; });
    std::uint32_t last = 0u;
    int spread = 0;
    for (Shot &s : g_shots) {
        spread = s.owner == last ? spread + 1 : 0;   // several at once: beside one another
        last = s.owner;
        if (s.aimed) continue;
        const float vx = loadf(m, s.attack + kShotSpeed), vy = loadf(m, s.attack + kShotSpeed + 4u), vz = loadf(m, s.attack + kShotSpeed + 8u);
        const float speed = std::sqrt(vx * vx + vy * vy + vz * vz), x = loadf(m, s.attack + kShotAt), y = loadf(m, s.attack + kShotAt + 4u), z = loadf(m, s.attack + kShotAt + 8u);
        if (!(speed > 5.0f && speed < 1000.0f)) continue;   // not on its way yet
        s.aimed = true;
        const PartyHere *here = nullptr;
        for (const PartyHere &p : g_parties) if (prey(p) == s.monster && s.monster != 0u) here = &p;
        float gap = 0;
        const Place *on = here != nullptr ? nearest(here->body, x, y, z, gap) : nullptr;
        if (on == nullptr) continue;
        const float dx = on->x - x, dy = on->y - y, dz = on->z - z, d = std::max(1.0f, std::hypot(dx, dz)), steps = std::max(1.0f, d / speed);
        const float up = std::clamp(dy / steps - loadf(m, s.attack + kShotPull) * steps * 0.5f, -0.7f * speed, 0.7f * speed);
        const float flat = std::sqrt(speed * speed - up * up);
        const float a = std::atan2(dx, dz) + 0.05f * static_cast<float>((spread + 1) / 2 * (spread % 2 ? 1 : -1));
        storef(m, s.attack + kShotSpeed, std::sin(a) * flat);
        storef(m, s.attack + kShotSpeed + 4u, up);
        storef(m, s.attack + kShotSpeed + 8u, std::cos(a) * flat);
        static const bool log = std::getenv("PSPRECOMP_MHFU_FIELD_LOG") != nullptr;
        if (log) std::fprintf(stderr, "[field] vblank %lld: shot %08X from (%.0f, %.0f, %.0f) for (%.0f, %.0f, %.0f), %.0f a frame, was (%.0f, %.0f, %.0f)\n", g_vblank, s.attack, x, y, z, on->x, on->y, on->z, speed, vx, vy, vz);
    }
}

// It is going to sleep in the player's trap: hands off, or it wakes.
bool being_caught(const GuestMemory &m, std::uint32_t monster) {
    return captures_on() && m.load8(monster + kObjCondition) == 1u && (m.load8(monster + kObjTrapped) != 0u || m.load8(monster + kObjPit) != 0u);
}

void strike(psprecomp::Runtime &rt, FieldHunter &h, PartyHere &here, const GuildHunter &o, const GuildHunt &hunt) {
    GuestMemory &m = rt.memory();
    const std::uint32_t foe = prey(here);
    if (foe == 0u || being_caught(m, foe)) return;
    float gap = 0;
    const float hy = h.y + 90.0f;
    const Place *at = nearest(here.body, h.x, hy, h.z, gap);
    if (at == nullptr || gap > h.weapon->reach + 40.0f) return;   // it is no longer there
    const int hp = health_of(m, foe), off = worth(h, here, o, hunt, 1.0);
    const std::uint32_t tally = foe + kObjPartDamage + 2u * static_cast<std::uint32_t>(at->part);
    m.store16(tally, static_cast<std::uint16_t>(static_cast<std::int16_t>(m.load16(tally)) + off));
    m.store8(foe + kObjWasHit, 2u);
    m.store8(foe + kObjHitPart, static_cast<std::uint8_t>(at->part));
    m.store16(foe + kObjHitBy, 0u);
    m.store32(foe + kObjLastBlow, 0u);   // no record of it: the game looks first
    std::fprintf(stderr, "[field] vblank %lld: hunter %d strikes for %d at part %d (bone %d, %.0f away), %d left\n", g_vblank, h.guild, off, at->part, at->bone, gap, std::max(0, hp - off));
    // Blood where it went in, as for a middling blow of the player's.
    static const std::uint32_t where = vcs::mod::mod_alloc(rt, 16u);
    if (where == 0u || rt.function_at(kBloodAt) == nullptr || rt.function_at(kBloodFrom) == nullptr) return;
    const float dx = h.x - at->x, dy = hy - at->y, dz = h.z - at->z, d = std::max(1.0f, std::sqrt(dx * dx + dy * dy + dz * dz)), k = std::min(1.0f, at->r * 0.8f / d);
    storef(m, where, at->x + dx * k);
    storef(m, where + 4u, at->y + dy * k);
    storef(m, where + 8u, at->z + dz * k);
    storef(m, where + 12u, 1.0f);
    call_game_f(rt, kBloodFrom, {foe, static_cast<std::uint32_t>(at->bone), 0u, 2u, where, 1u}, {0.8f});
    call_game_f(rt, kBloodAt, {foe, where, 2u, 2u, 1u, 1u}, {0.8f});
}

// The potion's green light and its glints, as round the player (from 0x09AAC8A0).
void drink_glow(psprecomp::Runtime &rt, const FieldHunter &h) {
    if (rt.function_at(kDrinkGlow) != nullptr) call_game_f(rt, kDrinkGlow, {h.body.obj, 0u, 0u, 10u, 0u}, {4.0f});
}

// PSPRECOMP_MHFU_FIELD_RUN="x,y,z;x,y,z" (test): instead of fighting they run
// from one place to the next and round again (over a ledge, say).
const std::vector<host::Vec3> &run_between() {
    static const std::vector<host::Vec3> points = [] {
        std::vector<host::Vec3> out;
        const char *p = std::getenv("PSPRECOMP_MHFU_FIELD_RUN");
        host::Vec3 at{};
        for (int used = 0; p != nullptr && std::sscanf(p, "%f,%f,%f%n", &at.x, &at.y, &at.z, &used) == 3; used = 0) {
            out.push_back(at);
            p += used;
            if (*p == ';') ++p;
        }
        return out;
    }();
    return points;
}

// The hunter on the floor under it, by a ledge move if that is far up or down.
void on_floor(FieldHunter &h) {
    float floor = h.y;
    if (!g_ground.height(h.x, h.z, h.y, floor)) return;
    if (std::fabs(floor - h.y) > kLedge && (h.doing == Do::Come || h.doing == Do::Retreat || h.doing == Do::Leave)) to_ledge(h, floor);
    else h.y += std::clamp(floor - h.y, -30.0f, 16.0f);
}

// ---- Reading the monster ---------------------------------------------------
// The owner's design (2026-12-23): as a fighting game's computer reads the
// player's buttons, they read the monster's moves; masters dodge most of it, new
// ones block or dodge badly. Never at once and never surely: how soon a hunter
// sees it, how well it times the roll and whether it goes the right way are its
// skill (its own, whatever the monster) and how badly it is hurt.
int eye(const GuildHunter &o) {
    static const std::vector<int> set = [] {   // PSPRECOMP_MHFU_FIELD_SKILL="10,50,95" (test): in turn
        std::vector<int> v;
        for (const char *c = std::getenv("PSPRECOMP_MHFU_FIELD_SKILL"); c != nullptr && *c != '\0'; c += *c == ',') {
            char *end = nullptr;
            v.push_back(static_cast<int>(std::strtol(c, &end, 10)));
            if (end == c) break;
            c = end;
        }
        return v;
    }();
    if (!set.empty()) return set[static_cast<std::size_t>(std::max(0, o.id - 1)) % set.size()];
    return o.skill;
}

// Every monster in the area: which move it is in, and what that move does. The
// game's own list says when an attack of its is live and what shape it has: a
// list like that of a monster's body, at +0x34, of places on its bones.
struct Watched {
    int motion = -1, before = -1, lead = 0;              // the one before, and how long it lasted
    long long since = 0, first = -1;                     // first: its first blow in this move
    float x = 0, y = 0, z = 0, facing = 0, pace = 1.0f;
    std::set<std::pair<std::uint32_t, std::uint32_t>> old;   // attacks left from the move before
};
std::map<std::uint32_t, Watched> g_watched;

bool g_book_held = false;
std::filesystem::path book_file() { return world_save_folder() / "moves.txt"; }
void open_book() {
    static bool open = false;
    if (open) return;
    open = true;
    // PSPRECOMP_MHFU_FIELD_BOOK=0 (test): they begin with nothing and learn it all.
    if (const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_BOOK"); v == nullptr || *v != '0') {
        moves_read(
#include "mhfu_moves.inc"
            , g_book);
        g_book_held = vcs::read_kept(book_file(), [](const std::string &text) { return moves_read(text, g_book); }) == vcs::Kept::Held;
    }
    g_book.changed = false;
    std::fprintf(stderr, "[moves] %zu attacks known\n", g_book.moves.size());
}
void save_book() {
    if (!g_book.changed || g_book_held) return;
    if (std::string why; !vcs::write_kept(book_file(), moves_write(g_book), &why)) {
        std::fprintf(stderr, "[moves] moves.txt was not written: %s\n", why.c_str());
        return;
    }
    g_book.changed = false;
    std::fprintf(stderr, "[moves] %zu attacks known, saved\n", g_book.moves.size());
}

void watch_monsters(const GuestMemory &m, const WorldFrame &f) {
    open_book();
    std::map<std::uint32_t, std::set<std::pair<std::uint32_t, std::uint32_t>>> live;
    std::uint32_t at = m.load32(m.load32(kAttacks) + kFirstAttack);
    for (int n = 0; at >= 0x08800000u && at < 0x0C000000u && n < 64; at = m.load32(at + 4u), ++n) live[m.load32(at + kShotOwner)].insert({at, m.load16(at + 0x1Au)});
    std::erase_if(g_watched, [&](const auto &w) { return std::find(f.monsters.begin(), f.monsters.end(), w.first) == f.monsters.end(); });
    for (const std::uint32_t o : f.monsters) {
        if (m.load16(o + kObjArea) != f.area || health_of(m, o) <= 0) { g_watched.erase(o); continue; }
        Watched &w = g_watched[o];
        const int kind = m.load8(o + kObjKind);
        const auto now = live.find(o);
        if (const int motion = m.load16(o + kObjMotion); motion != w.motion) {
            w.before = w.motion;
            w.lead = static_cast<int>(g_vblank - w.since);
            w.motion = motion;
            w.since = g_vblank;
            w.first = -1;
            w.x = loadf(m, o + kObjAt);
            w.y = loadf(m, o + kObjAt + 4u);
            w.z = loadf(m, o + kObjAt + 8u);
            w.facing = static_cast<float>(m.load16(o + kObjFacing)) * kTurn / 65536.0f;
            w.old = now == live.end() ? std::set<std::pair<std::uint32_t, std::uint32_t>>{} : now->second;
            continue;
        }
        if (w.before < 0 || now == live.end() || std::includes(w.old.begin(), w.old.end(), now->second.begin(), now->second.end())) continue;
        const int into = static_cast<int>(g_vblank - w.since);
        if (w.first < 0) {
            w.first = g_vblank;
            const bool fresh = g_book.find(kind, w.motion) == nullptr;
            w.pace = std::clamp(g_book.struck(kind, w.motion, w.before, w.lead, into, w.pace), 0.5f, 1.0f);
            if (fresh) std::fprintf(stderr, "[moves] vblank %lld: kind %d strikes in %d, at %d: new to them\n", g_vblank, kind, w.motion, into);
        }
        if (g_vblank - w.first > 120) continue;
        static std::vector<Place> shape;
        shape.clear();
        for (const auto &a : now->second) if (!w.old.contains(a)) shape_of(m, o, a.first, shape);
        for (const Place &p : shape) {
            if (p.y - p.r > w.y + 170.0f) continue;   // overhead
            g_book.reaches(kind, w.motion, std::atan2(p.x - w.x, p.z - w.z) - w.facing, std::hypot(p.x - w.x, p.z - w.z), p.r, static_cast<int>(static_cast<float>(into) / w.pace));
        }
    }
    if (g_vblank % 3600 == 0) save_book();
}

// Where a blow landed on one of them: all there is to go by for what a monster
// spits or throws, which has no place on its bones.
void learn_from_blow(const GuestMemory &m, std::uint32_t monster, float x, float z) {
    const auto at = g_watched.find(monster);
    if (at == g_watched.end() || at->second.first < 0) return;
    const Watched &w = at->second;
    g_book.reaches(m.load8(monster + kObjKind), w.motion, std::atan2(x - w.x, z - w.z) - w.facing, std::hypot(x - w.x, z - w.z), 60.0f, static_cast<int>(static_cast<float>(g_vblank - w.since) / w.pace));
}

// When the move it is in comes to a place, in vblanks from its start; -1 never.
int comes_to(const PartyHere &here, const Move &move, float x, float z, float margin) {
    const float dx = x - here.from_x, dz = z - here.from_z;
    const int at = move_comes(move, std::atan2(dx, dz) - here.from_facing, std::hypot(dx, dz), margin);
    return at < 0 ? -1 : static_cast<int>(static_cast<float>(at) * here.pace);
}

void read_monster(const GuestMemory &m, FieldHunter &h, const PartyHere &here, const GuildHunter &o) {
    Reading &r = h.reading;
    h.eye = std::clamp(eye(o) - (o.health < guild::kFull * 2 / 5 ? 15 : 0), 0, 100);
    const bool looks_again = r.since == here.motion_at && r.again != 0 && g_vblank >= r.again;
    if (r.since == here.motion_at && !looks_again) return;   // seen already
    if (!looks_again) {
        r = {};
        r.since = here.motion_at;
        r.move = g_book.find(m.load8(prey(here) + kObjKind), here.motion);
        if (r.move == nullptr) return;
    }
    r.again = 0;
    const int e = h.eye, poor = 100 - e, comes = comes_to(here, *r.move, h.x, h.z, 30.0f);
    // A new hunter also jumps at what will not reach it.
    // Else it goes on looking: it may walk into it yet.
    if (comes >= 0 ? looks_again && comes < g_vblank - here.motion_at : looks_again || between(0, 99) >= poor / 6) {
        if (g_vblank - here.motion_at < r.move->over) r.again = g_vblank + 5;
        return;
    }
    r.sees = 8 + poor * 22 / 100 + between(-3 - poor * 8 / 100, 3 + poor * 8 / 100);
    r.sees = std::max(0, r.sees - static_cast<int>(static_cast<float>(move_told(*r.move, here.before)) * here.pace));   // its wind-up told them
    const Guard *guard = guard_of(h.weapon->kind);
    const int blocks = guard == nullptr ? 0 : lance(h.weapon->kind) ? 80 : 75 - e * 6 / 10;
    if (between(0, 99) < blocks) r.plan = Reading::Plan::Guard;
    else if (between(0, 99) < 55 + e / 2) {
        // As it is about to hit, so that nothing touches it as it does.
        r.plan = Reading::Plan::Dodge;
        r.wrong = between(0, 249) < poor;
        r.off = between(-1 - poor / 5, 1 + poor / 5);
        if (comes < 0) r.alarm = r.move->hits;
    }
    std::fprintf(stderr, "[field] vblank %lld: hunter %d (eye %d) sees %d at %d, here at %d: %s\n", g_vblank, h.guild, e, here.motion, r.sees, comes,
                 r.plan == Reading::Plan::Guard ? "guard" : r.plan == Reading::Plan::Dodge ? (r.wrong ? "dodge, the wrong way" : "dodge") : "freezes");
}

// Whether a blow begun now is likely to be answered: an attack is going on, or
// the monster has just come into a move that its attacks come out of.
bool risky(const GuestMemory &m, const PartyHere &here) {
    const int kind = m.load8(prey(here) + kObjKind);
    const long long into = g_vblank - here.motion_at;
    for (auto at = g_book.moves.lower_bound({kind, 0}); at != g_book.moves.end() && at->first.first == kind; ++at) {
        if (at->first.second == here.motion && into < at->second.over) return true;
        if (at->second.after == here.motion && into < 30) return true;
    }
    return false;
}

// True once it acts on what it has read.
bool react(const GuestMemory &m, FieldHunter &h, const PartyHere &here) {
    Reading &r = h.reading;
    if (r.plan == Reading::Plan::None || r.move == nullptr) return false;
    const long long into = g_vblank - here.motion_at;
    if (r.since != here.motion_at || into > std::max(r.move->over, r.move->hits + 40)) { r.plan = Reading::Plan::None; return false; }
    if (into < r.sees) return false;
    bool early = false;
    if (r.plan == Reading::Plan::Dodge) {   // as it comes to where it stands by now
        const int comes = r.alarm >= 0 ? r.alarm : comes_to(here, *r.move, h.x, h.z, 30.0f);
        if (comes < 0) return false;
        // What goes on for longer than a roll keeps them safe: out of its way
        // while there is time, not through it.
        early = r.alarm < 0 && static_cast<float>(r.move->over) * here.pace - static_cast<float>(comes) > 24.0f && comes - into > 40;
        if (!early && into < comes - 1 + r.off) return false;
    }
    const bool free = h.doing == Do::Come || h.doing == Do::Ready || h.doing == Do::Draw || h.doing == Do::Reload || h.doing == Do::Retreat || (h.doing == Do::Swing && h.t > h.swing->length * (h.eye > 70 ? 9 : 11) / 20);
    if (r.plan == Reading::Plan::Guard && !h.in_hand) r.plan = Reading::Plan::Dodge;   // nothing to hold up
    if (!free) return false;   // in the middle of a blow: too late, or once it is done
    const float mx = loadf(m, prey(here) + kObjAt), mz = loadf(m, prey(here) + kObjAt + 8u), dx = h.x - mx, dz = h.z - mz;
    const bool drawn = h.in_hand;
    if (r.plan == Reading::Plan::Guard) {
        r.plan = Reading::Plan::None;
        start(h, Do::Guard);
        h.facing = std::atan2(-dx, -dz);
        play(h, guard_of(h.weapon->kind)->up);
        return true;
    }
    if (!early) r.plan = Reading::Plan::None;   // early: and once more, should it still come
    // The way that ends where the move does not come, or latest; of those the one
    // nearest to straight away from it. Not into a wall or over an edge.
    const auto open = [&](float b) {
        return ground_for({h.x, h.y, h.z}, h.x + std::sin(b) * 300.0f, h.z + std::cos(b) * 300.0f);
    };
    const float away = std::atan2(dx, dz);
    float a = away, best = -1.0e9f;
    for (int k = 0; k < 12; ++k) {
        const float b = away + static_cast<float>(k) * kTurn / 12.0f;
        const int comes = comes_to(here, *r.move, h.x + std::sin(b) * 420.0f, h.z + std::cos(b) * 420.0f, 60.0f);
        const float good = (comes < 0 ? 300.0f : static_cast<float>(comes)) - 20.0f * std::fabs(std::remainder(b - away, kTurn)) - (open(b) ? 0.0f : 1000.0f);
        if (good > best) { best = good; a = b; }
    }
    if (r.wrong) a += kTurn * 0.5f;
    start(h, Do::Dodge);
    h.safe = kUntouched;
    if (lance(h.weapon->kind) && drawn) {   // back, looking at it
        h.facing = std::atan2(-dx, -dz);
        a = h.facing + kTurn * 0.5f;
        play(h, kHop);
    } else {
        h.facing = a;
        play(h, kRoll);
    }
    h.way_x = std::sin(a);
    h.way_z = std::cos(a);
    std::fprintf(stderr, "[field] vblank %lld: hunter %d rolls from %d at %lld%s\n", g_vblank, h.guild, here.motion, into, early ? ", early" : "");
    return true;
}

// One of its party was struck and runs, and this one has not taken fright yet.
bool others_run(const FieldHunter &h) {
    return group_on() && h.calm && std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &o) { return &o != &h && o.party == h.party && o.doing == Do::Leave && !o.calm && o.stops.empty() && o.t > 20; });
}

void act(psprecomp::Runtime &rt, const WorldFrame &f, FieldHunter &h, Guild &g) {
    GuestMemory &m = rt.memory();
    ++h.t;
    if (h.safe > 0) --h.safe;
    if (h.hands_free > 0) --h.hands_free;
    if (h.ledge.move != Ledge::Move::None) { on_ledge(h); return; }
    if (const std::vector<host::Vec3> &points = run_between(); !points.empty() && (h.doing == Do::Come || h.doing == Do::Ready)) {
        h.doing = Do::Come;
        host::Vec3 to = points[static_cast<std::size_t>(h.swings) % points.size()];
        // Side by side, 130 apart.
        const float wx = points.back().x - points.front().x, wz = points.back().z - points.front().z, w = std::max(1.0f, std::hypot(wx, wz));
        const float side = 130.0f * static_cast<float>(&h - g_here.data());
        to.x += wz / w * side;
        to.z -= wx / w * side;
        if (go(h, to.x, to.y, to.z, 60.0f)) {
            ++h.swings;
            h.path_age = 1000;
            // PSPRECOMP_MHFU_FIELD_HANDS=1: the weapon out at one end, away at the other.
            static const bool shown = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_HANDS"); return v != nullptr && *v == '1'; }();
            if (shown && weapon(h, !h.in_hand, Do::Come)) return;
        }
        on_floor(h);
        return;
    }
    GuildHunter *o = guild_hunter(g, h.guild);
    const GuildParty *p = guild_party(g, h.party);
    PartyHere *here = nullptr;
    for (PartyHere &q : g_parties) if (q.party == h.party) here = &q;
    if (o == nullptr || p == nullptr || here == nullptr) return;
    const bool fight = p->state == PartyState::Out && here->on_screen && (here->foe != 0u || (!here->crossing && here->monster != 0u));
    const std::uint32_t foe = prey(*here);
    float mx = h.x + std::sin(h.facing) * 100.0f, my = h.y, mz = h.z + std::cos(h.facing) * 100.0f, room = 0;   // (nothing there: as it looks)
    if (foe != 0u) {
        mx = loadf(m, foe + kObjAt);
        my = loadf(m, foe + kObjAt + 4u);
        mz = loadf(m, foe + kObjAt + 8u);
        room = extent(here->body, mx, mz, h.angle, girth(m.load8(foe + kObjKind)) * (here->foe != 0u ? 0.15f : 0.4f)) + (h.weapon->clip > 0 ? h.stand : h.weapon->reach * 0.5f);
    }
    // Over, or gone elsewhere: not in the middle of a fall.
    if (!fight && (h.doing == Do::Come || h.doing == Do::TakeOut || h.doing == Do::Ready || h.doing == Do::Draw || (h.doing == Do::Swing && !(here->crossing && h.t < h.swing->length)) || h.doing == Do::Reload || h.doing == Do::Retreat || h.doing == Do::Drink || h.doing == Do::Guard || h.doing == Do::Lower)) {
        if (p->state != PartyState::Out && p->won) { start(h, Do::Cheer); h.wait = between(20, 90); }
        else {   // a small one felled on their way: on as before, with what they had yet to look at
            const bool calm = here->crossing && g_vblank - here->beaten < 900;
            std::vector<FieldHunter::Stop> stops;
            if (calm) stops.swap(h.stops);
            leave(f, h, by_day(here->area), calm);
            h.stops.swap(stops);
        }
    }
    const float sx = mx + std::sin(h.angle) * room, sz = mz + std::cos(h.angle) * room;
    if (fight && reading_on()) {
        read_monster(m, h, *here, *o);
        if (react(m, h, *here)) return;
    }
    switch (h.doing) {
        case Do::Dodge: {
            const bool hop = h.motion == kHop;
            const float speed = h.t <= 12 ? (hop ? 9.0f : 14.0f) : hop ? 3.9f : 6.2f;
            const host::Vec3 to{h.x + h.way_x * speed, h.y, h.z + h.way_z * speed};
            if (ground_for({h.x, h.y, h.z}, to.x, to.z, 30.0f)) { h.x = to.x; h.z = to.z; }
            if (h.t < (hop ? kHopFor : kRollFor)) break;
            h.angle = std::atan2(h.x - mx, h.z - mz);   // from this side now
            start(h, Do::Come);
            break;
        }
        case Do::Guard: {
            const Guard &with = *guard_of(h.weapon->kind);
            if (h.t == with.up_for && with.held != with.up) play(h, with.held);
            if (h.pushed > 0) {
                --h.pushed;
                host::Vec3 on{};
                const host::Vec3 to{h.x + h.push_x * 6.0f, h.y, h.z + h.push_z * 6.0f};
                if (g_ground.grid.snap(to, 60.0f, on) && std::fabs(on.y - h.y) < 60.0f) { h.x = to.x; h.z = to.z; }
            } else h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.05f);
            const Move *a = h.reading.move;
            const bool goes_on = a != nullptr && here->motion_at == h.reading.since && g_vblank - here->motion_at < a->over;
            if (h.t < with.up_for + 10 || h.pushed > 0 || (goes_on && h.t < 140)) break;
            start(h, Do::Lower);
            play(h, with.down);
            break;
        }
        case Do::Lower:
            if (h.t < guard_of(h.weapon->kind)->down_for) break;
            start(h, Do::Ready);
            h.wait = h.counters ? 3 : between(10, 40);
            h.swings = std::max(1, h.swings);
            h.counters = false;
            break;
        case Do::Away: case Do::Pose: break;
        case Do::TakeOut: case Do::PutAway:
            if (h.doing == Do::TakeOut && run_between().empty()) h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.05f);
            {
                const host::Vec3 to{h.x + std::sin(h.facing) * h.way_x, h.y, h.z + std::cos(h.facing) * h.way_z};
                if (h.way_x != 0.0f && ground_for({h.x, h.y, h.z}, to.x, to.z, 30.0f)) { h.x = to.x; h.z = to.z; }
            }
            if (h.t < h.wait) break;
            h.motion = h.in_hand ? kReady : kIdle;
            start(h, h.then);
            h.wait = h.then == Do::Ready ? between(5, 25) : 0;
            break;
        case Do::Come: {
            if (h.t < 2) own_side(h, mx, mz);
            const float d = std::hypot(sx - h.x, sz - h.z);
            // An archer or gunner shoots from wherever the shot is good.
            if (h.weapon->clip > 0 && h.t >= 45 && h.t % 10 == 5 && h.ledge.move == Ledge::Move::None) {
                float gap = 0;
                const Place *on = nearest(here->body, h.x, h.y + 90.0f, h.z, gap);
                if (on != nullptr && gap > kTooClose + 60.0f && gap < h.weapon->reach * 0.6f && !g_ground.blocked({h.x, h.y + 90.0f, h.z}, {on->x, on->y, on->z})) {
                    start(h, Do::Ready);
                    h.wait = between(5, 25);
                    h.swings = between(2, 5);
                    h.missed = 0;
                    break;
                }
            }
            // A small one never stands still: a blade strikes it from wherever it comes within reach.
            if (here->foe != 0u && h.weapon->clip == 0 && h.in_hand && h.t % 5 == 0) {
                float gap = 0;
                if (nearest(here->body, h.x, h.y + 90.0f, h.z, gap) != nullptr && gap < h.weapon->reach * 0.8f) {
                    start(h, Do::Ready);
                    h.wait = between(0, 8);
                    h.swings = between(1, 2);
                    break;
                }
            }
            if (d < kTakeOutAt && h.hands_free == 0 && weapon(h, true, Do::Come)) break;
            h.far = d > kPutAwayAt ? h.far + 1 : 0;
            if (h.far > 60 && weapon(h, false, Do::Come)) break;
            if (!go(h, sx, my, sz, 35.0f)) {
                if (h.no_way >= 6 && here->foe == 0u) climb(h, mx, my, mz);
                else if (h.lost > 1) { h.angle += 1.3f; h.lost = 0; }   // no way to that side
                break;
            }
            start(h, Do::Ready);
            h.wait = between(10, 50);
            h.swings = h.weapon->clip > 0 ? between(2, 5) : between(1, 3);
            h.missed = 0;
            break;
        }
        case Do::Ready: {
            h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.08f);
            if (o->health < guild::kFull * 2 / 5 && o->potions > 0) {
                const float dx = h.x - mx, dz = h.z - mz, d = std::max(1.0f, std::hypot(dx, dz));
                host::Vec3 on{};
                start(h, Do::Retreat);
                h.to_x = h.x; h.to_y = h.y; h.to_z = h.z;
                for (const float a : {0.0f, 0.7f, -0.7f, 1.4f, -1.4f}) {
                    const float c = std::cos(a), s = std::sin(a);
                    if (!g_ground.grid.snap({mx + (dx * c - dz * s) / d * 1000.0f, h.y, mz + (dx * s + dz * c) / d * 1000.0f}, 200.0f, on)) continue;
                    h.to_x = on.x; h.to_y = on.y; h.to_z = on.z;
                    break;
                }
                break;
            }
            float gap = 0;
            if (nearest(here->body, h.x, h.y + 90.0f, h.z, gap) == nullptr || gap > h.weapon->reach + 30.0f) { h.angle = std::atan2(h.x - mx, h.z - mz); start(h, Do::Come); break; }
            if (weapon(h, true, Do::Ready)) break;   // not before: hurt, or far off, it only has to put it away again
            h.motion = kReady;
            if (h.weapon->clip > 0) {
                // Too near it, and not cornered here: back off first.
                if (gap < kTooClose && h.missed == 0 && h.t < 2 && between(0, 2) != 0) { h.angle = std::atan2(h.x - mx, h.z - mz) + static_cast<float>(between(-60, 60)) / 100.0f; start(h, Do::Come); break; }
                // Something in the way, or it hits nothing from here: elsewhere.
                const Place *on = nearest(here->body, h.x, h.y + 90.0f, h.z, gap);
                if (h.missed >= 3 || (h.t == h.wait && g_ground.blocked({h.x, h.y + 90.0f, h.z}, {on->x, on->y, on->z}))) {
                    std::fprintf(stderr, "[field] vblank %lld: hunter %d has no shot from here%s\n", g_vblank, h.guild, h.missed >= 3 ? ", three missed" : "");
                    h.angle += (between(0, 1) ? 1.0f : -1.0f) * static_cast<float>(between(50, 110)) / 100.0f;
                    start(h, Do::Come);
                    break;
                }
            }
            if (h.t < h.wait) break;
            if (being_caught(m, foe)) { h.wait = h.t + 15; break; }
            if (h.weapon->clip > 0 && h.weapon->kind != kBow && h.loaded <= 0) { start(h, Do::Reload); play(h, kReload); break; }
            if (h.swings <= 0) {   // to another side
                h.angle += (between(0, 1) ? 1.0f : -1.0f) * static_cast<float>(between(50, 110)) / 100.0f;
                start(h, Do::Come);
                break;
            }
            // A good hunter does not begin a blow as the monster is about to strike.
            if (reading_on() && risky(m, *here) && between(0, 99) < h.eye) { h.wait = h.t + 6; break; }
            --h.swings;
            if (h.weapon->kind == kBow) { start(h, Do::Draw); play(h, kBowDraw); break; }
            start(h, Do::Swing);
            h.swing = &h.weapon->swings[static_cast<std::size_t>(between(0, 3))];
            if (reading_on() && between(0, 149) < h.eye)   // and keeps to short ones
                for (const Swing &s : h.weapon->swings) if (s.length < h.swing->length) h.swing = &s;
            play(h, h.swing->motion);
            break;
        }
        case Do::Draw:
            h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.08f);
            if (h.t < kBowDrawFor) break;
            start(h, Do::Swing);
            h.swing = &h.weapon->swings[0];
            play(h, h.swing->motion);
            break;
        case Do::Reload:
            if (h.t < kReloadFor) break;
            h.loaded = h.weapon->clip;
            start(h, Do::Ready);
            h.wait = between(5, 20);
            break;
        case Do::Swing:
            if (h.weapon->clip > 0) {
                h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.08f);
                if (h.t == (h.weapon->kind == kBow ? 2 : kGunShotAt)) { --h.loaded; if (foe == 0u || !being_caught(m, foe)) shoot(rt, h, *here); }
            } else {
                if (h.t < h.swing->length / 4) h.facing = turned(h.facing, std::atan2(mx - h.x, mz - h.z), 0.05f);
                if (h.t == h.swing->length * 2 / 5) strike(rt, h, *here, *o, p->hunt);
            }
            if (h.t < h.swing->length) break;
            start(h, Do::Ready);
            h.wait = between(5, h.weapon->clip > 0 ? 25 : 60);
            break;
        case Do::Stagger: case Do::Thrown: case Do::Cower:
            if (answered(h)) { start(h, Do::Ready); h.wait = 20; }
            break;
        case Do::Fallen:   // it stays down until the cart has it
            if (h.t <= h.answer.phases[0].length + h.answer.phases[1].length) (void)answered(h);
            else if (h.t > 300) away(m, h);
            break;
        case Do::Retreat:
            if (weapon(h, false, Do::Retreat)) break;
            if (!go(h, h.to_x, h.to_y, h.to_z, 60.0f) && h.t < 240) break;
            start(h, Do::Drink);
            play(h, kDrink);
            break;
        case Do::Drink:
            if (h.t == kDrinkFor) {
                if (o->potions > 0) { --o->potions; o->health = std::min(guild::kFull, o->health + 350); }
                std::fprintf(stderr, "[field] vblank %lld: hunter %d drank, health %d\n", g_vblank, h.guild, o->health);
                play(h, kDrunk);
                drink_glow(rt, h);
            }
            if (h.t >= kDrinkFor + kDrunkFor) start(h, Do::Come);
            break;
        case Do::Cheer:
            if (h.t >= h.wait && weapon(h, false, Do::Cheer)) break;
            h.motion = h.t < h.wait ? (h.in_hand ? kReady : kIdle) : h.t < h.wait + 192 ? kCheers : kIdle;
            if (h.t > h.wait + 700) {
                leave(f, h, map_toward_camp(f.area), true);
                std::fprintf(stderr, "[field] vblank %lld: hunter %d goes back to camp from area %d, to area %d at (%.0f, %.0f)\n", g_vblank, h.guild, f.area, map_toward_camp(f.area), h.to_x, h.to_z);
            }
            break;
        case Do::Gather: {   // as the player: again after a third of a second
            if (danger(m, f)) { h.stops.clear(); h.picks = 0; start(h, Do::Leave); break; }
            if (others_run(h)) {   // nobody stays behind with a line in the water
                std::fprintf(stderr, "[field] vblank %lld: hunter %d leaves it and runs with the others\n", g_vblank, h.guild);
                h.stops.clear();
                h.picks = 0;
                h.calm = false;
                start(h, Do::Leave);
                break;
            }
            if (h.line.on) {
                if (const int to = fishing_goes_on(rt, h.body.obj, h.line, h.motion, h.guild, g_vblank); to != 0) { h.motion = to; break; }
                h.motion = kIdle;
            }
            const int takes = h.gathers == kCast ? 0 : h.gathers == kMine ? kMineFor : h.gathers == kNet ? kNetFor : kGatherFor;
            if (h.t == takes) h.motion = kIdle;
            if (h.t < takes + 22) break;
            if (h.picks > 1) { --h.picks; start(h, Do::Gather); play(h, h.gathers); break; }
            h.picks = 0;
            // The others are not done yet, or on their way here: it waits for them.
            if (h.t < kWaitsFor && std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &o) { return &o != &h && o.party == h.party && ((o.doing == Do::Gather && o.picks > 0) || (o.doing == Do::Leave && o.stops.size() > h.stops.size())); })) break;
            start(h, Do::Leave);
            break;
        }
        case Do::Leave:
            if (weapon(h, false, Do::Leave)) break;
            if (group_on() && here->crossing && !h.calm && h.t > 600 && !danger(m, f)) h.calm = true;   // the fright is over
            if ((!h.stops.empty() || h.calm) && danger(m, f)) { h.stops.clear(); h.calm = false; if (group_on()) { h.t = 0; h.path_age = 1000; } }
            if (!h.stops.empty() && others_run(h)) { h.stops.clear(); h.calm = false; h.t = 0; h.path_age = 1000; }
            if (group_on()) {
                if (h.below > 0) { --h.below; h.motion = kIdle; break; }
                h.heading = turned(h.heading, h.facing, h.t < 60 ? 0.15f : 0.03f);
                FieldHunter &first = first_of(h);
                // The others are at a plant it had no room at: it waits by them.
                if (h.stops.empty() && h.calm && h.wait < kWaitsFor && std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &o) { return &o != &h && o.party == h.party && o.doing == Do::Gather && std::hypot(o.x - h.x, o.z - h.z) < 700.0f; })) {
                    ++h.wait;
                    h.motion = kIdle;
                    break;
                }
                if (&first == &h) {
                    tell_group(h);
                    const float gx = h.stops.empty() ? h.to_x : h.stops.front().place.x, gz = h.stops.empty() ? h.to_z : h.stops.front().place.z;
                    set_pace(h, std::hypot(gx - h.x, gz - h.z));
                } else {
                    // Together until they are nearly there; then each to its own place round the plant.
                    const bool near = !h.stops.empty() && (first.stops.size() != h.stops.size() || std::hypot(first.stops.front().plant.x - first.x, first.stops.front().plant.z - first.z) < 420.0f);
                    if (!near && h.t < 6000) {
                        if (beside_first(h, first)) break;
                        if (h.alone == 300) { h.lost = 0; h.path_age = 1000; }   // that was the way to the first, not this one
                    }
                    at_pace(h, h.calm ? walk_pace() * 1.1f : kRunPace);
                }
            }
            if (!h.stops.empty()) {
                const FieldHunter::Stop s = h.stops.front();
                if (h.lost > 5 || h.t > (group_on() ? 3600 : 1500)) { h.stops.erase(h.stops.begin()); h.lost = 0; h.t = 0; h.path_age = 1000; break; }   // no way there
                if (s.motion == kCast && std::hypot(s.place.x - h.x, s.place.z - h.z) < 90.0f) {
                    // Somebody is there already, the player or another hunter: it looks on.
                    const auto on_it = [&](float x, float z) { return std::hypot(x - s.place.x, z - s.place.z) < 80.0f; };
                    if (on_it(loadf(m, f.hunter + 0x80u), loadf(m, f.hunter + 0x88u)) ||
                        std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &o) { return &o != &h && o.doing == Do::Gather && on_it(o.x, o.z); })) {
                        h.stops.erase(h.stops.begin());
                        h.picks = 1;
                        h.gathers = kIdle;
                        h.facing = std::atan2(s.look.x - h.x, s.look.z - h.z);
                        std::fprintf(stderr, "[field] vblank %lld: hunter %d finds its place at the water taken\n", g_vblank, h.guild);
                        start(h, Do::Gather);
                        h.motion = kIdle;
                        break;
                    }
                }
                if (!go(h, s.place.x, s.place.y, s.place.z, 40.0f)) break;   // (a path ends within 30)
                if (const float dx = s.place.x - h.x, dz = s.place.z - h.z, d = std::hypot(dx, dz); d > 6.0f && s.motion != kIdle) {   // the last steps too, or two kneel in one place
                    const float step = std::min(h.pace, d);
                    h.x += dx / d * step;
                    h.z += dz / d * step;
                    h.facing = turned(h.facing, std::atan2(dx, dz), 0.18f);
                    h.motion = gait(h, step);
                    break;
                }
                h.stops.erase(h.stops.begin());
                if (s.motion != kCast && std::hypot(s.plant.x - s.place.x, s.plant.z - s.place.z) < 1.0f) break;   // no room round it: only passes
                h.picks = s.motion == kIdle || s.motion == kCast ? 1 : between(1, 3);
                h.facing = std::atan2(s.look.x - h.x, s.look.z - h.z);
                h.gathers = s.motion;
                std::fprintf(stderr, "[field] vblank %lld: hunter %d %s at (%.0f, %.0f), %d times\n", g_vblank, h.guild, s.motion == kMine ? "mines" : s.motion == kNet ? "swings a net" : s.motion == kIdle ? "keeps watch" : s.motion == kCast ? "fishes" : "gathers", s.plant.x, s.plant.z, h.picks);
                start(h, Do::Gather);
                if (s.motion == kIdle) h.motion = kIdle;
                else play(h, s.motion);
                if (s.motion == kCast) fishing_starts(m, h.body.obj, h.line, between(700, 1200));
                break;
            }
            if (const bool stays = h.t > (group_on() && h.calm ? 6000 : 1800) || h.lost > 5; stays || go(h, h.to_x, h.to_y, h.to_z, 80.0f)) {
                std::fprintf(stderr, "[field] vblank %lld: hunter %d %s (%.0f, %.0f)\n", g_vblank, h.guild, stays ? "finds no way out, gone at" : "goes out by the exit at", h.x, h.z);
                away(m, h);
            }
            break;
    }
    if (h.doing == Do::Away) return;
    on_floor(h);
}

// A small monster has struck one of them on their way: all of them turn on it, and
// on others of its kind close by, and then go on. They run when a large one comes,
// when one of them is badly hurt with nothing left to drink, or after a minute of it.
// PSPRECOMP_MHFU_FIELD_SMALL=0 (the control): they run at once.
void skirmish(const GuestMemory &m, const WorldFrame &f, Guild &g) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_SMALL"); return v != nullptr && *v == '0'; }();
    const auto there = [&](std::uint32_t o) { return std::find(f.monsters.begin(), f.monsters.end(), o) != f.monsters.end() && m.load16(o + kObjArea) == f.area && health_of(m, o) > 0; };
    // On foot, there and back, and not a long way round: one on top of a cliff is nobody's business, nor one below a drop.
    const auto reached = [&](const FieldHunter &h, std::uint32_t o) {
        std::vector<host::Vec3> way, back;
        const host::Vec3 from{h.x, h.y, h.z}, at{loadf(m, o + kObjAt), loadf(m, o + kObjAt + 4u), loadf(m, o + kObjAt + 8u)};
        if (!g_ground.grid.find_path(from, at, way) || !g_ground.grid.find_path(at, from, back)) return false;
        float far = 0.0f, x = h.x, z = h.z;
        for (const host::Vec3 &p : way) { far += std::hypot(p.x - x, p.z - z); x = p.x; z = p.z; }
        return far < 1600.0f;
    };
    const auto anyone = [&](int party, std::uint32_t o) { return std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &h) { return h.party == party && h.doing != Do::Away && h.doing != Do::Fallen && reached(h, o); }); };
    for (PartyHere &here : g_parties) {
        const std::uint32_t by = std::exchange(here.hit_by, 0u);
        if (off || (here.foe == 0u && (by == 0u || here.tired == g_visit || !there(by)))) continue;
        const GuildParty *p = guild_party(g, here.party);
        bool fit = true, lost = false;
        for (const FieldHunter &h : g_here) if (h.party == here.party && h.doing == Do::Come && h.no_way >= 6) lost = true;   // it went where nobody can follow
        for (const FieldHunter &h : g_here)
            if (const GuildHunter *o = guild_hunter(g, h.guild); h.party == here.party && h.doing != Do::Away && o != nullptr && o->health < guild::kFull / 4 && o->potions <= 0) fit = false;
        const auto turn_on = [&](std::uint32_t o) {
            here.foe = o;
            here.motion = here.before = -1;
            here.motion_at = g_vblank;
        };
        if (!here.on_screen || !here.crossing || p == nullptr || p->state != PartyState::Out || !fit || lost || danger(m, f) || (here.foe != 0u && g_vblank - here.foe_since > 3600)) {
            if (here.foe != 0u) std::fprintf(stderr, "[field] vblank %lld: party %d has had enough of it and runs\n", g_vblank, here.party);
            here.foe = 0u;
            here.beaten = -100000;
            here.tired = g_visit;
            continue;
        }
        if (here.foe == 0u) {
            if (!anyone(here.party, by)) continue;   // from a ledge: they run
            turn_on(by);
            here.foe_since = g_vblank;
            std::fprintf(stderr, "[field] vblank %lld: party %d turns on a small one (kind %d, health %d)\n", g_vblank, here.party, m.load8(by + kObjKind), health_of(m, by));
        } else if (!there(here.foe)) {
            const int kind = m.load8(here.foe + kObjKind);
            std::vector<std::pair<float, std::uint32_t>> near;
            for (const std::uint32_t o : f.monsters) {
                if (m.load8(o + kObjKind) != kind || !there(o)) continue;
                float best = 900.0f;
                for (const FieldHunter &h : g_here)
                    if (const float d = std::hypot(loadf(m, o + kObjAt) - h.x, loadf(m, o + kObjAt + 8u) - h.z); h.party == here.party && h.doing != Do::Away && d < best) best = d;
                if (best < 900.0f) near.push_back({best, o});
            }
            std::sort(near.begin(), near.end());
            const auto at = std::find_if(near.begin(), near.end(), [&](const auto &n) { return anyone(here.party, n.second); });
            const std::uint32_t next = at != near.end() ? at->second : 0u;
            std::fprintf(stderr, "[field] vblank %lld: party %d has felled it (kind %d), %s\n", g_vblank, here.party, kind, next != 0u ? "on to the next" : "and goes on");
            if (next == 0u) {
                here.foe = 0u;
                here.beaten = g_vblank;
                // Some were at a plant already and others not yet: all of them go on to the same one, or the party parts.
                std::size_t left = ~std::size_t{0};
                for (const FieldHunter &h : g_here) if (h.party == here.party && h.doing != Do::Away && h.doing != Do::Fallen) left = std::min(left, h.stops.size());
                for (FieldHunter &h : g_here) if (h.party == here.party && h.doing != Do::Away && h.stops.size() > left) h.stops.erase(h.stops.begin(), h.stops.end() - static_cast<std::ptrdiff_t>(left));
                continue;
            }
            turn_on(next);
        }
        for (FieldHunter &h : g_here) {
            if (h.party != here.party || (h.doing != Do::Leave && h.doing != Do::Gather) || h.ledge.move != Ledge::Move::None) continue;
            start(h, Do::Come);
            h.angle = std::atan2(h.x - loadf(m, here.foe + kObjAt), h.z - loadf(m, here.foe + kObjAt + 8u));
            h.picks = h.hands_free = h.far = h.lost = h.no_way = 0;
            h.motion = kIdle;
            h.blow_at = g_vblank;
        }
    }
}

// The background goes on with it from here.
void out_of_sight(Guild &g, PartyHere &here) {
    here.foe = here.hit_by = 0u;
    if (!here.on_screen) return;
    here.on_screen = false;
    GuildParty *p = guild_party(g, here.party);
    if (p != nullptr && p->state == PartyState::Out) {
        p->hunt.player_here = false;
        if (here.crossing) p->hunt.area = here.area;   // where they were going
        if (here.monster != 0u) p->hunt.by = By::Both;
        else guild_release(g, here.party);
        std::fprintf(stderr, "[field] vblank %lld: party %d is out of sight\n", g_vblank, here.party);
    }
    here.crossing = false;
}

// Who is on screen: the parties whose monster is in the player's area, and
// those looking for theirs there.
void on_and_off(GuestMemory &m, const WorldFrame &f, Guild &g) {
    for (PartyHere &here : g_parties) {
        GuildParty *p = guild_party(g, here.party);
        if (p == nullptr) continue;
        const auto each = [&](auto what) { for (FieldHunter &h : g_here) if (h.party == here.party) if (GuildHunter *o = guild_hunter(g, h.guild); o != nullptr) what(h, *o); };   // (null: gone for good since)
        if (p->state != PartyState::Out) { here.on_screen = false; continue; }
        GuildHunt &hunt = p->hunt;
        if (here.crossing) {
            bool any = false;
            each([&](const FieldHunter &h, const GuildHunter &) { any = any || h.doing != Do::Away; });
            if (!any) out_of_sight(g, here);
            continue;
        }
        const bool same = by_day(f.area) == hunt.area && here.region == g_region;
        const bool now = same && g.time >= hunt.found_at && (here.monster == 0u || here.area == f.area);
        if (now && !here.on_screen) {
            const bool crossing = here.monster == 0u, waits = crossing && here.waits == g_visit;
            if (waits && (g_vblank % 60 != 0 || danger(m, f))) continue;
            int shown = 0;
            host::Vec3 door{}, out{};
            const std::vector<int> links = open_ways(f, map_links(map_of(f.area), hunt.area));
            int next = 0;
            static const bool by_door = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_DOOR"); return v != nullptr && *v == '1'; }();   // test
            const bool walked_in = by_door || g_area_for > 600 || crossing;   // the player was here first
            // Where there is no way through (one exit only, or a cliff between), nobody is seen who has nothing to do there.
            bool back = waits, idle = false;
            bool has_door = !crossing ? exit_to(f, -1, door) : !waits && way_through(f, links, next, door, here.backs);
            if (crossing && !has_door && !here.backs.empty() && !danger(m, f)) back = true;
            const auto come = [&] { each([&](FieldHunter &h, const GuildHunter &o) {
                if (idle || !o.along || o.back_at > g.time || h.doing != Do::Away) return;
                start(h, Do::Come);
                const float room = 60.0f + (crossing ? 150.0f : 90.0f) * static_cast<float>(shown);
                if (!(!walked_in && place_near(h, loadf(m, here.monster + kObjAt), loadf(m, here.monster + kObjAt + 4u), loadf(m, here.monster + kObjAt + 8u), 450.0f)) &&
                    !(has_door && place_near(h, door.x, door.y, door.z, room))) { h.doing = Do::Away; return; }
                if (crossing) { leave(f, h, next, true); if (!danger(m, f)) look_about(m, f, h, shown); }
                if (back && h.stops.empty()) { h.doing = Do::Away; idle = true; return; }
                h.blow_at = g_vblank;
                h.safe = 60;
                h.in_hand = !walked_in && !crossing;   // in the middle of it, or only coming
                ++shown;
            }); };
            if (!back) come();
            // Not out of nowhere beside the player, who may have come in by that very exit: only once they went on.
            while (back && shown == 0 && !here.backs.empty()) {
                const float px = loadf(m, f.hunter + 0x80u), pz = loadf(m, f.hunter + 0x88u);
                const auto by = std::find_if(here.backs.begin(), here.backs.end(), [&](const BackWay &w) { return std::hypot(w.at.x - px, w.at.z - pz) > 1800.0f; });
                if (by == here.backs.end()) break;
                next = by->to;
                door = by->at;
                here.backs.erase(by);   // (one with nothing to do near it is not asked again)
                has_door = true;
                idle = false;
                come();
            }
            if (back && shown == 0 && !here.backs.empty()) {
                if (!waits) std::fprintf(stderr, "[field] vblank %lld: party %d waits to come in where the player stands\n", g_vblank, here.party);
                here.waits = g_visit;
                continue;
            }
            here.on_screen = true;
            here.waits = -1;
            hunt.by = By::Field;
            here.crossing = crossing;
            if (crossing) here.area = next;
            std::fprintf(stderr, "[field] vblank %lld: party %d in area %d, %d of them, %s\n", g_vblank, here.party, f.area, shown,
                         back ? "in and out the same way" : here.crossing ? "looking for their monster" : "fighting");
        } else if (!now && here.on_screen) {
            out_of_sight(g, here);
        } else if (now) {
            // Back from the camp.
            each([&](FieldHunter &h, const GuildHunter &o) {
                host::Vec3 door{};
                if (h.doing != Do::Away || !o.along || o.back_at > g.time || g_vblank % 60 != 0 || !exit_to(f, map_toward_camp(f.area), door) || !place_near(h, door.x, door.y, door.z, 60.0f)) return;
                start(h, Do::Come);
                h.blow_at = g_vblank;
                std::fprintf(stderr, "[field] vblank %lld: hunter %d joins them%s, in area %d by the exit at (%.0f, %.0f)\n", g_vblank, h.guild, o.back_at != 0 ? ", back from the camp" : "", f.area, door.x, door.z);
            });
        }
    }
}

// PSPRECOMP_MHFU_FIELD_PARTY="target,area,health,gear[,wounds]": a party of the
// guild is out after that target (guild_targets()) when the first quest begins.
void test_party(Guild &g) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_FIELD_PARTY");
    int target = 0, area = 0, health = 0, gear = 0, own = guild::kFull;
    if (text == nullptr || g_vblank != 1 || std::sscanf(text, "%d,%d,%d,%d,%d", &target, &area, &health, &gear, &own) < 4 || target < 0 || target >= static_cast<int>(guild_targets().size())) return;
    text = nullptr;
    g_soon = true;
    GuildParty &p = g.parties.front();
    p.state = PartyState::Out;
    p.hunt = GuildHunt{};
    p.hunt.target = target;
    p.hunt.rank = guild_targets()[static_cast<std::size_t>(target)].least;
    p.hunt.area = area;
    p.hunt.health = std::clamp(health, 1, guild::kFull);
    p.hunt.started = p.hunt.found_at = g.time;
    p.hunt.moves_at = g.time + 100000;
    for (GuildHunter &h : g.hunters)
        if (h.party == p.id) {
            h.along = true;
            h.weapon = h.armour = std::clamp(gear, 0, guild::kTopLevel);
            h.health = std::clamp(own, 1, guild::kFull);
            h.potions = own < guild::kFull ? 0 : guild::kPotions;
            h.back_at = h.hurt_until = 0;
        }
}

// PSPRECOMP_MHFU_FIELD_AGAIN="V,target,area" (test): at vblank V of the quest that
// party has lost, and is out again after another.
void test_again(Guild &g) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_FIELD_AGAIN");
    int when = 0, target = 0, area = 0;
    if (text == nullptr || std::sscanf(text, "%d,%d,%d", &when, &target, &area) != 3 || g_vblank != when || target < 0 || target >= static_cast<int>(guild_targets().size())) return;
    GuildParty &p = g.parties.front();
    guild_end(g, p.id, false, "a test", guild_note());
    p.state = PartyState::Out;
    p.hunt = GuildHunt{};
    p.hunt.target = target;
    p.hunt.rank = guild_targets()[static_cast<std::size_t>(target)].least;
    p.hunt.area = area;
    p.hunt.health = guild::kFull;
    p.hunt.started = p.hunt.found_at = g.time;
    p.hunt.moves_at = g.time + 100000;
    for (GuildHunter &h : g.hunters) if (h.party == p.id) h.along = true;
}

// PSPRECOMP_MHFU_FIELD_TEST="V:x,z,facing,class,rarity,motion/N;...": from vblank
// V of the quest a hunter stands there; with N, the next motion it has every N
// (to see what a motion is).
void test_poses(psprecomp::Runtime &rt, const WorldFrame &f) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_FIELD_TEST");
    GuestMemory &m = rt.memory();
    for (const char *p = text; p != nullptr && *p != '\0';) {
        long long when = 0;
        FieldHunter h;
        int kind = 0, rarity = 0, used = 0;
        if (std::sscanf(p, "%lld:%f,%f,%f,%d,%d,%d/%d%n", &when, &h.x, &h.z, &h.facing, &kind, &rarity, &h.motion, &h.play_every, &used) != 8) return;
        if (when == g_vblank) {
            scan_armour(m);
            const std::vector<int> &w = weapons_of(m, kind, rarity);
            const auto &sets = armour_sets(false, 0);
            if (!sets.empty() && build_body(rt, sets[(g_here.size() * 17u + 5u) % sets.size()], false, h.body, w.empty() ? Arms{} : Arms{kind, w.front()})) {
                h.y = loadf(m, f.hunter + 0x84u);
                h.doing = Do::Pose;
                h.in_hand = h.motion >= 1000;
                g_here.push_back(h);
            }
        }
        p += used;
        if (*p == ';') ++p;
    }
    for (FieldHunter &h : g_here) {
        if (h.doing != Do::Pose) continue;
        g_ground.height(h.x, h.z, h.y, h.y);
        for (int k = 1; h.play_every > 0 && g_vblank % h.play_every == 0 && k < 100; ++k) {
            const int next = h.motion / 100 * 100 + (h.motion + k) % 100;
            if (call_game(rt, kMotionData, {h.body.obj, static_cast<std::uint32_t>(next)}) == 0u) continue;
            if (h.motion == kDrink && next == kDrunk) drink_glow(rt, h);
            h.motion = next;
            std::fprintf(stderr, "[field] vblank %lld: class %d plays %d\n", g_vblank, m.load8(h.body.obj + kObjKind), next);
            break;
        }
    }
}

bool ours(std::uint32_t obj) {
    return obj >= 0x0A400000u && std::any_of(g_here.begin(), g_here.end(), [&](const FieldHunter &h) { return h.body.obj == obj; });
}

// The monsters' code is loaded with each quest: hooked again then.
psprecomp::Runtime::RecompiledFunction g_blow_lands = nullptr, g_blow_answer = nullptr, g_shot_lands = nullptr;
bool from_ours(const GuestMemory &m, std::uint32_t attack) { return attack != 0u && m.load8(attack + kShotOwnerKind) == 0u && ours(m.load32(attack + kShotOwner)); }

// An arrow or bullet of one of ours is in a monster: the game does all of it
// (blood, sound, the arrow stays in), but what it takes off is the guild's.
void shot_lands(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    static bool inside = false;
    GuestMemory &m = rt.memory();
    const std::uint32_t attack = ctx.gpr[4], monster = ctx.gpr[6], place = ctx.gpr[8];
    if (inside || !from_ours(m, attack)) { g_shot_lands(rt, ctx); return; }
    const std::uint32_t owner = m.load32(attack + kShotOwner);
    std::array<std::uint16_t, 9> tally{};
    for (std::uint32_t k = 0; k < tally.size(); ++k) tally[k] = m.load16(monster + kObjPartDamage + 2u * k);
    psprecomp::AllegrexContext *const base = vcs::host_call_base();
    vcs::set_host_call_base(&ctx);
    inside = true;
    const std::uint32_t v0 = call_game(rt, kShotLands, {attack, owner, monster, ctx.gpr[7], place, ctx.gpr[9]});
    inside = false;
    vcs::set_host_call_base(base);
    int game = 0, off = 0;
    for (std::uint32_t k = 0; k < tally.size(); ++k) {
        game += static_cast<std::int16_t>(m.load16(monster + kObjPartDamage + 2u * k)) - static_cast<std::int16_t>(tally[k]);
        m.store16(monster + kObjPartDamage + 2u * k, tally[k]);
    }
    Guild *g = guild_live();
    const std::uint32_t part = m.load16(place + 6u) & 7u;
    for (FieldHunter &h : g_here) {
        if (h.body.obj != owner || g == nullptr) continue;
        h.missed = 0;
        GuildHunter *o = guild_hunter(*g, h.guild);
        const GuildParty *p = guild_party(*g, h.party);
        for (PartyHere &here : g_parties)
            if (here.party == h.party && prey(here) == monster && o != nullptr && p != nullptr) off = worth(h, here, *o, p->hunt, 0.0);
        m.store16(monster + kObjPartDamage + 2u * part, static_cast<std::uint16_t>(static_cast<std::int16_t>(tally[part]) + off));
        std::fprintf(stderr, "[field] vblank %lld: hunter %d's shot hits for %d at part %u (bone %d; the game's own: %d), %d left\n", g_vblank, h.guild, off, part, m.load16(place), game, std::max(0, health_of(m, monster) - off));
    }
    ctx.gpr[2] = v0;
    ctx.pc = ctx.gpr[31];
}
void blow_lands(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t attack = ctx.gpr[4], owner = ctx.gpr[5], victim = ctx.gpr[6];
    GuestMemory &m = rt.memory();
    const bool friendly = from_ours(m, attack);   // a shot of theirs: through the player and one another
    if (!ours(victim) && !friendly) { g_blow_lands(rt, ctx); return; }
    // Booked as the game does, so that this attack does not hit it twice.
    const std::uint32_t k = m.load8(victim + kObjBlowNext) & 15u;
    m.store16(victim + kObjBlows + 2u * k, m.load16(attack + 0x1Au));
    m.store8(victim + kObjBlowNext, static_cast<std::uint8_t>((k + 1u) & 15u));
    // The player's own blows do nothing to them, nor their shots to anyone.
    if (!friendly && m.load8(attack + kShotOwnerKind) != 0u) g_blows.push_back({victim, owner, attack, owner != 0u ? loadf(m, owner + kObjAt) : 0.0f, owner != 0u ? loadf(m, owner + kObjAt + 8u) : 0.0f});
    ctx.pc = ctx.gpr[31];
}
void blow_answer(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t victim = ctx.gpr[7];
    if (ours(victim) || (from_ours(rt.memory(), ctx.gpr[5]) && victim == g_player)) ctx.pc = ctx.gpr[31];
    else g_blow_answer(rt, ctx);
}
void hook_blows(psprecomp::Runtime &rt) {
    const auto hook = [&](std::uint32_t at, psprecomp::Runtime::RecompiledFunction with, psprecomp::Runtime::RecompiledFunction &original, const char *name) {
        const auto now = rt.function_at(at);
        if (now == nullptr || now == with) return;
        original = now;
        rt.register_function(at, with, name);
        rt.set_guest_hook(at, true);
    };
    hook(kBlowLands, &blow_lands, g_blow_lands, "mhfu_field_blow_lands");
    hook(kBlowAnswer, &blow_answer, g_blow_answer, "mhfu_field_blow_answer");
    hook(kShotLands, &shot_lands, g_shot_lands, "mhfu_field_shot_lands");
}

// PSPRECOMP_MHFU_FIELD_WATCH=N (test, and to film): the player is put behind the
// N-th hunter (from 1) whenever that one is far off, and looks at its monster.
void watch_hunter(GuestMemory &m, const WorldFrame &f) {
    static const int who = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_WATCH"); return v != nullptr ? std::atoi(v) : 0; }();
    const FieldHunter *h = who > 0 && static_cast<std::size_t>(who) <= g_here.size() ? &g_here[static_cast<std::size_t>(who - 1)] : nullptr;
    const PartyHere *here = nullptr;
    for (const PartyHere &p : g_parties) if (h != nullptr && p.party == h->party && prey(p) != 0u) here = &p;
    g_watching = h != nullptr && here != nullptr && h->doing != Do::Away && h->doing != Do::Pose;
    if (!g_watching) return;
    const std::vector<host::Vec3> &points = run_between();
    if (!points.empty()) {   // from beside where they start, at the middle of the way
        const host::Vec3 &a = points.front(), &b = points.back();
        const float w = std::max(1.0f, std::hypot(b.x - a.x, b.z - a.z)), dx = (b.x - a.x) / w, dz = (b.z - a.z) / w;
        const float px = a.x - dx * 60.0f - dz * 170.0f, pz = a.z - dz * 60.0f + dx * 170.0f;
        for (const std::uint32_t at : {kObjAt, 0x200u, 0x210u}) { storef(m, g_player + at, px); storef(m, g_player + at + 4u, a.y); storef(m, g_player + at + 8u, pz); }
        for (const std::uint32_t o : f.monsters)   // nothing in the picture but them
            for (const std::uint32_t at : {kObjAt, 0x200u, 0x210u}) { storef(m, o + at, a.x + 3500.0f); storef(m, o + at + 8u, a.z + 2500.0f); }
        g_watch_yaw = std::atan2((a.x + b.x) * 0.5f + dz * 130.0f - px, (a.z + b.z) * 0.5f - dx * 130.0f - pz);
        return;
    }
    const float mx = loadf(m, prey(*here) + kObjAt), mz = loadf(m, prey(*here) + kObjAt + 8u);
    float x = loadf(m, g_player + kObjAt), z = loadf(m, g_player + kObjAt + 8u);
    static long long moved = -1000;
    host::Vec3 on{};
    // From the side of the two of them, out of the way, and out of harm's.
    const float cx = (h->x + mx) * 0.5f, cz = (h->z + mz) * 0.5f, a = std::atan2(h->x - mx, h->z - mz) + kTurn * 0.25f;
    m.store16(g_player + kObjUnhurt, 2u);
    // (Not while it comes in: by a door the player would go through it.)
    const bool fights = std::hypot(h->x - mx, h->z - mz) < 1400.0f;
    if (!fights && moved < 0) { g_watching = false; return; }
    // A place with nothing between it, or the camera behind it, and them.
    const auto clear = [&](const host::Vec3 &p) {
        const float w = std::max(1.0f, std::hypot(p.x - cx, p.z - cz)), bx = p.x + (p.x - cx) / w * 420.0f, bz = p.z + (p.z - cz) / w * 420.0f;
        return !g_ground.blocked({bx, p.y + 180.0f, bz}, {h->x, h->y + 90.0f, h->z}) && !g_ground.blocked({bx, p.y + 180.0f, bz}, {mx, h->y + 120.0f, mz});
    };
    const auto place = [&] {
        for (const float far : {480.0f, 380.0f, 600.0f})
            for (const float turn : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f})
                for (const float side : {1.0f, -1.0f}) {
                    const float b = a + turn;
                    if (g_ground.grid.snap({cx + side * std::sin(b) * far, h->y, cz + side * std::cos(b) * far}, 120.0f, on) && std::hypot(on.x - mx, on.z - mz) > 300.0f && clear(on)) return true;
                }
        return false;
    };
    const float py = loadf(m, g_player + kObjAt + 4u);
    if (fights && g_vblank - moved > 90 && (std::hypot(x - cx, z - cz) > 800.0f || std::hypot(x - mx, z - mz) < 220.0f || !clear({x, py, z})) && place()) {
        moved = g_vblank;
        for (const std::uint32_t at : {kObjAt, 0x200u, 0x210u}) { storef(m, g_player + at, on.x); storef(m, g_player + at + 4u, on.y); storef(m, g_player + at + 8u, on.z); }
        x = on.x; z = on.z;
        g_watch_yaw = std::atan2(cx - x, cz - z) + 0.3f;
    }
    g_watch_yaw = turned(g_watch_yaw, std::atan2(cx - x, cz - z) + 0.3f, 0.03f);   // past the player's shoulder
}

// PSPRECOMP_MHFU_FIELD_MOVES=1: each move of a party's monster, and from when to
// when its attacks can hit in it, where (ahead, to its right, up) and how big.
void log_moves(const GuestMemory &m) {
    static const bool on = std::getenv("PSPRECOMP_MHFU_FIELD_MOVES") != nullptr;
    if (!on) return;
    struct Move { int motion = -1; long long since = 0; };
    static std::map<std::uint32_t, Move> moves;
    struct Live { std::uint32_t id, owner; int motion; long long from, since; float x, z; };
    static std::map<std::uint32_t, Live> live;
    for (const PartyHere &p : g_parties) {
        if (p.monster == 0u) continue;
        Move &now = moves[p.monster];
        const int motion = m.load16(p.monster + kObjMotion);
        if (motion == now.motion) continue;
        std::fprintf(stderr, "[move] vblank %lld: kind %d plays %d after %d for %lld", g_vblank, m.load8(p.monster + kObjKind), motion, now.motion, g_vblank - now.since);
        const float x = loadf(m, p.monster + kObjAt), z = loadf(m, p.monster + kObjAt + 8u), a = static_cast<float>(m.load16(p.monster + kObjFacing)) * kTurn / 65536.0f;
        for (const FieldHunter &h : g_here) if (h.party == p.party && h.doing != Do::Away) std::fprintf(stderr, " (%.0f, %.2f)", std::hypot(h.x - x, h.z - z), std::remainder(std::atan2(h.x - x, h.z - z) - a, kTurn));
        std::fprintf(stderr, "\n");
        now = {motion, g_vblank};
    }
    std::map<std::uint32_t, Live> here;
    std::uint32_t at = m.load32(m.load32(kAttacks) + kFirstAttack);
    for (int n = 0; at >= 0x08800000u && at < 0x0C000000u && n < 64; at = m.load32(at + 4u), ++n) {
        const std::uint32_t owner = m.load32(at + kShotOwner), id = m.load16(at + 0x1Au);
        const auto k = moves.find(owner);
        if (k == moves.end()) continue;
        if (const auto l = live.find(at); l != live.end() && l->second.id == id && l->second.owner == owner) { here[at] = l->second; continue; }
        const float x = loadf(m, at + kShotAt), z = loadf(m, at + kShotAt + 8u);
        here[at] = {id, owner, k->second.motion, g_vblank, k->second.since, x, z};
        const float dx = x - loadf(m, owner + kObjAt), dz = z - loadf(m, owner + kObjAt + 8u), a = static_cast<float>(m.load16(owner + kObjFacing)) * kTurn / 65536.0f;
        std::fprintf(stderr, "[move] vblank %lld: kind %d in %d at %lld: attack %04X (%02X %02X) ahead %.0f right %.0f up %.0f:", g_vblank, m.load8(owner + kObjKind), k->second.motion, g_vblank - k->second.since, id,
                     m.load8(at + kShotKind), m.load8(at + 0xDu), dx * std::sin(a) + dz * std::cos(a), dx * std::cos(a) - dz * std::sin(a), loadf(m, at + kShotAt + 4u) - loadf(m, owner + kObjAt + 4u));
        for (std::uint32_t w = 0x14u; w < 0xC0u; w += 4u) std::fprintf(stderr, " %08X", m.load32(at + w));
        std::fprintf(stderr, "\n");
    }
    for (const auto &[a, l] : live)
        if (!here.contains(a)) std::fprintf(stderr, "[move] vblank %lld: attack %04X of %d over, hit from %lld to %lld\n", g_vblank, l.id, l.motion, l.from - l.since, g_vblank - l.since);
    live = std::move(here);
}

// PSPRECOMP_MHFU_FIELD_SHOTS=1: every new attack, whose it is, and the player's
// motions (to see how the game makes a shot).
void log_attacks(const GuestMemory &m, std::uint32_t player) {
    static const bool on = std::getenv("PSPRECOMP_MHFU_FIELD_SHOTS") != nullptr;
    if (!on) return;
    static std::map<std::uint32_t, std::uint32_t> known;
    static int motion = -1;
    if (const int now = m.load16(player + kObjMotion); now != motion) {
        motion = now;
        std::fprintf(stderr, "[shot] vblank %lld: the player (%08X, class %d) plays %d at (%.0f, %.0f)\n", g_vblank, player, m.load8(player + kObjKind), now, loadf(m, player + kObjAt), loadf(m, player + kObjAt + 8u));
    }
    static std::uint32_t in_hand = 0;
    if (const std::uint32_t now = m.load32(player + kObjState) & kDrawnBit; now != in_hand) std::fprintf(stderr, "[shot] vblank %lld: the weapon is %s (motion %d)\n", g_vblank, now != 0u ? "in hand" : "on the back", motion);
    in_hand = m.load32(player + kObjState) & kDrawnBit;
    static int unhurt = 0;
    if (const int now = m.load16(player + kObjUnhurt); (now != 0) != (unhurt != 0) || now > unhurt) std::fprintf(stderr, "[shot] vblank %lld: nothing hits the player: %d (motion %d)\n", g_vblank, now, motion);
    unhurt = m.load16(player + kObjUnhurt);
    std::map<std::uint32_t, std::uint32_t> here;
    std::uint32_t at = m.load32(m.load32(kAttacks) + kFirstAttack);
    for (int n = 0; at >= 0x08800000u && at < 0x0C000000u && n < 64; at = m.load32(at + 4u), ++n) {
        const std::uint32_t id = m.load16(at + 0x1Au);
        here[at] = id;
        if (const auto k = known.find(at); k != known.end() && k->second == id) continue;
        std::fprintf(stderr, "[shot] vblank %lld: attack %08X id %04X:", g_vblank, at, id);
        for (std::uint32_t w = 0; w < 0x100u; w += 4u) std::fprintf(stderr, "%s%08X", w % 32u == 0u ? "\n   " : " ", m.load32(at + w));
        std::fprintf(stderr, "\n");
    }
    known = std::move(here);
    // And every new object of the game's groups.
    static std::map<std::uint32_t, std::uint32_t> objects;
    std::map<std::uint32_t, std::uint32_t> now_there;
    const std::uint32_t block = m.load32(0x08A62D7Cu);
    for (std::uint32_t g = 0; g < 15u; ++g) {
        std::uint32_t o = m.load32(block + 0x80028u + g * 4u);
        for (int n = 0; o >= 0x08800000u && o < 0x0C000000u && n < 128; o = m.load32(o + 0x1C4u), ++n) {
            now_there[o] = m.load32(o);
            if (const auto k = objects.find(o); k != objects.end() && k->second == m.load32(o)) continue;
            std::fprintf(stderr, "[shot] vblank %lld: object %08X in group %u, methods %08X at (%.0f, %.0f, %.0f)\n", g_vblank, o, g, m.load32(o), loadf(m, o + 0x40u), loadf(m, o + 0x44u), loadf(m, o + 0x48u));
        }
    }
    objects = std::move(now_there);
}

// PSPRECOMP_MHFU_PLAYER_ACT="V:group,action;...": at vblank V of the quest the
// player's hunter does that, by the game's own call (to see what a reaction
// looks like; with _FIELD_SHOTS its motions are logged).
void test_player_acts(psprecomp::Runtime &rt, std::uint32_t player) {
    static const char *text = std::getenv("PSPRECOMP_MHFU_PLAYER_ACT");
    for (const char *p = text; p != nullptr && *p != '\0';) {
        long long when = 0;
        unsigned group = 0, action = 0;
        int used = 0;
        if (std::sscanf(p, "%lld:%u,%u%n", &when, &group, &action, &used) != 3) return;
        if (when == g_vblank) {
            std::fprintf(stderr, "[shot] vblank %lld: the player is told %u:%u\n", g_vblank, group, action);
            (void)call_game(rt, rt.memory().load32(rt.memory().load32(player) + 0x6Cu), {player, group, action, 12u});
        }
        p += used;
        if (*p == ';') ++p;
    }
}

bool field_enabled() {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_FIELD");
        return world_enabled() && (v == nullptr || *v != '0');
    }();
    return on;
}

}  // namespace

bool field_watch(float &yaw) {
    if (g_watching) yaw = g_watch_yaw + kTurn * 0.5f;   // the camera counts from behind
    return g_watching;
}

bool field_middle(const GuestMemory &m, float at[3], float &spread) {
    for (const PartyHere &p : g_parties) {
        float x = 0.0f, y = 0.0f, z = 0.0f, n = 0.0f;
        const auto along = [&](const FieldHunter &h) { return h.party == p.party && h.doing != Do::Away && h.doing != Do::Pose; };
        for (const FieldHunter &h : g_here) if (along(h)) { x += h.x; y += h.y; z += h.z; n += 1.0f; }
        if (n == 0.0f) continue;
        x /= n; y /= n; z /= n;
        const bool with = p.monster != 0u;   // it counts as much as all of them
        const float mx = with ? loadf(m, p.monster + kObjAt) : x, mz = with ? loadf(m, p.monster + kObjAt + 8u) : z;
        at[0] = (x + mx) * 0.5f; at[1] = y; at[2] = (z + mz) * 0.5f;
        spread = std::hypot(mx - at[0], mz - at[2]);
        for (const FieldHunter &h : g_here) if (along(h)) spread = std::max(spread, std::hypot(h.x - at[0], h.z - at[2]));
        return true;
    }
    return false;
}

bool field_one(int which, int &who, float at[3]) {
    for (const FieldHunter &h : g_here)
        if (h.doing != Do::Away && h.doing != Do::Pose && (who != 0 ? h.guild == who : which-- == 0)) { who = h.guild; at[0] = h.x; at[1] = h.y; at[2] = h.z; return true; }
    return false;
}

float field_nearest(const float at[3]) {
    float best = 1e9f;
    for (const FieldHunter &h : g_here)
        if (h.doing != Do::Away && h.doing != Do::Pose) best = std::min(best, std::hypot(h.x - at[0], h.y + 90.0f - at[1], h.z - at[2]));
    return best;
}

bool field_sides(const GuestMemory &m, float monster[3], float hunters[3], float *facing) {
    for (const PartyHere &p : g_parties) {
        if (p.monster == 0u) continue;
        float n = 0.0f;
        std::fill_n(hunters, 3, 0.0f);
        for (const FieldHunter &h : g_here) {
            if (h.party != p.party || h.doing == Do::Away || h.doing == Do::Pose) continue;
            hunters[0] += h.x; hunters[1] += h.y; hunters[2] += h.z; n += 1.0f;
        }
        if (n == 0.0f) continue;
        for (std::uint32_t k = 0u; k < 3u; ++k) { hunters[k] /= n; monster[k] = loadf(m, p.monster + kObjAt + 4u * k); }
        if (facing != nullptr) *facing = static_cast<float>(m.load16(p.monster + kObjFacing)) * kTurn / 65536.0f;
        return true;
    }
    return false;
}

int field_drinker(const GuestMemory &m, float hunter[3], float monster[3]) {
    static int whose = 0;
    const auto drinks = [](const FieldHunter &h) { return h.doing == Do::Drink; };
    const FieldHunter *one = nullptr;
    for (const FieldHunter &h : g_here) if (drinks(h) && (one == nullptr || h.guild == whose)) one = &h;
    whose = one != nullptr ? one->guild : 0;
    for (const PartyHere &p : g_parties) {
        if (one == nullptr || p.party != one->party || p.monster == 0u) continue;
        hunter[0] = one->x; hunter[1] = one->y; hunter[2] = one->z;
        for (std::uint32_t k = 0u; k < 3u; ++k) monster[k] = loadf(m, p.monster + kObjAt + 4u * k);
        return whose;
    }
    return 0;
}

bool field_blocked(const float from[3], const float to[3]) { return g_ground.blocked({from[0], from[1], from[2]}, {to[0], to[1], to[2]}); }

void install_field_hooks(psprecomp::Runtime &rt) {
    if (!field_enabled() || !install_body_hooks(rt)) return;
    static const psprecomp::Runtime::RecompiledFunction hunter_at = rt.function_at(kHunterAt);
    if (hunter_at != nullptr) {
        rt.register_function(kHunterAt, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
            const std::uint32_t slot = ctx.gpr[5], from = ctx.gpr[31];
            if (from == kArrowOwner && ctx.gpr[19] >= 0x08800000u && ctx.gpr[19] < 0x0A000000u && from_ours(r.memory(), ctx.gpr[19])) {
                ctx.gpr[2] = r.memory().load32(ctx.gpr[19] + kShotOwner);
                ctx.pc = from;
                return;
            }
            hunter_at(r, ctx);
            if (ctx.gpr[2] != 0u || slot == 0u || slot > g_seen.size() || ((from < kMonsterCode || from >= kMonsterCodeEnd) && from != kAttackLoop)) return;
            ctx.gpr[2] = g_seen[slot - 1u];
        }, "mhfu_field_hunter_at");
        rt.set_guest_hook(kHunterAt, true);
    }
    // At a quest's end the game frees its objects and motions while its program
    // still runs for the results: nothing of ours may look at them after that.
    // PSPRECOMP_MHFU_FIELD_END=0 (a control): we go on, as before 2026-12-25.
    before_objects_are_freed([](GuestMemory &m) {
        for (const FieldHunter &h : g_here) unlink_body(m, h.body.obj);
        static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_END"); return v == nullptr || *v != '0'; }();
        if (!on || g_vblank <= 0) return;
        std::fprintf(stderr, "[field] vblank %lld: the game frees the quest's objects\n", g_vblank);
        g_torn = true;
        quest_over(m);
    });
}

void field_vblank(psprecomp::Runtime &rt, const WorldFrame &f) {
    if (!field_enabled()) return;
    GuestMemory &m = rt.memory();
    if (!f.hunt) {
        if (g_vblank > 0) quest_over(m);
        g_torn = false;
        // The village's walk, for later: once its hunter stands, walks or runs there (+0x324: the motion).
        if (f.hunter != 0u && kept_walk(1) == 0u) {
            const std::uint32_t obj = f.hunter + 0x40u, now = m.load16(obj + 0x324u);
            if (now >= 1u && now <= 3u && m.load32(obj + kChannels + 0x38u) != 0u) keep_walk(rt, obj);
        }
        return;
    }
    if (g_torn) return;
    if (f.hunter == 0u || f.area < 0) return;
    ++g_vblank;
    g_player = f.hunter + 0x40u;
    log_attacks(m, f.hunter + 0x40u);
    test_player_acts(rt, f.hunter + 0x40u);
    log_moves(m);
    watch_monsters(m, f);
    if (f.area != g_area) {   // another area: whoever was seen in the last one is not here
        g_area = f.area;
        g_area_for = 0;
        ++g_visit;
        g_blows.clear();
        g_shots.clear();
        g_seen.clear();
        g_watching = false;
        for (FieldHunter &h : g_here) if (h.doing != Do::Pose) away(m, h);
        g_ground.revision = 0u;   // and the floor is another
        if (Guild *left = guild_live()) for (PartyHere &p : g_parties) out_of_sight(*left, p);
    }
    ++g_area_for;
    Guild *g = guild_live();
    const int map = map_of(f.area);
    if (g != nullptr) {
        test_party(*g);
        test_again(*g);
        if (map >= 0) build_bodies(rt, *g, map);
        meet_parties(m, f, *g, map);
        share_hunt(m, f, *g);
    }
    test_poses(rt, f);
    // Only where someone is, or will be.
    const bool wanted = std::any_of(g_here.begin(), g_here.end(), [](const FieldHunter &h) { return h.doing != Do::Away; }) ||
                        (g != nullptr && std::any_of(g_parties.begin(), g_parties.end(), [&](const PartyHere &p) {
                            const GuildParty *q = guild_party(*g, p.party);
                            return q != nullptr && q->state == PartyState::Out && q->hunt.area == by_day(f.area) && p.region == g_region;
                        }));
    if (g_here.empty() || g_area_for < 45 || !wanted || !look_at_ground(f)) return;
    hook_blows(rt);
    if (g != nullptr) {
        on_and_off(m, f, *g);
        take_blows(m, *g);
        skirmish(m, f, *g);
        for (PartyHere &p : g_parties) {
            const std::uint32_t o = prey(p);
            if (!p.on_screen || o == 0u) continue;
            body_of(m, o, p.body);
            if (const auto w = g_watched.find(o); w != g_watched.end()) {
                p.motion = w->second.motion;
                p.before = w->second.before;
                p.motion_at = w->second.since;
                p.from_x = w->second.x;
                p.from_z = w->second.z;
                p.from_facing = w->second.facing;
                p.pace = w->second.pace;
            }
        }
        aim_shots(m);
        for (FieldHunter &h : g_here) act(rt, f, h, *g);
        for (FieldHunter &h : g_here) if (h.line.on && h.doing != Do::Gather) fishing_ends(m, h.body.obj, h.line);   // hit, or a monster has come
        keep_apart(m, f.hunter);
    }
    for (FieldHunter &h : g_here) if (h.doing != Do::Away) show(rt, h, f.area);
    static const char *log = std::getenv("PSPRECOMP_MHFU_FIELD_LOG");   // =N: where everyone is, every N vblanks
    if (log != nullptr)   // and each new motion of their monsters
        for (const PartyHere &p : g_parties) {
            static std::map<std::uint32_t, int> last, small;
            if (p.foe != 0u && std::exchange(small[p.foe], health_of(m, p.foe)) != health_of(m, p.foe)) std::fprintf(stderr, "[field] vblank %lld: party %d's small one (%08X) has %d left\n", g_vblank, p.party, p.foe, health_of(m, p.foe));
            if (p.monster == 0u) continue;
            const int now = m.load16(p.monster + kObjMotion);
            if (last[p.monster] != now) std::fprintf(stderr, "[field] vblank %lld: party %d's monster (%08X) plays %d, health %d\n", g_vblank, p.party, p.monster, now, health_of(m, p.monster));
            last[p.monster] = now;
            // Its way to a capture: trapped (5 a shock trap), the last blow's kind,
            // how drugged it is and the limit, and the states waiting.
            static std::map<std::uint32_t, std::array<int, 5>> way;
            const std::array<int, 5> at{m.load8(p.monster + kObjTrapped), m.load16(p.monster + kObjHitBy), m.load16(p.monster + kObjDrugged), m.load8(p.monster + kObjCondition), m.load8(p.monster + kObjConditionDue)};
            if (way[p.monster] != at)
                std::fprintf(stderr, "[field] vblank %lld: monster %08X trap %d, hit by %d, drugged %d of %d, state %d, waiting %d\n", g_vblank, p.monster, at[0], at[1], at[2], m.load16(p.monster + kObjDrugLimit), at[3], at[4]);
            way[p.monster] = at;
        }
    if (const int every = log != nullptr ? std::atoi(log) : 0; every > 0 && g_vblank % every == 0) {
        for (const PartyHere &p : g_parties)
            if (p.monster != 0u)
                std::fprintf(stderr, "[field] %lld monster of party %d: area %d (%.0f, %.0f, %.0f) health %d\n", g_vblank, p.party, m.load16(p.monster + kObjArea), loadf(m, p.monster + kObjAt),
                             loadf(m, p.monster + kObjAt + 4u), loadf(m, p.monster + kObjAt + 8u), health_of(m, p.monster));
        for (const FieldHunter &h : g_here)
            std::fprintf(stderr, "[field] %lld hunter %d: doing %d for %d, motion %d, (%.0f, %.0f, %.0f), path %zu of %zu, lost %d%s\n", g_vblank, h.guild, static_cast<int>(h.doing), h.t, h.motion, h.x, h.y, h.z,
                         h.step, h.path.size(), h.lost, h.doing == Do::Away || walkable(h.x, h.y, h.z) ? "" : ", off the paths");
    }
    // The three nearest to a monster in their fight.
    watch_hunter(m, f);
    std::vector<std::pair<float, std::uint32_t>> near;
    for (const FieldHunter &h : g_here) {
        if (h.doing == Do::Away || h.doing == Do::Fallen) continue;
        float best = 1e9f;
        for (const PartyHere &p : g_parties)
            if (p.monster != 0u && p.area == f.area) best = std::min(best, std::hypot(loadf(m, p.monster + kObjAt) - h.x, loadf(m, p.monster + kObjAt + 8u) - h.z));
        near.push_back({best, h.body.obj});
    }
    std::sort(near.begin(), near.end());
    static const bool seen = std::getenv("PSPRECOMP_MHFU_FIELD_SEEN") == nullptr || *std::getenv("PSPRECOMP_MHFU_FIELD_SEEN") != '0';   // 0: a control
    g_seen.clear();
    for (std::size_t k = 0; seen && k < near.size() && k < 3u; ++k) g_seen.push_back(near[k].second);
}

}  // namespace mhfu
