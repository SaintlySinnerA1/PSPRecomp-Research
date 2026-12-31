# Evidence screenshots

Screenshots kept as proof of claims in the README, the [gallery](../GALLERY.md) and the journals. Each one
was taken automatically by a scripted test run (`tools/test/run_game.ps1`)
at a fixed frame (vblank), then shrunk to the PSP's 480×272 with
`tools/test/shrink_png.js`. Runs are deterministic: the same build and
script reach the same frame, so each image can be reproduced with your own
copy of the game.

Exceptions: the Dragon Age crossover images at the end are JPEGs: three are
frames of the two filmed runs under Clips, the others development captures,
not scripted test frames. The later JPEGs of Monster Hunter keep a larger size.

Rules (enforced by `tools/publish_check.js`): only here, at most 300 KB each,
each listed below. In `video/` at most four short clips of this project's own
mods: silent, at most 9 MB each, with a moving preview of at most 4 MB, and
moving before-and-after pictures as small, and short moving pictures
(`.webp`, at most 4 MB) of places and hunts. No other video, no asset dumps, no full-size captures. Game
images belong to their publishers and are shown only to document what this
project's code does.

## Clips

Scripted runs like the pictures, every frame the game drew saved (30 a second
in Monster Hunter, 20 in Coded Arms), so they run at the game's own speed. No sound. GitHub shows the previews; it does
not play the mp4 files on their page: "View raw" there downloads them.

| Clip | Run, vblanks | Shows |
|---|---|---|
| <a href="video/lane_tour.mp4"><img src="video/lane_tour.webp" alt="A walk through the lower lane" width="400"></a><br>[`video/lane_tour.mp4`](video/lane_tour.mp4) (preview: `video/lane_tour.webp`) | `film_tour3n`, 5,560 to 8,940, a wait at a stall cut out | A walk through the lower lane: the street and its stalls, the great steps with their visitors, and the hot springs. The player's name is blanked (`PSPRECOMP_MHFU_POKE=0x4A0:0000`) (`PSPRECOMP_MHFU_VILLAGE_LANE=1`, `PSPRECOMP_MHFU_VILLAGE=1`, seed 8, `PSPRECOMP_MHFU_LIVING_WORLD=1`) |
| <a href="video/hall_camera.mp4"><img src="video/hall_camera.webp" alt="The Guild Hall with a turning camera" width="400"></a><br>[`video/hall_camera.mp4`](video/hall_camera.mp4) (preview: `video/hall_camera.webp`) | `film_halln`, 6,560 to 8,060, the player's name blanked | The Guild Hall with the free camera turned a full circle, its crowd from `PSPRECOMP_MHFU_VILLAGE=1` (seed 1) |
| <a href="video/dragon_fight.mp4"><img src="video/dragon_fight.webp" alt="The High Dragon fights in Coded Arms" width="400"></a><br>[`video/dragon_fight.mp4`](video/dragon_fight.mp4) (preview: `video/dragon_fight.webp`) | `film_dragon6` (Coded Arms) | Dragon Age's High Dragon fights soldiers inside Coded Arms, then breathes fire at the player, who shoots back. The `dao_dragon` mod, in a copy with a film camera: it places and turns the player, the dragon and the soldiers act by themselves |
| <a href="video/horde_battle.mp4"><img src="video/horde_battle.webp" alt="Soldiers against darkspawn in Coded Arms" width="400"></a><br>[`video/horde_battle.mp4`](video/horde_battle.mp4) (preview: `video/horde_battle.webp`) | `film_horde5` (Coded Arms), 4,946 to 5,870 | Ferelden soldiers against a darkspawn horde, about 230 fighters at the start, each choosing its own opponent. Same mod, same kind of film camera |

## Moving pictures

Made on 2026-12-28 from the scenes named, every other frame the game drew saved,
with a camera of our own on a fixed path (`PSPRECOMP_MHFU_VIEWS`), also on the
hunts. No sound. Living World on. The player's own hunter is left out of the picture
(`PSPRECOMP_MHFU_HIDE_PLAYER=1`); the game goes on with him, so a monster may turn to
someone who is not there. Most names, marks and icons over people's heads are
turned off for the film; a few of the game's own still show. Everyone in our camera's
view is drawn, also whom the game's own camera would leave out. Where "Before" and
"After" stand in the corner, two runs of one script are joined, the first with the
mods, or the switch named in the row, off; a line slides from the first to the second,
on some also back (the way `tools/test/before_after_film.js` does it). In the pictures of Pokke's streets, springs,
hollow and cliff too, names and marks are off and the player is not drawn.

| Picture | Scene | Shows |
|---|---|---|
| <img src="video/trailer.webp" alt="Trailer" width="320"><br>`video/trailer.webp` | the scenes below, and `village_crowd` (8,800 to 9,280) | Half a minute of them: the lower lane, the springs, the bridge, the far side of the Farm, what is behind the Guild Hall, a party walking through the Forest and Hills, two hunts, and Pokke from the plaza over the roofs to the lane. The places and the short lines were written in when the clip was cut |
| <img src="video/ba_hall_room.webp" alt="The Guild Hall, before and after" width="320"><br>`video/ba_hall_room.webp` | `hall_seat`, 6,900 to 7,340, a camera path in `PSPRECOMP_MHFU_VIEWS` | The Guild Hall's crowd and firelight. Before: mods off |
| <img src="video/ba_behind_pokke.webp" alt="Pokke from behind, before and after" width="320"><br>`video/ba_behind_pokke.webp` | `village_crowd`, 8,900 to 9,980 (`nt_backs`, `nt_backs2`), and `village_bath`, 9,300 to 9,660, camera paths in `PSPRECOMP_MHFU_VIEWS` | What the PSP's camera never showed: the bridge and the lane beyond it, the back of the hunter's house, the village from above, the cliff by the Farm Lift. Before: mods off |
| <img src="video/ba_behind_hall.webp" alt="Behind the Guild Hall, before and after" width="320"><br>`video/ba_behind_hall.webp` | `hall_seat`, 7,000 to 7,360, a camera path in `PSPRECOMP_MHFU_VIEWS` | The Guild Hall turned round to where the PSP's camera stands: black before (mods off), the dining room after |
| <img src="video/ba_kitchen_wall.webp" alt="The Felyne Kitchen's fourth wall, before and after" width="320"><br>`video/ba_kitchen_wall.webp` | `kitchen_orbit`, 7,000 to 7,360, a camera path in `PSPRECOMP_MHFU_VIEWS` | From the hearth to the side the PSP's camera stood on: open and black before (`PSPRECOMP_MHFU_MAP_LOOK=0`), a wall after, with shelves and the cloth-hung passage to the hunter's house |
| <img src="video/kitchen.webp" alt="The Felyne Kitchen" width="320"><br>`video/kitchen.webp` | `kitchen_orbit` | The Felyne Kitchen |
| <img src="video/dining_room.webp" alt="The dining room" width="320"><br>`video/dining_room.webp` | `hall_seat`, 7,144 to 7,420, a camera path in `PSPRECOMP_MHFU_VIEWS` | The dining room the mod adds, with hunters at the tables, a Felyne waiter and the hearth |
| <img src="video/farm.webp" alt="Pokke Farm" width="320"><br>`video/farm.webp` | the Farm | Pokke Farm by day |
| <img src="video/ba_farm_back.webp" alt="The far side of Pokke Farm, before and after" width="320"><br>`video/ba_farm_back.webp` | `farm_cave` with the player put on the Farm, 8,000 to 8,420, a camera path in `PSPRECOMP_MHFU_VIEWS` | The Farm turned round: the sky painted almost black and no land before (mods off); the bright side's sky, clouds, mountains, wooded shore and water after |
| <img src="video/ba_house_inside.webp" alt="Inside the hunter's house, before and after" width="320"><br>`video/ba_house_inside.webp` | `kitchen_orbit`, 5,000 to 5,420, a camera path in `PSPRECOMP_MHFU_VIEWS` | The hunter's house turned round: black where the PSP's camera stands before (mods off); a wall, a shelf, a hide and an open door on to the village after |
| <img src="video/farm_sword.webp" alt="The great sword in its cave" width="320"><br>`video/farm_sword.webp` | `farm_cave`, 8,640 to 9,010, a test eye | The cave of the great sword; it was complete already |
| <img src="video/hunt_tigrex.webp" alt="A hunt on the snowy peak" width="320"><br>`video/hunt_tigrex.webp` | `fm_tigrex_ku`, 34,626 to 34,962 and 35,370 to 35,934 of one run (the quest "Absolute Power"; `PSPRECOMP_MHFU_GUILD_SEED=9`, `PSPRECOMP_MHFU_FIELD_CLASS=0,6,5`), one `follow` camera | Three hunters of the village and a Tigrex on the peak of the Snowy Mountains, by night: greatsword, dual blades and light bowgun. It roars, and they cover their ears as the player does |
| <img src="video/hunt_blangonga.webp" alt="A hunt in the snow" width="320"><br>`video/hunt_blangonga.webp` | `fm_blangonga2_kp`, 30,616 to 31,060 and 32,548 to 32,902 of one run (the Blangonga's urgent quest; `PSPRECOMP_MHFU_GUILD_SEED=10`, `PSPRECOMP_MHFU_FIELD_CLASS=8,4,1`), one `follow` camera | Three hunters of the village, a Blangonga and its pack in the snow by day: hunting horn, sword and shield, and heavy bowgun |
| <img src="video/hunt_forest.webp" alt="A hunt in the Great Forest" width="320"><br>`video/hunt_forest.webp` | `field_hypnoc`, eight pieces between 17,000 and 19,470 of one run (`PSPRECOMP_MHFU_GUILD_SEED=8`, `PSPRECOMP_MHFU_FIELD_CLASS=7,2,10`), `head`, `face` and `drink` cameras | Three hunters of the village and a Hypnocatrice, close up: long sword, hammer and bow (placed by the test) |
| <img src="video/hunters_exploring.webp" alt="Village hunters on their way through a map" width="320"><br>`video/hunters_exploring.webp` | maps without a quest, parties placed by `PSPRECOMP_MHFU_FIELD_PARTY`: Forest and Hills area 39, 12,834 to 13,278, `lead` camera; Desert area 141, 12,810 to 13,242, a test eye at (5530, 185, 7900); Desert area 147, 14,596 to 14,950, a slow test camera | A party of the village on its way: side by side, at a walk, past the plant-eaters by the river; at a plant in the Desert, where they kneel and gather; and at ore, where all three mine |
| <img src="video/hunt_mountains.webp" alt="A hunt in the Snowy Mountains" width="320"><br>`video/hunt_mountains.webp` | `field_party`, 13,200 to 13,500, cropped | The village's hunters and a Giadrome, from above (placed by the test) |

## Before and after

Two pictures of one place, and a line that slides from the first to the second
and back (`tools/test/before_after.js`). Builds of 2026-12-28. Both runs of a pair have the
same script and the same view, and differ only in the switches named. "Mods off" is
`PSPRECOMP_MHFU_LIVING_WORLD=0`, `_VILLAGE=0`, `_VILLAGE_LANE=0`, `_HALL_ROOM=0` and
`_MAP_LOOK=0`. The light's pairs are one run and one moment, drawn twice
(`PSPRECOMP_MHFU_LIGHTING_PAIR=1`), but for Pokke's, which is two runs.

| Picture | Run, vblank | Shows |
|---|---|---|
| <img src="video/ba_pokke_streets.webp" alt="The streets of the lower lane, before and after" width="320"><br>`video/ba_pokke_streets.webp` | `village_lane_people`, 6,100 to 6,520, a camera path in `PSPRECOMP_MHFU_VIEWS` | Along the lower lane, to the stairs and the upper street. Before: mods off. The PSP's camera never faced this side, so the game has nothing there |
| <img src="video/ba_pokke_springs.webp" alt="The hot springs, before and after" width="320"><br>`video/ba_pokke_springs.webp` | `village_bath`, 9,300 to 9,720, a camera path in `PSPRECOMP_MHFU_VIEWS` | The hot springs, the bathhouse and the stalls. Before: mods off |
| <img src="video/spring_bathers.webp" alt="Bathers in a hot spring" width="320"><br>`video/spring_bathers.webp` | `village_bath`, 9,300 to 9,540, a camera path in `PSPRECOMP_MHFU_VIEWS` | Bathers in one of the great pools, in the game's own innerwear |
| <img src="video/ba_pokke_hollow.webp" alt="The hollow, before and after" width="320"><br>`video/ba_pokke_hollow.webp` | `b8_off` and `b8_on`, 5,016, a test eye (`PSPRECOMP_MHFU_VIEWS`) at (12100, 700, 14500) towards (13800, -600, 13200) | The hollow below the lane. Before: mods off |
| <img src="video/pokke_hollow.webp" alt="The bunkhouse in the hollow" width="320"><br>`video/pokke_hollow.webp` | `village_bath`, 9,300 to 9,660, a camera path in `PSPRECOMP_MHFU_VIEWS` | Along the bunkhouse in the hollow, to the stair up to the lane |
| <img src="video/ba_lift_gully.webp" alt="The Farm Lift's crates over the hollow, before and after" width="320"><br>`video/ba_lift_gully.webp` | `village_crowd`, 9,000 to 9,380, a camera path in `PSPRECOMP_MHFU_VIEWS`, two builds | The mod's hollow with the Farm Lift's crates. Before (commit "what a slow camera showed"): they sink into the grass. After: a gully under them, with a rail |
| <img src="video/ba_pokke_backs.webp" alt="The cliff by the Farm Lift, before and after" width="320"><br>`video/ba_pokke_backs.webp` | `b8_off` and `b8_on`, 5,136, a test eye (`PSPRECOMP_MHFU_VIEWS`) at (12900, 200, 10200) towards (12800, -120, 11055) | The cliff by the Farm Lift: the bridge to the lane, guard rails, and land and sky behind. Before: mods off |
| <img src="video/ba_pokke_crowd.webp" alt="The plaza, before and after" width="320"><br>`video/ba_pokke_crowd.webp` | `village_crowd`, 8,900 to 9,320, a camera path in `PSPRECOMP_MHFU_VIEWS` | The plaza. Before: mods off; after with the Living World, its light too |
| <img src="video/ba_light_pokke.webp" alt="Light in Pokke, before and after" width="320"><br>`video/ba_light_pokke.webp` | `sun_shadows`, about 4,420, two runs, the player not drawn | The game's look and the mod's light, with the sun's shadows |
| <img src="video/ba_light_desert.webp" alt="Light in the Desert, before and after" width="320"><br>`video/ba_light_desert.webp` | `sun_hunt`, 25,200 | The same in the Desert |
| <img src="video/ba_light_forest.webp" alt="Light in the Great Forest, before and after" width="320"><br>`video/ba_light_forest.webp` | `field_hypnoc`, 20,000 | The same in the Great Forest, by day, the player and a hunter of the village at a Hypnocatrice (no sun's shadows there) |
| <img src="video/ba_keys.webp" alt="Buttons in a menu, before and after" width="320"><br>`video/ba_keys.webp` | `key_caps`, 10,640 | The smith's list. Before: `PSPRECOMP_MHFU_KEY_CAPS=0` |
| <img src="video/ba_see_through.webp" alt="A post before the hunter, before and after" width="320"><br>`video/ba_see_through.webp` | `fade_in_way`, 7,940, cropped | A gate post between the camera and the hunter. Before: `PSPRECOMP_MHFU_FADE=0` |

## Monster Hunter Freedom Unite (ULUS-10391 v1.01)

Build: commit 98468e7 unless noted. Scenarios: `profiles/mhfu/test/regress.psd1`.

| Image | Scenario, vblank | Shows |
|---|---|---|
| <a href="mhfu/newgame_12400_village_opening.png"><img src="mhfu/newgame_12400_village_opening.png" alt="newgame 12400 village opening" width="320"></a><br>`mhfu/newgame_12400_village_opening.png` | `newgame`, 12,400 | After character creation and the first save: the opening scene in Pokke Village |
| <a href="mhfu/quest1_18270_carve.png"><img src="mhfu/quest1_18270_carve.png" alt="quest1 18270 carve" width="320"></a><br>`mhfu/quest1_18270_carve.png` | `quest1`, 18,270 | First training quest: a Popo carved, "Raw Meat obtained." |
| <a href="mhfu/quest1_20700_objective_cleared.png"><img src="mhfu/quest1_20700_objective_cleared.png" alt="quest1 20700 objective cleared" width="320"></a><br>`mhfu/quest1_20700_objective_cleared.png` | `quest1`, 20,700 | Back at camp, the meat delivered: "Objective cleared!" |
| <a href="mhfu/questend1_24000_reward_noise_bug.png"><img src="mhfu/questend1_24000_reward_noise_bug.png" alt="questend1 24000 reward noise bug" width="320"></a><br>`mhfu/questend1_24000_reward_noise_bug.png` | run `questend1`, 24,000 (build of 2026-12-09, before 98468e7) | The reward menu works, but its background rendered as noise: a bug fixed on 2026-12-10. Shown at 240×136 because noise doesn't compress |
| <a href="mhfu/quest1_23600_results.png"><img src="mhfu/quest1_23600_results.png" alt="quest1 23600 results" width="320"></a><br>`mhfu/quest1_23600_results.png` | `quest1`, 23,600 | Quest Results: "Quest Cleared, Basic Training - Basics", reward 150z |
| <a href="mhfu/quest1_24800_save_prompt.png"><img src="mhfu/quest1_24800_save_prompt.png" alt="quest1 24800 save prompt" width="320"></a><br>`mhfu/quest1_24800_save_prompt.png` | `quest1`, 24,800 | "Would you like to save?" after the quest (Yes is chosen next) |
| <a href="mhfu/quest1_25900_training_school.png"><img src="mhfu/quest1_25900_training_school.png" alt="quest1 25900 training school" width="320"></a><br>`mhfu/quest1_25900_training_school.png` | `quest1`, 25,900 | After saving, back at the Training School: "You're back, huh?" |
| <a href="mhfu/kitchen_natural.jpg"><img src="mhfu/kitchen_natural.jpg" alt="kitchen natural" width="320"></a><br>`mhfu/kitchen_natural.jpg` | `gran_e`, `gran_kit2` | The Felyne Granny outside the house hires out chefs, then the Felyne Kitchen intro and its Order Food menu (no test pokes) |
| <a href="mhfu/farm_natural.jpg"><img src="mhfu/farm_natural.jpg" alt="farm natural" width="320"></a><br>`mhfu/farm_natural.jpg` | `farm_d`, `farm_e` | The farm man's Renovate menu, "Go to Pokke Farm", and the farm's intro (no test pokes) |
| <a href="mhfu/treasure.jpg"><img src="mhfu/treasure.jpg" alt="treasure" width="320"></a><br>`mhfu/treasure.jpg` | `hn_d`, `tres_b`, `tres_c`, `tres_gath`, `tres_give` | Treshi in the Guild Hall, the treasure quest card, departure, gathering, and treasure handed in at camp for 13000 points |
| <a href="mhfu/treasure_end.jpg"><img src="mhfu/treasure_end.jpg" alt="treasure end" width="320"></a><br>`mhfu/treasure_end.jpg` | `tres_end` | The treasure quest at its time limit: rewards, score screens (13000 points, High Score Updated), back in the Guild Hall |
| <a href="mhfu/comrade.jpg"><img src="mhfu/comrade.jpg" alt="comrade" width="320"></a><br>`mhfu/comrade.jpg` | `kit_kchg`, `kit_conv`, `kit_act`, `cm_ore`, `cmh_ore`, `kit_save` | Kitchen Board Change → chef becomes a comrade (cutscene), partner set on the Comrade Board, Tap on a Volcano quest and in the Shogun Ceanataur fight, bed save |
| <a href="mhfu/bowguns_gestures.jpg"><img src="mhfu/bowguns_gestures.jpg" alt="bowguns gestures" width="320"></a><br>`mhfu/bowguns_gestures.jpg` | `bf_o`, `bh_fire`, `bl_hunt`, `gs_hunt`, `gest` | Light and heavy bowgun firing with ○, a light-bowgun shot killing a Popo, the Great Sword kill, the gesture list and Wave |
| <a href="mhfu/widescreen.jpg"><img src="mhfu/widescreen.jpg" alt="widescreen" width="320"></a><br>`mhfu/widescreen.jpg` | `ws_off`, `ws_on` | 21:9 window (1904x816): left without WidenProjection (3D stretched), right with it (proportions kept, more scene at the sides) |
| <a href="mhfu/mouse_camera.jpg"><img src="mhfu/mouse_camera.jpg" alt="mouse camera" width="320"></a><br>`mhfu/mouse_camera.jpg` | `mlook2`, `mlook` | The camera turning around the hunter from a scripted mouse turn (`PSPRECOMP_LOOK_FILE`) |
| <a href="mhfu/house_backs.jpg"><img src="mhfu/house_backs.jpg" alt="house backs" width="320"></a><br>`mhfu/house_backs.jpg` | `spot_mid`, 4,739; `spot_gate`, 4,701 | The hunter's house from behind with the free camera: above as the game built it (`PSPRECOMP_MHFU_MAP_LOOK=0`), below with the added backs |
| <a href="mhfu/house_backs_fade.jpg"><img src="mhfu/house_backs_fade.jpg" alt="house backs fade" width="320"></a><br>`mhfu/house_backs_fade.jpg` | `nudge_square`, 5,321, 5,327, 5,333, 5,345 | A shop's back fading in as the camera turns from the game's own view (first picture: that view, unchanged) |
| <a href="mhfu/pokke_crowd.jpg"><img src="mhfu/pokke_crowd.jpg" alt="Pokke crowd" width="320"></a><br>`mhfu/pokke_crowd.jpg` | `village_crowd`, 9,400 (build of 2026-12-22) | The livelier Pokke Village: more people than the game's own limit of 20 |
| <a href="mhfu/pokke_talk.jpg"><img src="mhfu/pokke_talk.jpg" alt="A hunter talks about a new armour set" width="320"></a><br>`mhfu/pokke_talk.jpg` | run `tk_n`, 6,240 (build of 2026-12-22) | A hunter of the mod in the plaza talks about the set they wear: a Kut-Ku set, 8000z. The lines come from what the simulation recorded of the speaker (`PSPRECOMP_MHFU_LIVING_WORLD=1`) |
| <a href="mhfu/field_party.jpg"><img src="mhfu/field_party.jpg" alt="Three hunters of the mod and a Giadrome, the player running in" width="320"></a><br>`mhfu/field_party.jpg` | run `pi_v`, 13,185 (build of 2026-12-23) | A party the simulation sent out, met on the training quest: one is thrown to the ground by the Giadrome, two are still at it, the player (foreground) runs in (`PSPRECOMP_MHFU_LIVING_WORLD=1`, the party placed by `PSPRECOMP_MHFU_FIELD_PARTY`, the monster brought into the area by `PSPRECOMP_MHFU_SUMMON`) |
| <a href="mhfu/field_party_2.jpg"><img src="mhfu/field_party_2.jpg" alt="The party swings at the Giadrome" width="320"></a><br>`mhfu/field_party_2.jpg` | run `pi_v`, 15,030 | The same fight later on, seen past the player (snowed up in the foreground) |
| <a href="mhfu/field_tigrex.jpg"><img src="mhfu/field_tigrex.jpg" alt="Two hunters of the mod and the player under a Tigrex on the snowy peak" width="320"></a><br>`mhfu/field_tigrex.jpg` | run `fm_tigrex`, 36,400 (build of 2026-12-23) | The party after the Tigrex of the urgent quest "Absolute Power", at night on the peak: one hunter at its leg, one coming with the great sword, the player in the middle (party placed by `PSPRECOMP_MHFU_FIELD_PARTY`; the player led there by the test autopilot) |
| <a href="mhfu/pokke_hills.jpg"><img src="mhfu/pokke_hills.jpg" alt="The added hills behind Pokke and its clouds, before and after" width="320"></a><br>`mhfu/pokke_hills.jpg` | free camera, three views, each with two builds (2026-12-30 and 2026-12-31) | Left before, right after: the hill behind the bell tower without its even stripes, the rock west of the lane no longer drawn out into streaks, and the clouds without the grey line our soft shadows drew where two panels of sky meet |
| <a href="mhfu/moon_shadows.jpg"><img src="mhfu/moon_shadows.jpg" alt="A hunter on the Desert's sand by night: no shadow, and one that falls away from the moon" width="320"></a><br>`mhfu/moon_shadows.jpg` | roaming run, quest 10307, 21,400, one moment twice (build of 2026-12-30) | The Desert by night. Left without, right with the moonlight's shadows: the moon stands at the upper left, the shadow falls the other way |
| <a href="mhfu/light_shaft.jpg"><img src="mhfu/light_shaft.jpg" alt="The Desert's gorge: a black spike, and the shaft of light it was meant to be" width="320"></a><br>`mhfu/light_shaft.jpg` | roaming run, quest 10103, 15,000 (builds of 2026-12-30), the light as in the game | A fault of the renderer's: the shaft of light was drawn solid, a black spike (left); laid on top of the picture as the game asks (right) |
| <a href="mhfu/monster_shadow.jpg"><img src="mhfu/monster_shadow.jpg" alt="The round shadow of a Blangonga on a slope: cut by a straight line, and whole" width="320"></a><br>`mhfu/monster_shadow.jpg` | run `fm_blangonga2`, 31,810 and 30,530 (build of 2026-12-29) | The round shadow under a Blangonga on a slope. Left, the game's flat card, which the hill cuts off; right, the same moment with the shadow laid on the ground (`PSPRECOMP_MHFU_LIGHTING_PAIR=ground`) |
| <a href="mhfu/field_hypnoc.jpg"><img src="mhfu/field_hypnoc.jpg" alt="Three hunters of the mod and a Hypnocatrice in the Great Forest" width="320"></a><br>`mhfu/field_hypnoc.jpg` | `field_hypnoc`, 17,456, cropped, from above (build of 2026-12-28) | Three hunters of the village and a Hypnocatrice coming down, placed there by the test; the player is not drawn, and the game's display is turned off for the picture (`PSPRECOMP_MHFU_POKE=0x6B51C:01,0x6B51D:01`) |
| <a href="mhfu/field_archers.jpg"><img src="mhfu/field_archers.jpg" alt="A shot bursts on a Giadrome, an archer in front" width="320"></a><br>`mhfu/field_archers.jpg` | from a film of 2026-12-23 | Archers and gunners of the mod against a Giadrome: a shot bursts on it |
| <a href="mhfu/field_weapons.jpg"><img src="mhfu/field_weapons.jpg" alt="Three hunters of the mod with their weapons on their backs" width="320"></a><br>`mhfu/field_weapons.jpg` | from a film of 2026-12-23 | They put their weapons away with the player's motions before they travel (the caption is ours) |
| <a href="mhfu/hall_dining_room.jpg"><img src="mhfu/hall_dining_room.jpg" alt="The dining room behind the Guild Hall, four views" width="320"></a><br>`mhfu/hall_dining_room.jpg` | runs `bl1`, `bl2`, and `hall_cook`, 7,890 (build of 2026-12-23) | The room the mod adds behind the Guild Hall: the hearth and tables with hunters eating, the view from the door, and the Felyne cook talking. Built at run time from the hall's own pieces |
| <a href="mhfu/hall_seat.jpg"><img src="mhfu/hall_seat.jpg" alt="The player sits at two tables of the dining room" width="320"></a><br>`mhfu/hall_seat.jpg` | runs `sa`, 7,650, and `se2`, 7,740 (build of 2026-12-23) | The player (name Hunter) sits at two of the tables the mod adds, with the hall's own sitting |
| <a href="mhfu/hall_box.jpg"><img src="mhfu/hall_box.jpg" alt="Hunters at the Guild Hall's item box, four views" width="320"></a><br>`mhfu/hall_box.jpg` | `hall_box`, 9,080, 9,480 and 9,720; run `bxp`, 9,000 (build of 2026-12-24) | Two of the mod's hunters kneel at the hall's item box in turn and leave on a quest; with the player at the box they wait |
| <a href="mhfu/mods_menu.jpg"><img src="mhfu/mods_menu.jpg" alt="MODS in the Game Menu and its page" width="320"></a><br>`mhfu/mods_menu.jpg` | runs `mm1`, 2,500, and `mods_menu`, 2,700 (build of 2026-12-24) | MODS in the Game Menu, and its page: two mods, each active or inactive |
| <a href="mhfu/shop_walls.jpg"><img src="mhfu/shop_walls.jpg" alt="The item shop from the side, without and with the added pieces" width="320"></a><br>`mhfu/shop_walls.jpg` | camera run by the shops, 5,240 (build of 2026-12-24), left with `PSPRECOMP_MHFU_MAP_LOOK=0` | The side of the item shop the game never shows: left as the game has it, right with the added roof and the missing third of the wall |
| <a href="mhfu/look_round.jpg"><img src="mhfu/look_round.jpg" alt="Three faults before and after" width="320"></a><br>`mhfu/look_round.jpg` | camera runs in the hall and the lower lane (builds of 2026-12-24), top left with `PSPRECOMP_MHFU_MAP_LOOK=0`, bottom left with `PSPRECOMP_MHFU_VILLAGE_SHADOWS=0` | Left before, right after: papers against the quest board, the hill behind the village goes on, no shadows without people |
| <a href="mhfu/pokke_hollow.jpg"><img src="mhfu/pokke_hollow.jpg" alt="The hollow under the lower lane" width="320"></a><br>`mhfu/pokke_hollow.jpg` | walks and views of 2026-12-25 (`village_hollow` walks the same way) | The hollow, our own land below the lower lane: the bunkhouse and its hunters, the well and the guesthouse, and all of it from outside |
| <a href="mhfu/pokke_top_street.jpg"><img src="mhfu/pokke_top_street.jpg" alt="The top street of the lower lane" width="320"></a><br>`mhfu/pokke_top_street.jpg` | views and the walk `village_top`, 2026-12-25 | The top street, on our own land above the lane: from outside, and as the game's own camera shows it, with one who lives there on the bench |
| <a href="mhfu/pokke_cottages.jpg"><img src="mhfu/pokke_cottages.jpg" alt="Hunters at their cottages" width="320"></a><br>`mhfu/pokke_cottages.jpg` | walks of 2026-12-25 (`village_cottages` walks to the second) | Pokke's own hunters at home: on the top street one sees to the gear while the other looks on; by the great bow two talk before their door |
| <a href="mhfu/key_buttons.jpg"><img src="mhfu/key_buttons.jpg" alt="The player's keys in the game's prompts" width="320"></a><br>`mhfu/key_buttons.jpg` | runs of 2026-12-25 (`key_caps`, `item_bar`) | The player's own keys where the game drew PSP buttons, drawn by our code; a helmet and a sword at the smith's, turned with the mouse; the item bar on a hunt |
| <a href="mhfu/stalls.jpg"><img src="mhfu/stalls.jpg" alt="stalls" width="320"></a><br>`mhfu/stalls.jpg` | `village_stall` and two runs like it, 2026-12-24 | Three of the Lower Lane's stalls open for business: the game's own store menu with what lies on each counter |
| <a href="mhfu/smithy_and_door.jpg"><img src="mhfu/smithy_and_door.jpg" alt="The lane's smithy and the hall's new way in" width="320"></a><br>`mhfu/smithy_and_door.jpg` | camera run, `village_smith` and a run into the hall, 2026-12-24 | The smithy by the bridge, its smith with the game's own forging menu, and the player come in by the Guild Hall's new door |
| <a href="mhfu/see_through.jpg"><img src="mhfu/see_through.jpg" alt="A banner, a fence and a gate post in front of the hunter, solid and see-through" width="320"></a><br>`mhfu/see_through.jpg` | `village_bath` with the view turning, and `fade_in_way`, 2026-12-26; above with `PSPRECOMP_MHFU_FADE=0` | What stands between the camera and the player's hunter: above solid, below drawn see-through round him |
| <a href="mhfu/hall_crowd.jpg"><img src="mhfu/hall_crowd.jpg" alt="The Guild Hall with more hunters than the game allows" width="320"></a><br>`mhfu/hall_crowd.jpg` | run `hall_crowd`, 7,100 (build of 2026-12-24) | The dining room with 8 hunters more than before: 25 to 28 people in the two rooms, where the game holds 20 |
| <a href="mhfu/pokke_hunters.jpg"><img src="mhfu/pokke_hunters.jpg" alt="Hunters in the plaza of Pokke in fur armour, weapons on their backs" width="320"></a><br>`mhfu/pokke_hunters.jpg` | `village_guild_gear`, 8,500 (build of 2026-12-23) | Most hunters wear plain armour that suits the place, here Pokke's own Mafumofu, and carry the weapon they hunt with |
| <a href="mhfu/hall_talk.jpg"><img src="mhfu/hall_talk.jpg" alt="A hunter talks in the Guild Hall" width="320"></a><br>`mhfu/hall_talk.jpg` | run `tk_hall4`, 7,560 (build of 2026-12-22) | The same in the Guild Hall, in a Conga set |
| <a href="mhfu/pokke_talk_stall.jpg"><img src="mhfu/pokke_talk_stall.jpg" alt="A stall keeper talks" width="320"></a><br>`mhfu/pokke_talk_stall.jpg` | run `film_tour3`, about 6,920 (build of 2026-12-22) | A stall keeper in the lower lane, in the game's own talk box |
| <a href="mhfu/pokke_lower_lane.jpg"><img src="mhfu/pokke_lower_lane.jpg" alt="Pokke lower lane" width="320"></a><br>`mhfu/pokke_lower_lane.jpg` | run `film_tour3`, about 6,050 (build of 2026-12-22) | The lower lane, a street of our own beside the village, with its stalls and stream |
| <a href="mhfu/pokke_hot_springs.jpg"><img src="mhfu/pokke_hot_springs.jpg" alt="Pokke hot springs" width="320"></a><br>`mhfu/pokke_hot_springs.jpg` | run `film_tour3`, about 8,470 (build of 2026-12-22) | The hot springs below the great steps, with the bathhouse and a kept stall |
| <a href="mhfu/pokke_hot_spring_pool.jpg"><img src="mhfu/pokke_hot_spring_pool.jpg" alt="Pokke hot spring pool" width="320"></a><br>`mhfu/pokke_hot_spring_pool.jpg` | `village_bath`, 7,290 (build of 2026-12-22) | The hunter and two bathers in the first pool. The water and steam are the game's own materials |
| <a href="mhfu/pokke_stair_springs.jpg"><img src="mhfu/pokke_stair_springs.jpg" alt="Pokke stair springs" width="320"></a><br>`mhfu/pokke_stair_springs.jpg` | run `cc_a`, 7,050 (build of 2026-12-22) | Stone basins of hot water step down beside a staircase into a stream; two visitors sit in them, a keepsake stall stands above |
| <a href="mhfu/pokke_great_steps.jpg"><img src="mhfu/pokke_great_steps.jpg" alt="Pokke great steps" width="320"></a><br>`mhfu/pokke_great_steps.jpg` | run `film_tour3`, about 7,640 (build of 2026-12-22) | The great steps: a stone stairway down to the hot springs, stalls and visitors on the landings on one side, big pools on their own terraces on the other |
| <a href="mhfu/story_tigrex.jpg"><img src="mhfu/story_tigrex.jpg" alt="A hunter talks about a Tigrex" width="320"></a><br>`mhfu/story_tigrex.jpg` | `hall_talk`, 7,600 (build of 2026-12-28) | Piers in the Guild Hall, about the hunt the simulation sent them on |
| <a href="mhfu/story_wagon.jpg"><img src="mhfu/story_wagon.jpg" alt="Herbs for 19z at a stall" width="320"></a><br>`mhfu/story_wagon.jpg` | `village_prices`, 8,190 (build of 2026-12-28) | A Herb for 19z instead of 20z after the hunters' win in the Forest and Hills |
| <a href="mhfu/story_fangs.jpg"><img src="mhfu/story_fangs.jpg" alt="Congalala Fangs for 1540z" width="320"></a><br>`mhfu/story_fangs.jpg` | `village_wanted`, 7,000 (build of 2026-12-28) | A hunter pays double for a part they need (the five fangs were put in the pouch by the test) |
| <a href="mhfu/gallery_movies.jpg"><img src="mhfu/gallery_movies.jpg" alt="gallery movies" width="320"></a><br>`mhfu/gallery_movies.jpg` | `gall_all` | Gallery entries from a late save: PMF movies (top left two, bottom row) and in-engine Ecology scenes |
| <a href="mhfu/gather_tools.jpg"><img src="mhfu/gather_tools.jpg" alt="gather tools" width="320"></a><br>`mhfu/gather_tools.jpg` | `snow_m2`, `snow_bug2`, `det_x` | Mining (Iron Ore, pickaxe), bug catching (Bitterbug, Royal Rhino, bugnet) and fishing (cast, hook, "You caught a Bomb Arrowana") in the Snowy Mountains |
| <a href="mhfu/aim_bow.jpg"><img src="mhfu/aim_bow.jpg" alt="aim bow" width="320"></a><br>`mhfu/aim_bow.jpg` | `aim_bow_a` | The ranged aim bot: a bow (Hunter's Bow I) held on a Popo every frame by `aim_at`, arrows landing from one spot (`PSPRECOMP_HUNT_AIM`) |
| <a href="mhfu/pokke_photo_fixes.jpg"><img src="mhfu/pokke_photo_fixes.jpg" alt="Six places in Pokke before and after" width="320"></a><br>`mhfu/pokke_photo_fixes.jpg` | left: photos from a play session, 2026-12-24; right: the same eyes, `PSPRECOMP_MHFU_VIEWS` | The background behind the pond, the bridge, the Farm Lift from two sides, a shop's wall, and guard rails on the open edge |
| <a href="mhfu/pokke_rails.jpg"><img src="mhfu/pokke_rails.jpg" alt="Four places in Pokke without and with guard rails" width="320"></a><br>`mhfu/pokke_rails.jpg` | `rn_gp1` (before) and `rn_gp16`, vblanks 4,330 to 4,438, four test eyes (`PSPRECOMP_MHFU_VIEWS`), player and signs left out | Places where one could walk to an edge with nothing before it, found by `profiles/mhfu/tools/open_edges.js`: the mound over the road, the Farm Lift's plank walk and pit, the landing over the pond |

## Coded Arms (ULUS-10019)

Build: commit 98468e7. Scenarios: `profiles/codedarms/test/regress.psd1`.

| Image | Scenario, vblank | Shows |
|---|---|---|
| <a href="codedarms/training_2000_menu.png"><img src="codedarms/training_2000_menu.png" alt="training 2000 menu" width="320"></a><br>`codedarms/training_2000_menu.png` | `training`, 2,000 | Save loaded; the Sector 00 Training briefing before the level loads |
| <a href="codedarms/training_6400_in_level.png"><img src="codedarms/training_6400_in_level.png" alt="training 6400 in level" width="320"></a><br>`codedarms/training_6400_in_level.png` | `training`, 6,400 | In the training level after the Lua probe spawned enemies and the scripted walk |
| <a href="codedarms/fireworks.jpg"><img src="codedarms/fireworks.jpg" alt="fireworks" width="320"></a><br>`codedarms/fireworks.jpg` | run `fireworks`, 4,600 (2026-12-28) | The `fireworks` mod ([a first mod](../YOUR_FIRST_MOD.md)) in the training level. The same run without the command shows no sparks |

## Coded Arms × Dragon Age: Origins (crossover mods)

Captured in December 2026 with the mods in `profiles/codedarms/mods/`
(`dao_dragon`, `ca_puppets`): frames of the two films above, and captures
from the development sessions of 7–8 December. Dragon Age content
(models, animations, the Mountain Top level, sounds) was loaded at run time
from a locally installed copy of the game; no Dragon Age files are in this
repository. Dragon Age: Origins belongs to Electronic Arts / BioWare.

| Image | Shows |
|---|---|
| <a href="codedarms/dao_dragon_soldiers.jpg"><img src="codedarms/dao_dragon_soldiers.jpg" alt="dao dragon soldiers" width="320"></a><br>`codedarms/dao_dragon_soldiers.jpg` | The High Dragon and Dragon Age soldiers fighting in a Dragon Age level, with the Coded Arms HUD and pistol (from `film_dragon6`) |
| <a href="codedarms/dao_dragon_fire.jpg"><img src="codedarms/dao_dragon_fire.jpg" alt="dao dragon fire" width="320"></a><br>`codedarms/dao_dragon_fire.jpg` | The dragon breathing fire, a mod sprite effect using Dragon Age's flame texture (from `film_dragon6`) |
| <a href="codedarms/dao_dragon_war.jpg"><img src="codedarms/dao_dragon_war.jpg" alt="dao dragon war" width="320"></a><br>`codedarms/dao_dragon_war.jpg` | "Dragon War" scenario: the dragon against an army of soldiers on the mountain |
| <a href="codedarms/dao_puppets_retarget.jpg"><img src="codedarms/dao_puppets_retarget.jpg" alt="dao puppets retarget" width="320"></a><br>`codedarms/dao_puppets_retarget.jpg` | Coded Arms soldier models playing retargeted Dragon Age animations (labels above each); a Dragon Age soldier on the left plays the original |
| <a href="codedarms/dao_darkspawn_horde.jpg"><img src="codedarms/dao_darkspawn_horde.jpg" alt="dao darkspawn horde" width="320"></a><br>`codedarms/dao_darkspawn_horde.jpg` | Ferelden soldiers against a darkspawn horde, hurlocks and genlocks (from `film_horde5`) |
| <a href="codedarms/dao_archers.jpg"><img src="codedarms/dao_archers.jpg" alt="dao archers" width="320"></a><br>`codedarms/dao_archers.jpg` | Archers with Dragon Age bows and quivers; the horde in the distance |
