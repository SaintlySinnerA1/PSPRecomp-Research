// One Living World per save slot, the files (mods/living_world/mhfu_slot_file.hpp): which
// world goes with a character, and that writing one never loses another.
#include "../../../tests/host_check.hpp"
#include "mhfu_slot_file.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace mhfu;
namespace fs = std::filesystem;

namespace {
const std::string kAda = std::string("A\0d\0a\0", 6) + std::string(12, '\0'), kBo = std::string("B\0o\0", 4) + std::string(14, '\0');
const SlotAccept kAny = [](const std::string &g, const std::string &w) { return (g.empty() || g[0] == 'g') && (w.empty() || w[0] == 'w'); };
SlotWorld at(const std::string &name, std::uint32_t played, int sex = 0) { return {{name, sex, played}, "g" + std::to_string(played) + "\n", "w" + std::to_string(played) + "\nworld 3\n"}; }
std::string raw(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
void put(const fs::path &p, const std::string &text) { std::ofstream(p, std::ios::binary | std::ios::trunc) << text; }
fs::path with(fs::path p, const char *ending) { p += ending; return p; }
std::uint32_t played(const fs::path &p) {
    const auto text = vcs::without_seal(raw(p));
    const auto w = text ? slot_parse(*text) : std::nullopt;
    return w ? w->hunter.played : 0u;
}
bool save(const fs::path &folder, int slot, const SlotWorld &w, SlotTie &tie) { return slot_write(folder, slot, w, tie, nullptr, vcs::Write::Sure); }
}  // namespace

int main() {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / "psprecomp slot test";
    fs::remove_all(root, ec);
    int n = 0;
    const auto fresh = [&] { const fs::path f = root / std::to_string(++n); fs::create_directories(f, ec); return f; };

    // The text.
    for (const SlotWorld &w : {at(kAda, 77u, 1), SlotWorld{{"", 0, 0u}, "", ""}, SlotWorld{{kBo, 0, 4000000000u}, "", "w no line end"}}) {
        const std::string text = slot_text(w);
        const auto back = slot_parse(text);
        check(back && back->hunter.name == w.hunter.name && back->hunter.sex == w.hunter.sex && back->hunter.played == w.hunter.played && back->guild == w.guild && back->world == w.world, "written and read back");
        for (std::size_t cut = 0; cut < text.size(); ++cut) if (const auto part = slot_parse(text.substr(0, cut)); part && (part->guild != w.guild || part->world != w.world)) check(false, "a text cut short is taken for a whole one");
    }
    check(!slot_parse("mhfu-living-world-slot 2\nhunter 1 0 -\nguild 0\nworld 0\n") && !slot_parse("mhfu-guild 1\n") && !slot_parse(""), "another version, or another file, is refused");

    // Two saves, and the game going back to either.
    {
        const fs::path f = fresh(), file = slot_file(f, 0);
        SlotTie tie = slot_tie(slot_read(f, 0, {kAda, 0, 0u}, kAny));
        check(!tie.same && !tie.base, "nothing there: nothing read");
        check(save(f, 0, at(kAda, 1000u), tie) && tie.same && save(f, 0, at(kAda, 2000u), tie), "written twice");
        check(played(file) == 2000u && played(with(file, ".old")) == 1000u && !fs::exists(with(file, ".bak")), "the one before is kept, nothing is set aside");
        const auto got = [&](std::uint32_t p, const std::string &name = kAda, int sex = 0) { return slot_read(f, 0, {name, sex, p}, kAny); };
        check(got(1995u).from == SlotFrom::File && got(9000u).from == SlotFrom::File && got(1600u).from == SlotFrom::File, "the newest, whether the character is a little behind or far ahead");
        check(got(1003u).from == SlotFrom::OldCopy && got(1003u).world.guild == "g1000\n", "a character from before finds the world from before");
        check(got(5u).from == SlotFrom::File && got(1100u).from == SlotFrom::File, "nearness alone does not: the file is the slot's");
        check(got(2000u, kBo).from == SlotFrom::Nothing && got(2000u, kAda, 1).from == SlotFrom::Nothing, "never another hunter's");
        check(slot_read(f, 1, {kAda, 0, 2000u}, kAny).from == SlotFrom::Nothing, "nor another slot's");
        const SlotWorld late = at(kAda, 3000u);
        check(slot_read(f, 0, {kAda, 0, 2998u}, kAny, late).from == SlotFrom::Waiting && slot_read(f, 0, {kAda, 0, 1990u}, kAny, late).from == SlotFrom::File, "one that is not written yet counts too");

        // From the copy before: the newer one is set aside, and .old stays the save before, save after save.
        SlotRead back = got(1003u);
        tie = slot_tie(back);
        check(!tie.same && tie.base, "from the copy");
        check(save(f, 0, at(kAda, 1500u), tie), "saved on from there");
        check(played(file) == 1500u && played(with(file, ".old")) == 1000u && played(with(file, ".bak")) == 2000u, "the newer world is set aside, the one read is .old");
        check(save(f, 0, at(kAda, 1600u), tie) && save(f, 0, at(kAda, 1700u), tie) && played(with(file, ".old")) == 1600u && !fs::exists(with(file, ".bak2")), "and after that it is as ever");
        check(got(2001u).from == SlotFrom::Aside && got(2001u).world.hunter.played == 2000u, "a newer save put back finds the one set aside");

        // A main file that was lost.
        put(file, std::string(100, '\0'));
        check(got(1700u).from == SlotFrom::OldCopy, "a lost file: the copy");
        put(file, raw(with(file, ".old")).substr(0, 60));
        check(got(1700u).from == SlotFrom::OldCopy && fs::exists(file), "a file cut short: the copy, and nothing is moved by reading");
        put(file, vcs::with_seal(slot_text({{kAda, 0, 1700u}, "x of a later build", "w"})));
        check(got(1700u).from == SlotFrom::OldCopy, "one that this build cannot read");
        tie = slot_tie(got(1700u));
        check(save(f, 0, at(kAda, 1800u), tie) && raw(with(file, ".bak2")).find("later build") != std::string::npos, "is set aside, not written over");
    }

    // A new character over an old one, of the same name.
    {
        const fs::path f = fresh(), file = slot_file(f, 2);
        SlotTie old_one, new_one;
        check(save(f, 2, at(kAda, 5000u), old_one) && save(f, 2, at(kAda, 6000u), old_one), "the old one");
        check(save(f, 2, at(kAda, 60u), new_one) && save(f, 2, at(kAda, 120u), new_one) && save(f, 2, at(kAda, 180u), new_one), "the new one");
        check(played(file) == 180u && played(with(file, ".old")) == 120u && played(with(file, ".bak")) == 6000u && played(with(file, ".bak2")) == 5000u, "the old one's worlds are set aside");
        check(slot_read(f, 2, {kAda, 0, 4000u}, kAny).from == SlotFrom::File, "it stays the new one's, however long that plays with the mod off");
        check(slot_read(f, 2, {kAda, 0, 6001u}, kAny).world.hunter.played == 6000u && slot_read(f, 2, {kAda, 0, 170u}, kAny).world.hunter.played == 180u, "each finds its own");
        check(!fs::exists(slot_file(f, 0)) && !fs::exists(slot_file(f, 1)), "no other slot is touched");
    }

    {
        const fs::path f = fresh(), file = slot_file(f, 0);
        SlotTie old_one, new_one;
        check(save(f, 0, at(kAda, 430u), old_one) && save(f, 0, at(kAda, 504u), old_one) && save(f, 0, at(kAda, 0u), new_one), "a new one, saved once");
        check(slot_read(f, 0, {kAda, 0, 300u}, kAny).from == SlotFrom::File && !fs::exists(with(file, ".old")), "its second save did not reach us: still not the old one's");
        put(file, std::string(20, '\0'));
        check(slot_read(f, 0, {kAda, 0, 0u}, kAny).from == SlotFrom::Aside, "only when nothing of its own is left");
    }

    // What all characters shared until now.
    {
        const fs::path f = fresh(), file = slot_file(f, 1);
        put(f / "guild.txt", vcs::with_seal("g shared"));
        put(f / "world.txt", std::string(50, '\0'));
        put(f / "world.txt.old", "w before");
        SlotRead read = slot_read(f, 1, {kBo, 1, 700u}, kAny);
        check(read.from == SlotFrom::Shared && read.world.guild == "g shared" && !read.guild_old && read.world.world == "w before" && read.world_old, "both are taken over, one from its copy");
        SlotTie tie = slot_tie(read);
        check(save(f, 1, at(kBo, 900u, 1), tie), "written");
        const auto base = slot_parse(*vcs::without_seal(raw(with(file, ".old"))));
        check(played(file) == 900u && base && base->hunter.played == 700u && base->guild == "g shared", "the world as it was taken over is the one before");
        check(raw(f / "guild.txt") == vcs::with_seal("g shared") && raw(f / "world.txt") == std::string(50, '\0') && raw(f / "world.txt.old") == "w before" && !fs::exists(f / "guild.txt.bak") && !fs::exists(f / "world.txt.bak"), "the shared files stay as they are");
        check(slot_read(f, 0, {kAda, 0, 10u}, kAny).from == SlotFrom::Shared, "the next character gets its copy too");
        check(slot_read(f, 1, {kAda, 0, 10u}, kAny).from == SlotFrom::Nothing, "but not in a slot that has had a world");
        const fs::path g = fresh();
        put(g / "world.txt", "w only");
        read = slot_read(g, 0, {kAda, 0, 10u}, kAny);
        check(read.from == SlotFrom::Shared && read.world.guild.empty() && read.world.world == "w only", "only one of the two");
    }

#if defined(_WIN32)
    // Another program has the file.
    {
        const fs::path f = fresh(), file = slot_file(f, 0);
        SlotTie tie;
        check(save(f, 0, at(kAda, 100u), tie), "one");
        HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        SlotTie other;   // a new character's: the file is to be set aside first
        for (int i = 0; i < 3; ++i) check(!slot_write(f, 0, at(kAda, 5u), other, nullptr, vcs::Write::Quick) && !other.same, "cannot be set aside now");
        check(!fs::exists(with(file, ".bak")) && played(file) == 100u, "no copies pile up");
        const auto began = std::chrono::steady_clock::now();
        check(!slot_write(f, 0, at(kAda, 200u), tie, nullptr, vcs::Write::Quick), "nor written");
        check(std::chrono::steady_clock::now() - began < std::chrono::milliseconds(300), "a quick try does not hold up the game");
        // The game is left before it goes: the world was written beside.
        check(slot_write_beside(f, 0, at(kAda, 200u)) && slot_read(f, 0, {kAda, 0, 200u}, kAny).world.hunter.played == 200u, "written beside it");
        check(slot_read(f, 0, {kAda, 0, 100u}, kAny).from == SlotFrom::File, "which is not taken for the one before");
        CloseHandle(held);
        {
            SlotRead back = slot_read(f, 0, {kAda, 0, 200u}, kAny);
            SlotTie next = slot_tie(back);
            check(back.from == SlotFrom::Waiting && save(f, 0, at(kAda, 250u), next) && played(file) == 250u && played(with(file, ".old")) == 200u && played(with(file, ".bak")) == 100u && !fs::exists(with(file, ".new")), "and goes on from there");
            fs::remove(with(file, ".bak"), ec);
            fs::remove(with(file, ".old"), ec);
            SlotTie again;
            check(save(f, 0, at(kAda, 100u), again), "as it was");
            fs::remove(with(file, ".bak"), ec);
        }
        check(slot_write(f, 0, at(kAda, 5u), other, nullptr, vcs::Write::Quick) && played(file) == 5u && played(with(file, ".bak")) == 100u, "later it goes");
        held = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const SlotRead read = slot_read(f, 0, {kAda, 0, 5u}, kAny);
        check(read.held && read.from == SlotFrom::Aside, "held at the reading: it says so");
        CloseHandle(held);
    }
#endif
    fs::remove_all(root, ec);
    std::printf("slot files: all passed\n");
}
