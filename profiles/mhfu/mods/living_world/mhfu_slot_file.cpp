// The files of one Living World per save slot. See mhfu_slot_file.hpp.

#include "mhfu_slot_file.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

namespace mhfu {
namespace {

constexpr const char *kMagic = "mhfu-living-world-slot";
constexpr int kVersion = 1;
constexpr int kAside = 100;   // .bak, .bak2 ... .bak99
constexpr std::uint32_t kSameTime = 5u;   // seconds: a world is of the time of a save

std::filesystem::path beside(std::filesystem::path file) { return file += ".new"; }
std::filesystem::path aside(const std::filesystem::path &file, int n) {
    std::filesystem::path out = file;
    out += n == 1 ? std::string(".bak") : ".bak" + std::to_string(n);
    return out;
}
std::string hex(const std::string &bytes) {
    std::string out;
    char two[3];
    for (const char c : bytes) {
        std::snprintf(two, sizeof two, "%02x", static_cast<unsigned char>(c));
        out += two;
    }
    return out.empty() ? "-" : out;
}
std::optional<std::string> unhex(const std::string &text) {
    if (text == "-") return std::string();
    if (text.size() % 2u != 0u || text.find_first_not_of("0123456789abcdef") != std::string::npos) return std::nullopt;
    std::string out;
    for (std::size_t i = 0; i < text.size(); i += 2u) out += static_cast<char>(std::strtoul(text.substr(i, 2u).c_str(), nullptr, 16));
    return out;
}
// It gets the next free .bak. True: it is not there (any more).
bool set_aside(const std::filesystem::path &file, const std::filesystem::path &main, vcs::Write how, std::string &named, std::error_code &ec) {
    if (!std::filesystem::exists(file, ec)) { ec.clear(); return true; }
    int n = 1;
    while (n < kAside - 1 && std::filesystem::exists(aside(main, n), ec)) ++n;
    for (int tries = how == vcs::Write::Sure ? 20 : 1;;) {   // another program may have it for a moment
        std::filesystem::rename(file, aside(main, n), ec);
        if (!ec) break;
        if (--tries <= 0) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (named.empty()) named = aside(main, n).filename().string();
    return true;
}
// A file's text without its seal. `there`: there is one, whatever is in it. `held`: and it could not be opened.
std::optional<std::string> text_of(const std::filesystem::path &file, bool &there, bool *held = nullptr) {
    const std::optional<std::string> bytes = vcs::read_file_patiently(file, there);
    if (held != nullptr) *held = there && !bytes;
    if (!bytes || bytes->empty()) return std::nullopt;
    return vcs::without_seal(*bytes);
}

}  // namespace

std::string slot_text(const SlotWorld &w) {
    std::ostringstream out;
    out << kMagic << ' ' << kVersion << '\n'
        << "hunter " << w.hunter.played << ' ' << w.hunter.sex << ' ' << hex(w.hunter.name) << '\n'
        << "guild " << w.guild.size() << '\n' << w.guild
        << "world " << w.world.size() << '\n' << w.world;
    return out.str();
}

std::optional<SlotWorld> slot_parse(const std::string &text) {
    std::size_t at = 0;
    const auto line = [&]() -> std::istringstream {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::istringstream in(text.substr(at, end - at));
        at = std::min(end + 1u, text.size());
        return in;
    };
    std::string tag, name;
    int version = 0;
    SlotWorld w;
    if (auto in = line(); !(in >> tag >> version) || tag != kMagic || version != kVersion) return std::nullopt;
    if (auto in = line(); !(in >> tag >> w.hunter.played >> w.hunter.sex >> name) || tag != "hunter") return std::nullopt;
    const std::optional<std::string> bytes = unhex(name);
    if (!bytes) return std::nullopt;
    w.hunter.name = *bytes;
    for (const auto &[want, part] : {std::pair{"guild", &w.guild}, std::pair{"world", &w.world}}) {
        std::size_t size = 0;
        if (auto in = line(); !(in >> tag >> size) || tag != want || size > text.size() - at) return std::nullopt;
        *part = text.substr(at, size);
        at += size;
    }
    return w;
}

std::filesystem::path slot_file(const std::filesystem::path &folder, int slot) { return folder / ("slot" + std::to_string(slot + 1) + ".txt"); }

SlotRead slot_read(const std::filesystem::path &folder, int slot, const SlotHunter &hunter, const SlotAccept &accept, const std::optional<SlotWorld> &waiting) {
    SlotRead best;
    std::uint32_t off = 0u, best_rank = 0u;
    bool any = false;   // the slot has had a world of its own
    const auto offer = [&](const std::optional<SlotWorld> &w, SlotFrom from) {
        if (!w || w->hunter.name != hunter.name || w->hunter.sex != hunter.sex || !accept(w->guild, w->world)) return;
        const std::uint32_t by = w->hunter.played > hunter.played ? w->hunter.played - hunter.played : hunter.played - w->hunter.played;
        // Of the time of the save, the nearest; else by what it is: the file, one not written yet, the copy before, the nearest set aside.
        const std::uint32_t rank = by <= kSameTime ? 0u : from == SlotFrom::File ? 1u : from == SlotFrom::Waiting ? 2u : from == SlotFrom::OldCopy ? 3u : 4u;
        if (best.from != SlotFrom::Nothing && (rank > best_rank || (rank == best_rank && by >= off))) return;
        best.from = from;
        best.world = *w;
        off = by;
        best_rank = rank;
    };
    const auto look = [&](const std::filesystem::path &file, SlotFrom from, bool *held = nullptr) {
        bool there = false;
        const std::optional<std::string> text = text_of(file, there, held);
        any = any || there;
        if (text) offer(slot_parse(*text), from);
        return there;
    };
    const std::filesystem::path file = slot_file(folder, slot);
    bool held = false;
    look(file, SlotFrom::File, &held);
    if (waiting) any = true;
    offer(waiting, SlotFrom::Waiting);
    look(beside(file), SlotFrom::Waiting);
    look(vcs::old_copy_of(file), SlotFrom::OldCopy);
    for (int n = 1; n < kAside; ++n) {
        std::error_code ec;
        if (std::filesystem::exists(aside(file, n), ec)) look(aside(file, n), SlotFrom::Aside);
    }
    best.held = held;
    if (any) return best;
    // As it was until 2026-12-26: one world for all three. Read only, so the other characters and an older
    // build still find it.
    const auto shared = [&](const char *name, bool guild, std::string &part, bool &old) {
        for (const bool copy : {false, true}) {
            bool there = false;
            const std::filesystem::path from = copy ? vcs::old_copy_of(folder / name) : folder / name;
            const std::optional<std::string> text = text_of(from, there);
            if (!text || !(guild ? accept(*text, std::string()) : accept(std::string(), *text))) continue;
            part = *text;
            old = copy;
            best.from = SlotFrom::Shared;
            return;
        }
    };
    shared("guild.txt", true, best.world.guild, best.guild_old);
    shared("world.txt", false, best.world.world, best.world_old);
    if (best.from == SlotFrom::Shared) best.world.hunter = hunter;
    return best;
}

SlotTie slot_tie(const SlotRead &read) {
    SlotTie tie;
    tie.same = read.from == SlotFrom::File;
    if (!tie.same && read.from != SlotFrom::Nothing) tie.base = read.world;
    return tie;
}

bool slot_write(const std::filesystem::path &folder, int slot, const SlotWorld &w, SlotTie &tie, std::string *why, vcs::Write how) {
    const std::filesystem::path file = slot_file(folder, slot);
    tie.aside.clear();
    if (!tie.same) {
        // Whatever is there and is not this one: a hunter's of before, of the same name perhaps.
        const auto other = [&](const std::filesystem::path &there) {
            bool any = false;
            const std::optional<std::string> text = text_of(there, any);
            return !tie.base || !text || *text != slot_text(*tie.base);
        };
        for (const std::filesystem::path &there : {file, vcs::old_copy_of(file), beside(file)}) {
            std::error_code ec;
            if (!std::filesystem::exists(there, ec) || !other(there)) continue;
            if (!set_aside(there, file, how, tie.aside, ec)) {
                if (why != nullptr) *why = "the world there cannot be set aside (" + ec.message() + ")";
                return false;
            }
        }
        if (tie.base) {
            if (!vcs::write_kept(file, slot_text(*tie.base), why, how)) return false;
            tie.base.reset();
        }
        tie.same = true;
    }
    if (!vcs::write_kept(file, slot_text(w), why, how)) return false;
    std::error_code ec;
    if (how == vcs::Write::Sure) std::filesystem::remove(beside(file), ec);   // a quick one may not be on the disk yet
    return true;
}

bool slot_write_beside(const std::filesystem::path &folder, int slot, const SlotWorld &w) {
    const std::string text = vcs::with_seal(slot_text(w));
    return vcs::write_file_safely(beside(slot_file(folder, slot)), {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()}, false, nullptr, vcs::Write::Sure);
}

}  // namespace mhfu
