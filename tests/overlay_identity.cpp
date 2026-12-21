// Test the real --prefix registries without any game data. The matcher
// belongs to this fixture: each profile decides how to recognise its images.
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace psprecomp {
void register_overlay_alpha(Runtime &);
void register_overlay_beta(Runtime &);
}

namespace {
using namespace psprecomp;
constexpr std::uint32_t base = 0x09000000u;
constexpr auto common = base + 0x40u, only_a = base + 0x50u, only_b = base + 0x60u;
using Image = std::array<std::uint8_t, 0x70>;
constexpr auto end = base + static_cast<std::uint32_t>(Image{}.size());

void check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

Image read_image(GuestMemory &memory, const char *path) {
    const auto reloc = Elf32Image::from_file(path).load_and_relocate(memory);
    check(!reloc.invalid && !reloc.unsupported, "Invalid test image");
    Image image{};
    memory.copy_out(base, image);
    return image;
}

void check_entry(Runtime &rt, std::uint32_t pc, std::uint32_t expected) {
    AllegrexContext ctx{};
    ctx.gpr[31] = end;
    if (!expected) {
        check(!rt.has_function(pc), "Unexpected overlay registration");
        check(!rt.invoke_isolated_aot(pc, ctx), "Stale isolated target");
        ctx.pc = pc;
        check(!rt.invoke_chained_call(ctx), "Stale chained target");
        return;
    }
    check(rt.invoke_isolated_aot(pc, ctx) && ctx.gpr[2] == expected && ctx.pc == end,
          "Wrong isolated target");
    ctx.pc = pc;
    ctx.gpr[2] = 0;
    if (!rt.invoke_chained_call(ctx) || ctx.gpr[2] != expected || ctx.pc != end) {
        std::fprintf(stderr, "Chained PC 0x%08X expected marker %u, returned %u\n",
                     pc, expected, ctx.gpr[2]);
        throw std::runtime_error("Wrong chained target");
    }
    ctx.pc = pc;
    ctx.gpr[2] = 0;
    rt.run_nested(ctx, end, 1);
    check(ctx.gpr[2] == expected, "Wrong nested target");
}
} // namespace

int main(int argc, char **argv) try {
    using namespace psprecomp;
    const bool overlap = argc == 2 && std::string_view(argv[1]) == "--overlap";
    check(argc == 1 || overlap, "Usage: overlay_identity [--overlap]");
    Runtime rt;
    auto &memory = rt.memory();
    const auto a = read_image(memory, "alpha.elf");
    const auto b = read_image(memory, "beta.elf");
    check(a != b, "Fixture must contain two different images");
    auto unknown = a;
    unknown[only_a - base] ^= 1u; // same header and shared entry, different private code

    const auto outside = +[](Runtime &, AllegrexContext &) {};
    rt.register_function(base - 4, outside, "before");
    rt.register_function(end, outside, "after");

    // On each load compare all bytes here, including the private entry.
    // Always drop the previous functions, even when no image matches.
    auto sync = [&] {
        Image resident{};
        memory.copy_out(base, resident);
        rt.unregister_range(base, end);
        if (resident == a) register_overlay_alpha(rt);
        else if (resident == b) register_overlay_beta(rt);
        check(rt.function_at(base - 4) == outside && rt.function_at(end) == outside,
              "Unregister crossed an overlay boundary");
    };
    auto verify = [&](unsigned marker) {
        check_entry(rt, common, marker);
        check_entry(rt, only_a, marker == 1 ? 11 : 0);
        check_entry(rt, only_b, marker == 2 ? 12 : 0);
        check(rt.function_count() == (marker ? 4u : 2u), "Unexpected registration count");
    };

    memory.copy_in(base, a);
    sync();
    verify(1);
    const auto id = memory.load32(base + 4);
    memory.copy_in(base, b);
    check(memory.load32(base + 4) == id, "Fixture IDs differ");
    // First control: skipping a same-ID load retains A.
    verify(1);
    sync();
    verify(2);
    memory.copy_in(base, a);
    sync();
    verify(1);
    memory.copy_in(base, unknown);
    sync();
    verify(0);
    memory.copy_in(base, b);
    sync();
    verify(2);

    // Second control: registering A over B replaces the shared function,
    // but B's private PC remains callable until the entire range is cleared.
    memory.copy_in(base, a);
    register_overlay_alpha(rt);
    check_entry(rt, common, 1);
    check_entry(rt, only_b, 12);
    sync();
    verify(1);

    // Run both layouts in CTest. An overlapping main-module fast bucket
    // must yield to the new overlay just as an adjacent one does.
    rt.register_generated_unit(0, overlap ? base : base - 0x4000u, 0x4000u, rt.function_at(common));
    memory.copy_in(base, b);
    sync();
    verify(2);
    rt.cpu().gpr[31] = end;
    rt.run(common, 1);
    check(rt.cpu().gpr[2] == 2 && rt.cpu().pc == end, "Outer dispatch missed the replacement");

    memory.copy_in(base, unknown);
    sync();
    verify(0);
    rt.cpu().gpr[2] = 0;
    rt.run(common, 1);
    check(rt.cpu().gpr[2] == 0 && rt.stop_reason().starts_with("No recompiled function"),
          "Outer dispatch did not reject the unknown image");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
