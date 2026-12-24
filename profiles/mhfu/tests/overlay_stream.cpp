// Replay a validated scene stream in one Runtime. Compare each incremental
// registration against direct registration of just the current images in a
// clean Runtime. This checks dispatch, not execution of the overlay bodies.
#include "mhfu_overlays.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/sha256.hpp"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace psprecomp {
#define MHFU_OVERLAY(index, region, name) void register_overlay_##name(Runtime &);
#include "overlay_table.inc"
#undef MHFU_OVERLAY
}

namespace {
using psprecomp::Runtime;
struct Image {
    std::string_view name;
    unsigned id, region;
    std::string_view hash;
    void (*install)(Runtime &);
};

// Independent ULUS-10391 expectations from the prepared MWo3 images.
constexpr Image images[] = {
#define IMAGE(name, id, region, hash) {#name, id, region, hash, &psprecomp::register_overlay_##name}
    IMAGE(demo_task, 1, 0, "e9644c87e863ba67064684bc2d6ff9e457b50b639fc755a679c72be4c0148025"),
    IMAGE(demo_sub, 13, 1, "b13b00b5aa0544a9fd2d471c69e2c4bd55f20691b17ca72adaba24872cc4cd09"),
    IMAGE(cont_task, 12, 0, "b2e3e938f0ca50cb7d8a2a08918a9691687d27ac42cbb0b7795f2cc5fc04915a"),
    IMAGE(lobby_task, 7, 0, "3d0daa81e3d0e80d9cfacfaf650f997bf5fd210c10e826b513b275286aab0c09"),
    IMAGE(game_sub, 14, 1, "16c915b608b3edc55a2533bb7f9be067af4688db8e0fdae08f252293690055fc"),
    IMAGE(stage139, 171, 3, "e37b154b627d674f55194784701c9d66abdef93541be44bb3e46e57ec3a3327a"),
    IMAGE(arcade_task, 5, 0, "4ca4fef0233dfd0ab56c5ada6f3d38a719204939ddf9bdea5dc8c475a2148122"),
    IMAGE(game_task, 10, 0, "55f8996080a0cf2746a4e65d59991f1d78e59491b900a2c52f1b7715579a57d4"),
    IMAGE(stage098, 130, 3, "c56aa65d5b2e6d4869146c1290e542ed7fd54457c70471f18373718f488fc3e4"),
    IMAGE(stage099, 131, 3, "5ce952d3e02ad8f306101fa5d6de155cb59b9b261a859626b854d81bc57cd418"),
    IMAGE(stage066, 98, 3, "cf85ef0c54e83c6804c16bb3f23f887018b5624c9a7ebd6d435a8b7d76b04b1f"),
    IMAGE(stage085, 117, 3, "1301303d4e9177e7b4d2098487dc65acd77beb25c86b88263151e7794022b3ac"),
#undef IMAGE
};

const Image &lookup(std::string_view name) {
    for (const auto &image : images)
        if (image.name == name) return image;
    throw std::runtime_error("unexpected image " + std::string(name));
}

void load(Runtime &live, const Image &image, const std::filesystem::path &dir) {
    const auto path = dir / (std::string(image.name) + ".elf");
    if (psprecomp::sha256_file(path) != image.hash)
        throw std::runtime_error("wrong prepared image " + path.filename().string());
    const auto elf = psprecomp::Elf32Image::from_file(path);
    auto &mem = live.memory();
    elf.load_into(mem);
    const auto base = mhfu::kOverlayRegions[image.region].lo;
    if (mem.load32(base) != 0x336f574du || mem.load32(base + 4) != image.id ||
        mem.load32(base + 8) != base)
        throw std::runtime_error("wrong resident header");
    const auto before = mhfu::overlay_changes();
    if (!mhfu::sync_overlay_region(live, base) || mhfu::sync_overlay_region(live, base + 64) ||
        mhfu::overlay_changes() != before + 1)
        throw std::runtime_error("expected one registration change");
}

using Residents = const Image *[4];

std::size_t compare(const Runtime &live, const Residents &resident) {
    Runtime clean;
    for (const auto *image : resident)
        if (image) image->install(clean);
    for (unsigned i = 0; i < 4; ++i) {
        const auto &region = mhfu::kOverlayRegions[i];
        const auto name = resident[i] ? resident[i]->name : std::string_view{};
        if (mhfu::resident_overlay(i) != name) throw std::runtime_error("wrong resident");
        for (auto pc = region.lo; pc < region.hi; pc += 4) {
            if (live.function_at(pc) != clean.function_at(pc)) {
                std::cerr << region.name << " PC 0x" << std::hex << pc << std::dec << ": ";
                throw std::runtime_error("dispatch mismatch");
            }
        }
    }
    if (!clean.function_count() || clean.function_count() != live.function_count())
        throw std::runtime_error("wrong registration count");
    return clean.function_count();
}
} // namespace

int main(int argc, char **argv) {
    int step = 2;
    try {
        if (argc < 3) throw std::runtime_error("expected IMAGES NAME...");
        Runtime live;
        Residents resident{};
        std::size_t checks = 0;
        for (; step < argc; ++step) {
            const auto &image = lookup(argv[step]);
            const auto *previous = resident[image.region];
            load(live, image, argv[1]);
            resident[image.region] = &image;
            // Negative control: put the evicted functions back over the new ones.
            if (previous && step + 2 == argc && std::string_view(argv[step + 1]) == "--stale")
                previous->install(live);
            checks += compare(live, resident);
        }
        std::cout << "transitions=" << argc - 2 << " registrations=" << checks << '\n';
        return 0;
    } catch (const std::exception &e) {
        if (step < argc) std::cerr << "transition " << step - 1 << " " << argv[step] << ": ";
        std::cerr << e.what() << '\n';
        return 1;
    }
}
