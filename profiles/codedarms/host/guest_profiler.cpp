#include "guest_profiler.hpp"

#include "guest_symbols.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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

constexpr std::uint32_t kTextStart = 0x08804000u;
constexpr std::uint32_t kTextEnd = 0x08A30740u;  // end of .text; stubs follow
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
std::uintptr_t g_module_base = 0u;
std::unordered_map<std::uint32_t, std::uint64_t> g_host_rva_counts;
#endif
double g_report_seconds = 10.0;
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
        if (g_guest_thread != nullptr && SuspendThread(g_guest_thread) != static_cast<DWORD>(-1)) {
            CONTEXT context{};
            context.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(g_guest_thread, &context)) {
                const std::uintptr_t rip = static_cast<std::uintptr_t>(context.Rip);
                if (rip >= g_module_base && rip - g_module_base < 0x80000000u)
                    ++g_host_rva_counts[static_cast<std::uint32_t>(rip - g_module_base)];
                else
                    ++g_host_rva_counts[0xFFFFFFFFu];  // outside the exe (system/driver DLLs)
            }
            ResumeThread(g_guest_thread);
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
                    if (value < kTextStart + 8u || value >= kTextEnd || (value & 3u) != 0u) continue;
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
    g_runtime = &runtime;
#ifdef _WIN32
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_guest_thread,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    g_module_base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
#endif
    psprecomp::set_runtime_pre_dispatch_hook(&pre_dispatch);
    psprecomp::set_runtime_pre_chained_call_hook(&pre_chained);
    psprecomp::set_runtime_post_chained_call_hook(&post_chained);
    g_running.store(true);
    g_thread = std::thread(sampler_main);
    std::cerr << "[guest-profile] sampling every 1 ms, report every " << g_report_seconds << " s"
              << (guest_symbols_loaded() ? "" : " (no symbols loaded: addresses only)") << "\n";
}

void guest_profiler_shutdown() {
    if (!g_running.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

} // namespace vcs
