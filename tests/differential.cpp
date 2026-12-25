// Test-only bridge between the JS reference cases and real --auto output.
// Transfer raw bits, including untouched floating-point registers.
#include "psprecomp/runtime.hpp"
#include "program.hpp"
#ifdef DIFF_OVERLAYS
#include "overlay_fixture.hpp"
#endif

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <string>
#include <bit>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace psprecomp {
void register_overlay_diff(Runtime &);
}

namespace {
using Word = std::uint32_t;

struct Capture {
    std::ostringstream log;
    std::streambuf *previous = std::cerr.rdbuf(log.rdbuf());
    ~Capture() { std::cerr.rdbuf(previous); }
};

template<class T> void read(T &field) {
    Word bits;
    if (!(std::cin >> bits)) throw std::runtime_error("Incomplete input state");
    field = std::bit_cast<T>(bits);
}

template<class T> void print(T field) {
    std::cout << ' ' << std::bit_cast<Word>(field);
}

void execute(psprecomp::Runtime &rt, Word index) {
    psprecomp::AllegrexContext ctx{};
    read(ctx.pc);
    read(ctx.hi);
    read(ctx.lo);
    read(ctx.fcr31);
    for (auto &r : ctx.gpr) read(r);
    for (auto &r : ctx.fpr) read(r);
    for (auto &r : ctx.vfpu) read(r);
    for (auto &r : ctx.vfpu_ctrl) read(r);
#ifdef DIFF_GAME
    Word address;
    read(address);
    if (address != 0x08810000u && address != 0x04001000u)
        throw std::runtime_error("Unexpected scratch address");
    bool listed = false;
#ifdef DIFF_OVERLAYS
    Word owner;
    read(owner);
    for (std::size_t i = 0; i < std::size(entries); ++i)
        if (entries[i] == ctx.pc && owners[i] == owner) listed = true;
    if (!listed) throw std::runtime_error("Unknown overlay entry");
    {
        Capture registration;
        select_overlay(rt, owner, ctx.pc);
    }
#else
    listed = std::find(std::begin(entries), std::end(entries), ctx.pc) != std::end(entries);
#endif
    if (!listed || !rt.has_function(ctx.pc)) throw std::runtime_error("Unknown game function");
    constexpr auto memory_words = std::size(memory_offsets);
    auto location = [address](Word i) { return address + memory_offsets[i]; };
#else
    constexpr unsigned memory_words = 8;
    auto location = [address = ctx.gpr[6]](Word i) { return address - 8u + i * 4; };
#endif
    std::array<Word, memory_words> memory{};
    {
        Capture setup;
        for (Word i = 0; i < memory.size(); ++i) {
            read(memory[i]);
            rt.memory().store32(location(i), memory[i]);
        }
    }
    std::cout << "case " << index << '\n';
    {
        Capture trace;
        rt.run_nested(ctx, exit_pc, 16);
        if (rt.stopped()) throw std::runtime_error(rt.stop_reason());
        std::cout << trace.log.str();
    }
    std::cout << "state";
    print(ctx.pc);
    print(ctx.hi);
    print(ctx.lo);
    print(ctx.fcr31);
    for (auto r : ctx.gpr) print(r);
    for (auto r : ctx.fpr) print(r);
    for (auto r : ctx.vfpu) print(r);
    for (auto r : ctx.vfpu_ctrl) print(r);
    for (Word i = 0; i < memory.size(); ++i) print(rt.memory().load32(location(i)));
    std::cout << '\n';
}
} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Word index = 0;
    try {
        psprecomp::Runtime rt;
#ifdef DIFF_GAME
        std::string requested;
        if (!(std::cin >> requested) || requested != program_id) {
            // Let the driver finish writing its batch. Closing the pipe early
            // can mask the diagnostic with a spawnSync EOF error on Windows.
            std::cin.ignore(std::numeric_limits<std::streamsize>::max());
            std::cerr << "Different game or fixture. Rebuild the runner.\n";
            return 1;
        }
#endif
#if defined(DIFF_OVERLAYS)
        // Each case selects its own image in this runtime.
#elif defined(DIFF_CORPUS)
        psprecomp::register_generated_functions(rt);
#else
        psprecomp::register_overlay_diff(rt);
#endif
        std::cout << "diff1 " << program_id << '\n';
        while (std::cin >> index) execute(rt, index);
        if (!std::cin.eof()) throw std::runtime_error("Invalid case index");
    } catch (const std::exception &error) {
        std::cin.clear();
        std::cin.ignore(std::numeric_limits<std::streamsize>::max());
        std::cerr << "case " << index << ": " << error.what() << '\n';
        return 1;
    }
}
