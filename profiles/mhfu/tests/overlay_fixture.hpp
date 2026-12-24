#pragma once
#include "mhfu_overlays.hpp"
#include <stdexcept>
#include <string_view>

// Use the profile's real registration and eviction paths. The tested
// functions need only registers and scratch data, not overlay resources.
inline void select_overlay(psprecomp::Runtime &rt, unsigned id, unsigned pc) {
    struct Image { unsigned index, region; const char *name; };
    static constexpr Image images[] = {
#define MHFU_OVERLAY(index, region, name) {index, region, #name},
#include "overlay_table.inc"
#undef MHFU_OVERLAY
    };
    for (const auto &image : images) {
        if (image.index != id) continue;
        const auto region = image.region;
        const auto bounds = mhfu::kOverlayRegions[region];
        if (pc < bounds.lo || pc >= bounds.hi) throw std::runtime_error("Wrong overlay region");
        const std::string_view name(image.name);
        const bool change = name != mhfu::resident_overlay(region);
        const auto before = mhfu::overlay_changes();
        auto &mem = rt.memory();
        mem.store32(bounds.lo, 0x336f574du);
        mem.store32(bounds.lo + 4, id);
        mem.store32(bounds.lo + 8, bounds.lo);
        if (mhfu::sync_overlay_region(rt, pc) != change ||
            name != mhfu::resident_overlay(region) || mhfu::sync_overlay_region(rt, pc) ||
            mhfu::overlay_changes() != before + unsigned(change))
            throw std::runtime_error("Incorrect overlay transition");
        return;
    }
    throw std::runtime_error("Unknown overlay image");
}
