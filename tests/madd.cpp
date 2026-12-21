#include "psprecomp/runtime.hpp"
#include <cstdint>
#include <cstdio>

namespace psprecomp {
void madd_read(Runtime &, AllegrexContext &);
void madd_pair(Runtime &, AllegrexContext &);
} // namespace psprecomp

int main() {
    using namespace psprecomp;
    struct Vector {
        std::uint32_t a, b;
        std::uint64_t initial, once, twice;
    };
    constexpr Vector vectors[] = {
#include "madd_vectors.inc"
    };
    Runtime rt;
    for (const auto &v : vectors) {
        for (bool pair : {false, true}) {
            AllegrexContext ctx{};
            ctx.pc = pair ? 0x08804014u : 0x08804000u;
            ctx.gpr[31] = 0x08805000u;
            ctx.gpr[4] = v.a;
            ctx.gpr[5] = v.b;
            const auto hi = static_cast<std::uint32_t>(v.initial >> 32);
            const auto lo = static_cast<std::uint32_t>(v.initial);
            if (pair) {
                ctx.gpr[6] = hi;
                ctx.gpr[7] = lo;
                madd_pair(rt, ctx); // The second MADD executes in the return delay slot.
            } else {
                ctx.hi = hi;
                ctx.lo = lo;
                madd_read(rt, ctx);
            }
            const auto actual = (std::uint64_t{ctx.hi} << 32) | ctx.lo;
            const auto expected = pair ? v.twice : v.once;
            if (rt.stopped() || ctx.pc != 0x08805000u || actual != expected ||
                ctx.gpr[4] != v.a || ctx.gpr[5] != v.b ||
                (!pair && (ctx.gpr[2] != ctx.hi || ctx.gpr[3] != ctx.lo))) {
                std::fprintf(stderr, "MADD x%d (%08x, %08x) initial %08x:%08x got %08x:%08x %s\n",
                             pair ? 2 : 1, v.a, v.b, hi, lo, ctx.hi, ctx.lo, rt.stop_reason().c_str());
                return 1;
            }
        }
    }
}
