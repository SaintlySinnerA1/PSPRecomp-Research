// Test-only bridge between the JS reference cases and real --auto output.
// Transfer raw bits, including untouched floating-point registers.
#include "psprecomp/runtime.hpp"
#include "program.hpp"

#include <array>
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
    const Word start = ctx.gpr[6] - 8u;
    std::array<Word, 8> memory{};
    {
        Capture setup;
        for (Word i = 0; i < memory.size(); ++i) {
            read(memory[i]);
            rt.memory().store32(start + i * 4, memory[i]);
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
    for (Word i = 0; i < memory.size(); ++i) print(rt.memory().load32(start + i * 4));
    std::cout << '\n';
}
} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Word index = 0;
    try {
        psprecomp::Runtime rt;
        psprecomp::register_overlay_diff(rt);
        std::cout << "diff1 " << program_id << '\n';
        while (std::cin >> index) execute(rt, index);
        if (!std::cin.eof()) throw std::runtime_error("Invalid case index");
    } catch (const std::exception &error) {
        std::cerr << "case " << index << ": " << error.what() << '\n';
        return 1;
    }
}
