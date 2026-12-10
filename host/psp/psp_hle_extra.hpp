#pragma once

#include "psprecomp/runtime.hpp"

namespace psphle {

// Registers PSP imports beyond the VCS-derived HLE in vcs_profile.cpp: first
// needed by Coded Arms, used by every game since. Call after
// vcs::install_profile(). (Was codedarms_hle.hpp.)
void install_extra_hle(psprecomp::Runtime &runtime);

} // namespace psphle
