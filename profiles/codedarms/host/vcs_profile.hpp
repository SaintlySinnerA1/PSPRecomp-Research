#pragma once
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <string>

namespace vcs {
void install_profile(psprecomp::Runtime &runtime, std::uint32_t user_arena_start);

// While set, file HLE completes without simulated I/O latency (no thread
// switch). Host code that reuses file HLE on a scratch context sets it.
void set_io_timing_suppressed(bool suppressed);
// Whether simulated I/O latency is in effect (PSPRECOMP_NO_IO_TIMING unset and
// not suppressed).
bool io_timing_enabled();

// Guest virtual clock in microseconds (what sceKernelGetSystemTime reports).
std::uint64_t guest_time_us();
// Blocks the current PSP thread for `microseconds` of guest time and switches
// to the next ready thread; the thread later resumes at ctx's return address
// with v0 = return_value. Returns false if the thread could not be blocked.
bool block_current_thread(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx,
                          std::uint32_t microseconds, std::uint32_t return_value);

// Feeds the display window a dispatch/vblank heartbeat so long synchronous
// guest phases still show progress instead of looking frozen.
void install_display_heartbeat();

// Installs the timer-interrupt stand-in that keeps a purely computational guest
// loop from starving the PSP threads it is waiting on.
void install_starvation_preemption();

// Prints how much of the emulated UMD was served from real files and how much
// was silently zero-filled because no registered file covered the sector.
void report_disc_read_stats();

// Prints how each vblank reached the window: the Vulkan swapchain, or a GDI
// blit of the guest framebuffer the software GE filled.  The second number is
// what decides whether PSPRECOMP_GE_GPU_SKIP_DISPLAYED_RASTER is safe.
void report_present_stats();
[[nodiscard]] bool run_profile_self_tests(std::string &error);
}
