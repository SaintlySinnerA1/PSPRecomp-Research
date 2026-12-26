#pragma once

namespace psprecomp { class GuestMemory; class Runtime; }

namespace mhfu {
// Mouse camera (mhfu_camera.cpp): wraps the game's camera update so the
// mouse's turn reaches the game's own yaw. PSPRECOMP_MHFU_MOUSE_CAMERA=0
// leaves the game untouched.
void install_mouse_camera(psprecomp::Runtime &runtime);
// Once per displayed vblank, after input was read.
void mouse_camera_vblank();
// Whose view the eye has, in the village, the house or the hall: another
// camera of the game's (talks, scenes), the follow camera as the game holds
// it, or that camera turned, tilted or zoomed by the player.
enum class TownView { Other, Game, Turned };
TownView town_view(const float eye[3]);
// The eye a test looks from (PSPRECOMP_MHFU_VIEWS), if one does.
bool camera_test_view(float eye[3], float *target = nullptr);
// How far (radians) the last picture was turned on, as it was drawn, from the
// view it was built for.
float camera_late_turn();
// Whether the picture on screen may be drawn once more with the view turned on
// (host::GameAdapter::wants_picture_between).
bool camera_wants_picture_between();
// Where a point of the world is on the picture (480 x 272), with the mouse
// camera's turn in it. False behind the camera.
bool camera_to_picture(const psprecomp::GuestMemory &m, float x, float y, float z, float &px, float &py);

} // namespace mhfu
