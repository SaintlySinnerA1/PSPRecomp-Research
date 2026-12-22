#pragma once

namespace psprecomp { class Runtime; }

namespace mhfu {
// Mouse camera (mhfu_camera.cpp): wraps the game's camera update so the
// mouse's turn reaches the game's own yaw. PSPRECOMP_MHFU_MOUSE_CAMERA=0
// leaves the game untouched.
void install_mouse_camera(psprecomp::Runtime &runtime);
// Once per displayed vblank, after input was read.
void mouse_camera_vblank();
// The eye is the free camera's, in the village, the house or the hall, and
// turned, tilted or zoomed from the game's own view (false for that view and
// for the game's other cameras: talks, scenes).
bool mouse_camera_turned(const float eye[3]);
} // namespace mhfu
