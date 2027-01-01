// One Living World per save slot, in the running game. See mhfu_slots.hpp.

#include "mhfu_slots.hpp"

#include "mhfu_guild_host.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_pack_host.hpp"
#include "mhfu_slot_file.hpp"
#include "mhfu_world.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using psprecomp::GuestMemory;

namespace mhfu {
namespace {

constexpr std::uint32_t kGame = 0x089CC558u, kSaver = 0x09A44DA0u;   // pointers: the game's data, its save menus
// Of the save menus: the slot being played (-1: none), and the mark of its last save. Each save makes a new
// mark; it stands at kNew first and is copied to kMark when the save is on the disk. A load does the same
// after the character's data is in place. (The menus for loading and for choosing a slot begin with -1 and 0.)
constexpr std::uint32_t kSlot = 0x97Cu, kMark = 0x980u, kNew = 0x988u;
// At the bed the mark is copied only when the music is over, six seconds after the file was written; so what the
// game itself looks at before that (0x088BC5B4, 0x088BB5A0): its step (5 saving in the slot being played, 8 in the
// chosen one), whether the savedata program is still busy, and how it ended.
constexpr std::uint32_t kStep = 0xCu, kChosen = 0x8u, kBusy = 0x970u, kResult = 0x34u, kResultToo = 0x5E4u;
// Of the game's data: the character's name (18 bytes), sex, seconds played.
constexpr std::uint32_t kName = 0x4A0u, kNameBytes = 18u, kSex = 0x4B3u, kPlayed = 0x4468u;
constexpr std::uint32_t kTaskBase = kOverlayRegions[0].lo;
constexpr int kAgain = 600;   // vblanks until a world that could not be written is tried again

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

enum class Task { Other, Load, Make, Play };
Task task_now() {
    const char *name = resident_overlay(0);
    const auto is = [&](const char *what) { return std::strstr(name, what) != nullptr; };
    return is("cont_task") ? Task::Load : is("edit_task") ? Task::Make : is("lobby_task") || is("game_task") || is("arcade_task") ? Task::Play : Task::Other;
}

struct Unwritten {
    SlotWorld world;
    SlotTie tie;
    int wait{0};
};
std::array<std::optional<Unwritten>, 3> g_unwritten;   // by slot
bool g_have = false;       // a character's world is in memory
int g_from = -1;           // the slot it was read from or last written to
SlotTie g_tie;             // what it has to do with that slot's file
std::string g_guild_kept;  // the hunters' part, with the hunters switched off: carried along as it is
int g_seen_slot = -1;
std::uint64_t g_seen_mark = 0u;
std::uint64_t g_new_mark = 0u, g_done_mark = 0u;   // of a save on its way, and the last one we wrote with
bool g_busy = false;       // the savedata program has been at work on it
SlotHunter g_saver;        // the character as that save has it
int g_again = -1;          // the slot whose file was held as its character was loaded
Task g_task = Task::Other;

SlotHunter hunter_now(const GuestMemory &m) {
    SlotHunter h;
    const std::uint32_t game = m.load32(kGame);
    if (!in_ram(game)) return h;
    for (std::uint32_t k = 0u; k < kNameBytes; ++k) h.name += static_cast<char>(m.load8(game + kName + k));
    // What stands behind the name's end is left over from longer ones.
    for (std::size_t k = 0u; k + 1u < h.name.size(); k += 2u)
        if (h.name[k] == '\0' && h.name[k + 1u] == '\0') { std::fill(h.name.begin() + static_cast<std::ptrdiff_t>(k), h.name.end(), '\0'); break; }
    h.sex = m.load8(game + kSex);
    h.played = m.load32(game + kPlayed);
    return h;
}

// The one place where a character's world takes the place of another's.
void take_on(const SlotRead &read, int slot) {
    const std::string *guild = read.from != SlotFrom::Nothing && !read.world.guild.empty() ? &read.world.guild : nullptr;
    const std::string *world = read.from != SlotFrom::Nothing && !read.world.world.empty() ? &read.world.world : nullptr;
    const bool copy = read.from == SlotFrom::OldCopy, aside = read.from == SlotFrom::Aside;
    const char *note = copy ? "read from the copy before" : aside ? "read from a world set aside" : "read from the save";
    g_guild_kept = guild != nullptr ? *guild : std::string();
    world_take(world, read.world_old ? " from the copy before; world.txt was lost or damaged" : copy ? " from the copy before" : aside ? " from a world set aside" : "");   // first: the hunters hunt what lives there
    if (guild_enabled()) guild_take(guild, read.guild_old ? "read from the copy before (guild.txt was lost or damaged)" : note);
    pack_forget();
    g_have = true;
    g_from = slot;
    g_tie = slot_tie(read);
}

void loaded(const GuestMemory &m, int slot) {
    const SlotHunter hunter = hunter_now(m);
    std::optional<Unwritten> &left = g_unwritten[static_cast<std::size_t>(slot)];
    SlotRead read;
    // PSPRECOMP_MHFU_WORLD_FRESH=1: nothing is read, every character begins with a new world.
    static const bool fresh = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WORLD_FRESH"); return v != nullptr && *v == '1'; }();
    if (!fresh)
        read = slot_read(world_save_folder(), slot, hunter, [](const std::string &guild, const std::string &world) {
            Guild trial;
            return (guild.empty() || guild_read(guild, trial)) && (world.empty() || world_can_read(world));
        }, left ? std::optional<SlotWorld>(left->world) : std::nullopt);
    const char *what = "a new one, there is none of this hunter's";
    switch (read.from) {
    case SlotFrom::Nothing: break;
    case SlotFrom::File: what = "read"; break;
    case SlotFrom::OldCopy: what = "read from the copy before, which goes with this save"; break;
    case SlotFrom::Aside: what = "read from one set aside, which goes with this save"; break;
    case SlotFrom::Waiting: what = "the one that could not be written yet"; break;
    case SlotFrom::Shared: what = "taken over from the one all characters shared"; break;
    }
    std::fprintf(stderr, "[world] slot %d: %s%s\n", slot + 1, what, read.held ? " (its file is held by another program; tried once more before the village)" : "");
    take_on(read, slot);
    g_again = read.held ? slot : -1;
}

bool write(int slot, Unwritten &u, vcs::Write how) {
    std::string why;
    if (slot_write(world_save_folder(), slot, u.world, u.tie, &why, how)) {
        std::fprintf(stderr, "[world] slot %d written, %u s played by its hunter%s%s\n", slot + 1, u.world.hunter.played, u.tie.aside.empty() ? "" : "; the other world there is kept as ", u.tie.aside.c_str());
        return true;
    }
    if (how == vcs::Write::Sure) {
        const bool beside = slot_write_beside(world_save_folder(), slot, u.world);
        std::fprintf(stderr, "[world] slot %d was not written, tried again every %d s: %s; %s\n", slot + 1, kAgain / 60, why.c_str(), beside ? "it is kept beside it until then" : "nor beside it");
    }
    u.wait = kAgain;
    return false;
}

void saved(GuestMemory &m, int slot, std::uint64_t mark) {
    if (!g_have) return;
    g_done_mark = mark;
    g_again = -1;
    pack_saving(m);
    std::optional<Unwritten> &left = g_unwritten[static_cast<std::size_t>(slot)];
    Unwritten now;
    now.world.hunter = mark == g_new_mark ? g_saver : hunter_now(m);
    now.world.guild = guild_live() != nullptr ? guild_save_text() : g_guild_kept;
    now.world.world = world_save_text();
    if (g_from != slot) g_tie = {false, g_tie.same ? std::nullopt : g_tie.base, {}};   // a new character's first save, or another place
    now.tie = left && g_from == slot ? left->tie : g_tie;
    left.reset();
    if (!write(slot, now, vcs::Write::Sure)) left = std::move(now);
    g_tie = {true, std::nullopt, {}};   // from here on `left`, if there is one, knows what is still to be done
    g_from = slot;
}

// Has a character been loaded or saved since the last look?
void look(GuestMemory &m) {
    const std::uint32_t s = m.load32(kSaver);
    if (!in_ram(s)) return;
    const int slot = static_cast<std::int32_t>(m.load32(s + kSlot));
    const auto mark = [&](std::uint32_t at) { return static_cast<std::uint64_t>(m.load32(s + at + 4u)) << 32u | m.load32(s + at); };
    const std::uint64_t now = mark(kMark), coming = mark(kNew);
    if ((g_task == Task::Make || g_task == Task::Play) && coming != 0u && coming != now) {
        if (coming != g_new_mark) {   // right before the character is copied
            g_new_mark = coming;
            g_saver = hunter_now(m);
            g_busy = false;
        }
        const std::uint32_t step = m.load32(s + kStep), result = m.load32(s + kResult);
        const int where = step == 5u ? slot : step == 8u ? static_cast<std::int32_t>(m.load32(s + kChosen)) : -1;
        const bool busy = m.load8(s + kBusy) != 0u;
        if (where >= 0 && busy) g_busy = true;   // it is not yet, as the step begins
        if (where >= 0 && where <= 2 && coming != g_done_mark && g_busy && !busy && (result == 0u || (result == 2u && m.load32(s + kResultToo) == 0u))) saved(m, where, coming);
    }
    if (slot < 0 || slot > 2) { g_seen_slot = -1; g_seen_mark = 0u; return; }
    if (now == 0u || now != coming) return;      // half copied, or a save on its way (or one that failed)
    if (slot == g_seen_slot && now == g_seen_mark) return;
    g_seen_slot = slot;
    g_seen_mark = now;
    if (g_task == Task::Load) loaded(m, slot);
    else if ((g_task == Task::Make || g_task == Task::Play) && now != g_done_mark) saved(m, slot, now);
}

}  // namespace

void slots_overlay_loaded(GuestMemory &m, std::uint32_t base) {
    if (!world_enabled() || base != kTaskBase) return;
    look(m);   // what the task before did last
    g_task = task_now();
    if (g_task == Task::Make) {
        std::fprintf(stderr, "[world] a new character: a new world\n");
        take_on({}, -1);
    } else if (g_task == Task::Play && !g_have) {   // (no way there is known that does not load or make one)
        if (g_seen_slot >= 0) loaded(m, g_seen_slot);
        else take_on({}, -1);
    } else if (g_task == Task::Play && g_again >= 0) {
        loaded(m, g_again);
        g_again = -1;
    }
}

void slots_vblank(GuestMemory &m) {
    if (!world_enabled()) return;
    look(m);
    for (int slot = 0; slot < 3; ++slot)
        if (std::optional<Unwritten> &u = g_unwritten[static_cast<std::size_t>(slot)]; u && --u->wait <= 0 && write(slot, *u, vcs::Write::Quick)) u.reset();
}

}  // namespace mhfu
