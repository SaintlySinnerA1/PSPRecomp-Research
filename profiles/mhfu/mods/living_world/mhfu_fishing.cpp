// A hunter of ours with a rod. See mhfu_fishing.hpp.

#include "mhfu_fishing.hpp"

#include "mhfu_bodies.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <bit>
#include <cmath>
#include <cstdio>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

float loadf(const GuestMemory &m, std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); }

// (hunter, bait of a kind of its own): makes the float at the hunter's hand and
// throws it the way the hunter looks. In game_sub, there only on a quest.
constexpr std::uint32_t kThrow = 0x09C92470u, kThrowStart = 0x27BDFFF0u;
// The game's loose things (sparks, splashes, fish): a list, the newest first.
constexpr std::uint32_t kThings = 0x09D19860u, kFirstThing = 0x19030u;
constexpr std::uint32_t kThingNext = 4u, kThingOwner = 0xCu, kThingAt = 0x10u, kThingId = 0x20u, kFloatState = 0x29u, kFloatColour = 0x40u, kThingStep = 0x4Cu, kFloatWater = 0x90u, kFloatLine = 0x9Eu;   // the last: the line to the rod is drawn
constexpr std::uint32_t kFloatKind = 0x16u, kThingEnds = 0x24u;
// The hunter's: a line is out (or the float goes), what it does (0, 0x53: lands
// a fish), how long the float stays under (8 bits, a game frame each), whether
// there is bait, what is on the hook, and which bait; no voice while not 0.
constexpr std::uint32_t kObjBusy = 0x288u, kLineBit = 0x80000u, kObjAct = 0x298u, kObjBite = 0x5F0u, kObjBait = 0x690u, kObjOnHook = 0x692u, kObjBaitItem = 0x694u, kObjMute = 0x46Au;
constexpr std::uint32_t kObjArea = 0x29Au, kObjPlace = 0x40u, kObjTime = 0x90u;
constexpr std::uint16_t kWorm = 0x89u;   // every fish takes it
constexpr int kEases = 18;               // vblanks one motion takes to become the next; its time stands still
constexpr int kCastFor = 196, kLandedFor = 232, kReelsInFor = 244;
constexpr float kThrowAt = 104.0f, kPullAt = 118.0f;

bool ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0C000000u; }

// Calls what() for each loose thing; stops when it says so.
template <typename What> void each_thing(const GuestMemory &m, What what) {
    if (m.load32(kThrow) != kThrowStart) return;   // no quest's code there
    const std::uint32_t all = m.load32(kThings);
    if (!ram(all)) return;
    std::uint32_t at = m.load32(all + kFirstThing);
    for (int n = 0; ram(at) && n < 512; at = m.load32(at + kThingNext), ++n)
        if (what(at)) return;
}
std::uint32_t float_of(const GuestMemory &m, std::uint32_t obj, std::uint32_t id) {
    std::uint32_t found = 0;
    if (id != 0u) each_thing(m, [&](std::uint32_t at) { if (m.load32(at + kThingId) == id && m.load32(at + kThingOwner) == obj) found = at; return found != 0u; });
    return found;
}

// The game has no height of the water for these areas at night, and takes 0:
// the float would hang in the air or lie on the ground. The day's.
bool night_water(int area, float &y) {
    if (area == 1) y = -57.0f;
    else if (area == 259) y = 2.0f;
    else if (area == 261) y = -30.0f;
    else return false;
    return true;
}

}  // namespace

void fishing_starts(GuestMemory &m, std::uint32_t obj, Fishing &line, int patience) {
    line = Fishing{};
    line.on = true;
    line.patience = patience;
    line.time = 1e9f;   // (the last motion's time is still there)
    m.store32(obj + kObjBusy, m.load32(obj + kObjBusy) | kLineBit);
    m.store8(obj + kObjBite, 0u);
    m.store16(obj + kObjBait, 1u);
    m.store16(obj + kObjOnHook, 0u);
    m.store16(obj + kObjBaitItem, kWorm);
}

int fishing_goes_on(psprecomp::Runtime &rt, std::uint32_t obj, Fishing &line, int motion, int who, long long vblank) {
    GuestMemory &m = rt.memory();
    ++line.t;
    m.store32(obj + kObjBusy, m.load32(obj + kObjBusy) | kLineBit);   // without it the float goes
    const float now = loadf(m, obj + kObjTime), before = line.time;
    line.time = now;
    const auto passes = [&](float at) { return before < at && now >= at; };
    const auto next = [&](int to) { line.t = 0; line.time = 1e9f; return to; };
    int bite = static_cast<std::int8_t>(m.load8(obj + kObjBite));
    if (bite > 0 && line.t % 2 == 0) m.store8(obj + kObjBite, static_cast<std::uint8_t>(--bite));   // the player's step does it for theirs
    const std::uint32_t bobber = float_of(m, obj, line.float_id);
    if (bobber != 0u && !line.landed && m.load8(bobber + kFloatState) > 0u) {
        line.landed = true;
        std::fprintf(stderr, "[field] vblank %lld: hunter %d's float lies on the water at (%.0f, %.0f, %.0f), %.0f away\n", vblank, who, loadf(m, bobber + kThingAt), loadf(m, bobber + kThingAt + 4u), loadf(m, bobber + kThingAt + 8u),
                     std::hypot(loadf(m, bobber + kThingAt) - loadf(m, obj + kObjPlace), loadf(m, bobber + kThingAt + 8u) - loadf(m, obj + kObjPlace + 8u)));
    }
    switch (motion) {
        case kCast:
            if (passes(kThrowAt) && rt.function_at(kThrow) != nullptr && m.load32(kThrow) == kThrowStart) {
                call_game(rt, kThrow, {obj, 0u});
                const std::uint32_t all = m.load32(kThings), at = ram(all) ? m.load32(all + kFirstThing) : 0u;
                if (ram(at) && m.load8(at + kThingId + 3u) == kFloatKind && m.load32(at + kThingOwner) == obj) {
                    line.float_id = m.load32(at + kThingId);
                    m.store8(at + kFloatColour, static_cast<std::uint8_t>(who % 4));
                } else std::fprintf(stderr, "[field] vblank %lld: hunter %d has no float\n", vblank, who);   // too many things about
            }
            if (float y = 0.0f; bobber != 0u && !line.landed && night_water(m.load16(obj + kObjArea), y)) m.store32(bobber + kFloatWater, std::bit_cast<std::uint32_t>(y));   // (its first step looks the height up)
            return line.t < kCastFor + kEases ? motion : next(kLineOut);
        case kLineOut:
            if (bobber == 0u || line.t > line.patience) {
                std::fprintf(stderr, "[field] vblank %lld: hunter %d %s\n", vblank, who, bobber == 0u ? "has lost the float" : "pulls the line in, nothing on it");
                return next(kReelsIn);
            }
            line.bites = bite > 0 ? line.bites + 1 : 0;   // a fish tries it more than once
            if (line.bites < 8) return motion;
            std::fprintf(stderr, "[field] vblank %lld: hunter %d has a bite\n", vblank, who);
            m.store16(obj + kObjOnHook, 0u);
            [[fallthrough]];
        case kHooked:
            m.store16(obj + kObjAct, 0x5300u);   // (0, 0x53): the fish asks for it, and stays on the hook
            if (motion == kLineOut) return next(kHooked);
            if (!passes(kPullAt) && line.t < 160) return motion;
            m.store8(obj + kObjMute, 1u);   // the voice here would be the player's
            return next(kLanded);
        case kLanded:
            if (line.t == 40) std::fprintf(stderr, "[field] vblank %lld: hunter %d lands item %d\n", vblank, who, m.load16(obj + kObjOnHook));
            if (line.t < kLandedFor + kEases) return motion;
            break;
        case kReelsIn:
            if (line.t < kReelsInFor + kEases) return motion;
            break;
        default: break;
    }
    fishing_ends(m, obj, line);
    return 0;
}

void fishing_ends(GuestMemory &m, std::uint32_t obj, Fishing &line) {
    if (!line.on) return;
    each_thing(m, [&](std::uint32_t at) {
        if (m.load8(at + kThingId + 3u) != kFloatKind || m.load32(at + kThingOwner) != obj) return false;
        m.store32(at + kThingStep, 0u);   // its next step is its last
        m.store32(at + kThingStep + 4u, kThingEnds);
        m.store32(at + kThingStep + 8u, 0u);
        m.store8(at + kFloatLine, 0u);
        return false;
    });
    m.store32(obj + kObjBusy, m.load32(obj + kObjBusy) & ~kLineBit);
    m.store8(obj + kObjBite, 0u);
    m.store16(obj + kObjAct, 0u);
    m.store16(obj + kObjOnHook, 0u);
    m.store8(obj + kObjMute, 0u);
    line = Fishing{};
}

}  // namespace mhfu
