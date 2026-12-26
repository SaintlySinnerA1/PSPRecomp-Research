#pragma once
// Files a player must not lose (saves, histories): the new one is written beside
// the old, forced to the disk, and only then takes its place. Whatever goes
// wrong, the file under its own name is the old one or the new one, whole.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace vcs {

// Sure: wait until the disk has it, and a second for a program that holds the
// file. Quick: neither, for what is written again and again while playing. The
// old copy is then renewed at most once a minute, with a file that is known to be
// on the disk: if the power goes, that one is left.
enum class Write { Sure, Quick };

// <file>.part, then <file>. With `keep_old` the file from before stays as
// <file>.old, unless it is empty or nothing but zeros. False: the file is as it
// was, and `why` says what happened.
bool write_file_safely(const std::filesystem::path &file, std::span<const std::uint8_t> data, bool keep_old, std::string *why = nullptr, Write how = Write::Sure);

// A file's bytes. Another program may hold it for a moment (a backup, a virus
// scanner): it is asked for a second. `there` is false only if there is none.
std::optional<std::string> read_file_patiently(const std::filesystem::path &file, bool &there);

std::filesystem::path old_copy_of(const std::filesystem::path &file);
// Empty, or nothing but zeros: what a cut of the power leaves of a file whose
// name was written and whose contents were not.
bool looks_lost(std::span<const std::uint8_t> data);

// Our own text files: a first line with the length and a sum of what follows, so
// that a file cut short is known for one. Text without that line (written
// before 2026-12-25) is taken as it is.
std::string with_seal(const std::string &text);
std::optional<std::string> without_seal(const std::string &sealed);

// A sealed file or, if that is lost or damaged, its old copy: `take` gets the text
// and says whether it can use it. What it cannot use is set aside as <file>.bak
// (.bak2 ...). Held: there is a file, but it cannot be read or set aside now
// (`take` may have got the old copy), so it must not be written over.
enum class Kept { Nothing, File, OldCopy, Unreadable, Held };
Kept read_kept(const std::filesystem::path &file, const std::function<bool(const std::string &)> &take);
bool write_kept(const std::filesystem::path &file, const std::string &text, std::string *why = nullptr, Write how = Write::Quick);

} // namespace vcs
