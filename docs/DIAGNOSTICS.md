# Diagnostics and test switches

The runtime and the hosts are controlled by `PSPRECOMP_*` environment variables. This page explains the ones we actually reach for.

[env_switches.tsv](env_switches.tsv) lists **all** of them: name, where each is read, and the comment beside it. Regenerate it after adding a switch:

```bash
node tools/list_env_switches.js . > docs/env_switches.tsv
```

Names marked *(MHFU)* or *(CA)* exist only in that profile's host. The two hosts are forks of each other, so most switches work in both.

## Running a test

| Switch | What it does |
|---|---|
| `PSPRECOMP_STOP_VBLANK=N` | Stop after N vblanks (60 per second of game time). A completed run reports `Runtime stopped: VBlank diagnostic stop at N`. A scheduler deadlock fails the regression |
| `PSPRECOMP_CTRL_SCRIPT="v:buttons[:frames[:lx:ly]];..."` | Press PSP buttons at given vblanks (mask values in [PORTING_PLAYBOOK.md §10](PORTING_PLAYBOOK.md#10-input-and-testing)); `lx:ly` (0..255, 128 centre) holds the stick for the same frames |
| `PSPRECOMP_CTRL_STEPS="cond:buttons[:frames];..."` | Presses that wait for the game: `+N`, `@N` or guest memory (`0x090BDCA2.8=5`), in order. `A>B` as the buttons holds A and taps B in the middle; the hunt autopilot is silent meanwhile. Logs `[steps]` |
| `PSPRECOMP_WALK="start@x,z;x,z;u<vblank>"` + `PSPRECOMP_WALK_CAMERA=ptr` *(MHFU)* | Walk the player through world waypoints: the stick is recomputed every vblank from a camera block (eye at +0x20, target at +0x30). `u<vblank>` waits. `gX,Z` walks there by navmesh route (games with the `worldmesh` capability; ends early if the area changes). Logs `[walk]` reached / stuck |
| `PSPRECOMP_NAV_FLOOR_NY`, `_STEP`, `_CLIMB`, `_DROP` | Navmesh overrides: the least floor normal y (0.7), the step height (45), ledge climbs and drops (the game adapter's `movement_limits()` sets the defaults; MHFU: drop 1500, no climb) |
| `PSPRECOMP_GATHER=<vblank>` + `_BUTTON`, `_TOOL_BUTTON`, `_TAPS` (8), `_KINDS` (`p` plant, `m` mining, `b` bug, `o` other), `_ROAM=N`, `_HOME=area` | Gather autopilot (games with the `gather` capability): route to the nearest wanted point, tap until it is used up, then the next. `_TOOL_BUTTON` is tapped instead at mining and bug points (default `_BUTTON`). `_ROAM` takes N exits to explore further areas (games with `landmarks`); `_HOME` walks back to that area at the end. Waits for the walk and the hunt. Each area visit logs every gather point and landmark spot with the game's type number. Logs `[gather]`. MHFU: `_BUTTON=0x2000` (○, plants), `_TOOL_BUTTON=0x8000` (□, with the pickaxe or bugnet selected) |
| walk step `b<mask>` in `PSPRECOMP_WALK` | Tap these buttons (6 vblanks down, 24 up), then the next step. Logs `[walk] tapped` |
| `PSPRECOMP_WALK_WARP=1` | Each walk step `xN` first puts the player at that exit (games with `teleport`), then walks the last bit: reaches a far area in seconds. Logs `[walk] ... warped to the exit to area N` |
| walk step `xN` in `PSPRECOMP_WALK` | Walk into the exit to area N (games with `landmarks`); done when the area id is N |
| `PSPRECOMP_NAV_PPM=<dir>` | Write the navmesh grid and each planned route as `nav_<vblank>.ppm` (top-down: green walkable by height, red blocked, yellow route). Logs `[mesh]` / `[nav]` |
| `PSPRECOMP_NAV_AREA_GRACE=<vblanks>` | After an area change, wait this long before a stalled route counts as stuck (default 1200: area intros) |
| `PSPRECOMP_CTRL_DIAG=1` *(MHFU)* | Log each pad read while a button or the stick is active (and every 600th): buttons, stick, caller `ra`. Answers "does the game see my input?" |
| `PSPRECOMP_CTRL_FILE=path` | Interactive driving: a file holding `buttons [lx ly]`, re-read every 30 ms |
| `PSPRECOMP_CONFIG=path.ini` | Use this ini instead of the one beside the exe, e.g. `Backend=Software` for frame dumps |
| `PSPRECOMP_SAVEDATA_DIR=dir` | Saves go here. **Always set this in tests** so a run can't overwrite a real save |
| `PSPRECOMP_HOST_INPUT=0` | Ignore the real keyboard and mouse (tests while someone is using the PC) |
| `PSPRECOMP_WINDOW_HOLD=0` | Don't keep the window open after the run stops |
| `MHFU_OSK_TEXT=name` *(MHFU)* | Text the on-screen keyboard returns at once (default "Hunter") |

## Seeing what's on screen

| Switch | What it does |
|---|---|
| `PSPRECOMP_SHOT_DIR=dir` + `PSPRECOMP_SHOT_VBLANKS="v1,v2"` / `PSPRECOMP_SHOT_EVERY=N` *(MHFU)* | Save the DX12 frame at those vblanks as `shot_<v>.ppm`, at full speed. When no GPU frame comes (movies), the displayed RAM framebuffer is saved instead. Only one shot can be pending: list vblanks at least 2 apart |
| `PSPRECOMP_FRAME_DUMP_DIR=dir` (+ `_START`, `_LIMIT`, `_DUPLICATES`) | Write the guest framebuffer each frame as PPM. **Software backend only**: DX12 renders on the GPU and the dump stays black |
| `PSPRECOMP_MPEG_FRAME_DUMP_DIR=dir` | Write some decoded movie frames, to tell decoder output apart from presentation |
| `PSPRECOMP_DX12_FRAME_TRACE_FILE=path` | Creating that file traces the next DX12 frame's batches; a small mesh without depth write is listed corner by corner (`mesh=`) |
| `PSPRECOMP_CLICK_FILE` / `_HOVER_FILE` / `_KEY_FILE` *(CA)* | Inject a click, pointer move or key presses from a file (menu and UI tests) |

## Why is it stuck?

| Switch | What it does |
|---|---|
| *(always on)* guest error report | On a guest error or abnormal stop the host prints registers and a **named stack backtrace** (`[guest] sp+0xC 0x08859124 <sub_088590B0+0x74>`). Names come from the profile's `re/symbols.txt` (`PSPRECOMP_SYMBOLS_DIR`) |
| `PSPRECOMP_EVENT_DIAG=1` (+ `_FILTER=name`, `_STOP_POLLS=N`) | Log event-flag polls; after N polls of a matching flag, stop and dump **every thread** (state, pc, ra, wait) plus the ready queue. The best first look at a hang |
| `PSPRECOMP_SCHED_DIAG=1`, `PSPRECOMP_THREAD_DIAG=1` | Scheduler and thread lifecycle |
| `PSPRECOMP_CALLBACK_DIAG=1` *(MHFU)* | Callback notify and deliver (uid, function, owner thread). "notify" without a later "deliver" means the owner never reached a `*CB` wait that runs callbacks |
| `PSPRECOMP_HLE_HISTOGRAM=1` | At exit, the most-called imports (top entries only: a missing import may just be lower in the list). Shows what a loop is doing |
| `PSPRECOMP_HLE_TIME=1` | Time spent per HLE |
| `PSPRECOMP_TRACE_PC=0x...`, `PSPRECOMP_COUNT_PC=a,b,...` (+ `_ARGS=N`) | Report when a guest pc is dispatched / count hits of up to 8 addresses; `_ARGS=N` prints a0..t1 and ra for the first N hits. Both see calls *between* generated units only: a call inside one unit is a C++ goto and is not counted |
| `PSPRECOMP_HUNT=<vblank>` + `_ATTACK`, `_CARVE`, `_SHEATHE` (button masks), `_RANGE`, `_KIND`, `_KILLS`, `_CARVES`, `_LOG=N` | Hunt autopilot (games with the `actors` capability): walk to the nearest live actor, attack in range, sheathe, carve until carved out, next. Chases by navmesh route when the game has the `worldmesh` capability. Waits while a `PSPRECOMP_WALK` route walks. Actors in the hunter's area come first; a target in another area (`Actor::area`) is followed through the exits (`landmarks`). `_LOG` adds positions and a screenshot every N vblanks (with `PSPRECOMP_SHOT_DIR`). MHFU: `_ATTACK=0x1000 _CARVE=0x2000 _SHEATHE=0x8000` |
| `PSPRECOMP_MHFU_HUNTER_HP=max|N`, `PSPRECOMP_MHFU_MONSTER_HP=N` *(MHFU)* | Combat test switches: hold the hunter's HP at max (or N) every vblank (0 faints once, then the game ignores it; 1 lets every monster hit faint, `cart`); cap every monster's HP at N (1 = one-hit kills). AI, collision and damage code still run. Fixed-time button scripts desync when a fight ends early |
| `PSPRECOMP_MHFU_SUMMON=kind` *(MHFU)* | When a monster of that kind is in another area, move it into the hunter's area, 800 units away (experimental; for fights where the way there is not walkable yet). Logs `[mhfu] test summon` |
| `PSPRECOMP_MHFU_SUMMON_AFTER=N` *(MHFU)* | With `_SUMMON`: only once the hunter has been in this area for N vblanks, so it does not land where they came in (a lake, a wall) |
| `PSPRECOMP_MHFU_SUMMON_AT=dx,dz` *(MHFU)* | With `_SUMMON`: that far from the hunter instead of 800,0 (where that is a lake or a wall) |
| `PSPRECOMP_MHFU_SUMMON_IN=area` *(MHFU)* | With `_SUMMON`: bring it only while the hunter is in that area, not into the camp as well |
| `PSPRECOMP_MHFU_FIELD_PARTY="target,area,health,gear[,wounds]"` *(MHFU, Living World)* | The first party of the background hunters is out after that target (0 = Giadrome, 1 = Daimyo Hermitaur, 2 = Blangonga, ...) in that area as the first quest begins; health of the monster and of the hunters in thousandths, gear a level |
| `PSPRECOMP_MHFU_FIELD_TEST="V:x,z,facing,class,rarity,motion/N;..."` *(MHFU)* | From vblank V of a quest a hunter with a weapon of that class stands there and plays that motion, then the next one every N vblanks: to film what a motion is |
| `PSPRECOMP_MHFU_FIELD_CLASS="10,1,5"` *(MHFU)* | The hunters in the field carry these weapon classes in turn (10 bow, 1 light and 5 heavy bowgun) |
| `PSPRECOMP_MHFU_FIELD_SHOTS=1` *(MHFU)* | Every new attack (arrow, bullet, swing) with its first 256 bytes, every new object, and the player's motions |
| `PSPRECOMP_MHFU_FIELD_WATCH=N` *(MHFU)* | To film: the player is kept behind the N-th hunter in the field and looks at its monster |
| `PSPRECOMP_MHFU_FIELD_RUN="x,y,z;x,y,z"` *(MHFU)* | The hunters in the field run from one place to the next and round again instead of fighting (over a ledge, say) |
| `PSPRECOMP_MHFU_FIELD_LEDGE=0` *(MHFU)* | Control: they slide up and down ledges, without the climb and the jump |
| `PSPRECOMP_MHFU_FIELD_GROUP=0` *(MHFU)* | Control: a party that passes runs in a file, not side by side at a walk |
| `PSPRECOMP_MHFU_VILLAGE_WALL_DUMP=<file>` *(MHFU)* | Pokke's floor and walls, a triangle a line, once the village is up |
| `PSPRECOMP_MHFU_LANE_DUMP=<file>` *(MHFU, Living World)* | All that is drawn of Pokke, the game's and ours, a triangle a line. With the one above: `profiles/mhfu/tools/open_edges.js` finds drops without a rail |
| `PSPRECOMP_MOD_MEMORY_SHIFT=<hex bytes>` | Small blocks of the mods' memory begin that much higher. What the mods give the game (textures, objects) lies elsewhere then, as it does with another set of mods: finds faults that hang on an address. |
| `PSPRECOMP_MHFU_FIELD_SKILL="10,50,95"` *(MHFU)* | How well the hunters in the field read their monster, 0 to 100, in turn, whatever their skill |
| `PSPRECOMP_MHFU_FIELD_READ=0` *(MHFU)* | Control: they do not read the monster's moves, neither roll nor guard |
| `PSPRECOMP_MHFU_FIELD_MOVES=1` *(MHFU)* | Each move of a party's monster, when its attacks can hit in it, and where the hunters stood |
| `PSPRECOMP_MHFU_FIELD_HANDS=0` or `1` *(MHFU)* | 0 (control): the hunters' weapons are in the hand or on the back at once, without the motions. 1, with `_FIELD_RUN`: they take them out at one end and put them away at the other |
| `PSPRECOMP_MHFU_FIELD_BOOK=0` *(MHFU)* | The hunters in the field begin knowing no monster's moves and learn all of them by watching (`LivingWorld/moves.txt` next to the save) |
| `PSPRECOMP_MHFU_FIELD_AGAIN="V,target,area"` *(MHFU)* | Test: at vblank V of the quest the first party has lost, and is out again after another target |
| `PSPRECOMP_MHFU_FIELD_HUNTS=0`, `PSPRECOMP_MHFU_FIELD_END=0` *(MHFU)* | Controls: a party keeps the monster it first had, whatever it hunts now and in any region; the hunters in the field go on after the game has freed the quest's objects |
| `PSPRECOMP_MHFU_FIELD_LOG=N` *(MHFU)* | Every N vblanks: where each hunter in the field is, and what they do |
| `PSPRECOMP_MHFU_FIELD_DOOR=1` *(MHFU)* | A party always comes into the area by its exit, not already at the monster (to test the way in: on the snowy peak it ends below a cliff). Logs `[field] ... climbs from` |
| `PSPRECOMP_MHFU_QUEST_HOLD=1` *(MHFU)* | Test: every quest becomes a trip without goal or end, as by the gate; "Return Home" ends it. Logs `[roam]` |
| `PSPRECOMP_MHFU_ROAM=0`, `PSPRECOMP_MHFU_ROAM_KEEP=0` *(MHFU)* | Controls for roaming: the gate stays shut without a quest; going home takes everything back, as the game does for an abandoned quest |
| `PSPRECOMP_MHFU_ROAM_QUEST=<number>` *(MHFU)* | Test: the quest underneath a trip (10101 none, 10104 Giadrome, 10105 Bulldrome, 10203 Khezu, 10302 Blangonga, 10401 Tigrex; the others in `places()`, `mhfu_roam.cpp`), for the place chosen |
| `PSPRECOMP_MHFU_ROAM_PLACES=1` / `0` *(MHFU)* | Test: every map on the gate's page, whatever the player has done; or the Snowy Mountains only |
| `PSPRECOMP_MHFU_MARKET=0` / `2` *(MHFU)* | The hunters sell nothing at the lane's stall and ask for nothing (a control); or test: the player's hunter knows every item |
| `PSPRECOMP_MHFU_PURSES=0` *(MHFU)* | The hunters live by the Guild's fee alone: no supplies, no carves sold, no deals between them, and what the player sells at the stall is gone (a control) |
| `PSPRECOMP_MHFU_LANE_PRICES=0` *(MHFU)* | The Lower Lane's stalls ask the game's prices, whatever the hunters win or lose (a control) |
| `PSPRECOMP_MHFU_PACKS=0` *(MHFU)* | Beaten hunters leave no pack behind (a control) |
| `PSPRECOMP_MHFU_PACK="area,told[,x,y,z]"` *(MHFU, Living World)* | Test: the first party has just lost its pack in that area (the number of its stage by day, on any of the seven maps); told 1: the village knows. Without a place one is looked for as the player gets there. Logs `[pack]` |
| `PSPRECOMP_MHFU_PACK_CHANCE=100` *(MHFU, Living World)* | Test: how many of a hundred beaten parties leave a pack (33) |
| `PSPRECOMP_MHFU_PACK_TOUR=1` *(MHFU, Living World)* | Test, with `PSPRECOMP_MHFU_PACK`: the pack lies in whichever area the player comes to. With `PSPRECOMP_HUNT_ROAM=1` and a `PSPRECOMP_HUNT_KIND` nobody has, one run looks for a place in most areas of a map |
| `PSPRECOMP_MHFU_VILLAGE_COUNTER=0` *(MHFU, Living World)* | At a stall a passer-by can be asked instead of its keeper, as before 2026-12-29 (a control) |
| `PSPRECOMP_MHFU_WORLD_QUESTS=0` *(MHFU)* | Beaten hunters ask the player for nothing (a control). The test runner sets it; a scene that wants requests sets 1 |
| `PSPRECOMP_MHFU_WORLD_QUEST="map,target[,1]"` *(MHFU, Living World)* | Test: the first party has just lost to that monster there and asks for help (map in `hunt_maps()`, target in `guild_targets()`, e.g. `1,4` the Monoblos in the Desert); 1: it lost one of its own. The character must have done the quest. Logs `[asks]` |
| `PSPRECOMP_MHFU_ERRANDS=0` *(MHFU)* | The lane's keepers ask the player for nothing (a control). The test runner sets it; a scene that wants errands sets 1 |
| `PSPRECOMP_MHFU_ERRAND="stall,item[,number]"` *(MHFU, Living World)* | Test: that keeper (0 to 7) asks for that, from the first load on, e.g. `1,202,3` iron ore by the bridge (the pairs: `errand_goods()`). Logs `[errands]` |
| `PSPRECOMP_MHFU_LIGHTING=original\|cinematic[:strength]\|neutral` *(MHFU)* | Goes over the Living World's `lighting.ini`. `neutral`: the whole pass, changing nothing (a control). Logs `[lighting]` |
| `PSPRECOMP_MHFU_SHADE=strength[:reach]` *(MHFU)* | The soft shadows alone, also with the lighting original (1 is full, 0 none; reach in the game's units, 350). `[lighting]` counts the pictures `shaded` |
| `PSPRECOMP_MHFU_FIRES=strength[:flicker]` *(MHFU)* | The light of flames and lamps alone, also with the lighting original (1: twice as bright beside one; 0 none; flicker 0 to 1, 0.12). `[lighting]` counts lights and their cost |
| `PSPRECOMP_MHFU_SUN=strength[:all]` *(MHFU)* | The shadows of the sun, and by night of the moon, alone, also with the lighting original, in places that have one (0.38 beside a strength of 1, 0 none); with `:all` in every place, caves and nights too, to judge which should have one. `[lighting]` counts the pieces of the place, how often they were drawn from the sun, what moves, and the processor's time |
| `PSPRECOMP_GE_BLEND=0` | Only the five commonest ways of blending; the others solid, as before 2026-12-30 (light beams as black shapes). A line `[ge-blend]` names a rarer way when it is first set up (two that come to the same for D3D12 are named once) |
| `PSPRECOMP_GE_SUN_DIAG=vblanks` | Every so many vblanks (`[ge-sun]`): the pieces kept, how often they were drawn from the sun, what moves, where the sun stands, and the first light the game puts on people, turned into the place's own space. The direction that stays the same while the camera turns is the place's sun (MHFU's is read from the game). Also each mesh with a matrix of its own, with its size, and those that are found to move |
| `PSPRECOMP_GE_LIGHT_DIAG=vblank[,vblank...]` | What the renderer took for lights then, from the camera, and how the view had moved (`[ge-lights]`). Its printing is slow; it does not count for speed |
| `PSPRECOMP_MHFU_FIELD_WEAPON=0` *(MHFU)* | Hunters in the field have the weapon on the back in a fight too, as before 2026-12-27 (a control). With `PSPRECOMP_MHFU_FIELD_LOG` each change is logged |
| `PSPRECOMP_MHFU_VILLAGE_TABLES=0` *(MHFU)* | The hall's people walk as before 2026-12-27: through the tables (a control). Logs `walks through a table` |
| `PSPRECOMP_MHFU_GROUND_SHADOW=0` *(MHFU)* | The round shadows of large monsters as the game draws them, flat and level, instead of laid on the ground. `[lighting]` counts the ones laid |
| `PSPRECOMP_MHFU_LIGHTING_PAIR=1`, `sun` or `ground` *(MHFU)* | The picture that `PSPRECOMP_SHOT_BETWEEN` keeps has the game's look, or all but the sun, or all but the round shadows laid on the ground: before and after of one moment. Nothing flickers in the window |
| `PSPRECOMP_MHFU_GUILD_MORE=0` *(MHFU)* | The guild as it was before 2026-12-26: six monsters, each on its first map. Scenes that need what a seed used to give set it |
| `PSPRECOMP_MHFU_FIELD_ANSWERS=0` *(MHFU)* | Control: every attack that touches a hunter in the field is a wound, a roar or the wind of wings too, as before 2026-12-29 |
| `PSPRECOMP_MHFU_FIELD_STOPS=0` *(MHFU)* | Control: a party that only passes goes straight through, without a stop at a plant |
| `PSPRECOMP_MHFU_FIELD_TOOLS=0` *(MHFU)* | Control: they gather plants only, no ore and no insects. `2` (test): insects only, however far |
| `PSPRECOMP_MHFU_FIELD_SMALL=0` *(MHFU)* | Control: a party on its way runs from a small monster that strikes it (else it fights it off and goes on) |
| `PSPRECOMP_MHFU_FIELD_BACK=0` *(MHFU)* | Control: where an area has no way across, no party is seen (else it comes in, gathers and leaves by the same exit) |
| `PSPRECOMP_MHFU_FIELD_FISH=0` *(MHFU)* | Control: nobody fishes. `2` (test): they go to the lake of the area however far it is, and stop at nothing else |
| `PSPRECOMP_MHFU_PLAYER_ACT="V:group,action;..."` *(MHFU)* | Test: the player's hunter does that action of the game's at vblank V of the quest (a roar, wind, a throw), to time its motions |
| `PSPRECOMP_MHFU_FIELD_SAFE=0` *(MHFU)* | Control: a roll or a hop of a hunter in the field may end on any floor, not only where one can walk |
| `PSPRECOMP_MHFU_FIELD_SEEN=0`, `PSPRECOMP_MHFU_WORLD_FIELD=0` *(MHFU)* | Controls: monsters do not notice the hunters in the field; no hunters in the field at all |
| `PSPRECOMP_MHFU_WORLD_HUNTED=0` *(MHFU)* | Control: what the village's hunters hunt in the background leaves the monsters on the maps alone |
| `PSPRECOMP_MHFU_WORLD_MAPS=0`, `PSPRECOMP_MHFU_WORLD_WORDS=0` *(MHFU)* | Controls: only the Snowy Mountains remember their monsters, as until 2027; the village says nothing of them |
| `PSPRECOMP_WALK` token `cX,Z` | Climb: stand, tap `PSPRECOMP_WALK_CLIMB` (default 0x2000) with the stick toward X,Z, keep steering while the player rises (ledges, ivy); up to 4 tries |
| `PSPRECOMP_MHFU_LOG_POS=N` *(MHFU)* | Log the hunter position and area every N frames |
| `PSPRECOMP_MHFU_WALLS=1` *(MHFU)* | Add the wall mesh (steep triangles, *(0x09D19A90)) to the collision the navmesh uses; off by default because it over-blocks (LEARNINGS 2026-12-11) |
| `PSPRECOMP_HUNT_WAIT_AREA=N[,x,y,z]` | A target in another area is waited for in area N instead of being chased. With a place the hunter is put there and stands still, away from the ways out |
| `PSPRECOMP_HUNT_ROAM_WAIT=N` | With HUNT_ROAM: wait N vblanks in an empty area (respawns) before roaming on |
| `PSPRECOMP_HUNT_AIM=1` | Ranged hunt (games with the `aim` capability): in range the hunter stands still and the adapter points its drawn bow or bowgun at the target every vblank (`aim_at`: body facing, aim heading, pitch). Logs `[hunt] ... aim on/off` with `PSPRECOMP_HUNT_LOG` |
| `PSPRECOMP_HUNT_AIM_HOLD=mask` | With HUNT_AIM: buttons held while aimed (the bow's R) |
| `PSPRECOMP_HUNT_AIM_HEIGHT=N` | With HUNT_AIM: aim N units above the target's origin (default 100) |
| `PSPRECOMP_HUNT_AIM_MIN=N` | With HUNT_AIM: step back when nearer than N (default 300; 100 suits bowguns), or when the pitch cannot reach (a flyer overhead) |
| `PSPRECOMP_HUNT_FIRE_EVERY=N` | With HUNT_AIM: tap `PSPRECOMP_HUNT_ATTACK` every N vblanks (default 24) |
| `PSPRECOMP_HUNT_AIM_GIVEUP=N` | With HUNT_AIM: after N/2 aimed vblanks without damage close in to half the range; after N more, skip the target (default 1200; it is retried later). Logs `[hunt] ... no damage on ...` |
| `PSPRECOMP_HUNT_WARP=1` | Test bots (adapter `teleport`). When the hunt cannot walk to an exit (no route, near or far, then walking straight fails), it puts the hunter on the exit once per area visit and lets the game change areas: logs `[hunt] ... warped to the exit to N`. When a target cannot be reached or takes no damage, it puts the hunter 150 units from it at its height instead of skipping it, at most once per 3000 vblanks per target: logs `[hunt] ... warped beside 0x...` |
| `PSPRECOMP_HUNT_RELOAD=mask:N` | With HUNT_AIM: tap a reload every N vblanks in range (MHFU bowguns: `0x1000:150`) |
| `PSPRECOMP_MHFU_AIM_LOG=N` | MHFU: log every Nth `aim_at` call (`[aim] class ... action ... yaw ... pitch`) |
| `PSPRECOMP_WALK_CAMERA_PROGRESS=1` | Straight waypoints measure progress from the camera target (the old way) instead of the player position, for button scripts timed with it |
| `PSPRECOMP_WALK_DEBUG=1` | Straight walk waypoints log `[walk] debug at (x,z) eye (...) target (...) stick lx,ly` every 30 vblanks |
| `PSPRECOMP_HUNT_ROAM=1` | When the hunter's area has no target left and `PSPRECOMP_HUNT_KILLS` is not reached, walk to the least-visited neighbouring area and keep hunting (small monsters exist only in the current area). Logs `[hunt] ... roaming from area A to area B` |
| `PSPRECOMP_MHFU_POKE=offset:hexbytes,...` *(MHFU)* | Write bytes at GameSys + offset once the hunter is live, again after each overlay change (progress experiments). Logs `[mhfu] test poke` |
| `PSPRECOMP_MHFU_QUEST_TIME=S` *(MHFU)* | In a quest, cap the time left at S seconds (test time-up failure). Logs `[mhfu] test quest time` |
| `PSPRECOMP_MHFU_BOX=id:count,...`, `PSPRECOMP_MHFU_LOG_ZENNY=1` *(MHFU)* | Item Box test switch (1000 slots, GameSys + 0x3428): hold at least `count` of each id, re-applied after loads; logs `[mhfu] test box` and `[mhfu] box: item 202 20 -> 17` when the game changes them. LOG_ZENNY logs every money change once a hunter is loaded |
| `PSPRECOMP_MHFU_POUCH=id:count,...` *(MHFU)* | Once the hunter is live, hold at least `count` of each item in the pouch (ids: text table 1; 163 Herb, 173 Mountain Herbs). Logs `[mhfu] test pouch` |
| `PSPRECOMP_MHFU_ZENNY=N`, `PSPRECOMP_MHFU_GEAR=best|kind:id,...` *(MHFU)* | Test wealth: keep at least N zenny (buying still works); once the hunter is live, wear these pieces and add them to the equipment box (kinds: 0 legs, 1 head, 2 chest, 3 arms, 4 waist, 5 blademaster weapon, 6 gunner weapon). `best` = Shining Wyvern Blade (Sword and Shield, raw 240) + White Fatalis Z. The look and stats change at the next area load. Logs `[mhfu] test gear` |
| `PSPRECOMP_FONT_DIAG=1` *(MHFU)* | sceLibFont: glyphs the host font lacks (drawn from the fallback font) and, for non-ASCII codes, where each glyph image is written (format, position, buffer) |
| `PSPRECOMP_GAME_PRINT=1` *(MHFU)* | Print the game's own debug printf (0x0880D9EC) as `[game-print]` |
| `PSPRECOMP_NO_CHAIN=1` + `PSPRECOMP_TRACE=1` | Full dispatch trace (large). Use with a low `PSPRECOMP_MAX_DISPATCHES` |
| `PSPRECOMP_WATCH_WRITE=0x...` (+ `_SIZE`) | Report writes to a guest address range |
| `PSPRECOMP_RAM_DUMP_ON_ERROR=file`, `PSPRECOMP_RAM_DUMP_TRIGGER=path` | Dump user RAM on an error, or when a file appears (diff two dumps to find a variable) |
| `PSPRECOMP_WATCH="ptr+off"` (+ `_EVERY`, `_COUNT`, `_DIRECT`) *(MHFU)* | Log floats at [ptr]+off every N vblanks, e.g. the MHFU camera `89CBD04+20` with count 7 = eye and hunter |
| `PSPRECOMP_RAM_DUMP_DIR=dir` (+ `_START_VBLANK`, `_END_VBLANK`, `_INTERVAL`) | Dump user RAM (64 MiB from 0x08000000) at intervals. Dump while standing, moving, stopped, and search for values that change only while moving: that is how the MHFU camera and positions were found |
| `PSPRECOMP_MHFU_PUT=vblank:x,y,z;...` *(MHFU)* | Puts the hunter there at that vblank (tests of places a save cannot walk to). Logs `[mhfu] test: the hunter is put at` |
| `PSPRECOMP_MHFU_VIEWS=<file>` *(MHFU)* | A test's own camera, for films and pictures. Lines `V ex ey ez tx ty tz`: from vblank V on, from that eye towards that point; `V follow far down yaw turn`: over a party's fight, so far off, looking down so many degrees, from that side, turning so many degrees a second; `V face far down side turn`: from behind the hunters, low, past them at their monster, `side` degrees round and turning `turn` a second; `V head far down side turn`: before the monster, `side` degrees off the way it looks, with its hunters; `V drink far down side`: from then on, whenever one of them drinks a potion, a glide over to them, the monster behind, and back; `V round up step every`: over the hunter's head, looking round the horizon, `up` degrees up and `step` degrees further every `every` vblanks, for a place's whole sky; `V` alone ends it. Only what is drawn changes |
| `PSPRECOMP_MHFU_HIDE_PLAYER=1` *(MHFU)* | The player's hunter, weapon and round shadow are not drawn (films of places and their people); the game goes on with him |
| `PSPRECOMP_POKE_FILE=path` | Write "address value" lines into guest memory (try a fix live) |

## Subsystems

| Switch | Logs |
|---|---|
| `PSPRECOMP_IO_DIAG=1`, `PSPRECOMP_ASYNC_IO_DIAG=1`, `PSPRECOMP_DISC_READ_DIAG=1`, `PSPRECOMP_UMD_DIAG=1` | File and disc I/O, devctl commands (`[io] devctl <device> cmd=`) |
| `PSPRECOMP_NO_IO_TIMING=1` | Make I/O complete instantly (to test whether a bug is timing-related) |
| `PSPRECOMP_SAVEDATA_DIAG=1` *(MHFU)* | Savedata mode, names and result codes |
| `PSPRECOMP_MPEG_DIAG=1` | PSMF header, source file, ring buffer, AUs, decoded frames |
| `PSPRECOMP_AUDIO_DIAG`, `PSPRECOMP_SAS_DIAG`, `PSPRECOMP_ATRAC_DIAG`, `PSPRECOMP_AUDIO_WAV=file` | Audio paths (`[audio] output` shows each buffer's volume and peak); the last records output to a WAV. Audio needs real-time pacing: with `PSPRECOMP_FRAME_LIMIT=0` the host drops buffers as too far ahead |
| `PSPRECOMP_GE_DIAG`, `PSPRECOMP_GE_RENDER_TRACE` (+ vblank window) | GE command processing |
| `PSPRECOMP_GE_TRANSFER_DIAG=1` | GE block transfers (0xEA): source, destination, size; framebuffer readbacks |
| `PSPRECOMP_GE_TRANSFER_READBACK=0` | Turn off filling framebuffer→RAM copies from a GPU snapshot (on by default with DX12) |
| `PSPRECOMP_GE_TEX_WATCH=start,end` (hex) (+ `_FROM=<vblank>`) | Every draw that samples from or renders into that address range, with its render state and first vertex words |
| `PSPRECOMP_GE_SKIP_PCS=hex,hex-hex,...` | Skip the draws at these display-list addresses, or from one to another (bisect which draw breaks a picture). Lists in a row count as one draw, at the first one's address |
| `PSPRECOMP_DMAC_DIAG=1` *(MHFU)* | sceDmacMemcpy copies of 64 KB or more |
| `PSPRECOMP_FRAME_LIMIT=0` | No frame limiter: deterministic timing (the test runner's default). `@<vblank>`: none until then, for a timed run that has to get somewhere first |
| `PSPRECOMP_RTC_FIXED=<unix seconds>` | The PSP clock (sceRtcGetCurrentTick) starts at that time and advances 1/60 s per vblank instead of following the PC clock. Games that seed random numbers from the clock then repeat every roll, so a run can be replayed exactly (MHFU: quest start areas, fish bites) |
| `PSPRECOMP_MHFU_MAP_LOOK=0` | MHFU: leaves the town maps as the game built them (no added sky, house wall, hall front or backs of houses): the control for `mhfu_map_look.cpp` and `mhfu_house_backs.cpp`. With `PSPRECOMP_MHFU_LOG_POS` set, `[map]` lines say how many pieces are drawn |
| `PSPRECOMP_MHFU_PHOTOS_DIR=<folder>` | MHFU: where P saves its photos (default `photos` beside the executable). `=0`: no photo key, and P is START on menus again |
| `PSPRECOMP_MHFU_BACKS_FADE=0` | MHFU: the backs of the houses come in at once when the camera turns, not over 0.4 s: the control for the fade |
| `PSPRECOMP_LOOK_FILE=<path>` | "yaw pitch" radians added to the mouse look every vblank, re-read every 6 vblanks: tests the mouse camera without a mouse (Coded Arms; MHFU: pitch steps the fixed camera tilts on hunts, and MHFU also reads "yaw pitch until from": only between those vblanks) |
| `PSPRECOMP_MHFU_CAMERA_HOLD=0` *(MHFU)* | On a hunt the game turns the view back from walls and behind the hunter, as before 2026-12-25, and the eye does not go up over him at a wall |
| `PSPRECOMP_MHFU_CAMERA_LOG=1` *(MHFU)* | Every 60 vblanks (`=N`: every N): the hunt camera's yaw and the village free camera's turn and tilt; and what is drawn: which of the game's cameras, its record and kind (0 turns, 1 fixed, 2 on a rail, 3 follows), the eye, its heading |
| `PSPRECOMP_MHFU_CAMERA_ZONES=1` *(MHFU)* | On a hunt the corners with a camera of their own use it, as in the game (it does not turn with the mouse) |
| `PSPRECOMP_MHFU_CAMERA_FOV=<degrees>` *(MHFU)* | How wide the view is on a hunt, up and down, over `camera_fov` in keys.ini (50 to 75; 0: the game's own, 50) |
| `PSPRECOMP_MHFU_CAMERA_DISTANCE=<factor>` *(MHFU)* | How far the camera stands on a hunt at the start, over `camera_distance` in keys.ini (0.5 to 1.4; 1: the game's own) |
| `PSPRECOMP_MHFU_FARM_ORBIT=0` *(MHFU)* | At the Farm and in the Kitchen the picture is turned, not the camera, as before 2026-12-26 |
| `PSPRECOMP_MHFU_CAMERA_SPRINT=0` *(MHFU)* | The camera does not go back in a sprint, over `camera_sprint` in keys.ini |
| `PSPRECOMP_PRESENT_LOG=1` | `[shown] vblank= us= kind=` for each picture given to the window: `game` drawn this vblank, `flip` an older finished buffer flipped to, `cpu` a CPU one. With `PSPRECOMP_FRAME_LIMIT=1` it shows how evenly they come |
| `PSPRECOMP_SHOT_BETWEEN=<v1,v2,...>` | The first picture between two of the game's at or after each vblank, as `between_<v>.ppm` in `PSPRECOMP_SHOT_DIR`; `[shot] between <v>: none` when there is none within 8 vblanks |
| `PSPRECOMP_MHFU_BETWEEN=0/1/2` *(MHFU)* | Pictures between the game's, over `smooth_camera` in keys.ini: none; also without the frame limiter (tests); 2: every picture once more as it was (must be the same to the pixel) |
| `PSPRECOMP_MHFU_CAMERA_LATE=0` *(MHFU)* | Pictures are drawn as the game built them, not turned on by what the mouse did since (two vblanks more behind the hand) |
| `PSPRECOMP_MHFU_CAMERA_SOFT_WALLS=0` *(MHFU)* | On a hunt a wall brings the eye in all at once, when it is there, as the game does; with it, `walls:` log lines (`CAMERA_LOG`) give the game's distance, the look-ahead's and the one shown |
| `PSPRECOMP_MHFU_SHEETS=0` *(MHFU)* | Mist that goes with the camera (the Swamp by night) keeps the game's size, made for its narrower view, instead of growing with ours. With `CAMERA_LOG` a line says by how much |
| `PSPRECOMP_MHFU_FADE=0/1` *(MHFU)* | What stands between the camera and the hunter is drawn see-through, over `fade_in_way` in keys.ini. With `CAMERA_LOG`, `fades:` lines give the strength, his place and the marks on his draws; `PSPRECOMP_DX12_FRAME_TRACE` lists each draw's `mark=` and whether it `fades=` |
| `PSPRECOMP_MHFU_CAMERA_EASE_OUT=0` *(MHFU)* | On a hunt an eye that a wall had brought in goes back out in one picture |
| `PSPRECOMP_MHFU_MOUSE_CAMERA=0` *(MHFU)* | Do not hook the camera update; no mouse camera |
| `PSPRECOMP_MHFU_CONTROLS=psp` *(MHFU)* | The PSP layout instead of the modern keyboard and mouse one (right-drag turns the camera) |
| `PSPRECOMP_MHFU_MOUSE_SMOOTH=1` *(MHFU)* | The view glides after the mouse, as before 2026-12-25. With `PSPRECOMP_INPUT_DIAG=1` the log says after each move whether the view is with the mouse or how far behind |
| `PSPRECOMP_MHFU_MENU_MOUSE=0` *(MHFU)* | The pointer finds the menus' rows by their green bar in the picture, as before 2026-12-25. With `PSPRECOMP_INPUT_DIAG=1` the new way logs `[menu-mouse]` lines |
| `PSPRECOMP_MHFU_KEY_CAPS=0` *(MHFU)* | The game's own PSP buttons instead of the player's keys. With `PSPRECOMP_INPUT_DIAG=1` each place that draws a button logs one `[key-caps]` line (its return address, the button, the key) |
| `PSPRECOMP_MHFU_MENU_KEYS=0` *(MHFU)* | The menu keys of before 2026-12-25 instead of the `menu_` lines of keys.ini |
| `PSPRECOMP_MHFU_MODEL_VIEWER=0` *(MHFU)* | The smith's model viewer as the game has it: no turning or zooming with the mouse. With `PSPRECOMP_INPUT_DIAG=1` the new one logs `[model-viewer]` lines |
| `PSPRECOMP_MHFU_KEYS=<path>` *(MHFU)* | The key file to use instead of `mods/modern_controls/keys.ini` beside the executable (written with the defaults if missing) |
| `PSPRECOMP_MHFU_KEY_SCRIPT="vblank:Key+Key:vblanks;..."` *(MHFU)* | Holds PC keys (names as in `keys.ini`, e.g. `W`, `Mouse1`, `Space`) through the window's real key path, without the real keyboard; needs `PSPRECOMP_WINDOW=1`. Tests the modern layout. `vblank:Click@u,v:0` and `vblank:Hover@u,v:0` are a mouse click or pointer move on the picture (u, v 0..1). The wheel cannot be scripted |
| `PSPRECOMP_MHFU_CONTROLS_LOG=1` *(MHFU)* | The PSP buttons and stick the modern layout sends, on each change; each turn of a swing or a guard to the view; and with the weapon out every motion of the hunter, where he faced before it and where the nearest monster is (motions 1413 and 1415 are blocked blows, 201 to 208 blows that landed) |
| `PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0` *(MHFU)* | Control: blows go where the hunter walks and a guard stays as it was raised, as on the PSP |
| `PSPRECOMP_MHFU_HUNTER_DUMP=v1,v2,...` *(MHFU)* | The followed hunter's first 0x800 bytes as hex at those vblanks, for RAM diffs |
| `PSPRECOMP_INPUT_DIAG=1` | Pad state the game reads |

## Performance

| Switch | What it does |
|---|---|
| `PSPRECOMP_FPS_LOG=1` *(CA)* | Game frames per real second |
| `PSPRECOMP_GUEST_PROFILE=1` (+ `_FILE`) | Sample which guest functions take host time (`re/host_profile.js` summarises by function; `tools/host_lines.js` by source line, with a host built with `-DPSPRECOMP_HOST_LINE_TABLES=ON`) |
| `PSPRECOMP_GE_ASYNC_TRACE=1` | With the GE on its own thread (`PSPRECOMP_GE_ASYNC=1`, MHFU's default; `=0` turns it off): one line per GE worker event and thread switch, kept in memory and printed at exit |
| `PSPRECOMP_GE_JOIN_CENSUS=<vblank>` | From that vblank on, count what commands stand between two draws, and print the commonest at exit: draws with nothing between could be one |
| `PSPRECOMP_GE_JOIN_STRIPS=0` | Draw each strip of a run by itself again instead of the run as one triangle list (`host/psp/ge_join.hpp`); for an A/B of pictures or timing |
| `PSPRECOMP_GE_DECODE_CENSUS=1` | At exit: vertex-decode time per GE vertex format, split into a cost per draw and per vertex |
| `PSPRECOMP_GE_FAST_SKIN=0`, `PSPRECOMP_GE_FAST_SKIN_CHECK=1` | Turn off the fast decode for skinned and plain models (the control), or decode every vertex both ways and count differences |
| `PSPRECOMP_GPU_DRAIN_DIAG=1`, `PSPRECOMP_GPU_TIMING_DIAG=1` | GPU-side timing |
| `PSPRECOMP_GPU_WAIT_DIAG=<ms>` | Log every CPU wait for the GPU (frame fence, GPU idle) of at least that long, with the calling line and vblank |
| `PSPRECOMP_GUEST_PROFILE_THREAD=ge` | With `PSPRECOMP_GUEST_PROFILE` and `PSPRECOMP_GE_ASYNC` on: take the host samples (`.host.txt`, `.outside.txt`, `.stacks.txt`) from the GE worker thread instead of the game thread; the guest function report is then meaningless. Time in `__libcpp_condvar_wait` is the worker idle, waiting for a list |
| `PSPRECOMP_GUEST_PROFILE_VBLANKS=period:first[:count[:from]]` | With `PSPRECOMP_GUEST_PROFILE`: sample only vblanks first..first+count-1 of every period, from vblank `from` (a spike every 20 vblanks hides in a whole-run profile; the host tables add up from boot, so `from` keeps loading out) |
| `PSPRECOMP_MHFU_SLOW_HOOK_DIAG=<ms>` | Log any piece of MHFU's per-vblank host work (the whole `on_vblank`, camera, village, stage edit, Living World) of at least that long; `mhfu_slow.hpp` times any other block |
| `PSPRECOMP_GE_GPU_SKIN=0` | MHFU: skin and light characters on the CPU again (`decode_fast_skin`) instead of in the vertex shader `VSMainSkin`; for an A/B of pictures or timing. Off by default in the shared code (Coded Arms) |
| `PSPRECOMP_GE_GPU_SKIN_SPARSE=0` | MHFU: leave draws whose index stream has no compact range on the CPU instead of gathering their vertices for `VSMainSkin`; for an A/B (they split the GPU batches when left on the CPU) |
| `PSPRECOMP_DX12_SKIN_REUSE=0` | Store a separate shader record per GPU skin draw. By default DX12 shares the last record within a frame only when its length and all bytes match. Vertex data stays separate. See [offscreen tests](TESTING.md#dx12-skin-record-reuse). |
| `PSPRECOMP_DX12_TEXTURE_RESERVE=0` | Disable preparing unused 64 × 64 and 128 × 128 textures between uploads. Default 1 with shared heaps. Set 2 to trace preparation and use. Each `[texture-reserve]` line gives vblank, prepared side (0 if none), preparation time in microseconds, images taken and remaining counts. Trace separately from timing runs. |
| `PSPRECOMP_DX12_FULL_COLOR=0` or `1` | DX12: round colours to the 32 or 64 shades of the game's 16-bit framebuffer before they are blended, or keep 8 bits of each, whatever `[Rendering] FullColor` in the settings file says. A line `[ge-color]` says that they are kept |
| `PSPRECOMP_DX12_SHARP_TEXTURES=0` or `1` | DX12: draw the scene from the game's textures as they are, or from sharper copies made at run time, whatever `[Rendering] SharperTextures` in the settings file says. Needs `HardwareTransform=true` and the texture upload ring; `[sharp]` lines say when it is not used and why, and how long the card takes. The `[frame-trace]` line counts the copies (`sharp=`, `sharp_bytes=`) |
| `PSPRECOMP_DX12_SHARP_BIAS=<levels>` | The sharper copies' choice of size in the distance: below 0 a larger one (crisper, and it shimmers more), above 0 a smaller one. Default 0 |
| `PSPRECOMP_DX12_TEXTURE_DUMP=<existing folder>` | DX12: writes every picture the game loads as raw RGBA8, once each; the name gives 2D or 3D, checksum, size, format, levels, filter (n nearest, l linear) and edges (w wrap, c clamp). This is the game's own art: keep it local |
| `PSPRECOMP_DX12_TEXTURE_HEAPS=0` | DX12: give every texture a committed resource of its own again instead of a block in a shared 64 MB heap (a committed texture costs about 2 ms to create on the RX 6800M; a new area makes 30-50 at once) |
| `PSPRECOMP_POOL_IDLE_SPIN=1` | Worker pool (texture decode, software raster): a worker woken for a batch it is not part of spins about a millisecond before parking again, as before 2026-12-21, instead of parking at once |
| `PSPRECOMP_SHADER_CACHE=0` | Compile the host's shaders at every start instead of reading `shader_cache\` next to the exe |
| `PSPRECOMP_CHAIN_DIRECT=1` *(CA)* | Inline direct chains instead of the unit table (slower here; kept for comparison) |

## Tools beside the switches

- [Compatibility auditor](COMPATIBILITY_AUDIT.md) checks ELF/PRX files, overlay jobs and generated registries.
- `node tools/missing_imports.js <generated> host profiles/<game>/host` lists unresolved imports.
- `tools/list_env_switches.js`: regenerate `env_switches.tsv`.
- `configs/nids.csv`: every import name we know (library, NID, name).
- `profiles/codedarms/re/`: RE database (`build_db.js`, `lookup.js`, `symbols.txt`); see its README.
- Profile tools: `profiles/mhfu/tools/` (ISO, `DATA.BIN`, overlays, movies, codegen).
