#include "precise_sleep.hpp"

#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

void precise_sleep_until(std::chrono::steady_clock::time_point deadline) noexcept {
    using clock = std::chrono::steady_clock;
    // The last stretch is spun: even a high-resolution timer can wake a little
    // late when the scheduler is busy.
    constexpr auto spin = std::chrono::microseconds(200);
#ifdef _WIN32
    // One per thread. High-resolution timers (Windows 10 1803+) sleep to the
    // requested time without changing the system-wide tick; older systems fall
    // back to a normal timer with the tick raised to 1 ms.
    struct Timer {
        HANDLE handle = nullptr;
        bool high_resolution = false;
        Timer() {
            handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            TIMER_ALL_ACCESS);
            high_resolution = handle != nullptr;
            if (handle == nullptr) {
                timeBeginPeriod(1u);
                handle = CreateWaitableTimerExW(nullptr, nullptr, 0u, TIMER_ALL_ACCESS);
            }
        }
        ~Timer() {
            if (handle != nullptr) CloseHandle(handle);
            if (!high_resolution) timeEndPeriod(1u);
        }
    };
    thread_local Timer timer;
    const auto now = clock::now();
    if (timer.handle != nullptr && deadline - now > spin) {
        const auto wait = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now - spin);
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(wait.count() / 100);  // relative, 100 ns units
        if (due.QuadPart < 0 && SetWaitableTimerEx(timer.handle, &due, 0, nullptr, nullptr, nullptr, 0))
            WaitForSingleObject(timer.handle, INFINITE);
    }
#else
    if (deadline - clock::now() > spin) std::this_thread::sleep_until(deadline - spin);
#endif
    while (clock::now() < deadline) std::this_thread::yield();
}
