#pragma once
// Wall-clock sampling profiler for guest (game) code, by function name.
//
// PSPRECOMP_GUEST_PROFILE=<seconds>  enables it; every <seconds> it prints
// [guest-profile] lines (and appends them to PSPRECOMP_GUEST_PROFILE_FILE if
// set): where real time went -- "self" = the function that was executing,
// "total" = that function or anything it called (callers found by scanning
// the guest stack for return addresses, so totals are approximate).
// Firmware calls show under their import name (e.g. time blocked in
// sceDisplayWaitVblankStartCB is idle time).
//
// It makes every cross-function call take the runtime's slow observed path,
// so the game runs slower while profiling; compare shares, not absolutes.

namespace psprecomp {
class Runtime;
}

namespace vcs {

// Call after install_profile() (which resets the runtime hooks).
void guest_profiler_install(psprecomp::Runtime &runtime);
void guest_profiler_shutdown();

} // namespace vcs
