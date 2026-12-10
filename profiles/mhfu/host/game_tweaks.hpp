#pragma once

// Small changes to how the original game behaves, each behind a setting in
// CodedArmsNative.ini (see game_tweaks.cpp).

namespace psprecomp {
class Runtime;
}

namespace vcs {

// Installs the enabled tweaks once the game runs (called every frame; cheap).
void game_tweaks_sync(psprecomp::Runtime &runtime);

} // namespace vcs
