# MHFU: what "100% done" means

The goal: the whole game playable natively, start to finish, as on a PSP.
This is the checklist; the journal ([LEARNINGS.md](LEARNINGS.md)) says how
each item was done. Keep it current.

✅ verified (test or played) · 🟡 partly works / open bug · ⬜ not checked yet · ➖ out of scope for now

"Verified" means a scripted regression (`test/regress.psd1`) where possible.
Some items (feel, long play sessions) need a person to play.

## 1. Boot, menus, saves
| Item | State | Notes |
|---|---|---|
| Language select, logos, title, Game Menu | ✅ | `newgame` scenario |
| Character creation, name entry (OSK) | ✅ | name auto-accepted (`MHFU_OSK_TEXT`) |
| New save, save at the bed, Continue | ✅ | `save_village` |
| Saving after a quest | ✅ | `quest1` |
| Data Install (`ULUS10391DAT`) | 🟡 | install completes (183 files, 605 MB) and the option turns ON once saves carry PARAM.SFO (2026-12-10); the ON is lost at "Save Game Settings" and the game never reads the installed files. Little value on PC (it only shortens UMD loads) |
| Options menu (sound, controls, display) | ✅ | opens from the Game Menu, Right toggles (Quick Continue ON), "Save Game Settings" saves (2026-12-10) |
| Importing a Freedom 2 save | ➖ | |

## 2. Village and hubs
| Item | State | Notes |
|---|---|---|
| Pokke Village, free movement, talking to NPCs | ✅ | Elder, Training School |
| Shops, Smithy (forge and upgrade), Item Box | 🟡 | Item Box (Put In, Take Out, Change Equipment) and the general store (talk, Buy/Sell/Buy to Box, Buy list) work (2026-12-10). Smithy (Equipment Shop stall, 11365, 9415): ~20 ✕ of first-visit talk, then Weaponcraft / Armorcraft / Decorations, weapon groups and the craft list. Buying works (`buy`: Herb, 257z → 237z) and forging works (`craft`: Buster Sword from 3 Iron Ore + 500z, then equipped), 2026-12-10. Armor and upgrades untested |
| Farm, Felyne Kitchen, Felyne Comrades | ⬜ | Still locked after the first Elder quest: two "??????" entries left in Select Destination (2026-12-10). Needs more story progress or a progressed save |
| Village Elder quests (offline quest board) | 🟡 | after Beginner Training (save `runs/save_trained`, quest1's save) the Elder gives 1500z and opens the quest levels LV★ to LV★★★★★★ (2026-12-10; the stars needed two fixes). "Mountain Herb Picking" taken and departed: the gate's □ "Depart on a Quest" loads the Snowy Mountains camp with "Time limit: 50 min." (regression `elderquest`), and cleared by delivering 10 Mountain Herbs at the camp red box (regression `deliver`, test pouch). LV★ has 5 quests: 1, 2 (Anteka Antlers) and 4 (Popo Tongues, night map) cleared by delivery; 3 (Hunt the Carnivore!, 5 Giaprey) cleared by the autopilot after climbing ledges into the ice caves 92/93/94 (2026-12-11). 5 (Slay the Blangos!, Snowy Night) cleared too: the three Blangos are in area 106, past breakable ice blocks (2026-12-11). All five LV★ quests clear, and the LV★ Urgent Quest (The Carnivorous Leader, Giadrome) too (2026-12-11); Farm/Kitchen stay locked |
| Guild Hall (Gathering Hall, single player) | 🟡 | Unlocked by clearing the first Elder quest; Offline Gathering Hall loads (stage085) and the Guild Manager talks (regression `hall`, 2026-12-10). Its quests untested |
| Training School | 🟡 | Beginner Train → Basic Practice has 7 courses (Basics, BBQ, Gathering, Combining, Fishing, Transport, Hunting). Basics (`quest1`) and Hunting: Giadrome (`bigmonster`) played; the other five start and load camp; their goals are not played. Only Beginner Train is offered at this point (2026-12-10) |

## 3. Quests
| Item | State | Notes |
|---|---|---|
| Start a quest, base camp, Supply Box | ✅ | `quest1` |
| Hunt, carve, deliver, "Objective cleared!" | ✅ | `quest1`, vblank 20,700; a gathering quest cleared by the delivery box: `deliver` (2026-12-10) |
| Quest complete → reward screen | ✅ | `quest1`; camp scene behind the menus via GE block transfer + GPU readback (2026-12-10) |
| Reward screen → End → Quest Results → save → Training School | ✅ | `quest1` (2026-12-10) |
| Training School → back to the village | ✅ | `quest1`: Finish Training → Exit School → YES, village by ~27,700 (2026-12-10) |
| Failing a quest (carting 3×, time up), abandoning | ✅ | Abandoning works: Start → page 2 → Abandon Quest → Yes, QUEST RETURN, back to the village (regression `abandon`). Time up works: QUEST FAILED, score pages, village (regression `timeup`, test switch `MHFU_QUEST_TIME`). Carting out 3× works: Quest Failed (regression `cart`, hunter HP held at 1 against the Giadrome). 2026-12-10 |
| Every map loads and plays | 🟡 | Training School, Snowy Mountains camp, area 1 and area 2 load and play (2026-12-10); the navmesh walks camp → 1 → 2 and back. Ledges it cannot climb block the rest. Other maps untested |
| Big monster fights (each monster's overlay) | 🟡 | First one: the Giadrome (training 7/7) fights and dies, then "Quest completed!" (regression `bigmonster`, 2026-12-10). It is moved to the hunter with `MHFU_SUMMON` because its areas are behind ledges the autopilot cannot climb yet. Other monsters untried |
| Gathering, mining, bug catching, fishing | 🟡 | Gathering works (Snowy Mountains area 1: Herb, Sap Plant, Huskberry by `PSPRECOMP_GATHER`, 2026-12-10). Mining, bugs and fishing untested |
| Treasure hunting | ⬜ | |
| Ending / credits | ⬜ | |

## 4. Systems
| Item | State | Notes |
|---|---|---|
| All 11 weapon types | 🟡 | all 11 starter weapons equip from the Item Box and their models render on the hunter (2026-12-10). Blademaster weapons fight: 7 of 8 starter types killed a Popo on the Elder quest (2026-12-10); the Great Sword did not in time. The bow kills a Popo; bowguns draw and load ammo but the autopilot does not fire them |
| Item use, Combine, gestures | 🟡 | Drinking a Potion from the item bar works (regression `item`, 2026-12-10). Combining works (`combine`: Herb + Blue Mushroom = Potion). Gestures unchecked |
| Every code overlay loads without a missing function | 🟡 | static sweep (`tools/overlay_coverage.js`): every non-zero instruction in all 299 images is generated (2026-12-10); indirect entries mid-function only show up in play |

## 5. Presentation
| Item | State | Notes |
|---|---|---|
| 3D rendering, HUD | ✅ | |
| Translucent overlays (dialog dimmer) | ✅ | DX12 blended with rounded alpha; fixed 2026-12-10 |
| Minimap area shapes on a hunt | ✅ | `quest1` shot 18,270; fixed by the DX12 alpha fix (2026-12-10) |
| Cutscenes / movies | 🟡 | intro movie (`movie_0030.PMF`) plays all 1,890 frames; `newgame` shots 6,800 and 8,200 show it (2026-12-10). Gallery (Game Menu, Down ×1) lists Opening, MHF2 Opening and Promotion Video; all three play (2026-12-10). The other movies (in-game events) and movie sound unchecked |
| Music and sound effects | 🟡 | game mixes and the host plays them (real-time capture ~−20 dB, 2026-12-10); needs a listen by a person. Test runs need `PSPRECOMP_FRAME_LIMIT=1` for audio |
| Steady frame rate (game runs at 30 fps) | 🟡 | realtime-speed diag: median 100%, min 96.7% (2026-12-10); stutter unmeasured |

## 6. PC comforts
| Item | State | Notes |
|---|---|---|
| Keyboard and controller | 🟡 | scripted pad input verified; not yet played by a person |
| Higher resolution, widescreen | ⬜ | |
| Mouse camera | ⬜ | |

## 7. Out of scope for now
- Ad hoc multiplayer (needs networking; later).
- DATA.BIN files 0..2 (not used so far).
