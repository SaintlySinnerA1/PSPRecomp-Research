// Machine-readable companion to compatibility_audit.js. Only metadata and
// aggregate decoder results go to stdout. No generated code or game bytes.
#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/program_analysis.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
using namespace psprecomp;
using Range = std::pair<std::uint32_t, std::uint32_t>;

std::uint32_t address(std::string_view s) {
    if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2);
    std::uint32_t value{};
    const auto result = std::from_chars(s.data(), s.data() + s.size(), value, 16);
    if (result.ec != std::errc{} || result.ptr != s.data() + s.size())
        throw Error("Expected a hexadecimal code address");
    return value;
}

Range extent(std::uint32_t start, std::uint32_t size) {
    if (size > UINT32_MAX - start) throw Error("Address range wraps");
    return {start, start + size};
}

std::string gap_name(const DecodedInstruction &d) {
    return d.mnemonic + "/op" + std::to_string(d.word >> 26u);
}

bool printable(std::uint32_t word) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const auto byte = (word >> shift) & 0xffu;
        if (byte < 0x20 || byte > 0x7e) return false;
    }
    return true;
}

// A missing direct caller is weak evidence: the function could be a callback.
// Keep each candidate probeable, and let any called owner veto the text hint.
std::unordered_set<std::uint32_t> likely_text(const Elf32Image &elf, const GuestMemory &mem,
                                               const std::vector<ExecutableRange> &ranges) {
    AnalysisOptions options;
    options.code_ranges = ranges;
    const auto program = analyze_program(elf, mem, kDefaultPspUserLoadBase, 131072u, &options);
    std::unordered_set<std::uint32_t> called{elf.runtime_entry()};
    for (const auto &function : program.functions)
        called.insert(function.direct_calls.begin(), function.direct_calls.end());
    // The analyzer also seeds JAL targets even if it never follows the caller.
    for (const auto &[entry, source] : program.seeds)
        if (source == "direct_jal_target") called.insert(entry);

    std::unordered_set<std::uint32_t> text, keep;
    for (const auto &function : program.functions) {
        auto &dest = function.truncated || called.contains(function.entry) ? keep : text;
        for (const auto pc : function.labels) {
            const auto word = mem.load32(pc);
            if (printable(word)) dest.insert(pc);
            // Function labels omit delay slots, including ones with another owner.
            if (decode_allegrex(word).has_delay_slot() &&
                is_executable_address(program.executable_ranges, pc + 4u) &&
                printable(mem.load32(pc + 4u))) dest.insert(pc + 4u);
        }
    }
    for (const auto pc : keep) text.erase(pc);
    return text;
}

void scan(const Elf32Image &elf, std::vector<Range> ranges, bool sites, bool segments) {
    GuestMemory mem;
    const auto reloc = elf.load_and_relocate(mem);
    if (reloc.invalid || reloc.unsupported) throw Error("Incomplete ELF relocations");
    const auto module = elf.find_module_info(mem);
    std::cout << "module\t" << (module ? 1 : 0) << '\n';
    if (module) {
        if (module->stub_end < module->stub_top) throw Error("Invalid import bounds");
        for (const auto &imp : elf.scan_imports(mem, *module)) {
            if (imp.library.empty() || imp.library.find_first_of("\r\n\t") != std::string::npos)
                throw Error("Invalid import library name");
            std::cout << "import\t" << imp.library << '\t' << hex32(imp.nid) << '\n';
        }
    }

    std::vector<Range> loaded, executable;
    for (std::size_t i = 0; i < elf.segments().size(); ++i) {
        const auto &s = elf.segments()[i];
        if (s.type != 1u || !s.file_size) continue; // PT_LOAD, exclude BSS
        loaded.push_back(extent(elf.segment_runtime_address(i), s.file_size));
        if (s.flags & 1u) executable.push_back(loaded.back());
    }
    std::string_view source = "explicit";
    if (segments) {
        if (!ranges.empty()) throw Error("Choose segments or explicit ranges");
        source = "segments";
        ranges = executable;
    } else if (ranges.empty()) {
        source = "sections";
        for (const auto &s : elf.sections()) {
            // Only allocated, executable PROGBITS. Import wrappers are HLE.
            if (s.type == 1u && (s.flags & 6u) == 6u && s.size && s.name != ".sceStub.text")
                ranges.push_back(extent(elf.section_runtime_address(s), s.size));
        }
        if (ranges.empty()) {
            source = "segments";
            ranges = executable;
        }
    }
    if (ranges.empty()) throw Error("No executable ranges");
    std::sort(ranges.begin(), ranges.end());
    struct Gap {
        std::size_t count{}, text{};
        std::uint32_t first{}, first_review{};
    };
    std::vector<ExecutableRange> code_ranges;
    std::optional<std::unordered_set<std::uint32_t>> text;
    std::map<std::string, Gap> gaps;
    std::size_t words = 0, syscalls = 0;
    std::uint32_t previous = 0;
    for (auto [lo, hi] : ranges) {
        if (lo >= hi || ((lo | hi) & 3u) || lo < previous ||
            !std::any_of(loaded.begin(), loaded.end(), [=](auto p) {
                return lo >= p.first && hi <= p.second;
            })) throw Error("Empty, misaligned, overlapping or unmapped code range at " + hex32(lo));
        previous = hi;
        // Leave ranges empty in segment mode to match the generator's default seed discovery.
        if (source != "segments") code_ranges.push_back({lo, hi});
    }
    for (auto [lo, hi] : ranges) {
        for (auto pc = lo; pc < hi; pc += 4u) {
            const auto d = decode_allegrex(mem.load32(pc));
            ++words;
            if (d.kind == OpcodeKind::Syscall) ++syscalls;
            if (d.kind != OpcodeKind::Unsupported && d.kind != OpcodeKind::Vfpu) continue;
            // Avoid building the control-flow graph on scans without printable gaps.
            if (!text && printable(d.word)) text = likely_text(elf, mem, code_ranges);
            const bool likely = text && text->contains(pc);
            const auto name = gap_name(d);
            if (sites) {
                // Report only the opcode selector, never the complete game word.
                const auto op = d.word >> 26u;
                const auto sub = op == 0 ? d.word & 63u : (d.word >> 16u) & 1023u;
                std::cout << "site\t" << hex32(pc) << '\t' << name << '\t' << op
                          << '\t' << sub << '\t' << likely << '\n';
            }
            auto &gap = gaps[name];
            if (gap.count == 0) gap.first = pc;
            if (!likely && gap.count == gap.text) gap.first_review = pc;
            if (likely) ++gap.text;
            ++gap.count;
        }
    }
    std::cout << "scan\t" << source << '\t' << words << '\t' << syscalls << '\n';
    for (const auto &[name, gap] : gaps)
        std::cout << "gap\t" << name << '\t' << gap.count << '\t' << hex32(gap.first)
                  << '\t' << gap.text << '\t' << hex32(gap.first_review) << '\n';
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc < 2) throw psprecomp::Error("Usage: psp_audit_image <ELF/PRX> [--sites] [--segments | lo:hi ...]");
        std::vector<Range> ranges;
        const bool sites = argc >= 3 && std::string_view(argv[2]) == "--sites";
        int start = sites ? 3 : 2;
        const bool segments = start < argc && std::string_view(argv[start]) == "--segments";
        if (segments) ++start;
        for (int i = start; i < argc; ++i) {
            std::string_view s(argv[i]);
            const auto colon = s.find(':');
            if (colon == s.npos) throw psprecomp::Error("Expected lo:hi");
            ranges.emplace_back(address(s.substr(0, colon)), address(s.substr(colon + 1)));
        }
        scan(psprecomp::Elf32Image::from_file(argv[1]), ranges, sites, segments);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
