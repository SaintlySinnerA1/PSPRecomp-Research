# Living World

A livelier and bigger Pokke. Off until it is made active.

| Files | What |
|---|---|
| `mhfu_world`, `mhfu_ecology` | the regions and what changes in them (design: [LIVING_WORLD.md](../../LIVING_WORLD.md)) |
| `mhfu_guild`, `mhfu_guild_host`, `mhfu_guild_board` | the village's hunters: their quests, gear, luck and loss, and their list in the Guild Hall |
| `mhfu_village`, `mhfu_people`, `mhfu_talk` | who is about, room for more than 20 people, what they say |
| `mhfu_bodies`, `mhfu_field`, `mhfu_moves` | hunters in the game's own armour, and meeting them on a quest |
| `mhfu_market`, `mhfu_shelf` | what the hunters bring home and sell, ask for or buy from each other, the roads their wagons take, and a stall's lists and prices |
| `mhfu_pack`, `mhfu_pack_host` | the pack a beaten party may leave where it fell: when, what is in it, and how it lies there to be found |
| `mhfu_asks`, `mhfu_asks_host` | what beaten hunters ask the player for: a card more on the Elder's list |
| `mhfu_errand` | what the lane's keepers ask the player for |
| `mhfu_roam`, `mhfu_roam_page` | out of the gate without a quest, and the page that asks where to |
| `mhfu_lighting`, `mhfu_lighting_rules` | the light of each place, soft shadows where things touch, flickering light from fires and lamps and the shadows of the sun (Pokke, its farm and the hunting maps by day) and of the moonlight (the Desert and the Snowy Mountains by night), over the 3D scene; on with the mod, `lighting.ini` turns it off or changes it |
| `mhfu_slots`, `mhfu_slot_file` | one world per save slot: when a character is loaded or saved, and the files |
| `mhfu_paper` | the game's quest paper, for pages of ours |
| `mhfu_lane`, `mhfu_canteen` | the lower lane; the Guild Hall's dining room |

Each character has a world of its own, written when the game saves: `SAVEDATA/LivingWorld/slot1.txt` to `slot3.txt`.
Switches of the single parts, for tests: `PSPRECOMP_MHFU_LIVING_WORLD`,
`_VILLAGE`, `_VILLAGE_LANE`, `_HALL_ROOM`, `_HALL_CROWD`, `_WORLD_FIELD`, `_GUILD_BOARD`.
