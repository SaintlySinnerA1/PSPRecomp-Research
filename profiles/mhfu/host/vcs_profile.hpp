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

// From inside an HLE import: calls each guest function(a0, a1, a2, a3, t0,
// t1) in turn on the current thread, then returns to the import's caller with
// v0 = return_value -- handlers the game registered, for an event the import
// raises. False, and nothing changed, if that cannot be done here. (The game
// passes arguments 5 and 6 in t0/t1.)
struct GuestCall {
    std::uint32_t function, a0, a1, a2;
    std::uint32_t a3 = 0u, t0 = 0u, t1 = 0u;
};
bool call_guest_functions(psprecomp::AllegrexContext &ctx, const GuestCall *calls, std::size_t count,
                          std::uint32_t return_value);

// Queues a guest call for the current thread's next callback point (a CB
// wait such as sceDisplayWaitVblankStartCB): an event an import raises that
// the game must only hear after the import has returned.
void queue_guest_call(const GuestCall &call);

// Calls a guest function right now and returns its result: the host's way to
// use game functions (raycasts, allocation, sending messages) from scripts.
// Runs on a copy of the current thread's context with its own stack below
// the thread's, so the thread itself is untouched. Only between frames (the
// console tick) or inside a hook. The function must not wait (semaphores,
// sleeping, file I/O with latency): a thread switch inside it throws, because
// it cannot be resumed later. Arguments: a0-a3/t0-t3, f12-f19, and the rest
// on the stack at sp+0, sp+4, ...
struct GuestCallNow {
    std::uint32_t function{0u};
    std::uint32_t args[8]{};
    float fargs[8]{};
    std::uint32_t stack_args[8]{};
    std::uint32_t stack_count{0u};
};
struct GuestCallResult {
    std::uint32_t v0{0u}, v1{0u};
    float f0{0.0f};
};
GuestCallResult call_guest_now(psprecomp::Runtime &runtime, const GuestCallNow &call);
// True while call_guest_now runs (nested calls count).
bool host_call_active();
// The context a hook is running in, so a call it makes stacks below it.
// Hooks set it for the duration of their host code (null = the CPU's).
void set_host_call_base(psprecomp::AllegrexContext *ctx);
psprecomp::AllegrexContext *host_call_base();

// The PSP buttons the player holds (before capture), and whether a mod menu
// takes them: while captured the game sees no buttons and a centred stick.
std::uint32_t mod_input_buttons();
void mod_input_capture(bool capture);
// While a mod has the pad: the pointer over the picture (0..1 each way) once
// it has moved, and a left click since the last take.
bool mod_input_pointer(float &u, float &v);
bool mod_input_take_click(float &u, float &v);
// Function keys pressed since the last call (bit n = F(n+1)).
std::uint32_t mod_input_take_function_keys();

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
