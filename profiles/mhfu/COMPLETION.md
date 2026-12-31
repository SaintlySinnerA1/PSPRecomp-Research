# MHFU: what "100% done" means

The goal: the whole game playable natively, start to finish, as on a PSP.
This is the checklist; the journal ([LEARNINGS.md](LEARNINGS.md)) says how
each item was done. Keep it current.

✅ verified (test or played) · 🟡 partly works / open bug · ❌ does not work · ⬜ not checked yet · ➖ out of scope for now

"Verified" means a scripted regression (`test/regress.psd1`) where possible.
Some items (feel, long play sessions) need a person to play.

## 1. Boot, menus, saves
| Item | State | Notes |
|---|---|---|
| Language select, logos, title, Game Menu | ✅ | `newgame` scenario |
| Character creation, name entry (OSK) | ✅ | name auto-accepted (`MHFU_OSK_TEXT`) |
| New save, save at the bed, Continue | ✅ | `save_village` |
| Saving after a quest | ✅ | `quest1` |
| Data Install (`ULUS10391DAT`) | ✅ | install completes (183 files, 605 MB), the option turns ON, survives "Save Game Settings" and a reboot, and the game then reads its data from the install (137 opens from `ULUS10391DAT` on the way to the village). Fixed 2026-12-15: the game opens the installed files directly at `ms0:/PSP/SAVEDATA/...`, which now resolves to the host save folder |
| Options menu (sound, controls, display) | ✅ | opens from the Game Menu, Right toggles (Quick Continue ON), "Save Game Settings" saves (2026-12-10) |
| Importing a Freedom 2 save | ➖ | |

## 2. Village and hubs
| Item | State | Notes |
|---|---|---|
| Pokke Village, free movement, talking to NPCs | ✅ | Elder, Training School |
| Shops, Smithy (forge and upgrade), Item Box | ✅ | Item Box (Put In, Take Out, Change Equipment) and the general store (talk, Buy/Sell/Buy to Box, Buy list) work (2026-12-10). Smithy (Equipment Shop stall, 11365, 9415): ~20 ✕ of first-visit talk, then Weaponcraft / Armorcraft / Decorations, weapon groups and the craft list. Buying works (`buy`: Herb, 257z → 237z) and forging works (`craft`: Buster Sword from 3 Iron Ore + 500z, then equipped), 2026-12-10. Armor (`armorcraft`: Leather Helm from a Disk Stone + 150z, equipped) and upgrades (`improve`: Bone Blade → Bone Blade+, 3 Sm Monster Bones + 850z, attack 336 → 384), 2026-12-15 |
| Farm, Felyne Kitchen, Felyne Comrades | ✅ | Both open in normal play by talking to village NPCs (2026-12-15). The Felyne Granny beside the house hires out chefs (first free, then 150z), which opens the house's Felyne Kitchen: intro with the chefs, then Order Food → Today's Meals. The farm man by the bridge sets flag 28 (with 30 and 31), offers Renovate / Point Exchange / Explain Points, and "Go to Pokke Farm" loads stage046 with its intro. A chef becomes a Felyne Comrade at the Kitchen Board (Change/Dismiss → Change), is set as the partner at the Felyne Comrade Board (Active/Reserve), and goes on Guild Hall quest 1123 with the hunter: listed on the quest HUD, follows between areas, joins the Shogun Ceanataur fight (2026-12-15) |
| Village Elder quests (offline quest board) | ✅ | after Beginner Training (save `runs/save_trained`, quest1's save) the Elder gives 1500z and opens the quest levels LV★ to LV★★★★★★ (2026-12-10; the stars needed two fixes). "Mountain Herb Picking" taken and departed: the gate's □ "Depart on a Quest" loads the Snowy Mountains camp with "Time limit: 50 min." (regression `elderquest`), and cleared by delivering 10 Mountain Herbs at the camp red box (regression `deliver`, test pouch). LV★ has 5 quests: 1, 2 (Anteka Antlers) and 4 (Popo Tongues, night map) cleared by delivery; 3 (Hunt the Carnivore!, 5 Giaprey) cleared by the autopilot after climbing ledges into the ice caves 92/93/94 (2026-12-11). 5 (Slay the Blangos!, Snowy Night) cleared too: the three Blangos are in area 106, past breakable ice blocks (2026-12-11). All five LV★ quests clear, and the LV★ Urgent Quest (The Carnivorous Leader, Giadrome) too (2026-12-11). LV★★ to LV★★★★★★ and their urgents followed (2026-12-11 to 12-13): every new monster, map and quest type played by the autopilot, repeats cleared with the quest-clear test switch; LV★★★★★★ ends with "CLEAR!!" and the Elder points to the Gathering Hall. Village 7-9 stars hold only monsters already played, so they count as repeats |
| Guild Hall (Gathering Hall, single player) | ✅ | Low, High and G Rank counters, levels, urgents and the board work. Repeats were skipped under the warp rule; every new monster and map was cleared (mostly with `MHFU_MONSTER_HP` caps and the hunt autopilot), up to all Fatalis quests: 2223 Black, 3230 G Black, 3231 Crimson, 3232 White (2026-12-15). 3231/3232 unlock rule found in code (story flags 213-217 from kills). Event boards are empty (download quests) |
| Training School | 🟡 | Beginner Train: 7 courses, Basics and Hunting played. Solo Training grows with story flags: Battle Training (8 courses; Yian Kut-Ku course cleared end to end with points and save), G-Lv Training, Arrange Item, School Rules; one "????" entry stays locked (gate unknown). Group Training needs ad hoc (communications error with `MHFU_WLAN_ON`) (2026-12-15) |

## 3. Quests
| Item | State | Notes |
|---|---|---|
| Start a quest, base camp, Supply Box | ✅ | `quest1` |
| Hunt, carve, deliver, "Objective cleared!" | ✅ | `quest1`, vblank 20,700; a gathering quest cleared by the delivery box: `deliver` (2026-12-10) |
| Quest complete → reward screen | ✅ | `quest1`; camp scene behind the menus via GE block transfer + GPU readback (2026-12-10) |
| Reward screen → End → Quest Results → save → Training School | ✅ | `quest1` (2026-12-10) |
| Training School → back to the village | ✅ | `quest1`: Finish Training → Exit School → YES, village by ~27,700 (2026-12-10) |
| Failing a quest (carting 3×, time up), abandoning | ✅ | Abandoning works: Start → page 2 → Abandon Quest → Yes, QUEST RETURN, back to the village (regression `abandon`). Time up works: QUEST FAILED, score pages, village (regression `timeup`, test switch `MHFU_QUEST_TIME`). Carting out 3× works: Quest Failed (regression `cart`, hunter HP held at 1 against the Giadrome). 2026-12-10 |
| Every map loads and plays | 🟡 | Village maps (Snowy, Jungle, Desert, Swamp, Volcano, Forest and Hills, Great Forest, Tower, Fortress, Town, Battleground, Castle Schrade, Great Arena, Old maps of G Rank) load and their quests clear (2026-12-11 to 12-15). The autopilot cannot reach arena camps or climb everywhere; those were cleared with test switches |
| Big monster fights (each monster's overlay) | ✅ | Every monster met in village, Guild Hall and G Rank quests fights and dies, from Giadrome to Ukanlos and the three Fatalis (2026-12-15). Most were cleared with HP capped by test switch; full-HP long fights blunt the weapon and the autopilot does not sharpen |
| Gathering, mining, bug catching, fishing | ✅ | Gathering works (Snowy Mountains area 1: Herb, Sap Plant, Huskberry by `PSPRECOMP_GATHER`, 2026-12-10). Mining works (Snowy area 92: Iron Ore ×4, pickaxe with □) and bug catching works (area 99: Bitterbug, Insect Husk, Carpenterbug, Royal Rhino, bugnet with □), 2026-12-15. Fishing works: bait selected, □ casts at a fishing spot (Snowy lake), ✕ when the float goes under caught a Bomb Arrowana (2026-12-15) |
| Treasure hunting | ✅ | Treshi at the back of the Guild Hall introduces treasure hunting (story flag 12), then opens the treasure counter (list 33, 4001-4007). "Treasure in the Mountains!" is contracted for 500z and departs with an empty item bar; gathering gives treasure loot; at camp Treshi takes treasure for points (Dynasty Vase and Felyne Crown from the test pouch, 13000 points); at the time limit: Quest Cleared, rewards, score and Pokke Points, save, back to the hall (2026-12-15). The other six treasure maps are the same quest type |
| Ending / credits | ✅ | After 3233 Absolute Zero (Ukanlos, the G urgent): save, then the ending movie and the full staff roll (~6.5 min) play, and the game returns to the Guild Hall with Update Information (2026-12-15) |

## 4. Systems
| Item | State | Notes |
|---|---|---|
| All 11 weapon types | ✅ | all 11 starter weapons equip from the Item Box and their models render on the hunter (2026-12-10). Ten kill a Popo under the hunt autopilot: 7 Blademaster types (2026-12-10), the Great Sword with more time, the bow (△) and the light bowgun (2026-12-15). Bowguns fire with ○ (△ draws and reloads); the heavy bowgun fires and empties its clip, but the autopilot cannot aim it (it turns too slowly when drawn) |
| Item use, Combine, gestures | ✅ | Drinking a Potion from the item bar works (regression `item`, 2026-12-10). Combining works (`combine`: Herb + Blue Mushroom = Potion). Gestures: Start → Gestures lists all 12 and Wave plays (2026-12-15) |
| Every code overlay loads without a missing function | 🟡 | static sweep (`tools/overlay_coverage.js`): every non-zero instruction in all 299 images is generated (2026-12-10); indirect entries mid-function only show up in play |

## 5. Presentation
| Item | State | Notes |
|---|---|---|
| 3D rendering, HUD | ✅ | |
| Translucent overlays (dialog dimmer) | ✅ | DX12 blended with rounded alpha; fixed 2026-12-10 |
| Minimap area shapes on a hunt | ✅ | `quest1` shot 18,270; fixed by the DX12 alpha fix (2026-12-10) |
| Cutscenes / movies | ✅ | intro movie (`movie_0030.PMF`) plays all 1,890 frames with its sound (recorded at real speed, 2026-12-15). From a late save the Gallery has 17 entries and all play: 8 are PMF movies (002e, 002f, 0032, 0033, 0035, 0036, 0038, 0039) and 9 are in-engine Ecology scenes (run `gall_all`, 2026-12-15). In-engine story cutscenes play after quests. Eight PMF files (0031, 0034, 0037, 003a-003e) were not reached; they use the same decoder |
| Background music | ✅ | plays since 2026-12-28 (it was silent before: the FFmpeg we shipped could not decode ATRAC3). All 132 tracks our runs have loaded decode without an error; a recording at real speed matches the village's theme (0.92; the old silent one 0.09); the theme goes back to its loop point (scene `village_music`). Still to be listened to by a person: Guild Hall, Farm, hunts. LEARNINGS "The music has never played" |
| Sound effects and movie sound | ✅ | the game mixes and the host plays them (real-time capture ~−20 dB, 2026-12-10). A village recording was listened to by a person: "sounds like the PSP" (2026-12-15). Test runs need `PSPRECOMP_FRAME_LIMIT=1` for audio |
| Steady frame rate (game runs at 30 fps) | ✅ | realtime-speed diag: median 100%, min 96.7% (2026-12-10). A person watched many test runs and saw no stutter (2026-12-15) |

## 6. PC comforts
| Item | State | Notes |
|---|---|---|
| Keyboard and controller | 🟡 | Modern keyboard and mouse layout (2026-12-18, `mods/modern_controls/mhfu_controls.cpp`; keys in `mods/modern_controls/keys.ini` beside the exe): WASD, LShift sprint, left click attack, right click guard/aim, E second attack, Space roll, F interact (talk, doors, confirm), R use item, Q / wheel item bar, Tab map, Esc or I menu (Esc backs out of menus). Layout 2 (same day, after the first play) replaces an older ini, keeping it as `.old`. Mouse on menus (hover selects, click confirms; MHFU's green highlight bar), Left Ctrl frees the pointer, bow/bowgun aim with the mouse while right click is held (light bowgun checked). Every key checked in scripted runs through the window's real key path (`PSPRECOMP_MHFU_KEY_SCRIPT`), including sword and shield guard and a light bowgun (left click fires once drawn). Since 2026-12-24: the wheel and keys 1 to 4 work the item bar, a gamepad has a modern layout (`pad = psp` for the old one), bow and bowgun aim exactly with mouse or stick, and the pointer works on "[Yes] - No" and the item box (`item_bar`, `aim_keys`, `pad_village`, `click_no`, `box_mouse`). Since 2026-12-25 the pointer takes the row under it in the language screen, the Game Menu, the shops' menus and most lists, without looking for the green bar (`language_click`, `list_mouse`). The game shows the player's own keys where it drew PSP buttons, menus have keys of their own, and the smith's models turn with a drag and zoom with the wheel (`key_caps`, `item_bar`). Since 2026-12-25 every blow goes where the camera looks and a held guard turns with the mouse (`attack_view`). The new parts are not yet played by a person |
| Mods | 🟡 | MODS in the Game Menu: Living World and Modern controls, each Active or Inactive, each with its own folder (2026-12-24, `host/mhfu_mods_menu.cpp`, [mods/](mods/README.md); `mods_menu`). Not yet tried by a person |
| Photo key | 🟡 | P saves a PNG and a text file with the place, camera and people near (2026-12-24, `host/mhfu_photo.cpp`; `photo`, `photo_menu`). Not yet tried by a person |
| Higher resolution, widescreen | ✅ | `InternalScale` up to 8 (3840x2176, checked) or any `InternalWidth`/`InternalHeight`. Widescreen: a window wider than 16:9 shows more world at the sides (21:9 checked); the host narrows each 3D projection (`[Widescreen] WidenProjection`) and keeps the HUD and menus in the middle 16:9. Full-screen 2D pictures (title, loading) stretch; objects culled by the game's own 16:9 view may pop in at the far edges (2026-12-15) |
| Sharper textures | ✅ | `SharperTextures=true`: the scene's textures drawn from copies four times as wide and high, worked out from the textures themselves at run time, with smaller levels for the distance; menus unchanged. Seen in Pokke, the Guild Hall and by day on every hunting map but the Tower and the arenas; play test open (2026-12-31) |
| All shades of a colour | ✅ | `FullColor=true`: haze, skies and soft light are drawn in 8 bits a colour, not in the 32 or 64 shades of the game's 16-bit framebuffer. Seen in the Swamp and the Jungle, where the skies had steps and streaks (2026-12-31; `full_color`; play test open) |
| Mouse camera | ✅ | The mouse turns the camera around the hunter through the game's own yaw, so collision, recentre and the minimap follow. With the modern layout (2026-12-18) it is always on in the field (village, halls, hunts; the pointer is grabbed, and freed while a menu is open); on hunts mouse up/down steps the game's fixed camera tilts (checked: the view rises step by step). In the village and halls the fixed views are turned and tilted round the hunter at the GE (scripted runs; far turns show the edges of the scenery). With `PSPRECOMP_MHFU_CONTROLS=psp`, right-drag turns it. Since 2026-12-25 the view goes with the mouse at once, without the glide, and on hunts the game no longer turns it back from walls (`mouse_camera`), with a wall right behind him the eye goes over the hunter's shoulders (`camera_wall`), and it goes with a long aim (`aim_long`); speed, glide and swing are in `keys.ini`. 2026-12-26: distance by V and the wheel (`hunt_zoom`), the Farm and Kitchen (`farm_orbit`, `kitchen_orbit`), soft walls (`camera_corner`), things in the way see-through (`fade_in_way`), pictures between while it turns (`smooth_camera`). Not yet played by a person since |

## 7. Out of scope for now
- Ad hoc multiplayer (needs networking; later).
- DATA.BIN files 0..2 (not used so far).
