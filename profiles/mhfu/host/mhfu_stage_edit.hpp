#pragma once
// Stage editing: copies of the village's own buildings, drawn by the game,
// new ground, and an in-game editor for layout files. Off unless
// PSPRECOMP_MHFU_VILLAGE_LAYOUT, _BUILD or _GROUND is set (LEARNINGS
// 2026-12-19, "A bigger Pokke" and after).

#include "mhfu_ground.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace psprecomp { class Runtime; }

namespace mhfu {

// Where the hunter and the camera are, for the editor (adapter, each vblank).
struct StageEditView {
    bool hunter = false;
    float hunter_pos[3]{};
    int area = -1;           // the area the hunter is in (139 the village)
    bool camera = false;
    float eye[3]{}, target[3]{};
    float view_turn = 0.0f;  // the free camera's turn away from the game's view (radians)
};

// Once per vblank: puts the edited village model in place when the village
// stage is up, and lets go of it when the stage goes; runs the editor (F6).
void stage_edit_vblank(psprecomp::Runtime &runtime, const StageEditView &view);

// The hunter just came out into the village by the game's own door, having gone
// in by a copy's: where to put him instead, and how far to turn him (radians).
// Once per return; false otherwise.
bool stage_edit_take_return(float to[3], float &turn);

// The mouse camera's motion this vblank (take_look radians): while the
// editor is open and a mouse button is held it drags the piece instead, and
// true says the camera must not turn.
bool stage_edit_take_mouse(float yaw, float pitch);

// Goes up each time the editor puts a model in the stage record or takes
// its own away (the camera reads the drawn village again).
unsigned stage_edit_model_generation();

// The editor's own village model while it is in the stage record (0: the
// game's own).
std::uint32_t stage_edit_model();

// A layout is set: the editor builds the village's model.
bool stage_edit_has_layout();
// The lower lane stands in the village now.
bool stage_edit_lane_up();

// The layout has the lower lane (mhfu_lane.cpp).
bool stage_edit_lane();

// A stage PMO with groups added to its meshes (empty with nothing to add).
std::vector<std::uint8_t> stage_model_with_groups(const std::vector<std::uint8_t> &pmo, const std::vector<ExtraGroup> &groups);

// A collision block (walls or floor) that was loaded at was_at, made again for
// the address at, with triangles added and the game's own that `drop` picks left out.
std::vector<std::uint8_t> stage_hits(const std::vector<std::uint8_t> &block, std::uint32_t was_at, std::uint32_t at, const std::vector<HitsTriangle> &extra,
                                     const std::function<bool(const float *corners, const float *normal)> &drop);

} // namespace mhfu
