// Saves are never lost half way (host/platform/safe_file.cpp).
#include "safe_file.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>
#include <tuple>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {
int g_failed = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++g_failed;
}
std::span<const std::uint8_t> bytes(const std::string &s) { return {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()}; }
std::string text_of(const std::filesystem::path &p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
} // namespace

int main() {
    std::error_code ec;
    // A folder whose letters no single code page has.
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"psprecomp safe \x0141ukasz \x0416 \x72e9";
    std::filesystem::remove_all(root, ec);
    const std::filesystem::path file = root / "a" / "SAVE.BIN", old = vcs::old_copy_of(file);
    std::filesystem::path part = file;
    part += ".part";
    check(vcs::write_file_safely(file, bytes("one"), true), "the first");
    check(text_of(file) == "one" && !std::filesystem::exists(old) && !std::filesystem::exists(part), "it is there, and nothing else");
    check(vcs::write_file_safely(file, bytes("two, longer"), true) && text_of(file) == "two, longer" && text_of(old) == "one", "the one before is kept");
    check(vcs::write_file_safely(file, bytes("3"), true) && text_of(file) == "3" && text_of(old) == "two, longer", "a shorter one leaves nothing of the longer");
    { std::ofstream(file, std::ios::binary | std::ios::trunc) << std::string(100, '\0'); }
    check(vcs::write_file_safely(file, bytes("four"), true) && text_of(old) == "two, longer", "a lost file does not push out the good old one");
    const std::string big(3u << 20u, 'x');
    check(vcs::write_file_safely(file, bytes(big), false) && text_of(file) == big && text_of(old) == "two, longer", "a big one, the old copy left alone");
    bool there = false;
    check(vcs::read_file_patiently(file, there) == big && there, "read back");
    check(!vcs::read_file_patiently(root / "none", there) && !there, "none is none");
#if defined(_WIN32)
    // Another program holds the file and lets nobody at it.
    const HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    std::string why;
    check(!vcs::write_file_safely(file, bytes("five"), true, &why) && !why.empty(), "a held file cannot be replaced, and it says so");
    check(!vcs::read_file_patiently(file, there) && there, "a held file is there, but cannot be read");
    CloseHandle(held);
    check(text_of(file) == big && !std::filesystem::exists(part), "and it is as it was");
    // Another program reads it, or the old copy, for a moment: waited for.
    check(vcs::write_file_safely(file, bytes("seven"), true), "seven");
    for (const auto &[held_file, now, before] : {std::tuple{file, "eight", "seven"}, std::tuple{old, "nine", "eight"}}) {
        const HANDLE reader = CreateFileW(held_file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        check(reader != INVALID_HANDLE_VALUE, "the reader has it");
        std::thread lets_go([&] { Sleep(200); CloseHandle(reader); });
        check(vcs::write_file_safely(file, bytes(now), true) && text_of(file) == now && text_of(old) == before, "a reader for a moment, and the old copy is still the one before");
        lets_go.join();
    }
    // The new file cannot be written at all.
    std::filesystem::create_directory(part, ec);
    check(!vcs::write_file_safely(file, bytes("ten"), true) && text_of(file) == "nine", "no room for the new one: the old stays");
    std::filesystem::remove(part, ec);
#endif
    const std::string text = "mhfu-guild 1\ntime 5 6\nname 1 0 0 Runa\n", sealed = vcs::with_seal(text);
    check(vcs::without_seal(sealed) == text, "sealed and opened");
    check(vcs::without_seal(text) == text, "text from before the seal");
    for (std::size_t n = 12; n < sealed.size(); ++n) check(!vcs::without_seal(sealed.substr(0, n)), "cut short at any place");
    std::string changed = sealed;
    changed.back() = 'x';
    check(!vcs::without_seal(changed), "changed");
    check(vcs::without_seal(vcs::with_seal("")) == "", "empty text");

    // A history: damaged, lost, held.
    const std::filesystem::path guild = root / "guild.txt", bak = root / "guild.txt.bak";
    std::string got;
    const auto take = [&](const std::string &t) { return t.starts_with("mhfu") && (got = t, true); };
    const auto put = [](const std::filesystem::path &p, const std::string &t) { std::ofstream(p, std::ios::binary | std::ios::trunc) << t; };
    check(vcs::read_kept(guild, take) == vcs::Kept::Nothing, "no history yet");
    check(vcs::write_kept(guild, "mhfu 1") && vcs::write_kept(guild, "mhfu 2") && vcs::read_kept(guild, take) == vcs::Kept::File && got == "mhfu 2", "written and read");
#if defined(_WIN32)
    // Saves close together: the old copy stays the one that is known to be on the
    // disk, and is renewed once it is a minute old.
    const std::filesystem::path guild_old = vcs::old_copy_of(guild);
    check(vcs::write_kept(guild, "mhfu 2b") && vcs::without_seal(text_of(guild_old)) == "mhfu 1", "the old copy is not pushed out by quick saves");
    std::filesystem::last_write_time(guild_old, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(2), ec);
    check(vcs::write_kept(guild, "mhfu 2c") && vcs::without_seal(text_of(guild_old)) == "mhfu 2b", "it is renewed after a minute");
    put(guild_old, vcs::with_seal("mhfu 1"));
#endif
    put(guild, text_of(guild).substr(0, 20));
    check(vcs::read_kept(guild, take) == vcs::Kept::OldCopy && got == "mhfu 1" && std::filesystem::exists(bak) && !std::filesystem::exists(guild), "cut short: the old copy, the bad one set aside");
    check(vcs::write_kept(guild, "mhfu 3") && vcs::read_kept(guild, take) == vcs::Kept::File && got == "mhfu 3", "and on from there");
    put(guild, "other");
    put(vcs::old_copy_of(guild), "");
    check(vcs::read_kept(guild, take) == vcs::Kept::Unreadable && std::filesystem::exists(root / "guild.txt.bak2"), "neither can be used; the first .bak stays");
    put(guild, "mhfu plain");
    check(vcs::read_kept(guild, take) == vcs::Kept::File && got == "mhfu plain", "one from before the seal");
#if defined(_WIN32)
    const HANDLE kept = CreateFileW(guild.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    check(vcs::read_kept(guild, take) == vcs::Kept::Held, "held by another program");
    CloseHandle(kept);
#endif
    std::filesystem::remove_all(root, ec);
    if (g_failed == 0) std::printf("safe file: ok\n");
    return g_failed == 0 ? 0 : 1;
}
