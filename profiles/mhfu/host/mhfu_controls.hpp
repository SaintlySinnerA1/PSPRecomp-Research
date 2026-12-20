#pragma once

namespace mhfu {
// Modern keyboard and mouse controls (mhfu_controls.cpp): a third-person PC
// layout in place of the PSP buttons, while the hunter is in the field (the
// village, the halls and hunts). PSPRECOMP_MHFU_CONTROLS=psp turns it off.
//
// Called once at start (after the window is set up).
void install_modern_controls();
// Once per displayed vblank from the mouse camera: whether the game's camera
// is running (the hunter is in the field), and the mouse's vertical motion
// this vblank in radians (down is positive).
void modern_controls_vblank(bool field, float pitch);
// The followed hunter has a bowgun out: there circle fires and triangle
// reloads, so the main attack and the second attack swap (left click fires).
void modern_controls_set_bowgun_drawn(bool drawn);
// The followed hunter has a bow or bowgun out (right click then aims).
void modern_controls_set_ranged_drawn(bool drawn);
// The followed hunter has any weapon out (Q then puts it away).
void modern_controls_set_weapon_drawn(bool drawn);
// A key (Windows virtual-key code) held at the last gameplay poll; false off
// the field and with the PSP layout. For host-drawn mod menus.
bool modern_controls_vk_down(int vk);
// While true the game gets no buttons from the keys (a host-drawn menu is up).
void modern_controls_capture_keys(bool captured);
// The hunter is aiming (ranged weapon out, right click held, on a hunt): the
// mouse steers the aim through the stick instead of turning the camera.
bool modern_controls_aiming();
// The mouse's motion this vblank, radians (yaw + left, pitch + down), for
// the aim.
void modern_controls_set_aim_motion(float yaw, float pitch);
// The modern layout is on.
bool modern_controls_enabled();
// A menu or dialogue box is open over the field (set by the adapter from RAM).
void modern_controls_set_menu_open(bool open);
bool modern_controls_menu_open();
// The free camera's turn (radians) away from the game's own view: the keys
// turn the stick by it so W still walks away from the camera.
void modern_controls_set_view_turn(float radians);
float modern_controls_view_turn();
// While on, the mouse wheel goes to the camera (zoom) instead of the item
// bar: the village, the house and the hall, where no item is used.
void modern_controls_set_wheel_zoom(bool on);
// Wheel notches since the last call while the zoom has the wheel (+ away
// from the player).
int modern_controls_take_wheel();
} // namespace mhfu
