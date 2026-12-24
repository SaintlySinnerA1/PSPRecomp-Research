#pragma once
// The background hunters (mhfu_guild.hpp) in the running game: their clock,
// their save (SAVEDATA/LivingWorld/guild.txt) and a panel. On with the Living
// World mode; PSPRECOMP_MHFU_WORLD_GUILD=0 leaves them out (the village's
// hunters then come and go by dice, as before; a control).

#include "mhfu_guild.hpp"

namespace mhfu {

// Null when off. Read from the save (or founded) the first time.
Guild *guild_live();
// Once per vblank; playing: in the village, the hall or on a quest; hunt: on a quest.
void guild_vblank(bool playing, bool hunt);
// The village is on screen this vblank: parties come and go there.
void guild_watched();
// What a party did, for the log; the guild is saved soon after.
const GuildNote &guild_note();

}  // namespace mhfu
