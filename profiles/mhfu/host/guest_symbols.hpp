#pragma once
// Names for guest (PSP) addresses in host diagnostics, read from the
// reverse-engineering database: re/symbols.txt (hand-maintained names) and
// re/out/functions.tsv (every function's range, from `node re/build_db.js`).
//
// Search order for the re/ directory: PSPRECOMP_SYMBOLS_DIR, <exe dir>/re,
// then the profile source tree this exe was built from. Missing files just
// mean addresses print without names.

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace psprecomp {
class Runtime;
}

namespace vcs {

void guest_symbols_load(const std::filesystem::path &executable_directory);
bool guest_symbols_loaded() noexcept;

// "FontTask_Update+0xBC", "g_player", or "" when nothing is known.
std::string guest_symbol(std::uint32_t address);

// Start address and name of the function containing `address` (from
// functions.tsv / imports). Returns false when the address is in no function.
bool guest_function_at(std::uint32_t address, std::uint32_t &start, std::string &name);

// Address of a named symbol (symbols.txt first, then functions.tsv names such
// as sub_08812345). False when the name is unknown.
bool guest_symbol_address(const std::string &name, std::uint32_t &address);

// symbols.txt names starting with prefix, sorted, at most limit of them.
std::vector<std::string> guest_symbol_names_with_prefix(const std::string &prefix, std::size_t limit);

// Copy of text with every 0x08xxxxxx/0x09xxxxxx address followed by <name>.
std::string guest_symbolize_text(const std::string &text);

// Registers, nearby return addresses on the guest stack (a best-effort
// backtrace) -- all with names. For fatal-error reports.
void guest_report_state(std::ostream &out, const psprecomp::Runtime &runtime);

} // namespace vcs
