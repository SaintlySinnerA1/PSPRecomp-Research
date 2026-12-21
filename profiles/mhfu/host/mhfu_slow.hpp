#pragma once
// PSPRECOMP_MHFU_SLOW_HOOK_DIAG=<ms>: log any timed piece of the per-vblank
// host work (on_vblank: the whole, camera, village, stage edit, living world)
// that takes at least that long ("[mhfu] slow hook: camera 22.70 ms"). Off
// (no clock reads) without the switch. Put a SlowHookTimer in a block to
// time it; that is how the test harness's 20 ms log writes were found
// (2026-12-21).

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace mhfu {

inline double slow_hook_threshold_ms() {
    static const double ms = [] {
        const char *v = std::getenv("PSPRECOMP_MHFU_SLOW_HOOK_DIAG");
        return v != nullptr && *v != 0 ? std::atof(v) : -1.0;
    }();
    return ms;
}

struct SlowHookTimer {
    const char *what;
    bool on = slow_hook_threshold_ms() >= 0.0;
    std::chrono::steady_clock::time_point start = on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    explicit SlowHookTimer(const char *w) : what(w) {}
    ~SlowHookTimer() {
        if (!on) return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (ms >= slow_hook_threshold_ms()) std::fprintf(stderr, "[mhfu] slow hook: %s %.2f ms\n", what, ms);
    }
};

} // namespace mhfu
