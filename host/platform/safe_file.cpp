#include "safe_file.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vcs {
namespace {

constexpr const char *kSeal = "whole-file ";

std::filesystem::path beside(const std::filesystem::path &file, const char *ending) {
    std::filesystem::path out = file;   // not through string(): letters outside the code page are lost there
    out += ending;
    return out;
}
bool failed(std::string *why, const char *what, unsigned long code) {
    if (why != nullptr) *why = std::string(what) + " (error " + std::to_string(code) + ")";
    return false;
}
std::uint32_t sum_of(std::string_view text) {   // FNV-1a
    std::uint32_t h = 2166136261u;
    for (const char c : text) h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
    return h;
}

} // namespace

std::filesystem::path old_copy_of(const std::filesystem::path &file) { return beside(file, ".old"); }
bool looks_lost(std::span<const std::uint8_t> data) {
    return std::all_of(data.begin(), data.end(), [](std::uint8_t b) { return b == 0u; });
}

#if defined(_WIN32)
namespace {
constexpr int kTries = 20;   // 50 ms apart
// Another program (a virus scanner, a cloud folder) has the file for a moment:
// again and again, as long as `tries` lasts. 0, or Windows' error.
template <typename Step> DWORD while_held(int tries, Step step) {
    for (;;) {
        if (step()) return 0;
        const DWORD error = GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION) return error != 0 ? error : 1;
        if (--tries <= 0) return error;
        Sleep(50);
    }
}
constexpr auto kOldFor = std::chrono::seconds(60);
bool on_the_disk(const std::filesystem::path &file, int tries) {
    HANDLE h = INVALID_HANDLE_VALUE;
    if (while_held(tries, [&] { return (h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) != INVALID_HANDLE_VALUE; }) != 0) return false;
    const bool ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    return ok;
}
// Whether the old copy is to be renewed now: always for a sure write; else not
// while it is less than a minute old.
bool old_is_due(const std::filesystem::path &old, Write how) {
    if (how == Write::Sure) return true;
    std::error_code ec;
    const auto written = std::filesystem::last_write_time(old, ec);
    if (ec) return true;
    const auto age = std::filesystem::file_time_type::clock::now() - written;
    return age > kOldFor || age < -kOldFor;   // (the clock was set back)
}
} // namespace

bool write_file_safely(const std::filesystem::path &file, std::span<const std::uint8_t> data, bool keep_old, std::string *why, Write how) {
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) return failed(why, "no folder", static_cast<unsigned long>(ec.value()));
    const std::filesystem::path part = beside(file, ".part"), old = old_copy_of(file);
    const HANDLE out = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return failed(why, "cannot make the new file", GetLastError());
    bool ok = true;
    DWORD error = 0;
    for (std::size_t at = 0; ok && at < data.size();) {
        const DWORD want = static_cast<DWORD>(std::min<std::size_t>(data.size() - at, 1u << 20u));
        DWORD wrote = 0;
        ok = WriteFile(out, data.data() + at, want, &wrote, nullptr) != 0 && wrote == want;
        if (!ok) error = GetLastError();
        at += wrote;
    }
    if (ok && how == Write::Sure && FlushFileBuffers(out) == 0) ok = false, error = GetLastError();
    if (CloseHandle(out) == 0 && ok) ok = false, error = GetLastError();
    if (!ok) {
        DeleteFileW(part.c_str());
        return failed(why, "cannot write the new file", error);
    }
    const int tries = how == Write::Sure ? kTries : 1;
    if (keep_old && std::filesystem::exists(file, ec) && old_is_due(old, how) && on_the_disk(file, tries)) {
        std::ifstream in(file, std::ios::binary);
        const std::string was{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        in.close();
        if (!looks_lost({reinterpret_cast<const std::uint8_t *>(was.data()), was.size()})) {
            // A second name for the same bytes, which are on the disk; a copy where
            // the drive knows no such thing. Under a name of its own first, so
            // there is an old copy at every moment.
            const std::filesystem::path fresh = beside(file, ".old.part");
            DeleteFileW(fresh.c_str());
            if (CreateHardLinkW(fresh.c_str(), file.c_str(), nullptr) != 0 || (CopyFileW(file.c_str(), fresh.c_str(), FALSE) != 0 && on_the_disk(fresh, 1)))
                if (while_held(tries, [&] { return MoveFileExW(fresh.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING) != 0; }) != 0) DeleteFileW(fresh.c_str());
        }
    }
    error = while_held(tries, [&] { return MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | (how == Write::Sure ? MOVEFILE_WRITE_THROUGH : 0u)) != 0; });
    if (error == 0) return true;
    DeleteFileW(part.c_str());
    return failed(why, "cannot replace the file", error);
}

std::optional<std::string> read_file_patiently(const std::filesystem::path &file, bool &there) {
    there = true;
    for (int i = 0; i < kTries; ++i) {
        const HANDLE in = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (in != INVALID_HANDLE_VALUE) {
            std::string out;
            char block[65536];
            DWORD got = 0;
            bool ok = true;
            while ((ok = ReadFile(in, block, sizeof block, &got, nullptr) != 0) && got != 0) out.append(block, got);
            CloseHandle(in);
            if (ok) return out;
        } else if (const DWORD error = GetLastError(); error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            there = false;
            return std::nullopt;
        }
        Sleep(50);
    }
    return std::nullopt;
}
#else
bool write_file_safely(const std::filesystem::path &file, std::span<const std::uint8_t> data, bool keep_old, std::string *why, Write) {
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    const std::filesystem::path part = beside(file, ".part");
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) {
            std::filesystem::remove(part, ec);
            return failed(why, "cannot write the new file", 0);
        }
    }
    if (keep_old && std::filesystem::exists(file, ec)) {
        bool there = false;
        const std::string was = read_file_patiently(file, there).value_or(std::string());
        if (!looks_lost({reinterpret_cast<const std::uint8_t *>(was.data()), was.size()})) std::filesystem::copy_file(file, old_copy_of(file), std::filesystem::copy_options::overwrite_existing, ec);
    }
    std::filesystem::rename(part, file, ec);
    return ec ? failed(why, "cannot replace the file", static_cast<unsigned long>(ec.value())) : true;
}
std::optional<std::string> read_file_patiently(const std::filesystem::path &file, bool &there) {
    std::error_code ec;
    there = std::filesystem::exists(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
#endif

std::string with_seal(const std::string &text) {
    char line[64];
    std::snprintf(line, sizeof line, "%s%zu %08x\n", kSeal, text.size(), sum_of(text));
    return line + text;
}
std::optional<std::string> without_seal(const std::string &sealed) {
    if (!sealed.starts_with(kSeal)) return sealed;
    const std::size_t end = sealed.find('\n');
    if (end == std::string::npos) return std::nullopt;
    std::string text = sealed.substr(end + 1u);
    if (with_seal(text) != sealed) return std::nullopt;
    return text;
}

Kept read_kept(const std::filesystem::path &file, const std::function<bool(const std::string &)> &take) {
    const auto from = [&](const std::filesystem::path &path, bool &there) {
        const std::optional<std::string> bytes = read_file_patiently(path, there);
        const std::optional<std::string> text = bytes ? without_seal(*bytes) : std::nullopt;
        return std::pair{bytes.has_value(), text && take(*text)};
    };
    bool there = false, old_there = false;
    const auto [read, taken] = from(file, there);
    if (taken) return Kept::File;
    bool aside = !there;
    if (there && read) {
        for (int i = 1; i < 100 && !aside; ++i) {
            const std::filesystem::path bak = beside(file, i == 1 ? ".bak" : (".bak" + std::to_string(i)).c_str());
            std::error_code ec;
            if (std::filesystem::exists(bak, ec)) continue;
            std::filesystem::rename(file, bak, ec);
            if (ec) break;
            aside = true;
        }
    }
    const bool old = from(old_copy_of(file), old_there).second;
    if (!aside) return Kept::Held;
    return old ? Kept::OldCopy : there ? Kept::Unreadable : Kept::Nothing;
}
bool write_kept(const std::filesystem::path &file, const std::string &text, std::string *why, Write how) {
    const std::string sealed = with_seal(text);
    return write_file_safely(file, {reinterpret_cast<const std::uint8_t *>(sealed.data()), sealed.size()}, true, why, how);
}

} // namespace vcs
