#pragma once
// One Living World per save slot, the files (owner, 2026-12-26): what is in
// SAVEDATA/LivingWorld/slot1.txt to slot3.txt, which file goes with a character,
// and how one is replaced without losing another. No game in here (tests/slot_file_test.cpp).

#include "safe_file.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace mhfu {

// Whose world it is: the 18 bytes of the name as the game has them, and the
// seconds this hunter had played when it was written.
struct SlotHunter {
    std::string name;
    int sex{0};
    std::uint32_t played{0u};
};

// The hunters' part (mhfu_guild.hpp) and the monsters' (mhfu_world.cpp), in one
// file, so that the two are always of the same moment. Either may be empty.
struct SlotWorld {
    SlotHunter hunter;
    std::string guild, world;
};
std::string slot_text(const SlotWorld &w);
std::optional<SlotWorld> slot_parse(const std::string &text);

std::filesystem::path slot_file(const std::filesystem::path &folder, int slot);   // slot 0 to 2

// Where a character's world came from. Nothing: it is to be founded.
enum class SlotFrom { Nothing, File, OldCopy, Aside, Waiting, Shared };
struct SlotRead {
    SlotFrom from{SlotFrom::Nothing};
    SlotWorld world;
    bool guild_old{false}, world_old{false};   // Shared: from the old copy of guild.txt, of world.txt
    bool held{false};                          // the slot's file is there and another program has it
};
// The text of one of the two parts is one this build can read.
using SlotAccept = std::function<bool(const std::string &guild, const std::string &world)>;
// The world for this character: the slot's file. Only if that is lost, or if
// another one is of the very time of this character's save (an older save was put
// back), the copy before (.old), one set aside (.bak), or one that could not be
// written yet (`waiting`, and .new on the disk). Never one of another name or
// sex; names are often the same, so nearness alone does not make it this one's. If the slot has no file at all, a copy of what all characters shared
// until 2026-12-26 (guild.txt, world.txt). Changes nothing on the disk.
SlotRead slot_read(const std::filesystem::path &folder, int slot, const SlotHunter &hunter, const SlotAccept &accept, const std::optional<SlotWorld> &waiting = std::nullopt);

// What a world in memory has to do with the slot's file. `same`: it was read
// from that file or written to it. If not, the files there are other worlds: they
// are set aside as .bak at the next write, and `base`, the world as it was read (if it
// was), goes in first, so that .old is the world of the save before.
struct SlotTie {
    bool same{false};
    std::optional<SlotWorld> base;
    std::string aside;   // where the last write put it, for the log
};
SlotTie slot_tie(const SlotRead &read);
// False: nothing is lost, and the same call can be made again (`tie` knows how far it came).
// Sure leaves nothing behind but the file and .old.
bool slot_write(const std::filesystem::path &folder, int slot, const SlotWorld &w, SlotTie &tie, std::string *why = nullptr, vcs::Write how = vcs::Write::Sure);
// The slot's file cannot be written now: the same beside it, as .new, so that the game can be left.
bool slot_write_beside(const std::filesystem::path &folder, int slot, const SlotWorld &w);

}  // namespace mhfu
