#include "guest_profiler.hpp"
#include "game_adapter.hpp"

#include "guest_symbols.hpp"
#include "psp_host_shared.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <timeapi.h>
#endif

namespace vcs {
namespace {

// The game's code, from its adapter (stubs follow .text).
constexpr std::uint32_t kStubEnd = 0x08A30D88u;
constexpr std::size_t kMaxDepth = 256u;

// Shadow stack of guest call targets, written by the main (guest) thread in
// the runtime hooks and read racily by the sampler thread.
std::array<std::atomic<std::uint32_t>, kMaxDepth> g_stack{};
std::atomic<std::uint32_t> g_depth{0u};      // number of chained frames above the root
std::atomic<std::uint32_t> g_root_pc{0u};    // pc the outer dispatcher entered
std::atomic<const psprecomp::AllegrexContext *> g_ctx{nullptr};
psprecomp::Runtime *g_runtime = nullptr;

std::atomic<bool> g_running{false};
std::thread g_thread;
#ifdef _WIN32
// The guest runs on the thread that installed the profiler; its native
// instruction pointer is sampled too (host time: GE translation, HLE...).
HANDLE g_guest_thread = nullptr;
std::atomic<HANDLE> g_ge_thread{nullptr};
bool g_sample_ge = false;
std::uintptr_t g_module_base = 0u;
std::uintptr_t g_module_size = 0u;
std::unordered_map<std::uint32_t, std::uint64_t> g_host_rva_counts;
// Samples outside the exe (system and driver DLLs): by module, and by the
// exe code that called into them (the first return address into the exe
// found on a copy of the stack). Written to <file>.outside.txt.
std::unordered_map<std::string, std::uint64_t> g_outside_module_counts;
std::unordered_map<std::uint32_t, std::uint64_t> g_outside_caller_counts;
// Every host sample with the first two exe return addresses above it (the
// caller and its caller, approximately: found by scanning a copy of the
// stack), so folded or shared code can be told apart by who called it.
// Written to <file>.stacks.txt as "rip caller1 caller2 count" (hex RVAs;
// ffffffff = outside the exe or not found).
struct StackKey {
    std::uint32_t rip, caller1, caller2;
    bool operator==(const StackKey &) const = default;
};
struct StackKeyHash {
    std::size_t operator()(const StackKey &k) const noexcept {
        return (static_cast<std::size_t>(k.rip) * 0x9E3779B97F4A7C15ull) ^ (static_cast<std::size_t>(k.caller1) << 21) ^ k.caller2;
    }
};
std::unordered_map<StackKey, std::uint64_t, StackKeyHash> g_stack_counts;

// The first stack slot that holds an address in the exe just after a call
// instruction (E8 rel32, or FF /2 in its 2-7 byte forms).
std::uint32_t first_exe_return(const std::uint64_t *slots, std::size_t count, std::size_t *found_at = nullptr) {
    for (std::size_t i = 0; i < count; ++i) {
        const std::uintptr_t value = static_cast<std::uintptr_t>(slots[i]);
        if (value < g_module_base + 0x1000u || value >= g_module_base + g_module_size) continue;
        const auto *code = reinterpret_cast<const std::uint8_t *>(value);
        bool after_call = code[-5] == 0xE8u;
        for (int length = 2; !after_call && length <= 7; ++length)
            after_call = code[-length] == 0xFFu && ((code[-length + 1] >> 3) & 7u) == 2u;
        if (after_call) {
            if (found_at != nullptr) *found_at = i;
            return static_cast<std::uint32_t>(value - g_module_base);
        }
    }
    return 0xFFFFFFFFu;
}
#endif
double g_report_seconds = 10.0;
// PSPRECOMP_GUEST_PROFILE_VBLANKS=period:first[:count[:from]]: sample only
// while the displayed vblank index modulo period is first..first+count-1
// (and the index is at least from), to look at work that runs only on some
// vblanks (a spike every 20 vblanks hides in a whole-run profile; the host
// tables add up from boot). 1:0:1:7000 samples everything from vblank 7000.
// Read while the game thread is suspended.
std::uint64_t g_vblank_period = 0u, g_vblank_first = 0u, g_vblank_count = 1u, g_vblank_from = 0u;
std::string g_report_file;

void pre_dispatch(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx, std::uint32_t pc, std::int32_t) {
    g_ctx.store(&ctx, std::memory_order_relaxed);
    g_depth.store(0u, std::memory_order_relaxed);
    g_root_pc.store(pc, std::memory_order_relaxed);
}

void pre_chained(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx, std::uint32_t target, std::uint32_t depth) {
    g_ctx.store(&ctx, std::memory_order_relaxed);
    if (depth < kMaxDepth) g_stack[depth].store(target, std::memory_order_relaxed);
    g_depth.store(depth + 1u, std::memory_order_relaxed);
}

void post_chained(psprecomp::Runtime &, psprecomp::AllegrexContext &, std::uint32_t, std::uint32_t depth) {
    g_depth.store(depth, std::memory_order_relaxed);
}

struct Counts {
    std::uint64_t self{};
    std::uint64_t total{};
};

void report(std::unordered_map<std::uint32_t, Counts> &counts, std::uint64_t samples, double seconds,
            std::uint64_t outside, double game_fps) {
    struct Row {
        std::uint32_t start;
        Counts counts;
        std::string name;
    };
    std::vector<Row> rows;
    rows.reserve(counts.size());
    for (const auto &[start, c] : counts) {
        std::uint32_t s = start;
        std::string name;
        if (!guest_function_at(start, s, name)) {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "0x%08X", start);
            name = buffer;
        }
        rows.push_back({start, c, name});
    }
    std::ostringstream out;
    const auto pct = [&](std::uint64_t n) { return samples ? 100.0 * static_cast<double>(n) / static_cast<double>(samples) : 0.0; };
    char line[512];
    std::snprintf(line, sizeof(line),
                  "[guest-profile] %.1f s, %llu samples; game frames/s %.1f; outside guest dispatch %.1f%%\n", seconds,
                  static_cast<unsigned long long>(samples), game_fps, pct(outside));
    out << line;
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.counts.self > b.counts.self; });
    out << "[guest-profile] by self time:\n";
    for (std::size_t i = 0; i < rows.size() && i < 40u; ++i) {
        std::snprintf(line, sizeof(line), "[guest-profile]   %5.1f%% self %5.1f%% total  0x%08X %s\n",
                      pct(rows[i].counts.self), pct(rows[i].counts.total), rows[i].start, rows[i].name.c_str());
        out << line;
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.counts.total > b.counts.total; });
    out << "[guest-profile] by total (incl. callees, approx):\n";
    for (std::size_t i = 0; i < rows.size() && i < 40u; ++i) {
        std::snprintf(line, sizeof(line), "[guest-profile]   %5.1f%% total %5.1f%% self  0x%08X %s\n",
                      pct(rows[i].counts.total), pct(rows[i].counts.self), rows[i].start, rows[i].name.c_str());
        out << line;
    }
    std::cerr << out.str();
    if (!g_report_file.empty()) {
        std::ofstream file(g_report_file, std::ios::app);
        file << out.str();
    }
}

std::uint32_t function_start(std::uint32_t pc) {
    std::uint32_t start = pc;
    std::string name;
    return guest_function_at(pc, start, name) ? start : pc;
}

void sampler_main() {
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    std::unordered_map<std::uint32_t, Counts> counts;
    std::unordered_map<std::uint32_t, std::uint32_t> start_cache;  // pc -> function start
    const auto start_of = [&](std::uint32_t pc) {
        auto it = start_cache.find(pc);
        if (it != start_cache.end()) return it->second;
        const std::uint32_t s = function_start(pc);
        start_cache.emplace(pc, s);
        return s;
    };
    std::uint64_t samples = 0u, outside = 0u;
    // Main_IncFrameCounter bumps a u16 at 0x09BB4384 once per game frame.
    const auto frame_counter = [] { return static_cast<std::uint32_t>(g_runtime->memory().load16(0x09BB4384u)); };
    std::uint32_t frames_at_start = frame_counter();
    auto window_start = std::chrono::steady_clock::now();
    std::unordered_set<std::uint32_t> seen;
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::microseconds(1000));
        ++samples;
#ifdef _WIN32
        const HANDLE target = g_sample_ge ? g_ge_thread.load() : g_guest_thread;
        if (target != nullptr && SuspendThread(target) != static_cast<DWORD>(-1)) {
            if (g_vblank_period != 0u &&
                (vcs::host_display_vblank_index() < g_vblank_from ||
                 (vcs::host_display_vblank_index() + g_vblank_period - g_vblank_first) % g_vblank_period >= g_vblank_count)) {
                ResumeThread(target);
                --samples;
                continue;
            }
            CONTEXT context{};
            context.ContextFlags = CONTEXT_CONTROL;
            std::uintptr_t outside_rip = 0u;
            static std::array<std::uint64_t, 8192> stack_copy{};  // 64 KB: driver and DXGI waits sit deep below the exe frame
            std::size_t stack_slots = 0u;
            std::uint32_t sample_rva = 0xFFFFFFFFu;
            if (GetThreadContext(target, &context)) {
                const std::uintptr_t rip = static_cast<std::uintptr_t>(context.Rip);
                // No map updates (heap allocations) until the thread runs
                // again: a suspended thread holding the heap lock would
                // deadlock the sampler and, through it, the game.
                if (rip >= g_module_base && rip - g_module_base < 0x80000000u)
                    sample_rva = static_cast<std::uint32_t>(rip - g_module_base);
                else
                    outside_rip = rip;  // outside the exe (system/driver DLLs)
                {
                    // Copy only (no lookups that could take a lock the
                    // suspended thread holds); read after it resumes.
                    MEMORY_BASIC_INFORMATION region{};
                    const std::uintptr_t rsp = static_cast<std::uintptr_t>(context.Rsp) & ~std::uintptr_t{7};
                    if (VirtualQuery(reinterpret_cast<const void *>(rsp), &region, sizeof(region)) != 0u &&
                        region.State == MEM_COMMIT) {
                        const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
                        stack_slots = std::min<std::size_t>(stack_copy.size(), (end - rsp) / 8u);
                        std::memcpy(stack_copy.data(), reinterpret_cast<const void *>(rsp), stack_slots * 8u);
                    }
                }
            }
            ResumeThread(target);
            if (sample_rva != 0xFFFFFFFFu || outside_rip != 0u) ++g_host_rva_counts[sample_rva];
            if (stack_slots != 0u) {
                std::size_t at = 0u;
                const std::uint32_t caller1 = first_exe_return(stack_copy.data(), stack_slots, &at);
                const std::uint32_t caller2 = caller1 == 0xFFFFFFFFu ? 0xFFFFFFFFu
                    : first_exe_return(stack_copy.data() + at + 1u, stack_slots - at - 1u);
                ++g_stack_counts[StackKey{sample_rva, caller1, caller2}];
            }
            if (outside_rip != 0u) {
                HMODULE module = nullptr;
                char path[MAX_PATH] = "?";
                if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       reinterpret_cast<LPCSTR>(outside_rip), &module))
                    GetModuleFileNameA(module, path, MAX_PATH);
                const char *slash = std::max(std::strrchr(path, '\\'), std::strrchr(path, '/'));
                ++g_outside_module_counts[slash != nullptr ? slash + 1 : path];
                ++g_outside_caller_counts[first_exe_return(stack_copy.data(), stack_slots)];
            }
        }
#endif
        const std::uint32_t depth = std::min<std::uint32_t>(g_depth.load(std::memory_order_relaxed), kMaxDepth);
        const std::uint32_t root = g_root_pc.load(std::memory_order_relaxed);
        std::uint32_t top = depth > 0u ? g_stack[depth - 1u].load(std::memory_order_relaxed) : root;
        if (top == 0u) { ++outside; continue; }
        const std::uint32_t self = start_of(top);
        seen.clear();
        seen.insert(self);
        counts[self].self++;
        counts[self].total++;
        const auto add_total = [&](std::uint32_t pc) {
            const std::uint32_t s = start_of(pc);
            if (seen.insert(s).second) counts[s].total++;
        };
        for (std::uint32_t i = 0; i + 1u < depth; ++i) add_total(g_stack[i].load(std::memory_order_relaxed));
        if (depth > 0u) add_total(root);
        // Callers below the native frames (lost when an import call unwound to
        // the dispatcher): return addresses on the guest stack.
        const psprecomp::AllegrexContext *ctx = g_ctx.load(std::memory_order_relaxed);
        if (ctx != nullptr && g_runtime != nullptr) {
            const std::uint32_t sp = ctx->gpr[29];
            const auto &memory = g_runtime->memory();
            const std::uint8_t *base = memory.raw_pointer(sp, 0x800u);
            if (base != nullptr) {
                for (std::uint32_t off = 0; off < 0x800u; off += 4u) {
                    std::uint32_t value;
                    std::memcpy(&value, base + off, 4u);
                    if (value < host::game().code_range().begin + 8u || value >= host::game().code_range().end || (value & 3u) != 0u) continue;
                    const std::uint8_t *call = memory.raw_pointer(value - 8u, 4u);
                    if (call == nullptr) continue;
                    std::uint32_t word;
                    std::memcpy(&word, call, 4u);
                    const bool jal = (word >> 26) == 3u;
                    const bool jalr = (word >> 26) == 0u && (word & 63u) == 9u;
                    if (jal || jalr) add_total(value - 8u);
                }
            }
        }
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - window_start).count();
        if (seconds >= g_report_seconds) {
            const std::uint32_t frames_now = frame_counter();
            report(counts, samples, seconds, outside,
                   static_cast<double>((frames_now - frames_at_start) & 0xFFFFu) / seconds);
            frames_at_start = frames_now;
#ifdef _WIN32
            // Raw host samples: "rva count" lines, symbolized offline by
            // re/host_profile.js (llvm-nm on the exe).
            if (!g_report_file.empty() && !g_host_rva_counts.empty()) {
                std::ofstream host(g_report_file + ".host.txt", std::ios::trunc);
                for (const auto &[rva, count] : g_host_rva_counts) host << std::hex << rva << ' ' << std::dec << count << '\n';
            }
            if (!g_report_file.empty() && !g_outside_module_counts.empty()) {
                // "module <name> <count>" and "caller <rva> <count>" lines
                // (tools/host_lines.js reads them).
                std::ofstream outside(g_report_file + ".outside.txt", std::ios::trunc);
                for (const auto &[name, count] : g_outside_module_counts) outside << "module " << name << ' ' << count << '\n';
                for (const auto &[rva, count] : g_outside_caller_counts) outside << "caller " << std::hex << rva << ' ' << std::dec << count << '\n';
            }
            if (!g_report_file.empty() && !g_stack_counts.empty()) {
                std::ofstream stacks(g_report_file + ".stacks.txt", std::ios::trunc);
                for (const auto &[key, count] : g_stack_counts)
                    stacks << std::hex << key.rip << ' ' << key.caller1 << ' ' << key.caller2 << ' ' << std::dec << count << '\n';
            }
#endif
            counts.clear();
            samples = outside = 0u;
            window_start = now;
        }
    }
#ifdef _WIN32
    timeEndPeriod(1);
#endif
}

} // namespace

void guest_profiler_install(psprecomp::Runtime &runtime) {
    const char *env = std::getenv("PSPRECOMP_GUEST_PROFILE");
    if (env == nullptr || *env == '\0') return;
    g_report_seconds = std::max(1.0, std::atof(env));
    if (const char *file = std::getenv("PSPRECOMP_GUEST_PROFILE_FILE"); file != nullptr) g_report_file = file;
    if (const char *which = std::getenv("PSPRECOMP_GUEST_PROFILE_THREAD"); which != nullptr && std::strcmp(which, "ge") == 0)
        g_sample_ge = true;
    if (const char *v = std::getenv("PSPRECOMP_GUEST_PROFILE_VBLANKS"); v != nullptr && *v != '\0') {
        unsigned long long period = 0, first = 0, count = 1, from = 0;
        if (std::sscanf(v, "%llu:%llu:%llu:%llu", &period, &first, &count, &from) >= 2 && period != 0u && count != 0u) {
            g_vblank_period = period;
            g_vblank_first = first % period;
            g_vblank_count = count;
            g_vblank_from = from;
            std::cerr << "[guest-profile] only vblanks " << g_vblank_first << ".." << (g_vblank_first + count - 1u)
                      << " of every " << period << ", from " << from << "\n";
        }
    }
    g_runtime = &runtime;
#ifdef _WIN32
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_guest_thread,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    g_module_base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    {
        const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(g_module_base);
        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(g_module_base + static_cast<std::uintptr_t>(dos->e_lfanew));
        g_module_size = nt->OptionalHeader.SizeOfImage;
    }
#endif
    psprecomp::set_runtime_pre_dispatch_hook(&pre_dispatch);
    psprecomp::set_runtime_pre_chained_call_hook(&pre_chained);
    psprecomp::set_runtime_post_chained_call_hook(&post_chained);
    g_running.store(true);
    g_thread = std::thread(sampler_main);
    std::cerr << "[guest-profile] sampling every 1 ms, report every " << g_report_seconds << " s"
              << (guest_symbols_loaded() ? "" : " (no symbols loaded: addresses only)") << "\n";
}

void guest_profiler_register_ge_thread() {
#ifdef _WIN32
    HANDLE handle = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &handle,
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
        if (HANDLE old = g_ge_thread.exchange(handle); old != nullptr) CloseHandle(old);
    }
#endif
}

void guest_profiler_shutdown() {
    if (!g_running.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

} // namespace vcs
