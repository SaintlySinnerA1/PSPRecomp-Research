#pragma once

namespace psprecomp { class Runtime; }

namespace mhfu {
// Registers MHFU-specific HLE imports. Call after the shared host's HLE so
// these take precedence.
void install_hle(psprecomp::Runtime &runtime);
// sceLibFont from a host font (mhfu_font.cpp); called by install_hle.
void install_font_hle(psprecomp::Runtime &runtime);
} // namespace mhfu
