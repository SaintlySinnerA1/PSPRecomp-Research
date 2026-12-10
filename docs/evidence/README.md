# Evidence screenshots

Screenshots kept as proof of claims in the README and the journals. Each one
was taken automatically by a scripted test run (`tools/test/run_game.ps1`)
at a fixed frame (vblank), then shrunk to the PSP's 480×272 with
`tools/test/shrink_png.js`. Runs are deterministic: the same build and
script reach the same frame, so each image can be reproduced with your own
copy of the game.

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

## Coded Arms (ULUS-10019)

Build: commit 98468e7. Scenarios: `profiles/codedarms/test/regress.psd1`.

| Image | Scenario, vblank | Shows |
|---|---|---|
| `codedarms/training_2000_menu.png` | `training`, 2,000 | Save loaded; the Sector 00 Training briefing before the level loads |
| `codedarms/training_6400_in_level.png` | `training`, 6,400 | In the training level after the Lua probe spawned enemies and the scripted walk |
