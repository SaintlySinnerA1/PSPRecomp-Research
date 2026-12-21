#include "psprecomp/runtime.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>

namespace psprecomp {
void partial_product(Runtime &, AllegrexContext &);
void determinant(Runtime &, AllegrexContext &);
void full_product(Runtime &, AllegrexContext &);
void dot_product(Runtime &, AllegrexContext &);
} // namespace psprecomp

int main() try {
    using namespace psprecomp;
    Runtime runtime;
    AllegrexContext ctx{};
    constexpr float s[]{1, 2, 3, 7};
    constexpr float t[]{4, 5, 6, 8};
    auto run = [&](auto function, unsigned offset, unsigned sp = 0xE4u,
                   unsigned tp = 0xE4u, unsigned dp = 0u) {
        ctx.write_vfpu_vector(s, 12, 4);
        ctx.write_vfpu_vector(t, 4, 4);
        ctx.write_vfpu_vector(s, 8, 4); // sentinel in lanes the controls must preserve
        ctx.vfpu_ctrl[0] = sp;
        ctx.vfpu_ctrl[1] = tp;
        ctx.vfpu_ctrl[2] = dp;
        ctx.pc = 0x08804000u + offset;
        ctx.gpr[31] = 0x08805000u;
        function(runtime, ctx);
        if (runtime.stopped()) throw std::runtime_error(runtime.stop_reason());
        if (ctx.pc != ctx.gpr[31]) throw std::runtime_error("Product did not return");
        if (ctx.vfpu_ctrl[0] != 0xE4u || ctx.vfpu_ctrl[1] != 0xE4u || ctx.vfpu_ctrl[2] != 0u)
            throw std::runtime_error("Product left a pending prefix");
    };
    auto check = [&](unsigned reg, std::array<float, 4> expected, const char *message) {
        std::array<float, 4> result{};
        ctx.read_vfpu_vector(result.data(), reg, 4);
        if (result != expected) throw std::runtime_error(message);
    };

    run(partial_product, 0);
    check(12, {12, 12, 5, 7}, "VCRS.T in-place partial product");
    run(partial_product, 0, 0, 0, 0x201u); // saturate x, preserve y
    check(12, {1, 2, 5, 7}, "VCRS.T fixed swizzles and destination prefix");
    run(partial_product, 0, 0x100E4u, 0x400E4u);
    check(12, {-12, 12, -5, 7}, "VCRS.T negate modifiers");

    run(determinant, 12);
    check(4, {4, -3, 6, 8}, "VDET.P scalar destination overlapping T");
    run(determinant, 12, 0xE1u, 0u); // S.yx, forced T.yx
    check(4, {4, 6, 6, 8}, "VDET.P swizzle");
    run(determinant, 12, 0x200E4u);
    check(4, {4, 13, 6, 8}, "VDET.P double negation");
    run(determinant, 12, 0xE4u, 0xE4u, 0x100u);
    check(4, {4, 5, 6, 8}, "VDET.P scalar mask");
    run(determinant, 12, 0xE4u, 0xE4u, 3u);
    check(4, {4, -1, 6, 8}, "VDET.P scalar saturation");

    run(full_product, 24);
    check(8, {-3, 6, -3, 7}, "VCRSP.T control");
    run(dot_product, 36);
    check(8, {14, 2, 3, 7}, "VDOT.P control");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
