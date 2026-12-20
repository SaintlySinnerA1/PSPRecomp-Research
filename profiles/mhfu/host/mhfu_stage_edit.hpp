#pragma once
// Stage editing: copies of the village's own buildings, drawn by the game.
// Off unless PSPRECOMP_MHFU_VILLAGE_BUILD is set (research; LEARNINGS
// 2026-12-19, "A bigger Pokke").

namespace psprecomp { class Runtime; }

namespace mhfu {

// Once per vblank: puts the edited village model in place when the village
// stage is up, and lets go of it when the stage goes.
void stage_edit_vblank(psprecomp::Runtime &runtime);

} // namespace mhfu
