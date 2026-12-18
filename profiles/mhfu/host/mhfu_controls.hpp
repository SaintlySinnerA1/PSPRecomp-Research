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
// The modern layout is on.
bool modern_controls_enabled();
} // namespace mhfu
