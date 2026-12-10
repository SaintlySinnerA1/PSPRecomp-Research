#include "guest_symbols.hpp"
#include "game_adapter.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <ostream>
#include <sstream>
#include <unordered_map>
#include <vector>

// The game's RE database folder (symbols.txt, out/functions.tsv), set by
// psprecomp_add_game(RE_DIR ...).
#ifndef PSPRECOMP_RE_SOURCE_DIR
#define PSPRECOMP_RE_SOURCE_DIR ""
#endif

namespace vcs {
namespace {

struct FunctionRange {
    std::uint32_t start{};
    std::uint32_t end{};
    std::string name;
};

struct Symbol {
    std::uint32_t address{};
    std::uint32_t size{};
    std::string kind;
    std::string name;
};

struct SymbolDatabase {
    bool loaded{};
    std::vector<FunctionRange> functions;            // sorted by start
    std::unordered_map<std::uint32_t, Symbol> exact;  // symbols.txt
    std::vector<Symbol> sized_data;                   // data with a size
    std::vector<Symbol> labels;                       // sorted by address
};

SymbolDatabase &database() {
    static SymbolDatabase db;
    return db;
}

std::string hex_offset(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%X", value);
    return buffer;
}

bool parse_hex(const std::string &text, std::uint32_t &out) {
    std::string digits = text;
    if (digits.rfind("0x", 0) == 0 || digits.rfind("0X", 0) == 0) digits.erase(0, 2);
    if (digits.empty() || digits.size() > 8) return false;
    char *end = nullptr;
    const unsigned long value = std::strtoul(digits.c_str(), &end, 16);
    if (end == nullptr || *end != '\0') return false;
    out = static_cast<std::uint32_t>(value);
    return true;
}

void load_functions(const std::filesystem::path &file, SymbolDatabase &db) {
    std::ifstream in(file);
    std::string line;
    bool header = true;
    while (std::getline(in, line)) {
        if (header) { header = false; continue; }
        std::istringstream fields(line);
        std::string start, end, count, name;
        if (!std::getline(fields, start, '\t') || !std::getline(fields, end, '\t') ||
            !std::getline(fields, count, '\t') || !std::getline(fields, name, '\t')) continue;
        FunctionRange range;
        if (!parse_hex(start, range.start) || !parse_hex(end, range.end)) continue;
        range.name = name;
        db.functions.push_back(std::move(range));
    }
    std::sort(db.functions.begin(), db.functions.end(),
              [](const FunctionRange &a, const FunctionRange &b) { return a.start < b.start; });
}

void load_symbols(const std::filesystem::path &file, SymbolDatabase &db) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        if (const auto semi = line.find(';'); semi != std::string::npos) line.resize(semi);
        std::istringstream fields(line);
        std::string address, kind, name, size;
        if (!(fields >> address >> kind >> name)) continue;
        fields >> size;
        Symbol symbol;
        if (!parse_hex(address, symbol.address)) continue;
        symbol.kind = kind;
        symbol.name = name;
        if (!size.empty()) symbol.size = static_cast<std::uint32_t>(std::strtoul(size.c_str(), nullptr, 0));
        if (kind == "data" && symbol.size > 0u) db.sized_data.push_back(symbol);
        if (kind == "label") db.labels.push_back(symbol);
        db.exact[symbol.address] = std::move(symbol);
    }
    std::sort(db.labels.begin(), db.labels.end(),
              [](const Symbol &a, const Symbol &b) { return a.address < b.address; });
}

void load_imports(const std::filesystem::path &file, SymbolDatabase &db) {
    // stub, library, nid, name, callers
    std::ifstream in(file);
    std::string line;
    bool header = true;
    while (std::getline(in, line)) {
        if (header) { header = false; continue; }
        std::istringstream fields(line);
        std::string stub, library, nid, name;
        if (!std::getline(fields, stub, '\t') || !std::getline(fields, library, '\t') ||
            !std::getline(fields, nid, '\t') || !std::getline(fields, name, '\t')) continue;
        FunctionRange range;
        if (!parse_hex(stub, range.start)) continue;
        range.end = range.start + 8u;
        range.name = name + " [" + library + "]";
        db.functions.push_back(std::move(range));
    }
}

} // namespace

void guest_symbols_load(const std::filesystem::path &executable_directory) {
    SymbolDatabase &db = database();
    std::vector<std::filesystem::path> candidates;
    if (const char *env = std::getenv("PSPRECOMP_SYMBOLS_DIR"); env != nullptr && *env != '\0') candidates.emplace_back(env);
    candidates.push_back(executable_directory / "re");
    if (*PSPRECOMP_RE_SOURCE_DIR != '\0') candidates.emplace_back(PSPRECOMP_RE_SOURCE_DIR);
    std::error_code ec;
    for (const auto &dir : candidates) {
        const auto symbols = dir / "symbols.txt";
        const auto functions = dir / "out" / "functions.tsv";
        if (!std::filesystem::exists(symbols, ec) && !std::filesystem::exists(functions, ec)) continue;
        load_symbols(symbols, db);
        load_imports(dir / "out" / "imports.tsv", db);
        load_functions(functions, db);
        db.loaded = !db.functions.empty() || !db.exact.empty();
        if (db.loaded) {
            std::fprintf(stderr, "[symbols] %zu functions, %zu names from %s\n", db.functions.size(), db.exact.size(),
                         dir.string().c_str());
            return;
        }
    }
}

bool guest_symbols_loaded() noexcept { return database().loaded; }

std::string guest_symbol(std::uint32_t address) {
    const SymbolDatabase &db = database();
    if (!db.loaded) return {};
    if (const auto it = db.exact.find(address); it != db.exact.end()) return it->second.name;
    const auto it = std::upper_bound(db.functions.begin(), db.functions.end(), address,
                                     [](std::uint32_t a, const FunctionRange &r) { return a < r.start; });
    if (it != db.functions.begin()) {
        const FunctionRange &range = *(it - 1);
        if (address < range.end) {
            std::string name = range.name;
            const auto label_end = std::upper_bound(db.labels.begin(), db.labels.end(), address,
                                                    [](std::uint32_t a, const Symbol &s) { return a < s.address; });
            if (address != range.start) name += "+" + hex_offset(address - range.start);
            if (label_end != db.labels.begin()) {
                const Symbol &label = *(label_end - 1);
                if (label.address > range.start) name += " (" + label.name + "+" + hex_offset(address - label.address) + ")";
            }
            return name;
        }
    }
    for (const Symbol &symbol : db.sized_data) {
        if (address > symbol.address && address < symbol.address + symbol.size) {
            return symbol.name + "+" + hex_offset(address - symbol.address);
        }
    }
    return {};
}

bool guest_function_at(std::uint32_t address, std::uint32_t &start, std::string &name) {
    const SymbolDatabase &db = database();
    const auto it = std::upper_bound(db.functions.begin(), db.functions.end(), address,
                                     [](std::uint32_t a, const FunctionRange &r) { return a < r.start; });
    if (it == db.functions.begin()) return false;
    const FunctionRange &range = *(it - 1);
    if (address >= range.end) return false;
    start = range.start;
    const auto named = db.exact.find(range.start);
    name = named != db.exact.end() ? named->second.name : range.name;
    return true;
}

bool guest_symbol_address(const std::string &name, std::uint32_t &address) {
    const SymbolDatabase &db = database();
    for (const auto &[at, symbol] : db.exact) {
        if (symbol.name == name) {
            address = at;
            return true;
        }
    }
    for (const FunctionRange &range : db.functions) {
        if (range.name == name) {
            address = range.start;
            return true;
        }
    }
    return false;
}

std::vector<std::string> guest_symbol_names_with_prefix(const std::string &prefix, std::size_t limit) {
    std::vector<std::string> names;
    for (const auto &[at, symbol] : database().exact) {
        if (symbol.name.compare(0, prefix.size(), prefix) == 0) names.push_back(symbol.name);
    }
    std::sort(names.begin(), names.end());
    if (names.size() > limit) names.resize(limit);
    return names;
}

std::string guest_symbolize_text(const std::string &text) {
    if (!database().loaded) return text;
    std::string out;
    out.reserve(text.size() + text.size() / 4u);
    const auto is_hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); };
    std::size_t i = 0;
    while (i < text.size()) {
        // 0x0[89]XXXXXX not preceded/followed by another hex digit
        if (i + 10u <= text.size() && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X') && text[i + 2] == '0' &&
            (text[i + 3] == '8' || text[i + 3] == '9') && (i == 0 || !is_hex(text[i - 1]))) {
            bool ok = true;
            for (std::size_t k = 4; k < 10; ++k) ok = ok && is_hex(text[i + k]);
            if (ok && (i + 10u == text.size() || !is_hex(text[i + 10u]))) {
                const std::string token = text.substr(i, 10u);
                std::uint32_t address{};
                parse_hex(token, address);
                out += token;
                if (const std::string name = guest_symbol(address); !name.empty()) out += "<" + name + ">";
                i += 10u;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

void guest_report_state(std::ostream &out, const psprecomp::Runtime &runtime) {
    static const char *const kNames[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2",
                                           "t3",   "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5",
                                           "s6",   "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
    const auto &cpu = runtime.cpu();
    const auto fmt = [](std::uint32_t v) {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "0x%08X", v);
        std::string s = buffer;
        if (const std::string name = guest_symbol(v); !name.empty()) s += " <" + name + ">";
        return s;
    };
    out << "[guest] pc=" << fmt(cpu.pc) << "\n";
    for (int r = 1; r < 32; ++r) {
        const std::uint32_t v = cpu.gpr[r];
        if (v == 0u) continue;
        out << "[guest]   " << kNames[r] << "=" << fmt(v) << "\n";
    }
    // Best-effort backtrace: words on the guest stack that point just after
    // a jal/jalr inside game code are return addresses.
    const std::uint32_t sp = cpu.gpr[29];
    const auto &memory = runtime.memory();
    int found = 0;
    out << "[guest] stack return addresses (sp=" << fmt(sp) << "):\n";
    for (std::uint32_t offset = 0; offset < 0x2000u && found < 24; offset += 4u) {
        const std::uint32_t slot = sp + offset;
        if (!memory.contains(slot, 4u)) break;
        const std::uint32_t value = memory.load32(slot);
        // A return address: inside the game's code, past a call (value - 8).
        static const host::AddressRange code = host::game().code_range();
        if (value < code.begin + 8u || value >= code.end || (value & 3u) != 0u) continue;
        const std::uint32_t call = memory.load32(value - 8u);
        const bool is_jal = (call >> 26) == 3u;
        const bool is_jalr = (call >> 26) == 0u && (call & 63u) == 9u;
        if (!is_jal && !is_jalr) continue;
        out << "[guest]   sp+" << hex_offset(offset) << "  " << fmt(value) << "\n";
        ++found;
    }
}

} // namespace vcs
