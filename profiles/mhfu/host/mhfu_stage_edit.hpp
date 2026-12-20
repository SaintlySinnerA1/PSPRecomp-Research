#pragma once
// Stage editing: copies of the village's own buildings, drawn by the game,
// new ground, and an in-game editor for layout files. Off unless
// PSPRECOMP_MHFU_VILLAGE_LAYOUT, _BUILD or _GROUND is set (LEARNINGS
// 2026-12-19, "A bigger Pokke" and after).

namespace psprecomp { class Runtime; }

namespace mhfu {

// Where the hunter and the camera are, for the editor (adapter, each vblank).
struct StageEditView {
    bool hunter = false;
    float hunter_pos[3]{};
    bool camera = false;
    float eye[3]{}, target[3]{};
    float view_turn = 0.0f;  // the free camera's turn away from the game's view (radians)
};

// Once per vblank: puts the edited village model in place when the village
// stage is up, and lets go of it when the stage goes; runs the editor (F6).
void stage_edit_vblank(psprecomp::Runtime &runtime, const StageEditView &view);

// The mouse camera's motion this vblank (take_look radians): while the
// editor is open and a mouse button is held it drags the piece instead, and
// true says the camera must not turn.
bool stage_edit_take_mouse(float yaw, float pitch);

} // namespace mhfu
