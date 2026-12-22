# Evidence screenshots

Screenshots kept as proof of claims in the README and the journals. Each one
was taken automatically by a scripted test run (`tools/test/run_game.ps1`)
at a fixed frame (vblank), then shrunk to the PSP's 480×272 with
`tools/test/shrink_png.js`. Runs are deterministic: the same build and
script reach the same frame, so each image can be reproduced with your own
copy of the game.

Exception: the Dragon Age crossover images at the end are development
captures (1280×720 JPEG), not scripted test frames.

Rules (enforced by `tools/publish_check.js`): only here, at most 300 KB each,
each listed below. No video, no asset dumps, no full-size captures. Game
images belong to their publishers and are shown only to document what this
project's code does.

## Monster Hunter Freedom Unite (ULUS-10391 v1.01)

Build: commit 98468e7 unless noted. Scenarios: `profiles/mhfu/test/regress.psd1`.

| Image | Scenario, vblank | Shows |
|---|---|---|
| `mhfu/newgame_12400_village_opening.png` | `newgame`, 12,400 | After character creation and the first save: the opening scene in Pokke Village |
| `mhfu/quest1_18270_carve.png` | `quest1`, 18,270 | First training quest: a Popo carved, "Raw Meat obtained." |
| `mhfu/quest1_20700_objective_cleared.png` | `quest1`, 20,700 | Back at camp, the meat delivered: "Objective cleared!" |
| `mhfu/questend1_24000_reward_noise_bug.png` | run `questend1`, 24,000 (build of 2026-12-09, before 98468e7) | The reward menu works, but **its background renders as noise: an open bug**. Shown at 240×136 because noise doesn't compress |
| `mhfu/quest1_23600_results.png` | `quest1`, 23,600 | Quest Results: "Quest Cleared, Basic Training - Basics", reward 150z |
| `mhfu/quest1_24800_save_prompt.png` | `quest1`, 24,800 | "Would you like to save?" after the quest (Yes is chosen next) |
| `mhfu/quest1_25900_training_school.png` | `quest1`, 25,900 | After saving, back at the Training School: "You're back, huh?" |
| `mhfu/kitchen_natural.jpg` | `gran_e`, `gran_kit2` | The Felyne Granny outside the house hires out chefs, then the Felyne Kitchen intro and its Order Food menu (no test pokes) |
| `mhfu/farm_natural.jpg` | `farm_d`, `farm_e` | The farm man's Renovate menu, "Go to Pokke Farm", and the farm's intro (no test pokes) |
| `mhfu/treasure.jpg` | `hn_d`, `tres_b`, `tres_c`, `tres_gath`, `tres_give` | Treshi in the Guild Hall, the treasure quest card, departure, gathering, and treasure handed in at camp for 13000 points |
| `mhfu/treasure_end.jpg` | `tres_end` | The treasure quest at its time limit: rewards, score screens (13000 points, High Score Updated), back in the Guild Hall |
| `mhfu/comrade.jpg` | `kit_kchg`, `kit_conv`, `kit_act`, `cm_ore`, `cmh_ore`, `kit_save` | Kitchen Board Change → chef becomes a comrade (cutscene), partner set on the Comrade Board, Tap on a Volcano quest and in the Shogun Ceanataur fight, bed save |
| `mhfu/bowguns_gestures.jpg` | `bf_o`, `bh_fire`, `bl_hunt`, `gs_hunt`, `gest` | Light and heavy bowgun firing with ○, a light-bowgun shot killing a Popo, the Great Sword kill, the gesture list and Wave |
| `mhfu/widescreen.jpg` | `ws_off`, `ws_on` | 21:9 window (1904x816): left without WidenProjection (3D stretched), right with it (proportions kept, more scene at the sides) |
| `mhfu/mouse_camera.jpg` | `mlook2`, `mlook` | The camera turning around the hunter from a scripted mouse turn (`PSPRECOMP_LOOK_FILE`) |
| `mhfu/house_backs.jpg` | `spot_mid`, 4,739; `spot_gate`, 4,701 | The hunter's house from behind with the free camera: above as the game built it (`PSPRECOMP_MHFU_MAP_LOOK=0`), below with the added backs |
| `mhfu/house_backs_fade.jpg` | `nudge_square`, 5,321, 5,327, 5,333, 5,345 | A shop's back fading in as the camera turns from the game's own view (first picture: that view, unchanged) |
| `mhfu/gallery_movies.jpg` | `gall_all` | Gallery entries from a late save: PMF movies (top left two, bottom row) and in-engine Ecology scenes |
| `mhfu/gather_tools.jpg` | `snow_m2`, `snow_bug2`, `det_x` | Mining (Iron Ore, pickaxe), bug catching (Bitterbug, Royal Rhino, bugnet) and fishing (cast, hook, "You caught a Bomb Arrowana") in the Snowy Mountains |
| `mhfu/aim_bow.jpg` | `aim_bow_a` | The ranged aim bot: a bow (Hunter's Bow I) held on a Popo every frame by `aim_at`, arrows landing from one spot (`PSPRECOMP_HUNT_AIM`) |

## Coded Arms (ULUS-10019)

Build: commit 98468e7. Scenarios: `profiles/codedarms/test/regress.psd1`.

| Image | Scenario, vblank | Shows |
|---|---|---|
| `codedarms/training_2000_menu.png` | `training`, 2,000 | Save loaded; the Sector 00 Training briefing before the level loads |
| `codedarms/training_6400_in_level.png` | `training`, 6,400 | In the training level after the Lua probe spawned enemies and the scripted walk |

## Coded Arms × Dragon Age: Origins (crossover mods)

Captured during development sessions, 7–8 December 2026, with the mods in
`profiles/codedarms/mods/` (`dao_dragon`, `ca_puppets`). Dragon Age content
(models, animations, the Mountain Top level, sounds) was loaded at run time
from a locally installed copy of the game; no Dragon Age files are in this
repository. Dragon Age: Origins belongs to Electronic Arts / BioWare.

| Image | Shows |
|---|---|
| `codedarms/dao_dragon_soldiers.jpg` | The High Dragon and Dragon Age soldiers fighting in a Dragon Age level, with the Coded Arms HUD and pistol |
| `codedarms/dao_dragon_fire.jpg` | The dragon breathing fire (a mod sprite effect using Dragon Age's flame texture) |
| `codedarms/dao_dragon_war.jpg` | "Dragon War" scenario: the dragon against an army of soldiers on the mountain |
| `codedarms/dao_puppets_retarget.jpg` | Coded Arms soldier models playing retargeted Dragon Age animations (labels above each); a Dragon Age soldier on the left plays the original |
| `codedarms/dao_darkspawn_horde.jpg` | Ferelden soldiers against a darkspawn horde (hurlocks and genlocks); unit counts at the top |
| `codedarms/dao_archers.jpg` | Archers with Dragon Age bows and quivers; the horde in the distance |
