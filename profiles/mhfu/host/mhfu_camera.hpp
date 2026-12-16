#pragma once

namespace psprecomp { class Runtime; }

namespace mhfu {
// Mouse camera (mhfu_camera.cpp): wraps the game's camera update so the
// mouse's turn reaches the game's own yaw. PSPRECOMP_MHFU_MOUSE_CAMERA=0
// leaves the game untouched.
void install_mouse_camera(psprecomp::Runtime &runtime);
// Once per displayed vblank, after input was read.
void mouse_camera_vblank();
} // namespace mhfu
