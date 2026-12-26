#pragma once

namespace mhfu {
enum class PspButton;   // mhfu_key_caps.hpp
enum class KeyPlace;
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
// A test's keys (PSPRECOMP_MHFU_KEY_SCRIPT), once per vblank; the call above
// does it, so only for a game with the mod inactive.
void modern_controls_test_keys();
// The followed hunter has a bowgun out: there circle fires and triangle
// reloads, so the main attack and the second attack swap (left click fires).
void modern_controls_set_bowgun_drawn(bool drawn);
// The followed hunter stands with a bow or bowgun up (right click then aims;
// a bow also walks while it is held, and the mouse turns the camera then).
void modern_controls_set_ranged_ready(bool ready);
// A bow or bowgun is out (ready: and can aim, which begins some frames after the press).
void modern_controls_set_ranged_drawn(bool drawn);
bool modern_controls_ranged_drawn();
// The followed hunter has any weapon out (Q then puts it away).
void modern_controls_set_weapon_drawn(bool drawn);
// A key (Windows virtual-key code) held at the last gameplay poll; false off
// the field and with the PSP layout. For host-drawn mod menus.
bool modern_controls_vk_down(int vk);
// While true the game gets no buttons from the keys (a host-drawn menu is up).
void modern_controls_capture_keys(bool captured);
// The hunter is aiming (ranged weapon up, right click held, on a hunt): the
// mouse turns the aim instead of the camera.
bool modern_controls_aiming();
// The aim button is held, whatever the hunter is doing.
bool modern_controls_aim_held();
// The mouse's motion this vblank, radians (yaw + left, pitch + down), for
// the aim; the adapter takes it (times aim_speed) and turns the hunter's aim.
void modern_controls_add_aim(float yaw, float pitch);
void modern_controls_take_aim(float &yaw, float &pitch);
// An aim starts where the camera looks (face_camera in the ini).
bool modern_controls_aim_to_view();
// Every swing goes where the camera looks, and a held guard turns with it
// (attacks_to_view in the ini; keyboard and mouse only, a stick points for itself).
bool modern_controls_attacks_to_view();
// The camera's part of keys.ini: how fast the mouse turns it, whether it glides
// after the mouse, and whether it may swing in behind a running hunter now.
float modern_controls_mouse_speed();
// How wide the view is on a hunt, up and down in degrees; 0 for the game's own.
float modern_controls_camera_fov();
// How far the camera stands on a hunt at the start (1: the game's own), and
// whether it goes back a little in a sprint.
float modern_controls_camera_distance();
bool modern_controls_camera_sprint();
bool modern_controls_mouse_smooth();
// A picture between each two of the game's, with the view turned on.
bool modern_controls_smooth_camera();
bool modern_controls_fade_in_way();
bool modern_controls_camera_swing();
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
// For the item bar (mhfu_item_bar.cpp), each since the last call: steps along
// it asked for on a hunt (+ next), the quick key pressed (0..3, else -1), and
// whether an attack, roll or guard began. And a press of square to the game.
int modern_controls_take_item_steps();
int modern_controls_take_quick_key();
bool modern_controls_take_acted();
void modern_controls_tap_square();
// Wheel notches since the last call while the zoom has the wheel, or on a hunt
// with its key held (+ away from the player).
int modern_controls_take_wheel();
// The model viewer in the shops (mhfu_model_viewer.cpp): this list has one, it
// is open, the back key may close it, and the wheel is for it.
void modern_controls_set_viewer(bool there, bool open, bool closes, bool wheel);
int modern_controls_take_viewer_wheel();
// The key to show for one of the PSP's buttons: a virtual-key code or one of
// mhfu_key_caps.hpp's; 0 if no key does what it did.
int modern_controls_key(PspButton button, KeyPlace place);
} // namespace mhfu
