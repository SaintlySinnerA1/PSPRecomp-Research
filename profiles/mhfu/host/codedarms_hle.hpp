#pragma once

#include "psprecomp/runtime.hpp"

namespace codedarms {

// Registers the PSP imports Coded Arms needs beyond the VCS-derived HLE.
// Call after vcs::install_profile().
void install_hle(psprecomp::Runtime &runtime);

} // namespace codedarms
