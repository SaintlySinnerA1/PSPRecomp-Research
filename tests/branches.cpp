// Execute real --auto output. The expected register file and write count
// come from the cases here, independently of the decoder and generator.
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace psprecomp {
void register_overlay_branches(Runtime &);
}

namespace {
using namespace psprecomp;
using Word = std::uint32_t;
constexpr Word base = 0x08804000u;
constexpr Word fall = 0x08806000u, taken = 0x08807000u;
constexpr Word value = 0xDECAFBADu, guard = 0x12345678u;

enum class Slot { Store, Annul, LoadCondition, LoadTarget, LinkRa, LinkS2, Countdown };
struct Case {
    const char *name;
    Word offset, condition, exit;
    Slot slot;
};

constexpr Case cases[] = {
    {"beq taken",       0x00, 0, taken, Slot::Store},
    {"beq fallthrough", 0x00, 1, fall,  Slot::Store},
    {"beql taken",      0x20, 0, taken, Slot::Store},
    {"beql annulled",   0x20, 1, fall,  Slot::Annul},
    {"beq load nonzero", 0x40, 0, taken, Slot::LoadCondition},
    {"beq load zero",   0x40, 1, fall,  Slot::LoadCondition},
    {"jr load target",  0x60, 0, fall,  Slot::LoadTarget},
    {"jal local",       0x70, 0, fall,  Slot::LinkRa},
    {"jal cross-unit",  0x80, 0, fall,  Slot::LinkRa},
    {"jalr via s2",     0x90, 0, fall,  Slot::LinkS2},
    {"bgtz countdown",  0xc0, 3, fall,  Slot::Countdown},
    {"bne cross-unit",  0xe0, 1, taken, Slot::Store},
    {"bne fallthrough", 0xe0, 0, fall,  Slot::Store},
};

// Restrict the write trace to guest execution, excluding fixture setup.
struct Capture {
    std::ostringstream log;
    std::streambuf *previous = std::cerr.rdbuf(log.rdbuf());
    ~Capture() { std::cerr.rdbuf(previous); }
};

bool execute(Runtime &rt, const Case &c, Word address, bool watched) {
    AllegrexContext ctx{};
    ctx.pc = base + c.offset;
    ctx.gpr[4] = c.condition;
    ctx.gpr[5] = value;
    ctx.gpr[6] = address;
    ctx.gpr[8] = base + 0x118;
    ctx.gpr[16] = fall;
    ctx.gpr[17] = taken;
    ctx.gpr[18] = 0x08808000u;
    ctx.gpr[31] = 0x08809000u;
    auto expected = ctx.gpr;
    expected[2] = c.exit == taken ? 2u : 1u;
    Word initial = 0xA5A5A5A5u;
    Word stored = 0;
    unsigned writes = 0;
    switch (c.slot) {
    case Slot::Store:
        stored = value;
        writes = 1;
        break;
    case Slot::Countdown:
        expected[4] = 0;
        writes = 3;
        break;
    case Slot::Annul: break;
    case Slot::LoadCondition:
        // Either direction of this load reverses the original branch condition.
        initial = expected[4] = c.condition ^ 1u;
        break;
    case Slot::LoadTarget:
        initial = expected[16] = taken;
        expected[2] = 0; // This JR's slot is a load instead of a marker.
        break;
    case Slot::LinkRa:
    case Slot::LinkS2:
        writes = 1;
        stored = ctx.pc + 8;
        expected[c.slot == Slot::LinkRa ? 31 : 18] = stored;
        expected[9] = stored; // The callee reads the link saved by the slot.
        expected[3] = 1; // The callee returns exactly once.
        break;
    }

    auto &memory = rt.memory();
    {
        Capture setup;
        memory.store32(address - 4, guard);
        memory.store32(address, initial);
        memory.store32(address + 4, guard);
    }
    std::string trace;
    {
        Capture capture;
        rt.run_nested(ctx, c.exit, 8);
        trace = capture.log.str();
    }
    const Word actual = memory.load32(address);
    const Word wanted = writes ? stored : initial;
    unsigned count = 0;
    for (std::size_t i = 0; (i = trace.find("[watch-write]", i)) != std::string::npos; ++i) ++count;
    if (rt.stopped() || ctx.pc != c.exit || ctx.gpr != expected || actual != wanted ||
        memory.load32(address - 4) != guard || memory.load32(address + 4) != guard ||
        (watched && count != writes)) {
        std::cerr << "pc=" << std::hex << ctx.pc << " expected=" << c.exit
                  << " data=" << actual << " expected=" << wanted << std::dec << " writes=" << count << " expected=" << writes << '\n';
        for (std::size_t i = 0; i < expected.size(); ++i)
            if (ctx.gpr[i] != expected[i])
                std::cerr << "r" << std::dec << i << "=" << std::hex << ctx.gpr[i]
                          << " expected=" << expected[i] << '\n';
        std::cerr << trace << rt.stop_reason() << '\n';
        return false;
    }
    return true;
}
} // namespace

int main(int argc, char **argv) {
    const bool watched = argc == 2 && std::string_view(argv[1]) == "--watched";
    if (argc != 1 && !watched) return 2;
    psprecomp::Runtime rt;
    psprecomp::register_overlay_branches(rt);
    for (Word address : {0x08810000u, 0x04001000u}) {
        for (const auto &c : cases) {
            try {
                if (execute(rt, c, address, watched)) continue;
            } catch (const std::exception &error) {
                std::cerr << error.what() << '\n';
            }
            std::cerr << c.name << " at " << std::hex << address << '\n';
            return 1;
        }
    }
}
