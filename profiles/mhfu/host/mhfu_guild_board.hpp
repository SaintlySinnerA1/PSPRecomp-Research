#pragma once
// The guild's list of its hunters, on the board in the Guild Hall: who is here,
// who has gone and who is dead, their rank and what they brought down. To read
// only. And the names of the hunters in the hall, when one is near them.
// On with the background hunters; PSPRECOMP_MHFU_GUILD_BOARD=0 leaves it out.

namespace psprecomp { class Runtime; }

namespace mhfu {

// Once per vblank; hunter: where the player stands, or null.
void guild_board_vblank(psprecomp::Runtime &rt, int area, const float *hunter);
bool guild_board_open();

}  // namespace mhfu
