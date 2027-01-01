# Monster Hunter Freedom Unite (USA) profile

A native Windows build of **Monster Hunter Freedom Unite**, ULUS-10391, `DISC_VERSION` 1.01, made by static recompilation. A good dump has ISO SHA-1 `F5CB0EAEBBF5008BD8D486832229AE97A16BBEE6`, which matches the USA hash listed by mhfu-decomp. Other regions and versions won't work: every address below is for this build.

Nothing from the game is in this repository. You build it from your own disc, and everything the steps below produce stays in your workspace.

**Status (2026-12-15): finished.** Plays from boot to the staff roll: village and Guild Hall quests in every rank, the Kitchen, the Farm, treasure hunts, saving. The background music plays since 2026-12-28. PC extras: higher internal resolution (up to 8x), widescreen, keyboard and mouse with a mouse camera. Networking is out of scope (the game shows its own network error). The checklist is [COMPLETION.md](COMPLETION.md); the journal is [LEARNINGS.md](LEARNINGS.md).

The steps below are how the port was first brought up; the sections after them are reference.

## Build

The commands below expect this repository in a folder called `PSPRecomp` inside your workspace: `git clone https://github.com/SaintlySinnerA1/PSPRecomp-Research PSPRecomp`.

The paths are what we use; any directory outside the repo works.

```bash
# llvm-mingw, CMake, Ninja and Node.js must be on PATH
W=/c/dev/mhfu                                  # workspace: never inside the repo
T=PSPRecomp/profiles/mhfu/tools                # run the steps below from $W

# 1. Disc contents
node $T/extract_iso.js "<your MHFU ISO>" $W/extracted
B=$W/extracted/PSP_GAME/SYSDIR/BOOT.BIN
D=$W/extracted/PSP_GAME/USRDIR/DATA.BIN

# 2. Overlays and movies out of DATA.BIN (encrypted archive; see "DATA.BIN")
node $T/extract_overlays.js $D $B $W/overlays
node $T/extract_movies.js   $D $B $W/extracted/PSP_GAME/USRDIR/movies

# 3. Generate C++ for the main module + 298 overlays (~30 s, ~184 MB).
#    The recompiler comes from a framework-only build: the mhfu profile
#    refuses to configure until the generated code exists.
cmake -S PSPRecomp -B $W/build/framework -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE=""
cmake --build $W/build/framework --target psp_recomp
node $T/prepare_recomp.js $B $W/overlays $W/work
bash $T/run_codegen.sh $W/build/framework/psp_recomp.exe $B $W/work $W/generated

# 4. Build the game. Each compile job needs ~0.7 GB RAM; cap -j accordingly.
#    After regenerating, re-run the configure step so CMake sees new files.
cmake -S PSPRecomp -B $W/build/mhfu -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE=mhfu \
      -DMHFU_GENERATED_DIR=$W/generated
cmake --build $W/build/mhfu --target MHFUNative -j5
```

Run it from the workspace: `build/mhfu/profiles/mhfu/MHFUNative.exe extracted/PSP_GAME/SYSDIR/BOOT.BIN extracted`. Settings are in `MHFUNative.ini` beside the exe (copied from `config/`).

Sanity checks:

- `mhfu_link_check.exe` registers all 298 overlays: "swapped 298 overlays (1 without code)". `show_select_task` is a 128-byte stub with no code.
- `node PSPRecomp/tools/missing_imports.js generated PSPRecomp/host PSPRecomp/profiles/mhfu/host PSPRecomp/profiles/mhfu/mods` should report 0 missing.

## Memory map

| Range | What |
|---|---|
| 0x08804000..0x0890DF58 | main `.text` (entry `module_start` 0x08906A54, gp 0x089D3BA0) |
| 0x0890DF58..0x0890E7D8 | `.sceStub.text`: import stubs. **Keep out of codegen ranges** |
| 0x0890FA18..0x089CBBB0 | `.data`, including static-ctor code 0x089B93D8..0x089BAB70 (ctor table 0x089BAB70, walked by `sub_0890C41C`) |
| 0x089CBB90 | table of overlay region bases |
| 0x09A5F300..0x09C19100 | overlay region **task** (12 overlays: `demo_task`, `edit_task`, `lobby_task`, `game_task` 1.78 MB, ...) |
| 0x09C19100..0x09D1A280 | region **sub** (`demo_sub`, `game_sub`) |
| 0x09D1A280..0x09D63100 | region **em**: 17 monster overlays |
| 0x09D63100..0x09D65500 | region **stage**: 267 small `stageNNN` overlays |
| ..0x09D65580 | end of BOOT.BIN's BSS. The overlay regions live inside it |

Compiler: Metrowerks "MW MIPS C Compiler 2.4.1.01", the same as Coded Arms.

## Overlays

Each overlay image starts with a header:

| Offset | Field |
|---|---|
| +0x00 | `"MWo3"` |
| +0x04 | overlay index (unique; how the host identifies it) |
| +0x08 | load address |
| +0x0C | code size |
| +0x10 | data size |
| +0x14 | BSS size |
| +0x18 / +0x1C | ctor table start / end |
| +0x20 | name |

How the game loads one: `sub_08890144(ctx, fileId, region)` loads the file, then `sub_088901F8` calls `sub_0890DEBC`, which clears BSS and runs the ctors. The host hooks 0x0890DEBC to swap in the generated code for whatever overlay is now resident in that region (`host/mhfu_overlays.cpp`). A dispatch to an address with no function triggers the same check.

Overlays call straight into main and into other regions: `game_task` alone has 6,657 calls into main and 1,007 into other regions. `prepare_recomp.js` therefore seeds each image with entry points found in all the others.

## DATA.BIN

772 MB, encrypted, and every file is read as raw sectors.

**Cipher.** Each byte goes through the substitution table at `D_0899A138` in BOOT.BIN. Each word is then XORed with a key stream:

```
k0 = k0*0x7F8D % 0xFFF1;  k1 = k1*0x2345 % 0xFFD9;  key = k1<<16 | k0
```

That's `sub_0884EC3C` (seed), `sub_0884ECAC` (next) and `sub_0884EA1C` (decrypt). Seed s gives k0 = s & 0xFFFF (or 0x7F8D if 0) and k1 = s >> 16 (or 0x2345 if 0).

**Header** (seed 0):
- 0x6808 bytes of sector table: file i covers sectors [t[i], t[i+1]).
- Then 0x1968 bytes of (file id, exact size) pairs.

**Files.** Each file is seeded with its start sector. Files 0..2 don't decode with that seed; the scheme is still unknown. The 17 movies (file ids 0x2E..0x3E) are **not encrypted**. `tools/databin.js` is the reader as a Node module.

**How the game reads it.**
1. The `fakeRofsLoader` thread opens `disc0:/PSP_GAME/USRDIR/DATA.BIN`.
2. It gets the base sector from `sceIoGetstat(...).st_private[0]`.
3. It then reads `disc0:/sce_lbn0x<base+sector>_size0x<n>`, helped by the `sha1Thread` and `transferThread` threads.

Some files are Sony PRXs loaded with `sceKernelLoadModuleByID`. Their libraries are HLE'd, so the host just reports success.

## Runtime facts

**Timing.** MHFU never calls `sceDisplayWaitVblank*`. A vblank sub-interrupt (int 30, handler `sub_08804678`) wakes the main loop. Two VTimers run alongside it:
- `ChangeThreadVTimer` changes thread priorities inside the interrupt.
- The sound engine's `CsePspVTimer`.

Each VTimer handler gets (uid, &scheduled, &now, common) and returns its next delay (0x411A µs). The main loop runs at 30 FPS.

**Threads.**

| Thread | Purpose |
|---|---|
| `user_main` | Game loop |
| `priorityChanger` | Thread priorities |
| `CheckExitGame` | Exit check |
| `fakeRofsLoader`, `sha1Thread`, `transferThread` | DATA.BIN reading |
| `sndPrxLoader`, `CsePspSndDrvThread`, `CsePspSasRendThread`, `CsePspAtrac3DecodeThrd` ×2 | Sound engine |
| `calcSumThread` | Save checksum |
| `readThread`, `videoThread`, `audioThread` | Movie playback, created by the `demo_sub` overlay |

**Save flow.**

The save state machine is `sub_088BA870`; its object holds the state at +0xC. The message-dialog wrapper is `sub_088BFEF8`.

1. **Boot:** AUTOLOAD own save (`ULUS10391` / `MHP2NDG.BIN`) → AUTOLOAD the Freedom 2 save (`ULUS10266` / `MHP2ND.BIN`, for import) → SIZES.
2. **New character:** AUTOLOAD → AUTOSAVE.
3. **Memory-stick callback:** `MSSample` (`sub_088C0200`, created in `sub_088C0198`) is registered via devctl `fatms0:` 0x02415821. It sets object+0x978 = stick present.
4. **Failure path:** if the load result was 0x80110307 (object+0x9AC set) and +0x978 is 0, the game shows "Memory Stick Duo™ found." and aborts. That's what happens when callbacks don't run in `*CB` waits.

**Movies.** Playback runs in the `demo_sub` overlay:
- The "movie manager" state machine is at 0x09C1A480 (byte state at +0, jump table 0x09C1B700). In its playing state it sets event bit 0x100 once per frame.
- `videoThread` waits on bit 0x100, then decodes one frame.
- `readThread` fills the ring buffer through its callback 0x09C1A610.
- The intro after the first save is `movie_0030.PMF` (480×272, 64.7 s).

**Camera and positions** (found here; see LEARNINGS "Finding the hunter"):

| Address | Meaning |
|---|---|
| [0x089CBD04] | active camera: +0x00 FOV, +0x04 far, +0x08 aspect, **+0x20 eye, +0x30 look-at = hunter** (village and hunts) |
| 0x09999900 | camera-zone state (village, house, hall): +0x00 the follow camera record in use, +0x1C the stage's camera part (pack part 4; its +0x1C points to the list of records). A record of type 0x102 (+0x04) puts the eye at hunter + (+0x20, +0x24, +0x28), read every frame |
| [0x09D63640] (village table 0x09D63518) | spot table: 24-byte records, u16 type at +2 (1 door, 2 gate, 3 sign), x, y, z, radius, a last word; type 0 ends it (doors, signs, tutorial triggers). The game reads it through this pointer, so copies' doors are added there |
| [0x09D63664] (village 0x09D635B0) | talk points (type 6, 32-byte records, x at +0x10): Elder (10509, 8533) id 0x11 |
| [0x08A62D7C] | the hunter: +0x80 position (x, y, z floats), int16 **+0x324 HP** (green bar), **+0x45E max HP** (bar frame) |
| [0x09C122B0] +0x1220 | 20 monster pointers; each monster: +0x40 position, int16 **+0x2E4 HP**, +0x1E8 kind byte (Popo 0x46), +0x54F carves left (byte, Popo-tested) |

**Mods** (`host/mhfu_mods.cpp`, `host/mhfu_mods_menu.cpp`, 2026-12-24): the Game Menu has a line MODS, with a page that says Active or Inactive for each. **Living World** is all that is added to Pokke and its people ([its folder](mods/living_world/README.md)); inactive until chosen. **Modern controls** is the mouse camera and the PC and gamepad layout ([its folder](mods/modern_controls/README.md)); active until switched off, and then the PSP's own are back. The fuller backgrounds are there while either is active. Going back restarts the game if something changed. Beside the executable each mod has a folder, `mods/<id>/`, with `mod.ini` (`active = yes` or `no`) and its settings; without its folder a mod is not installed. The `PSPRECOMP_MHFU_*` switches of the single parts below still work and win over it. `PSPRECOMP_MHFU_MODS_DIR=<folder>` is another mods folder, `=0` none, and then no MODS in the menu (every test run).

**PC controls** (`mods/modern_controls/mhfu_controls.cpp`, 2026-12-18): in the field the mouse turns the camera and the keys are a third-person PC layout (layout 3, 2026-12-19: WASD, LShift sprint, left click △, right click R, Mouse4 or C ○, Space ✕, F interact everywhere (□ + ✕ in the village, ○ on a hunt, confirm in menus), E □ (use the item; E, F and Space all advance a dialogue), Q draws or puts away the weapon (△ / □), wheel along the item bar on a hunt (with V held it brings the camera nearer or further, from half to 1.4 times the game's distance, 2026-12-25; not on a gamepad), 1 to 4 use its first four items at once, the weapon put away first (2026-12-24; `PSPRECOMP_MHFU_ITEM_BAR=0` is the old wheel, which the game took for an attack) (in the village, the house and the hall it zooms the camera), middle click L, Tab SELECT, Esc or I menu (and back inside menus), arrows D-pad). On a hunt every blow goes where the camera looks, whichever way he walks: he turns as it begins, for each blow of a combo; a shield or a great sword held up turns with the mouse on the spot; the roll goes where he walks (2026-12-25, keyboard and mouse only; `attacks_to_view = off` in the key file, control `PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0`). LShift only sprints: with the weapon out it does nothing. Mouse up/down tilts the view smoothly, and with a bow or bowgun out, holding right click aims with the mouse, from where the camera looks. A gamepad has a layout of its own (2026-12-24): right stick camera and aim, RT main attack, LT R, RB run and second attack, LB and R3 recentre, D-pad left and right along the item bar, up and down the first two items; `pad = psp` in the key file is the PSP's. Left Ctrl frees the pointer (again, or a click, grabs it back). On menus the pointer selects (hover) and clicks (confirm), the wheel moves the selection and right click backs out; "[Yes] - No" and the item box's grid take the pointer too (2026-12-24); the START menu follows the pointer directly (its row is written to the game, and its page arrows click); so do the language screen, the Game Menu, the shops' menus and most lists (2026-12-25, `mods/modern_controls/mhfu_menu_mouse.cpp`: the row under the pointer, a row a frame; `PSPRECOMP_MHFU_MENU_MOUSE=0` is the control), and the rest by stepping the D-pad towards the pointer. Where the game draws a button it shows the player's own key from the key file, as a small key or mouse in the game's pixel style, and the PSP's buttons while a gamepad is in use (2026-12-25, `mods/modern_controls/mhfu_key_caps.cpp`, drawn by our code; `PSPRECOMP_MHFU_KEY_CAPS=0`). Menus have keys of their own in the key file (`menu_` lines: E or Enter chooses, Esc or right click goes back, R is Info, Z and X turn pages); in the smith's lists F shows the model, a left drag turns it and the wheel zooms (`mhfu_model_viewer.cpp`). In the village, the hunter's house and the Guild Hall the mouse turns and tilts the game's own follow camera round the hunter as on a hunt (2026-12-20), and the eye comes in where a house or the ground is between it and the hunter; each new place starts from the game's view (`PSPRECOMP_MHFU_VILLAGE_ORBIT=0` goes back to turning the picture, `PSPRECOMP_MHFU_ORBIT_CLEAR=0` leaves the eye out; LEARNINGS "The village camera turns like a hunt's"). The view goes with the mouse at once (2026-12-25; until then it eased after it: `mouse_smooth = on` in the key file, or `PSPRECOMP_MHFU_MOUSE_SMOOTH=1`), and `mouse_speed` sets how fast. On a hunt the game no longer turns the view back from a wall: the eye comes in instead, and goes up over the hunter's shoulders when the wall is right behind him (`PSPRECOMP_MHFU_CAMERA_HOLD=0` is the control); it comes in softly too, a third of a second before the wall is in the way (2026-12-26), and goes back out softly, and the corners with a fixed camera of their own no longer take the view from the mouse. What stands between the camera and the hunter (a post, a banner, a villager, a monster's side) is drawn see-through round him (`fade_in_way = on`, 2026-12-26). The view on a hunt is wider than the game's (`camera_fov = 58` degrees up and down, as in Pokke; `game` for its own 50, up to 75); an aim keeps the game's. A turn of the mouse has 60 pictures a second (`smooth_camera`): between each two of the game's 30 the last one is drawn once more with the view where the mouse is by then; hunters and monsters keep the game's 30. At the Pokke Farm and in the Kitchen the camera goes round the hunter too (2026-12-26), from the first move of the mouse there. The camera has weight (2026-12-20): in the village, the house and the hall it trails the hunter a little, with a gamepad swings in behind a running hunter after a moment (`camera_swing` in the key file: pad, on or off), and lets a post or a trunk pass without pulling in (`PSPRECOMP_MHFU_CAMERA_SMOOTH=0` is the camera as it was, `PSPRECOMP_MHFU_CAMERA_FOLLOW=0` drops only the swing, `PSPRECOMP_MHFU_CAMERA_ZOOM=f` sets the starting zoom; LEARNINGS "A camera with weight"). Turned, the view stays on the hunter: the game's follow camera has a dead zone of 6.37 degrees that left the hunter about 80 pixels to one side and swung it across the picture when the turn changed side, so the look point leads it (`PSPRECOMP_MHFU_CAMERA_AIM=0` is the control; LEARNINGS "Looking at the hunters"). A drawn bowgun swaps left click and the second attack, so left click fires. Keys live in `mods/modern_controls/keys.ini` beside the exe, written with the defaults on first start. `PSPRECOMP_MHFU_CONTROLS=psp` goes back to the PSP layout.

**Living World mode** (`mods/living_world/mhfu_world.cpp`, 2026-12-19, milestone 01; off unless `PSPRECOMP_MHFU_LIVING_WORLD=1`): since 2027-01-01 every hunting map remembers its monsters (milestone 11), the other six as one region each, and the village's hunters hunt those same animals (milestone 12). First built for one map: on the Snowy Mountains map the field becomes four regions (North, South, East, West) that share the scenery but keep their own monsters. At camp, T opens a travel menu (W/S choose, Enter go, Esc back); the trip fades out, puts the region's own large monsters into the game (HP, area, position), moves the hunter back to the camp start and shows the region's name. The quest clock runs on. F7 shows an inspector: each region's monsters and a journal. The regions are part of the character's own world, one per save slot (`SAVEDATA/LivingWorld/slot1.txt` to `slot3.txt`, versioned text; never the character save; read when the character is loaded, written when the game saves): at a quest's start a region's surviving monster is matched to the game's monster of that kind and keeps its wounds. A region whose large monster died stays without one (the game's monster is kept out of the field there), and each region's small monsters are counted per area on the first visit and lowered by kills: the game's spawns beyond that are kept out of the field, so nothing respawns for free (milestone 02). While the hunter is elsewhere the regions go on living on the quest clock (milestone 03, `mods/living_world/mhfu_ecology.cpp`): wounds heal, large monsters move between places their kind has been seen standing, fight each other and feed on the herds, herds grow back, and a dead large monster is replaced by a newcomer after 30 minutes (`PSPRECOMP_MHFU_WORLD_ECOLOGY=0` turns this off, a control). `PSPRECOMP_MHFU_WORLD_FRESH=1` gives every character a fresh world; one it cannot read is set aside (`.bak`) at the next save, and the one before (`.old`) is used if the last was lost or damaged. `PSPRECOMP_MHFU_WORLD_TEST="vblank:hp=N;..."` sets the large monsters' HP (a stand-in for a fight; also `kill=K`, `hide=K`, `show=K`, and `pass=N`: N seconds of quest time at once), `PSPRECOMP_MHFU_WORLD_POPULATIONS=0` turns the small-monster limit off (a control) and `PSPRECOMP_MHFU_WORLD_LOG=N` logs every monster each N vblanks. Regressions `livingworld`, `livingworld_save`, `livingworld_dead`, `livingworld_pop`, `livingworld_time`, `livingworld_regrow`; the rules have a test of their own without the game (CTest `mhfu_ecology`); milestone handoffs in [LIVING_WORLD.md](LIVING_WORLD.md).

**Lively Pokke** (`mods/living_world/mhfu_village.cpp`, 2026-12-19; off unless `PSPRECOMP_MHFU_VILLAGE=1`): the village and the Guild Hall get people who act out scenes, differently every visit. A director per scene gives each villager a queue of tasks and stages group scenes: a party of hunters comes in by the gate, gathers in the plaza and talks (the speaker keeps one talking motion for its turn with a gesture now and then and faces its listeners, the others listen and face the speaker), shops at the store's counter, takes a quest from the Elder and heads out; hunters go over to someone and chat, or argue until one stomps and storms out while the other shrugs; the two women chat and walk the plaza with the extra townsfolk. In the Guild Hall hunters eat and talk at the table, parties come in by the door, read the quest board, check in at the counter, sit down to eat or go out on a quest. They take their time, like people: most chats last 1-3 minutes and one in four 5-20, a meal at the hall's table 2-20 minutes, a visit to the store or the board 30 s to 2 minutes, and someone standing about stays up to 3 minutes looking at the plaza (LEARNINGS "Villagers who take their time"). Who comes, when, where and for how long is random (seeded from the clock each time lobby_task loads; `PSPRECOMP_MHFU_VILLAGE_SEED=N` repeats a visit, and the log names the seed and each scene). A villager stops while the hunter talks to it and goes on after. Hall hunters talk with the rival hunter's lines (the hall has no plain hunter talk). Each hunter wears one of the game's real armour sets, picked by the seed for its rank (low, high or G rank: 358 complete sets each for male and female hunters, grouped from the armour tables) and sex: the hunter stays a villager for the director and the talk, its own model is not drawn (its draw method is skipped), and a hunter body built in mod memory from the game's armour files (DATA.BIN) through the game's own part builder follows its place, facing (its own +0x1F4) and motions (`PSPRECOMP_MHFU_VILLAGE_HIDE=old` and `PSPRECOMP_MHFU_VILLAGE_FACE=0` are the controls; LEARNINGS "Looking at the hunters"). Like the player in town, they carry no weapon. `PSPRECOMP_MHFU_VILLAGE_ARMOUR=0` leaves the villagers' one hunter body. The extra villagers are copies of the game's own village records added to lobby_task's spawn table in mod memory; people move by the game's own walk, run and gesture motions, steered by the host, blended by the game's own cross-fade (8 frames; `PSPRECOMP_MHFU_VILLAGE_BLEND=n`, 0 = hard cuts). Walkers keep their own lane, steer round anyone ahead (the player too), stand where no one else is, wait at the gate until it is clear, and take different routes; some come in by the Training School path, some run, and a few head off to the Training School (LEARNINGS "Village hunters that move like people"). Each hunter's armour is fixed by the seed, so it keeps it after a quest. Since 2026-12-22 the village holds more people than the game's list of 20 (`mods/living_world/mhfu_people.cpp` keeps the rest and hooks the list's functions): two parties of two to four hunters go out and come back together, tell the Elder, shop, visit the smithy and set off again, with more townsfolk and Felynes about; people stand and meet along the sides of the plaza and use the middle only when those are full; no two people come nearer than a body's width (`PSPRECOMP_MHFU_VILLAGE_APART=0` turns that off; `PSPRECOMP_MHFU_VILLAGE_CROWD=old` is the village of before, `=20` the crowd cut off at the game's 20; LEARNINGS "More than 20 people in the village"). Experiment switches: `PSPRECOMP_MHFU_VILLAGE_ADD` (append a record), `_PEOPLE` (host-walked routes), `_ROUTE` (a Felyne route the game runs), `_TEST`, `_RETYPE` (talk identity after spawning), `_SWEEP` (play motions), `_OPENING` (start with a chat or an argument at a node, or shopping, at a time: `chat@7/9000`, `shop/4700`), `_LOG=N` (every villager each N vblanks). Regressions `village` (the old numbers), `village_crowd`, `hall_lively`, `village_return` (out on a quest and back with armoured hunters); findings in LEARNINGS.md.

**Photo key** (`host/mhfu_photo.cpp`, 2026-12-24): P saves the picture as a PNG, with a text file beside it that says where it was taken (area, position, camera, mods, people near). In `photos` beside the executable, or `PSPRECOMP_MHFU_PHOTOS_DIR=<folder>`; `=0` turns it off. START on menus is O instead of P then (Enter passes the title too).

**The town maps all the way round** (`host/mhfu_map_look.cpp`, 2026-12-21; on unless `PSPRECOMP_MHFU_MAP_LOOK=0`): the sides the game's fixed cameras never faced, for the free camera: the rest of the village's sky, a front wall in the hunter's house, and the Guild Hall's front with its doorway. In the maps' own materials; drawn only while the eye is inside the room, so the game's own views stay as they were. The village's houses, shops, porch and tower, and the cliff and rock by the hunter's house, have backs too (`host/mhfu_house_backs.cpp`, 2026-12-22): drawn only once the free camera is turned, tilted or zoomed from the game's own view, and it stops at them. Pokke Farm has its far side since 2026-12-28 (`host/mhfu_farm_back.cpp`): sky, clouds, mountains, shore and water. LEARNINGS.md, "The town maps all the way round", "The backs of Pokke's houses" and "The far side of Pokke Farm".

**A bigger Pokke (research)** (`host/mhfu_stage_edit.cpp`, 2026-12-19; off unless `PSPRECOMP_MHFU_VILLAGE_BUILD` is set): copies of the village's own buildings, placed anywhere, drawn by the game and solid. `PSPRECOMP_MHFU_VILLAGE_BUILD="7@1400,-300;7@494,-1279,g,90"` places copies of mesh 7 (the hunter's house): a move in x and z, then optionally a height (`g` or left out: follow the ground) and a turn in degrees. The host builds a bigger copy of the village model in mod memory with the copied pieces added, and points the game's model record at it; it rebuilds the village's wall block with a closed box of walls round each copy. Nothing from the game goes in the repository: a layout is mesh numbers and moves. How the village is drawn and collides, the mistakes on the way, and the plan for more ground are in LEARNINGS.md ("A bigger Pokke").

**New ground round Pokke and layout files** (`host/mhfu_ground.cpp`, 2026-12-19; off unless `PSPRECOMP_MHFU_VILLAGE_GROUND` or a layout file is set): ground all round the village, drawn with its own grass and snow, walkable, with the camera following the hunter over it; the village's edge walls open onto it. `PSPRECOMP_MHFU_VILLAGE_LAYOUT=profiles/mhfu/layouts/pokke_bigger.txt` loads a layout file (ground and copies), read again whenever it is saved while the game runs: the base of a map editor. Format in `layouts/README.md`, findings in LEARNINGS.md ("New ground round Pokke"). A layout can also hide the village's own meshes (`hide MESH`), and the cloud bank round the village is pushed out beyond the new ground (it hid the hunter far south). Since 2026-12-20 the ground can reach 50000 units: the game's collision grid is made bigger and far ground is built in big quads (LEARNINGS "Ground past the old grid").

**A fuller Guild Hall** (2026-12-24; part of Living World): eight more hunters pass through (`PSPRECOMP_MHFU_HALL_CROWD=<0 to 12>`), standing about in parties, at the board, the counter, the tables and the item box. Whoever is behind the wall between the rooms is not drawn (`mods/living_world/mhfu_canteen_wall.hpp`). Test: `hall_crowd`.

**Hunters in the background** (`mods/living_world/mhfu_guild.cpp`, 2026-12-22; part of the Living World mode, with `PSPRECOMP_MHFU_VILLAGE=1`): nine hunters in four parties live on whether you look or not. They set off after a monster of about their level, follow it from area to area, get carted, win or lose, earn, buy better gear and may be laid up after a bad loss. In Pokke a party leaves by the gate when its hunt begins and comes back when it is over, to tell the Elder with a raised fist or a shrug; who was hurt is missing; new armour shows after the next load (a quest, a house). They are kept in the character's own world (`SAVEDATA/LivingWorld/slot1.txt` to `slot3.txt`). F7 in the village lists them. `PSPRECOMP_MHFU_WORLD_GUILD=0` turns them off. Since 2026-12-23 they have names and lives: a few die or are hurt for good, some move on, a beginner takes the place; □ before the board in the Guild Hall opens the list of them (`mods/living_world/mhfu_guild_board.cpp`), and in the hall names show when you are near. The Guild Hall has a dining room behind it, with a hearth, a kitchen and Felynes who cook and serve, where they eat and go in and out, and you can sit down with them (`mods/living_world/mhfu_canteen.cpp`; `PSPRECOMP_MHFU_HALL_ROOM=0` leaves it out; regressions `hall_room`, `hall_cook`, `hall_seat`). `PSPRECOMP_MHFU_GUILD_LIVES=0`: no one goes; `PSPRECOMP_MHFU_GUILD_BOARD=0`: no list, no names. Rules and limits: [LIVING_WORLD.md](LIVING_WORLD.md), milestone 04; regressions `village_guild`, `village_guild_gear`, `village_newcomer`, `hall_list`, CTest `mhfu_guild`.

**Out without a quest** (`mods/living_world/mhfu_roam.cpp`, 2026-12-26; part of the Living World mode): with no quest accepted, Pokke's gate says "Leave the Village"; choose a place on the page (the Snowy Mountains, and every map where you have done a village quest) and you are there with no goal, no time limit and nothing lost by fainting. "Return Home" in the menu brings you back with what you found. Now and then a large monster is about, of a kind whose quest you have done. The page also says who of Pokke is hunting where. English only so far. Test: `roam_gate` and the other `roam_` scenes.

**A party in the field** (`mods/living_world/mhfu_field.cpp`, 2026-12-23; part of the Living World mode): on a quest in the Snowy Mountains, the Desert, the Jungle, the Swamp, the Volcano, Forest and Hills (the last four since 2026-12-26) or the Great Forest (since 2026-12-28) you can meet the background hunters. If your quest's monster is of the kind they are after, it is the same one: they fight it beside you in their own armour, with their own weapons, it fights them back, and whoever kills it, the objective is cleared. They remember whether you helped, watched or left, and tell you so in Pokke. If not, they pass by looking for theirs. They are hunters of their own, never party members. `PSPRECOMP_MHFU_WORLD_FIELD=0` turns it off. What is not there yet: [LIVING_WORLD.md](LIVING_WORLD.md), milestone 04; regressions `field_party`, `field_help`, `field_left`, `field_monoblos`, `field_jungle`, `field_swamp`, `field_velocidrome`, `field_congalala`, `field_gendrome`, `field_iodrome`, `field_volcano`, `field_kutku`, `field_basarios`, `field_gravios`, `field_rathian`, `field_rathalos`.

**What they say** (`mods/living_world/mhfu_talk.cpp`, 2026-12-22; with `PSPRECOMP_MHFU_VILLAGE=1`): press ✕ beside anyone the mod added, in Pokke, on the lane or in the Guild Hall, and they talk in the game's own box about what is true of them: their armour and its price, the last hunt, who is laid up, their wares, the springs. The game's own villagers keep their lines. `PSPRECOMP_MHFU_VILLAGE_TALK=0` turns it off; regressions `village_talk`, `hall_talk`, CTest `mhfu_talk`.

**The lower lane** (`mods/living_world/mhfu_lane.cpp`, 2026-12-22; off unless `PSPRECOMP_MHFU_VILLAGE_LANE=1` or a layout with the word `lane`, such as `layouts/pokke_lower_lane.txt`): a street of homes south-east of Pokke, over a bridge from the ledge beside the Farm Lift: a family home, a hunters' cottage, a work yard and two more homes on the lane, four and a second hunters' cottage on an upper street behind them, up two stone stairs, and behind those **the top street** (2026-12-25), up a third stair or round by a slope at its west end: two homes, the third cottage, two Felyne homes, a yard with a snowman and a bench that looks down over the lane. A palisade, a barred gate, a watchtower and a great bow guard it, with wooded hills and mountains all round. On the open side the great steps go down 330 from the road to the hot springs: a wide stone stairway of three landings, each with a big pool to wade into on a terrace one can walk all round, the water running from one to the next, and on its other side a stall with a bench. A fence taller than a man keeps them from the street, with one gate; it fades while it hides the player. At their foot lie three older pools, the bathhouse and benches under parasols. Stone basins step down beside both stairs of the upper street, for the Felynes, into a stream that feeds the first big pool. Eight stalls in all (hot spring eggs, food, cold milk, keepsakes), and a foot bath by the road. Right after the bridge a stair goes down to **the hollow** (2026-12-25): two terraces with three homes, a bunkhouse for visiting hunters (a covered porch, a weapon rack, two doors), a two-storey guesthouse with a gallery, four small Felyne homes with ears on their roofs, a well, washing, a seat at the edge and a railed gully for the crates of the Farm Lift (2026-12-29); houses there fade while they hide the player. The homes are shells (no doors to go in by) in the village's own style, made from numbers with the village's textures; trees and grass are copied from the player's own game at run time. The village itself stays as it is, but for the one wall that closed the ledge. With `PSPRECOMP_MHFU_VILLAGE=1` people live there: one goes to the yard for wood and ore, two from the upper street go to its rail, the bow, the gate, the yard, a stall or the foot bath, four bathe, seven visitors in everyday clothes go round the stalls, the foot bath and the benches, four pairs walk about and stop to talk, four sit in the big pools and six Felynes in the basins, eight keep the stalls (on a stool, until someone comes to buy), with the background hunters (`PSPRECOMP_MHFU_LIVING_WORLD=1`) two pairs of Pokke's own hunters have the two newer cottages (by turns one pair is at home there, sees to its gear on the bench before the door and sets off from there; after a hunt they come home to it), two live on the top street and go to its yard, its bench or down to a stall, three live in the hollow and go to its well, woodpile and seat, two hunters stay at its bunkhouse, some of the visitors at its guesthouse, four Felynes are about, and two hunters walk to the village, take a quest from the Elder and leave by the gate, later to come home. Regressions `village_lane`, `village_upper`, `village_bath`, `village_springs`, `village_lane_people`, `village_hollow`, `village_top`, `village_cottages`, `village_cottage_home`; findings in LEARNINGS.md ("The lower lane", "The upper street", "The hot spring", "More hot springs, visitors and clothes", "Basins down the stairs, and a stream", "The great steps", "Room at the springs", "The hollow", "The top street", "The cottages have their hunters").

**In-game village editor** (`host/mhfu_stage_edit.cpp`, 2026-12-19; with a layout file set): F6 in the village opens a panel; WASD or a left-drag moves the selected piece, Q/E or a right-drag turns it, R/F/G set its height, Tab/X select, N adds a copy in front of the hunter, [ ] change its mesh, Delete removes it, H hides the nearest original, Enter saves the layout file and U goes back to it. Ctrl frees the pointer: click a piece to pick it and drag it, or click the ground to bring it there; the selected piece is marked with a dotted footprint and an arrow. B edits the new ground's edges; Z and Y undo and redo. A copied house has a working door (□ enters the house, and he comes back out there) and a hidden one loses its door (`PSPRECOMP_MHFU_VILLAGE_SPOTS=0` turns this off). Keys and limits in `layouts/README.md`; regressions `village_edit`, `village_pointer`, `village_undo`, `village_door`.

**Controls** (the game's own): stick moves; in the village □ is the action (doors, bed, talk); on a hunt ○ is the action (supply box, gather) and Start opens the quest menu (□ there zooms the map). Text pages: ✕ next, Left/Right turn pages, ○ exits tutorials. Yes/No prompts start on No.

**Other addresses** (from the Pokee notes, not yet verified here):

| Address | Meaning |
|---|---|
| 0x089CC558 | game system pointer |
| 0x08A62D94 | pad "pressed" |
| 0x08979924 | Data Install table |
| 0x09A04B78+6 | options byte |

## Host notes

**HLE files:**
- `host/mhfu_hle.cpp`: MHFU-only HLE (WLAN MAC, network fallbacks, OSK, printf).
- `host/mhfu_font.cpp`: sceLibFont from Windows GDI Arial.
- `host/mhfu_nid_names.inc`: names for imports the core registry lacks.

**Shared files.** The rest of `host/` is the Coded Arms host (`vcs_*` and `codedarms_*` file names, see [DECISIONS.md](../../docs/DECISIONS.md)). Coded Arms-specific helpers are disabled by `kCodedArmsGameHooks = false` in `vcs_profile.cpp`.

**Name entry.** The OSK returns `MHFU_OSK_TEXT` (default "Hunter") immediately.

**Saves.** Saves go to `SAVEDATA/ULUS10391/` beside the exe, or `PSPRECOMP_SAVEDATA_DIR`. The save before the last stays beside it as `MHP2NDG.BIN.old`: it is used by itself if the last one is empty or gone, and to go back to it by hand, copy it over `MHP2NDG.BIN` with the game closed. To start afresh by hand, remove both.

How each of these facts was found, wrong turns included, is in [LEARNINGS.md](LEARNINGS.md). The parts that apply to any game are in [PORTING_PLAYBOOK.md](../../docs/PORTING_PLAYBOOK.md).

## Testing

Logic run (DX12, about 4 minutes): name a character, save, watch the intro, reach the village.

```powershell
$env:PSPRECOMP_SAVEDATA_DIR = "C:\dev\mhfu\runs\savedata"   # never the real save
$env:PSPRECOMP_STOP_VBLANK = "14000"
$env:PSPRECOMP_CTRL_SCRIPT = "200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2700:0x40;2740:0x40;2780:0x40;2820:0x40;2860:0x40;2900:0x40;2940:0x40;3100:0x4000;3250:0x80;3350:0x4000;3700:0x4000;4000:0x4000;4400:0x4000;4650:0x80;4750:0x4000;5100:0x4000;5400:0x4000"
.\build\mhfu\profiles\mhfu\MHFUNative.exe extracted\PSP_GAME\SYSDIR\BOOT.BIN extracted
```

What the script does:
- **200–2400:** language, logos, title, New Game.
- **2700–2940:** seven Downs to CONFIRM.
- **3100–3350:** Cross, then Left + Cross so "Use this character?" answers Yes (the prompts default to No).
- **3700–4400:** beginner question, "Save this character?", and choosing slot 1.
- **4650–5400:** Left + Cross to confirm the save, then Cross through "Start Game?".

Success shows these stderr lines:
- `[ovl] task: edit_task -> lobby_task`
- `[ovl] sub: demo_sub -> game_sub`
- `[ovl] stage: ... -> stage066`

For pictures, use `PSPRECOMP_SHOT_DIR` with `PSPRECOMP_SHOT_VBLANKS="v1,v2"` or `PSPRECOMP_SHOT_EVERY=N` (DX12, full speed). The software backend's frame dump (`Backend=Software` ini via `PSPRECOMP_CONFIG`, plus `PSPRECOMP_FRAME_DUMP_DIR`, `_START`, `_LIMIT`) is for checking the renderer itself: about 30 minutes to vblank 12,500.

**Runner.** The shared runner does all of the above in one line and makes a contact sheet; the regression runs the kept scenarios (`test/regress.psd1`). See docs/TESTING.md.

```powershell
.\tools\test\run_game.ps1 -Game mhfu -Name t1 -Stop 16000 -Script (Get-Content profiles\mhfu\test\newgame_buttons.txt) -ShotEvery 400   # new game to the village
.\tools\test\run_game.ps1 -Game mhfu -Name l1 -Stop 4500 -FromSave save_village -Script "200:0x4000;..."                                 # from a kept save
.\tools\test\regress.ps1 -Game mhfu
```

**Walking.** `PSPRECOMP_WALK="<start vblank>@x,z;x,z;u<vblank>;..."` with `PSPRECOMP_WALK_CAMERA=89CBD04` walks the hunter through world waypoints (`u<vblank>` waits, e.g. during a talk). `[walk]` lines report each waypoint reached or skipped as stuck. `PSPRECOMP_WATCH=89CBD04+30` logs the hunter's position.

**Routes found so far** (vblanks from Continue on a save made at the bed after the opening):
- village from Continue: ~3,900;
- Elder: walk 4,000–5,418, □ at 5,520, ✕ every 110 from 5,700 to 7,250;
- Training School signpost: walk on from 7,400, □ at 9,150;
- Basic Training accepted: ~12,050; on the hunt at ~13,300.

## References

| Project | License | Use |
|---|---|---|
| [mhfu-decomp](https://github.com/YggdrasziI/mhfu-decomp) | CC0 | Function names may be used |
| [Pokee-MHFU_Recomp](https://github.com/LocalBBQ/Pokee-MHFU_Recomp) | MIT | Reference port of this exact build. Its notes informed the savedata SIZES fix, devctl/power callback values and dialog lifecycle |
| MHForever, FreedomUniteRecomp | GPL-3 | Read only; nothing copied |
| PPSSPP | GPL | HLE behaviour reference; nothing copied. NID names are facts |
