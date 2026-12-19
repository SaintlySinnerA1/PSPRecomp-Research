#include "mhfu_overlays.hpp"

#include "psprecomp/runtime.hpp"

#include <cstdio>

namespace psprecomp {
#define MHFU_OVERLAY(index, region, name) void register_overlay_##name(Runtime &);
#include "overlay_table.inc"
#undef MHFU_OVERLAY
} // namespace psprecomp

namespace mhfu {
namespace {

struct OverlayEntry {
    std::uint32_t index;  // header +4, unique per overlay
    int region;
    const char *name;
    void (*register_fn)(psprecomp::Runtime &);
};

const OverlayEntry kOverlays[] = {
#define MHFU_OVERLAY(index, region, name) {index##u, region, #name, &psprecomp::register_overlay_##name},
#include "overlay_table.inc"
#undef MHFU_OVERLAY
};

constexpr std::uint32_t kOverlayMagic = 0x336F574Du;  // "MWo3"
const OverlayEntry *g_resident[4] = {};
psprecomp::Runtime::RecompiledFunction g_init_original = nullptr;
void (*g_loaded_callback)(psprecomp::GuestMemory &, std::uint32_t) = nullptr;

int region_of(std::uint32_t address) {
    for (int i = 0; i < 4; ++i)
        if (address >= kOverlayRegions[i].lo && address < kOverlayRegions[i].hi) return i;
    return -1;
}

const OverlayEntry *find_overlay(std::uint32_t index) {
    for (const auto &entry : kOverlays)
        if (entry.index == index) return &entry;
    return nullptr;
}

void overlay_init_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t base = ctx.gpr[4];
    sync_overlay_region(runtime, base);
    g_init_original(runtime, ctx);  // ctx.pc is still kOverlayInitPc
    if (g_loaded_callback != nullptr) g_loaded_callback(runtime.memory(), base);
}

bool missing_function_hook(psprecomp::Runtime &runtime, std::uint32_t pc) {
    if (region_of(pc) < 0) return false;
    sync_overlay_region(runtime, pc);
    return runtime.has_function(pc);
}

} // namespace

namespace {
std::uint32_t g_overlay_changes = 0u;
} // namespace

bool sync_overlay_region(psprecomp::Runtime &runtime, std::uint32_t address) {
    const int region = region_of(address);
    if (region < 0) return false;
    const auto &r = kOverlayRegions[region];
    auto &memory = runtime.memory();
    const OverlayEntry *now = nullptr;
    if (memory.load32(r.lo) == kOverlayMagic && memory.load32(r.lo + 8u) == r.lo)
        now = find_overlay(memory.load32(r.lo + 4u));
    if (now != nullptr && now->region != region) now = nullptr;
    if (now == g_resident[region]) return false;
    runtime.unregister_range(r.lo, r.hi);
    if (now != nullptr) now->register_fn(runtime);
    std::fprintf(stderr, "[ovl] %s: %s -> %s\n", r.name,
                 g_resident[region] ? g_resident[region]->name : "-", now ? now->name : "-");
    g_resident[region] = now;
    ++g_overlay_changes;
    return true;
}

std::uint32_t overlay_changes() { return g_overlay_changes; }

void set_overlay_loaded_callback(void (*callback)(psprecomp::GuestMemory &, std::uint32_t base)) {
    g_loaded_callback = callback;
}

void install_overlay_manager(psprecomp::Runtime &runtime) {
    g_init_original = runtime.function_at(kOverlayInitPc);
    if (g_init_original == nullptr) {
        std::fprintf(stderr, "[ovl] overlay init 0x%08X not recompiled; relying on dispatch misses\n", kOverlayInitPc);
    } else {
        // Its only caller (sub_088901F8) is in another unit, so the per-PC
        // override is always reached; no guest hook (which would tax every
        // same-unit call) is needed.
        runtime.register_function(kOverlayInitPc, &overlay_init_hook, "mhfu_overlay_init_hook");
    }
    psprecomp::set_runtime_missing_function_hook(&missing_function_hook);
}

const char *resident_overlay(int region) {
    return region >= 0 && region < 4 && g_resident[region] ? g_resident[region]->name : "";
}

int overlay_count() { return static_cast<int>(sizeof(kOverlays) / sizeof(kOverlays[0])); }

} // namespace mhfu
