// Hunter bodies of our own. See mhfu_bodies.hpp.

#include "mhfu_bodies.hpp"
#include "mhfu_fishing.hpp"

#include "mhfu_guild.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"
#include "vcs_profile.hpp"
#include "mod/mod_hooks.hpp"
#include "lua/console_lua.hpp"

#include <tuple>
#include <sstream>
#include <iterator>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kGuestStack = 0x09B58000u;
constexpr std::uint32_t kGp = 0x089D3BA0u;
constexpr std::uint32_t kReturnSentinel = 0xFFFFFFF0u;
// Weapons (LEARNINGS, 2026-12-22, "A hunter in the field"): the field's own
// hunter maker (0x088DB778) builds the armour, then the weapon, and points the
// hunter at its class's motions.
constexpr std::uint32_t kBuildWeapon = 0x08868234u;    // (block, object, hunter): part buffer 6
constexpr std::uint32_t kWeaponRest = 0x088DAD58u;     // (object, model): how it hangs (+0x7F4)
constexpr std::uint32_t kWeaponShown = 0x088CF210u;    // (object, state): which of its parts show; the state is byte +0x612
constexpr std::uint32_t kTintHair = 0x088CEAB8u;       // (object): the head's first material in the colour at +0x4E4
constexpr std::uint32_t kReadGear = 0x088D66F4u;       // (hunter)
constexpr std::uint32_t kCoreSetUp = 0x088DCFCCu;      // (hunter), the core class's
constexpr std::uint32_t kClearModel = 0x088626E4u;    // (object)
// The weapon's draw. The core class's (town) hangs it on the back whatever the
// hunter does; the player's on a quest puts it by +0x7F2: 0 and 1 in the hand,
// 2 on the back. These three are in game_task, there only on a quest.
constexpr std::uint32_t kCoreWeaponDraw = 0x088D3F68u, kQuestWeaponDraw = 0x09A933C0u;   // (object)
constexpr std::uint32_t kToolDraw = 0x088D168Cu;   // (hunter): what its motion (+0x324) has in the hand: 415 a pickaxe, 418 a net, 804 to 809 a rod
constexpr std::uint32_t kWeaponPlace = 0x09A92228u;    // (object, 0): for +0x7F2, by its motion
constexpr std::uint32_t kWeaponState = 0x09A70598u;    // (object, place): +0x612, of the weapon's own parts
constexpr std::uint32_t kObjRest = 0x7F4u, kObjPlace = 0x7F2u, kObjAct = 0x298u;   // act: u8 what sort (1 an attack), u8 which
constexpr std::uint32_t kSetUpStart = 0x27BDFFD0u;     // the preview class's set-up begins so (0x09AB53B0, in lobby_task)
constexpr std::uint32_t kWeaponFiles = 0xD50u;         // + model (0x08866F6C)
constexpr std::uint32_t kWeaponMotions = 0xD45u;       // + class
constexpr std::uint32_t kObjMotions = 0x1ACu;          // the class's motions, ids from 1000 (0x08865254)
constexpr std::uint32_t kObjWeaponModel = 0x534u;      // u16
constexpr std::uint32_t kObjWeaponClass = 0x1E8u;      // byte
constexpr std::uint32_t kWeaponClasses = 0x089785A8u;  // byte a model (0x0885CCD0)
constexpr std::uint32_t kBlades = 0x0895A0ECu, kBladesEnd = 0x08960CBCu;   // 24 bytes: u16 model, u8 rarity
constexpr std::uint32_t kGuns = 0x08960CBCu, kGunsEnd = 0x08963374u;       // 28 bytes, the same start (then the head armour)

constexpr std::uint32_t kGameBlock = 0x08A62D7Cu;      // *: object groups, part buffers, its heap at +0x80000
constexpr std::uint32_t kHeapAlloc = 0x08859B44u;      // (heap, size, align)
constexpr std::uint32_t kHeapFree = 0x08859C40u;       // (heap, address)
constexpr std::uint32_t kFreeGroups = 0x088665A8u;     // (block): every grouped object destroyed (+0x8) and freed
constexpr std::uint32_t kModMemory = vcs::mod::kModMemoryBase, kModMemoryEnd = 0x0C000000u;
constexpr std::uint32_t kGroupHead = 0x80028u, kGroupTail = 0x80064u, kGroupCount = 0x800A0u;  // + group * 4
constexpr std::uint32_t kHunterGroup = 2u;             // only grouped objects are updated and drawn
constexpr std::uint32_t kObjGroup = 0x1C0u, kObjNext = 0x1C4u, kObjPrev = 0x1C8u;
constexpr std::uint32_t kPartBuffers = 0x80258u;       // + (hunter * 8 + slot) * 4: the part files
constexpr std::uint32_t kPartFlags = 0x800A8u;         // + (hunter * 8 + slot) * 8: 1 copies the texture to VRAM
constexpr std::uint32_t kPartBases = 0x089B662Cu;      // u16 [sex][part]: file = base + model (0x08866E10)
constexpr std::uint32_t kBareBases = 0x089B6644u;      // u16 [sex][part]: hair when no helm (0xFFFF: none)
constexpr std::uint32_t kSkinFiles = 0x089B665Cu;      // u16 [sex]: slot 7, the skin texture (0x08866FB0)
constexpr std::uint32_t kBuildPart = 0x08867F34u;      // (block, object, hunter, part)
constexpr std::uint32_t kHunterCore = 0x089BAF48u;     // method table: steps with no pad input
constexpr std::uint32_t kHunterPreview = 0x089BB0D8u;  // method table: its set-up (+0x10) works, the core's crashes
constexpr std::uint32_t kObjectSize = 0x6000u;

// The armour tables: 40-byte records, +0 male model, +2 female model, +4 who
// (bit 0 male, 1 female, 2 blademaster, 3 gunner), +5 rarity (0 = Rare 1),
// +8..+0x11 price, defence and resistances. Pieces of one set share those.
struct ArmourTable { std::uint32_t at; int count; int part; };
constexpr ArmourTable kArmourTables[5] = {
    {0x08973954u, 415, 0}, {0x08963374u, 436, 2}, {0x08967794u, 420, 3}, {0x0896B934u, 411, 4}, {0x0896F96Cu, 409, 5}};

std::vector<ArmourSet> g_sets[2][3];   // [female][tier]
std::map<std::tuple<std::string, std::string, bool>, ArmourSet> g_called[2];   // [female]: name, mark, for a gunner
int tier_of(int rarity) { return rarity <= 3 ? 0 : rarity <= 6 ? 1 : 2; }  // low, high, G rank


// DATA.BIN entry id, decrypted (the game's cipher, profiles/mhfu/tools/databin.js:
// each word's bytes through the table at 0x0899A138, then XOR a keystream
// seeded by the entry's start sector; the directory is seeded with 0).
bool read_data_bin_uncached(psprecomp::Runtime &rt, std::uint32_t id, std::vector<std::uint8_t> &out);
// Decrypted files kept for the session: every hunter of a sex shares its
// skin file, and sets share parts, so a body after the first reads little
// from disk (each armour load took 20-28 ms, a hitch when a hunter first
// showed: "[village] cost" lines, run snd_on). Cleared past 48 MB.
bool read_data_bin(psprecomp::Runtime &rt, std::uint32_t id, std::vector<std::uint8_t> &out) {
    static std::map<std::uint32_t, std::vector<std::uint8_t>> cache;
    static std::size_t cached_bytes = 0u;
    if (const auto it = cache.find(id); it != cache.end()) { out = it->second; return true; }
    if (!read_data_bin_uncached(rt, id, out)) return false;
    if (cached_bytes + out.size() > 48u * 1024u * 1024u) { cache.clear(); cached_bytes = 0u; }
    cache[id] = out;
    cached_bytes += out.size();
    return true;
}
bool read_data_bin_uncached(psprecomp::Runtime &rt, std::uint32_t id, std::vector<std::uint8_t> &out) {
    static std::array<std::uint8_t, 256> table{};
    static bool have_table = false;
    GuestMemory &m = rt.memory();
    if (!have_table) {
        for (std::uint32_t i = 0; i < 256u; ++i) table[i] = m.load8(0x0899A138u + i);
        have_table = true;
    }
    auto decrypt = [&](std::vector<std::uint8_t> &buf, std::uint32_t seed) {
        std::uint32_t k0 = (seed & 0xFFFFu) != 0u ? seed & 0xFFFFu : 0x7F8Du;
        std::uint32_t k1 = (seed >> 16) != 0u ? seed >> 16 : 0x2345u;
        for (std::size_t i = 0; i + 4 <= buf.size(); i += 4) {
            for (std::size_t j = 0; j < 4; ++j) buf[i + j] = table[buf[i + j]];
            k0 = (k0 * 0x7F8Du) % 0xFFF1u;
            k1 = (k1 * 0x2345u) % 0xFFD9u;
            const std::uint32_t key = (k1 << 16) | k0;
            for (std::size_t j = 0; j < 4; ++j) buf[i + j] ^= static_cast<std::uint8_t>(key >> (8 * j));
        }
    };
    std::FILE *f = std::fopen((rt.game_root() / "PSP_GAME" / "USRDIR" / "DATA.BIN").string().c_str(), "rb");
    if (f == nullptr) return false;
    // The directory stream is one keystream from 0: decrypt through id + 2 words.
    std::vector<std::uint8_t> head((id + 2u) * 4u);
    bool ok = std::fread(head.data(), 1, head.size(), f) == head.size();
    if (ok) decrypt(head, 0u);
    std::uint32_t start = 0u, end = 0u;
    if (ok) {
        std::memcpy(&start, head.data() + id * 4u, 4);
        std::memcpy(&end, head.data() + id * 4u + 4u, 4);
        ok = end > start && end - start < 512u;
    }
    if (ok) {
        out.assign(static_cast<std::size_t>(end - start) * 2048u, 0u);
        ok = _fseeki64(f, static_cast<long long>(start) * 2048, SEEK_SET) == 0 &&
             std::fread(out.data(), 1, out.size(), f) == out.size();
        if (ok) decrypt(out, start);
    }
    std::fclose(f);
    return ok;
}

// While a body is built every allocation from the game block's heap
// (0x08859B44: the object's set-up, the part builder's model instances and
// bone nodes) comes from mod memory: the block heap holds about five hunters,
// and it is wiped on every stage change while our bodies live on.
bool g_building_body = false;
std::vector<std::uint32_t> g_body_memory;   // what the body being built took
psprecomp::Runtime::RecompiledFunction g_heap_alloc = nullptr;
std::uint32_t body_alloc(psprecomp::Runtime &rt, std::uint32_t size) {
    const std::uint32_t at = vcs::mod::mod_alloc(rt, size);
    if (at != 0u) g_body_memory.push_back(at);
    return at;
}
// The villagers' model instances and bones (0x09ADB7D8, 0x09ADB82C) as well:
// the heap holds those of about 35 people, the next gets a null, and the game
// writes to it (a read of 0x250 at 0x09ADB96C, runs ro_a to ro_c with 36
// records). They are freed one by one as the scene changes.
constexpr std::uint32_t kPersonParts = 0x09ADB804u, kPersonBones = 0x09ADB850u;   // where the two calls return to
std::vector<std::uint32_t> g_people_memory;
bool (*g_people_too)() = nullptr;
void body_heap_alloc(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (!g_building_body && (ctx.gpr[31] == kPersonParts || ctx.gpr[31] == kPersonBones) && g_people_too != nullptr && g_people_too()) {
        if (const std::uint32_t at = vcs::mod::mod_alloc(rt, ctx.gpr[5]); at != 0u) {
            g_people_memory.push_back(at);
            ctx.gpr[2] = at;
            ctx.pc = ctx.gpr[31];
            return;
        }
    }
    if (!g_building_body) { g_heap_alloc(rt, ctx); return; }
    ctx.gpr[2] = body_alloc(rt, ctx.gpr[5]);
    ctx.pc = ctx.gpr[31];
}
// Nothing in mod memory goes back to the game's heap (a guard: the bodies are
// out of the groups before the game frees them, below).
psprecomp::Runtime::RecompiledFunction g_heap_free = nullptr;
void body_heap_free(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (ctx.gpr[5] >= kModMemory && ctx.gpr[5] < kModMemoryEnd) {
        if (const auto at = std::find(g_people_memory.begin(), g_people_memory.end(), ctx.gpr[5]); at != g_people_memory.end()) {
            vcs::mod::mod_free(*at);
            g_people_memory.erase(at);
        }
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_heap_free(rt, ctx);
}


bool in_group(const GuestMemory &m, std::uint32_t block, std::uint32_t obj) {
    int n = 0;
    for (std::uint32_t o = m.load32(block + kGroupHead + kHunterGroup * 4u); o >= 0x08800000u && o < 0x0C000000u && n < 256;
         o = m.load32(o + kObjNext), ++n)
        if (o == obj) return true;
    return false;
}

// A hunter body in set, built through the
// game's own part builder for hunter 1 (the multiplayer reservation, unused
// alone): its part buffers point at ours for the call, and its VRAM flags
// are cleared so each body keeps its textures in its own files (hunter 1's
// one VRAM area, shared, hung the GE with two different sets).
std::uint32_t build(psprecomp::Runtime &rt, const ArmourSet &set, bool female, const Arms &arms) {
    GuestMemory &m = rt.memory();
    const std::uint32_t block = m.load32(kGameBlock), sex = female ? 1u : 0u;
    std::uint32_t file[8];
    for (std::uint32_t p = 0; p < 6u; ++p) {
        const int model = set.model[p];
        const std::uint32_t bare = m.load16(kBareBases + (sex * 6u + p) * 2u);
        file[p] = model <= 0 && bare != 0xFFFFu && p == 2u ? bare + static_cast<std::uint32_t>(-model) : m.load16(kPartBases + (sex * 6u + p) * 2u) + static_cast<std::uint32_t>(model);
    }
    file[6] = arms.kind >= 0 ? kWeaponFiles + static_cast<std::uint32_t>(arms.model) : 0u;
    file[7] = m.load16(kSkinFiles + sex * 2u);
    std::uint32_t buf[8] = {};
    for (std::uint32_t s = 0; s < 8u; ++s) {
        if (file[s] == 0u) continue;
        std::vector<std::uint8_t> data;
        if (!read_data_bin(rt, file[s], data)) { std::fprintf(stderr, "[village] armour: no file %X\n", file[s]); return 0u; }
        buf[s] = body_alloc(rt, (static_cast<std::uint32_t>(data.size()) + 63u) & ~63u);
        if (buf[s] == 0u) { std::fprintf(stderr, "[village] armour: mod memory full\n"); return 0u; }
        m.copy_in(buf[s], data);
    }
    std::uint32_t motions = 0u;
    if (arms.kind >= 0 && !arms.carried) {
        std::vector<std::uint8_t> data;
        if (!read_data_bin(rt, kWeaponMotions + static_cast<std::uint32_t>(arms.kind), data)) return 0u;
        motions = body_alloc(rt, (static_cast<std::uint32_t>(data.size()) + 63u) & ~63u);
        if (motions == 0u) { std::fprintf(stderr, "[village] armour: mod memory full\n"); return 0u; }
        m.copy_in(motions, data);
    }
    const std::uint32_t mem = body_alloc(rt, kObjectSize);
    if (mem == 0u) { std::fprintf(stderr, "[village] armour: mod memory full\n"); return 0u; }
    g_building_body = true;
    std::uint32_t obj = 0u;
    call_guest(rt, 0x0880C464u, {mem, 0u, kObjectSize});   // memset
    call_guest(rt, 0x08864544u, {0x1110u, mem}, &obj);     // object header
    call_guest(rt, 0x088CE05Cu, {obj});                    // hunter constructor
    m.store32(obj, kHunterPreview);
    if (const std::uint32_t set_up = m.load32(kHunterPreview + 0x10u); rt.function_at(set_up) != nullptr && m.load32(set_up) == kSetUpStart) {
        call_game(rt, set_up, {obj});
    } else {   // on a quest lobby_task is not there: the same writes
        call_game(rt, kClearModel, {obj});
        for (std::uint32_t at = 0x1F0u; at < 0x220u; at += 4u) m.store32(obj + at, 0u);
        for (const std::uint32_t at : {0x220u, 0x224u, 0x228u}) m.store32(obj + at, 0x3F800000u);   // its size
        m.store32(obj + 0x324u, 0u);
        m.store32(obj + 0x328u, 0u);
        for (const std::uint32_t at : {0x2ACu, 0x2B0u, 0x2B4u}) m.store32(obj + at, 0xFFFFFFFFu);
        m.store8(obj + 0x230u, 0xFFu);   // seen, not faded
    }
    std::uint32_t saved[8];
    std::uint8_t flag[8];
    for (std::uint32_t s = 0; s < 8u; ++s) {
        saved[s] = m.load32(block + kPartBuffers + (8u + s) * 4u);
        flag[s] = m.load8(block + kPartFlags + (8u + s) * 8u);
        m.store32(block + kPartBuffers + (8u + s) * 4u, buf[s]);
        m.store8(block + kPartFlags + (8u + s) * 8u, 0u);
    }
    for (std::uint32_t part = 0; part < 6u; ++part) call_game(rt, kBuildPart, {block, obj, 1u, part});
    if (arms.kind >= 0) {
        call_game(rt, kBuildWeapon, {block, obj, 1u});
        if (motions != 0u) m.store32(obj + kObjMotions, motions);
        m.store8(obj + kObjWeaponClass, static_cast<std::uint8_t>(arms.kind));
        m.store16(obj + kObjWeaponModel, static_cast<std::uint16_t>(arms.model));
    }
    for (std::uint32_t s = 0; s < 8u; ++s) {
        m.store32(block + kPartBuffers + (8u + s) * 4u, saved[s]);
        m.store8(block + kPartFlags + (8u + s) * 8u, flag[s]);
    }
    g_building_body = false;
    m.store32(obj, kHunterCore);
    if (set.hair != 0u) {
        m.store32(obj + 0x4E4u, set.hair);
        call_game(rt, kTintHair, {obj});
    }
    if (arms.kind >= 0 && arms.carried) {
        call_game(rt, kWeaponRest, {obj, static_cast<std::uint32_t>(arms.model)});
        call_game(rt, kWeaponShown, {obj, m.load8(obj + 0x612u)});
        m.store32(obj + 0x614u, m.load32(obj + 0x614u) | 0x400u);   // the draw (0x088DD26C) leaves the weapon out without it; on a quest the core's set-up sets it
    }
    std::fprintf(stderr, "[village] armour: body %08X, %s, models %d,%d,%d,%d,%d; mod memory %u KB\n", obj, female ? "female" : "male",
                 set.model[0], set.model[2], set.model[3], set.model[4], set.model[5], vcs::mod::mod_memory_used() / 1024u);
    return obj;
}


std::vector<void (*)(GuestMemory &)> g_before_free;

// PSPRECOMP_MHFU_FIELD_WEAPON=0 (the control): the town's draw, always on the back.
bool quest_weapons(const psprecomp::Runtime &rt) {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_FIELD_WEAPON"); return v == nullptr || *v != '0'; }();
    const GuestMemory &m = rt.memory();
    return on && m.load32(kQuestWeaponDraw) == 0x27BDFC00u && m.load32(kWeaponPlace) == 0x27BDFFF0u && m.load32(kWeaponState) == 0x27BDFFF0u &&
           m.load32(kWeaponState + 0x10u) == 0x90830612u && rt.function_at(kQuestWeaponDraw) != nullptr;
}
}  // namespace

bool carry_weapon(psprecomp::Runtime &rt, HunterBody &body, int motion, bool strikes) {
    GuestMemory &m = rt.memory();
    const std::uint32_t obj = body.obj;
    if (m.load32(obj + kObjMotions) == 0u || !quest_weapons(rt)) return false;
    if (body.rest == 0u || m.load32(obj + kObjRest) != body.rest) {   // the core's set-up looked up the player's
        call_game(rt, kWeaponRest, {obj, m.load16(obj + kObjWeaponModel)});
        body.rest = m.load32(obj + kObjRest);
        m.store8(obj + 0x612u, 0u);
        call_game(rt, kWeaponShown, {obj, 0u});
    }
    m.store16(obj + 0x324u, static_cast<std::uint16_t>(motion));
    m.store16(obj + 0x326u, static_cast<std::uint16_t>(motion + 100));
    const std::uint32_t place = call_game(rt, kWeaponPlace, {obj, 0u}) & 0xFFFFu;
    m.store16(obj + kObjPlace, static_cast<std::uint16_t>(place));
    const std::uint16_t act = m.load16(obj + kObjAct);
    m.store16(obj + kObjAct, strikes ? 1u : 0u);
    call_game(rt, kWeaponState, {obj, place});
    m.store16(obj + kObjAct, act);
    return place != 2u;
}

void link_body(GuestMemory &m, std::uint32_t obj) {
    const std::uint32_t block = m.load32(kGameBlock);
    if (in_group(m, block, obj)) return;
    const std::uint32_t head = block + kGroupHead + kHunterGroup * 4u, tail = block + kGroupTail + kHunterGroup * 4u;
    m.store32(obj + kObjNext, 0u);
    if (m.load32(head) == 0u) { m.store32(head, obj); m.store32(obj + kObjPrev, 0u); }
    else { m.store32(m.load32(tail) + kObjNext, obj); m.store32(obj + kObjPrev, m.load32(tail)); }
    m.store32(obj + kObjGroup, kHunterGroup);
    m.store32(tail, obj);
    m.store32(block + kGroupCount, m.load32(block + kGroupCount) + 1u);
}

void unlink_body(GuestMemory &m, std::uint32_t obj) {
    const std::uint32_t block = m.load32(kGameBlock);
    if (!in_group(m, block, obj)) return;
    const std::uint32_t next = m.load32(obj + kObjNext), prev = m.load32(obj + kObjPrev);
    if (prev != 0u) m.store32(prev + kObjNext, next);
    else m.store32(block + kGroupHead + kHunterGroup * 4u, next);
    if (next != 0u) m.store32(next + kObjPrev, prev);
    else m.store32(block + kGroupTail + kHunterGroup * 4u, prev);
    m.store32(obj + kObjNext, 0u);
    m.store32(obj + kObjPrev, 0u);
    m.store32(block + kGroupCount, m.load32(block + kGroupCount) - 1u);
}


bool call_guest(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args, std::uint32_t *v0) {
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

// Calls a game function through the dispatcher (call_guest above runs a
// single compiled body only, so a function that calls into another unit
// stops at that call).
std::uint32_t call_game(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args) {
    vcs::GuestCallNow call;
    call.function = pc;
    int i = 0;
    for (const std::uint32_t a : args) call.args[i++] = a;
    return vcs::call_guest_now(rt, call).v0;
}

// The same with float arguments (f12 onwards).
std::uint32_t call_game_f(psprecomp::Runtime &rt, std::uint32_t pc, std::initializer_list<std::uint32_t> args,
                          std::initializer_list<float> fargs) {
    vcs::GuestCallNow call;
    call.function = pc;
    int i = 0;
    for (const std::uint32_t a : args) call.args[i++] = a;
    i = 0;
    for (const float f : fargs) call.fargs[i++] = f;
    return vcs::call_guest_now(rt, call).v0;
}

// The names of the armour pieces, in the game's text block: a table each for
// the head (7), chest, arms, waist and legs (15).
std::string armour_name(const GuestMemory &m, int part, int index) {
    constexpr std::uint32_t kText = 0x089CC560u;
    constexpr std::uint32_t tables[6] = {15u, 0u, 7u, 9u, 11u, 13u};
    const std::uint32_t t = kText + m.load32(kText + (tables[part] + 2u) * 4u);
    std::string s;
    for (std::uint32_t at = t + m.load32(t + static_cast<std::uint32_t>(index) * 4u); s.size() < 40u; ++at) {
        const char ch = static_cast<char>(m.load8(at));
        if (ch == 0) break;
        s += ch;
    }
    return s;
}

void scan_armour(const GuestMemory &m) {
    if (!g_sets[0][0].empty()) return;
    for (auto &sex : g_sets) for (auto &t : sex) t.clear();
    for (int sex = 0; sex < 2; ++sex) {
        std::map<std::array<std::uint8_t, 11>, std::pair<ArmourSet, std::uint32_t>> sets;  // pieces found, as a mask
        for (const ArmourTable &t : kArmourTables)
            for (int i = 1; i < t.count; ++i) {
                const std::uint32_t r = t.at + static_cast<std::uint32_t>(i) * 40u;
                const std::uint8_t who = m.load8(r + 4u);
                const int model = m.load16(r + static_cast<std::uint32_t>(sex) * 2u);
                if ((who & (1u << sex)) == 0u || (model == 0 && t.part != 2)) continue;
                std::array<std::uint8_t, 11> key{};
                key[0] = m.load8(r + 5u);
                for (std::uint32_t k = 0; k < 10u; ++k) key[k + 1u] = m.load8(r + 8u + k);
                auto &[set, mask] = sets[key];
                if ((mask & (1u << t.part)) != 0u) continue;
                mask |= 1u << t.part;
                set.model[static_cast<std::size_t>(t.part)] = model;
                if (t.part == 3) set.chest = i;
            }
        for (const auto &[key, entry] : sets) {
            if (entry.second != 0x3Du) continue;   // parts 0, 2-5
            std::istringstream words(armour_name(m, 3, entry.first.chest));   // "Khezu Vest S": name, piece, mark
            std::vector<std::string> w{std::istream_iterator<std::string>(words), {}};
            if (w.empty() || w[0] == "dummy") continue;   // the game's unfinished ones
            g_sets[sex][tier_of(key[0])].push_back(entry.first);
            const std::string mark = w.size() > 2u && w.back().size() == 1u ? w.back() : "";
            if (!mark.empty()) w.pop_back();
            const bool light = w.back() == "Vest";
            w.pop_back();
            std::string name;
            for (const std::string &part : w) name += (name.empty() ? "" : " ") + part;
            g_called[sex].try_emplace({name, mark, light}, entry.first);
        }
    }
    // PSPRECOMP_MHFU_VILLAGE_WARDROBE=1: every piece's name and models.
    if (const char *v = std::getenv("PSPRECOMP_MHFU_VILLAGE_WARDROBE"); v != nullptr && *v == '1')
        for (const ArmourTable &t : kArmourTables)
            for (int i = 0; i < t.count; ++i) {
                const std::uint32_t r = t.at + static_cast<std::uint32_t>(i) * 40u;
                std::fprintf(stderr, "[wardrobe] part %d piece %d who %X rarity %d male %d female %d %s\n", t.part, i, m.load8(r + 4u), m.load8(r + 5u) + 1, m.load16(r), m.load16(r + 2u),
                             armour_name(m, t.part, i).c_str());
            }
    std::fprintf(stderr, "[village] armour: %zu/%zu/%zu male sets, %zu/%zu/%zu female (low/high/G rank)\n", g_sets[0][0].size(),
                 g_sets[0][1].size(), g_sets[0][2].size(), g_sets[1][0].size(), g_sets[1][1].size(), g_sets[1][2].size());
}

const std::vector<ArmourSet> &armour_sets(bool female, int tier) { return g_sets[female ? 1 : 0][tier]; }

const ArmourSet *set_called(bool female, const std::string &name, int rank, bool gunner) {
    static const std::vector<std::string> marks[3] = {{""}, {"S", "U", ""}, {"X", "Z", "U", "S", ""}};   // the game's, best first
    const auto &sets = g_called[female ? 1 : 0];
    for (const std::string &mark : marks[std::clamp(rank, 0, 2)])
        for (const bool light : {gunner, !gunner})
            if (const auto it = sets.find({name, mark, light}); it != sets.end()) return &it->second;
    return nullptr;
}

const std::vector<int> &weapons_of(const GuestMemory &m, int kind, int rarity) {
    static std::map<std::pair<int, int>, std::vector<int>> all;
    if (all.empty()) {
        const auto add = [&](std::uint32_t at, std::uint32_t size, std::uint32_t end) {
            for (at += size; at + size <= end; at += size) {   // the first is none
                const int model = m.load16(at);
                all[{m.load8(kWeaponClasses + static_cast<std::uint32_t>(model)), m.load8(at + 2u)}].push_back(model);
            }
        };
        add(kBlades, 24u, kBladesEnd);
        add(kGuns, 28u, kGunsEnd);
        all[{-1, 0}];
    }
    static const std::vector<int> none;
    const auto it = all.find({kind, rarity});
    return it != all.end() ? it->second : none;
}

namespace {
// 0xBBGGRR. Mostly dark and brown, some fair or red, the last grey.
constexpr std::uint32_t kHairColours[] = {0x1C2024u, 0x24303Cu, 0x203450u, 0x284468u, 0x305880u, 0x24405Cu, 0x4078A0u, 0x68B0D8u, 0x2C48A8u, 0x9CA0A4u};
}  // namespace

std::uint32_t hair_colour_in_turn(std::uint32_t turn) { return kHairColours[turn % 9u * 4u % 9u]; }

ArmourSet with_head(const ArmourSet &set, bool female, const std::string &head, int rank, bool gunner, std::uint32_t look) {
    ArmourSet s = set;
    s.hair = kHairColours[static_cast<std::size_t>(guild_hair(look ^ 0x5C0Au, static_cast<int>(std::size(kHairColours))))];
    if (head == "-") s.model[2] = -guild_hair(look, kHairs);
    else if (const ArmourSet *other = head.empty() ? nullptr : set_called(female, head, rank, gunner); other != nullptr) s.model[2] = other->model[2];
    return s;
}

Arms arms_of(const GuestMemory &m, int kind, int level, std::uint32_t look) {
    const std::vector<int> &w = weapons_of(m, kind, std::clamp(level / 3, 0, 9));
    return w.empty() ? Arms{} : Arms{kind, w[(look >> 13) % w.size()]};
}

bool build_body(psprecomp::Runtime &rt, const ArmourSet &set, bool female, HunterBody &body, const Arms &arms) {
    g_body_memory.clear();
    const std::uint32_t obj = build(rt, set, female, arms);
    if (obj == 0u) {
        for (const std::uint32_t at : g_body_memory) vcs::mod::mod_free(at);
        return false;
    }
    body = HunterBody{obj, {0u, 0u}, 0u, g_body_memory};
    return true;
}

bool install_body_hooks(psprecomp::Runtime &rt) {
    if (g_heap_alloc != nullptr) return true;
    const psprecomp::Runtime::RecompiledFunction alloc = rt.function_at(kHeapAlloc);
    static psprecomp::Runtime::RecompiledFunction free_groups = rt.function_at(kFreeGroups);
    g_heap_free = rt.function_at(kHeapFree);
    if (alloc == nullptr || free_groups == nullptr || g_heap_free == nullptr) return false;
    g_heap_alloc = alloc;
    rt.register_function(kHeapAlloc, &body_heap_alloc, "mhfu_body_heap_alloc");
    rt.set_guest_hook(kHeapAlloc, true);
    // Leaving the lobby (out on a quest) the game destroys and frees every
    // grouped object (abArm1: it freed a body into its heap and crashed):
    // the bodies leave the groups first.
    rt.register_function(kFreeGroups, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
        for (const auto what : g_before_free) what(r.memory());
        free_groups(r, ctx);
    }, "mhfu_body_free_groups");
    rt.set_guest_hook(kFreeGroups, true);
    rt.register_function(kHeapFree, &body_heap_free, "mhfu_body_heap_free");
    rt.set_guest_hook(kHeapFree, true);
    // The player's gear, read again into every hunter object: not into ours.
    // It gave a great sword the player's class, sword and shield, and the draw
    // then looked for the shield (guest error, runs fh_e, mo_b).
    // The core class's set-up does the same once, as a quest begins.
    static const psprecomp::Runtime::RecompiledFunction read_gear = rt.function_at(kReadGear), core_set_up = rt.function_at(kCoreSetUp);
    if (read_gear != nullptr && core_set_up != nullptr) {
        rt.register_function(kReadGear, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
            if (ctx.gpr[4] < kModMemory) read_gear(r, ctx);
            else ctx.pc = ctx.gpr[31];
        }, "mhfu_body_read_gear");
        rt.set_guest_hook(kReadGear, true);
        rt.register_function(kCoreSetUp, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
            // (It has to run: without it they lie in the ground, run mo_d.)
            GuestMemory &m = r.memory();
            const std::uint32_t obj = ctx.gpr[4];
            const bool ours = obj >= kModMemory && m.load32(obj + kObjMotions) != 0u;
            const std::uint16_t model = ours ? m.load16(obj + kObjWeaponModel) : std::uint16_t{0};
            const std::uint8_t kind = ours ? m.load8(obj + kObjWeaponClass) : std::uint8_t{0};
            core_set_up(r, ctx);
            if (!ours) return;
            m.store16(obj + kObjWeaponModel, model);
            m.store8(obj + kObjWeaponClass, kind);
        }, "mhfu_body_core_set_up");
        rt.set_guest_hook(kCoreSetUp, true);
    }
    if (static const psprecomp::Runtime::RecompiledFunction draw = rt.function_at(kCoreWeaponDraw); draw != nullptr) {
        rt.register_function(kCoreWeaponDraw, [](psprecomp::Runtime &r, psprecomp::AllegrexContext &ctx) {
            // Ours with their class's motions are the hunters on a quest.
            const std::uint32_t obj = ctx.gpr[4];
            if (obj < kModMemory || r.memory().load32(obj + kObjMotions) == 0u || !quest_weapons(r)) { draw(r, ctx); return; }
            // The game draws a tool for its own hunters only: here for ours, with the weapon.
            if (const int motion = r.memory().load16(obj + 0x324u); motion == 415 || motion == 418 || with_rod(motion)) {
                psprecomp::AllegrexContext *const base = vcs::host_call_base();
                vcs::set_host_call_base(&ctx);
                call_game(r, kToolDraw, {obj});
                vcs::set_host_call_base(base);
            }
            ctx.pc = kQuestWeaponDraw;
        }, "mhfu_body_weapon_draw");
        rt.set_guest_hook(kCoreWeaponDraw, true);
    }
    return true;
}
namespace { std::uint32_t g_walk[2] = {0u, 0u}; }
std::uint32_t kept_walk(std::uint32_t channel) { return g_walk[channel]; }
void keep_walk(psprecomp::Runtime &rt, std::uint32_t obj) {
    if (g_walk[1] != 0u) return;
    GuestMemory &m = rt.memory();
    for (std::uint32_t ch = 0; ch < 2u; ++ch) {
        if (g_walk[ch] != 0u) continue;
        const std::uint32_t from = call_game(rt, kMotionData, {obj, 2u + ch * 100u});
        if (from == 0u) return;
        // What it is (20 bytes), and as many parts as +4 says, each with its size at +8: no address in it (0x0886025C).
        const std::uint32_t parts = m.load32(from + 4u);
        std::uint32_t size = 20u;
        for (std::uint32_t k = 0; k < parts && parts < 200u && size < 0x20000u; ++k) size += m.load32(from + size + 8u);
        if (parts == 0u || parts >= 200u || size >= 0x20000u) return;
        const std::uint32_t at = vcs::mod::mod_alloc(rt, (size + 15u) & ~15u);
        if (at == 0u) return;
        for (std::uint32_t k = 0; k < size; k += 4u) m.store32(at + k, m.load32(from + k));
        g_walk[ch] = at;
        std::fprintf(stderr, "[body] the village's walk, channel %u: %u parts, %u bytes kept\n", ch, parts, size);
    }
}

bool bodies_ready() { return g_heap_alloc != nullptr; }
void before_objects_are_freed(void (*what)(GuestMemory &)) { g_before_free.push_back(what); }
void people_from_mod_memory(bool (*when)()) { g_people_too = when; }
std::size_t free_people_memory() {
    const std::size_t n = g_people_memory.size();
    for (const std::uint32_t at : g_people_memory) vcs::mod::mod_free(at);
    g_people_memory.clear();
    return n;
}

}  // namespace mhfu
