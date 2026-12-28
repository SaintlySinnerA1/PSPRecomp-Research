#pragma once
// The background hunters (mhfu_guild.hpp) in the running game: their clock,
// their save (SAVEDATA/LivingWorld/guild.txt) and a panel. On with the Living
// World mode; PSPRECOMP_MHFU_WORLD_GUILD=0 leaves them out (the village's
// hunters then come and go by dice, as before; a control).

#include "mhfu_guild.hpp"

namespace psprecomp { class GuestMemory; }

namespace mhfu {

// Null when off. Read from the save (or founded) the first time.
Guild *guild_live();
// Once per vblank; playing: in the village, the hall or on a quest; hunt: on a quest.
void guild_vblank(bool playing, bool hunt);
// Each vblank before that: whether the player's own quest has just been cleared, and where (area: a stage, -1 none).
void guild_player_quest(const psprecomp::GuestMemory &m, bool hunt, int area);
// The player goes home from a trip without a quest: what was brought down on it.
void guild_player_trip(const psprecomp::GuestMemory &m);
// The village is on screen this vblank: parties come and go there.
void guild_watched();
// What a party did, for the log; the guild is saved soon after.
const GuildNote &guild_note();

}  // namespace mhfu
