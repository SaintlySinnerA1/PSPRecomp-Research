#pragma once

#include <chrono>

// Sleeps until `deadline` to within ~0.1 ms. A plain sleep on Windows rounds
// up to the system timer tick (15.6 ms unless something raised it), which at
// 60 Hz is most of a frame: the frame limiter overslept by up to a whole vblank
// whenever no other program happened to have raised the timer resolution.
void precise_sleep_until(std::chrono::steady_clock::time_point deadline) noexcept;
