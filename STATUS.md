# STATUS: where the project stands (read this first)

One short page that answers "where are we, what changed lately, what is
next, and what is waiting on a person". Details live elsewhere:
[COMPLETION](profiles/mhfu/COMPLETION.md) (the per-feature checklist),
LEARNINGS (how each thing was found), git log (every change).

**Rules for this file**
- Read it at the start of every work session, and again whenever an AI
  agent's context is summarized or reset. Summaries drop things; this file
  is the cross-check.
- Update it in the same commit as any change of state: a feature done, a
  new blocker, a decision, a new next step. A commit that changes nothing
  here does not need to touch it.
- Keep it short: about 150 lines. The log keeps about the last two weeks;
  older entries are dropped because git history keeps them.
- No personal details. Decisions are written as project rules, not as who
  said what.

*Last updated: 2027-01-01*

---

## Now

**On hiatus since 2027-01-01, for at least three months** (until April 2027 at the earliest).

**Where to pick up (2027-01-01).** LIVING_WORLD milestone 12 is built and committed.
Of its 51 scenes 38 came out as they should (the control among them, by failing). Of the other 13, twelve show no fault in the game so far: a hunt's end
now decides which monsters are left, so the same `GUILD_SEED` gives other hunts, and the world is read before the hunters.
Four of the 13 pass against the logs of that round with their new expectation; to run again: `hall_seats`,
`village_cottages`, `village_cottage_alone`, `village_counter`, `village_guild`, `village_guild_gear`, `village_wanted`,
`village_money` (still needs a seed in which a hunter buys at the stall). Also worth a run: `hall_box`, `errand_iron`, `field_help`, `field_end`.
**Possible fault, look at this first:** `lasting_fallen`, run again with the hint closed, still fails. The party fells the quest's
monster while the player is in another region; back there the carcass lies and the game says its word on a first Giadrome, but
2700 vblanks later the quest was not seen as cleared. Either the clear comes later than the scene waits, or such a quest cannot be finished.
Then the play test (see "Waiting on a person").

**Camera verification (2026-12-27).** [Check a turn, aim and effect coverage](docs/TESTING.md#camera-regression-and-projection-coverage)
with recorded or headless MHFU runs. The corner and bow controls
distinguish frozen views, wall jumps and missed FOV changes. [Effect probes](docs/TESTING.md#projection-triggers)
now cover the Smoke Bomb and kitchen flowers. Of seven projection
sites, three ran with scripted play, three more with redirected exits
and one only with edited layer flags. See #35, #36 and #36a.

**Navigation reports (2026-12-25).** [Replay and compare walks](docs/TESTING.md#navigation-regression-reports)
with copied saves. The reporter checks stage loads and hunter positions
against the script and flags unsupported success messages. See #34
for the two reproducible Volcano stalls and the night control.

**World navigation (2026-12-25).** The [offline route planner](docs/TESTING.md#automatic-world-navigation)
builds 29 MHFU quest graphs. It reproduces both Guild maps and
excludes three daytime returns from night routes. The hunter walked
all three returns. Volcano still needs help reaching the exits from
camp. See research queue #33 for controls and handoff.

**Stage usage (2026-12-25).** [Check stage references and resources](docs/TESTING.md#stage-usage-and-unused-slots).
The remaining 23 MHFU stages share a minimal code template. ID zero
is used during reset, 19 have empty packs and three reuse stage 001
scenery. No packaged quest map or Gallery scene references them.
Keep the entries for compatibility. See research queue #32.

**Stage inventory (2026-12-25).** [Identify all 267 MHFU tables](docs/TESTING.md#all-stage-tables-and-quest-specific-exits)
using the main executable. Of the 44 missed by the layout scan, 11
have flagged records, four use quest-specific exits and 29 have no
listed landmarks. Gameplay confirmed 21 more tables (244 total).
The Ancient Tower quest selected the route through 125 and 83. See
research queue #31 for the two exit methods and 23 unconfirmed visits.

**Live landmark verification (2026-12-25).** All 223 MHFU candidate
tables matched the active object's method and records in
[headless gameplay captures](docs/TESTING.md#live-stage-landmarks).
Most visits used redirected travel. 221 matched after 120 VBlanks or
more. Stages 017 and 126 matched only on entry and hit display-list
errors on longer redirected runs. See research queue #30.

**Cross-image mapping (2026-12-25).** [Find related overlay functions](docs/TESTING.md#cross-image-function-mapping)
across 298 MHFU images. The differential test checked 568 pointer
returns. Symbol suggestions are for review only.

**Full scene verification (2026-12-24).** [Compare native builds](docs/TESTING.md#full-scenes-and-overlay-streaming)
on the MHFU quest and hall routes and Coded Arms training. All three
passed checkpoints. Training matched exactly. MHFU positions and
captures varied on repeated runs. Replay checks dispatch across 22
overlay transitions. See [research #28](docs/RESEARCH_QUEUE.md) for controls.

**Gameplay and overlay verification (2026-12-24).** [Run the tests](docs/TESTING.md#gameplay-sequences-and-overlays)
to compare 18 main entries and six entries in five MHFU overlays.
Coded Arms covers firing, reloading and hit history. A stage swap
checks two different results at the same PC. Use matching private
images and rebuild the runners. No runtime or gameplay change.

**Differential verification (2026-12-24).** [Build and compare](docs/TESTING.md#differential-verification)
checks 352 synthetic cases against independent results and optionally
a second build. Use both normal and watched modes when changing AOT
code. The watched control detected a missing store even when the final
memory matched. No game files or runtime changes needed.

**Crowd scaling (2026-12-24).** [Pokke and Hall controls](docs/FRAMEWORK_RESEARCH.md#npc-rendering-and-crowd-scaling)
favour keeping carried weapons. Use `frame_pacing.js --workload`
to repeat the 61310dd baseline after the Hall and GE changes in
0ef9b56. No runtime change here.

**DX12 skin record reuse (2026-12-23).** [Validation](docs/FRAMEWORK_RESEARCH.md#dx12-skin-record-reuse)
covers both index paths, frame reset and camera replay. The backend
now shares byte-identical records within a frame by default. Set
`PSPRECOMP_DX12_SKIN_REUSE=0` to compare. Rebuild both games after
merging. No regeneration needed. The village [draw measurements](docs/FRAMEWORK_RESEARCH.md#ge-draws-and-display-lists)
also explain the `list_us` residual and why batch merging stays on.

**Frame pacing (2026-12-23).** [Frame pacing](docs/FRAMEWORK_RESEARCH.md#frame-pacing-and-reserve-use)
covers longer runs in both games and the new ledge regression.
Keep the DX12 reserve settings. The 69.6 ms spike did not recur.
Refills peaked at 0.25 ms in the measured crowd window. Use
`tools/test/frame_pacing.js` on existing logs. No runtime changes.

**DX12 texture reserve (2026-12-23).** [Research and timings](docs/FRAMEWORK_RESEARCH.md#dx12-texture-reserve)
show 59 of 68 village textures used prepared images. Four later pairs
saved 8–13 ms, one still over budget. Coded Arms passed 2/2 and MHFU
50/50 on b3ce3d3 with the change. The added ranged test passed after
integrating 7d694c0. Rebuild both games after merging. Use
`PSPRECOMP_DX12_TEXTURE_RESERVE=0` for a control.

**Shared T8 decoder (2026-12-22).** [Village measurements](docs/FRAMEWORK_RESEARCH.md#shared-t8-decoder-and-dx12-creation)
on 4dca462 put the first crowd picture at 50 ms versus 59–60 ms.
The original route varied. Both still miss 33.3 ms. Most allocation
time is in DX12 resource creation. Keep shared heaps enabled. Rebuild
both games after merging the decoder. No regeneration needed.
[Verification](docs/RESEARCH_QUEUE.md) includes the six follow-up
scenarios on 9806bee. The initial cart miss passed on replay.

**Village fade-in (2026-12-22).** [Research measurements](docs/FRAMEWORK_RESEARCH.md#first-visible-village-picture-follow-up-on-2026-12-22)
on cf40d49 found 68 new textures. A private T8 palette test reduced the
picture from 57 ms to 42–46 ms in two runs. Still above budget. Keep
the armour preload and renderer settings unchanged pending wider tests.

**Compiled branch checks (2026-12-22).** [Two native tests](docs/TESTING.md#compiled-branch-and-delay-slot-tests)
run 13 cases in RAM and VRAM on the research branch. They cover delay-slot
ordering, skipped and duplicate stores, link values and cross-unit calls.
No game rebuild or regeneration required.

**Framework research (2026-12-22).** [Items 12–16](docs/RESEARCH_QUEUE.md)
cover Coded Arms VSRT4, generated traps, screenshot comparisons, transition
timings and the hell2k follow-up. Merged. The slow vblanks as the village
loads (armour built for every hunter at once, 40-48 ms) fall on a black
screen, so they stay as they are.

**Shared handoff (2026-12-21).** Opus and Codex check the local
`C:/dev/recomp/PSPRecomp-HANDOFF.md` at startup and on resume.
Record new assignments, acknowledgements and integration decisions
there so both worktrees see them immediately.

**Handoff for Opus (2026-12-21).** Opus remains the primary developer
and leads MHFU gameplay. Codex handles independent framework research,
verification and planning. See [the research note](docs/FRAMEWORK_RESEARCH.md)
for the VFPU, overlay and texture tests. [Queue item 4](docs/RESEARCH_QUEUE.md)
fixes stale DX12 pixels after TEXFLUSH on `codex/framework-research`.
Both renderers passed the RAM and VRAM tests. All 36 game scenarios
passed with the fix. Review alongside the GPU skinning changes.
[Queue items 3 and 9](docs/RESEARCH_QUEUE.md) cover the overlay dispatch
fix on `codex/framework-research`. Unloading a range disables overlapping
fast buckets. All 298 MHFU images and 36 game regressions passed.
Review the runtime fix. Neither game needs a profile change.
No change to the gameplay queue. Codex needs owner approval for project
changes and uses a separate worktree when working alongside Opus.

**Auditor for Opus (2026-12-21).** The compatibility auditor is on the
local `codex/framework-research` branch. See
`git show codex/framework-research:docs/COMPATIBILITY_AUDIT.md` for usage.
MHFU has 211 regular registrations and 61 explicit offline fallbacks.
Coded Arms has 201 regular registrations. Both scans found zero missing
imports. MHFU now has 44 BREAK guards and Coded Arms has 153 flagged words.
[Signed MADD](docs/FRAMEWORK_RESEARCH.md#mhfu-madd-reachability) covers
all 11 MHFU sites on the research branch. Both test configurations and
all 36 game scenarios passed. Rebuild the tools and regenerate MHFU main
after integration. No overlay or game edits are needed.
[Queue item 5](docs/RESEARCH_QUEUE.md) separates likely text from
other candidates. Neither normal scan flagged likely text. Scanning
the full Coded Arms executable segment with `--segments` found 4,778
likely text sites among 14,283 candidates. Strict mode retains all sites.
[Research queue items 1, 2 and 8](docs/RESEARCH_QUEUE.md) cover the original
209 candidates and the Boomerang pitch helper. Include vsocp in the same
regeneration. The new vcrs.t and vdet.p support (70d439b) passed the
compiled synthetic tests and all 36 game regressions. Neither instruction
appears in the two games' audited ranges.

**Monster Hunter Freedom Unite (main work).** The port is finished
(2026-12-15): the game plays from boot to the ending, with up to 8x
resolution, widescreen and a mouse camera. Since then the work is
**modding MHFU**. The Game Menu has a page MODS with two mods, each active or
not and each in a folder of its own (2026-12-24, `host/mhfu_mods_menu.cpp`,
[profiles/mhfu/mods](profiles/mhfu/mods/README.md)): **Living World**, which is
everything added to Pokke and its hunters (off until chosen), and
**Modern controls** (on). Their parts, each with a switch for tests:
- **Modern controls** (2026-12-18): keyboard and mouse layout 3, mouse
  menus, mouse aim (`mods/modern_controls/mhfu_controls.cpp`); since 2026-12-20 the
  camera in the village, the house and the hall turns like a hunt's, and
  the camera has weight: a trail, a swing in behind a running hunter (with
  the gamepad), wheel zoom in town, and the view stays on the hunter after a
  turn (`mods/modern_controls/mhfu_camera.cpp`). Since 2026-12-25 the view
  goes with the mouse at once and stays where it was left (on hunts the game
  used to turn it back near walls), and the pointer takes the row under it in
  the game's lists (`mhfu_menu_mouse.cpp`). The game shows the player's own keys
  where it drew PSP buttons (chunky light keys, the owner's choice; the PSP's again
  with a gamepad), menus have keys of their own (E chooses, R is Info), and at the
  smith's F shows the model, a drag turns it and the wheel zooms (`mhfu_key_caps.cpp`,
  `mhfu_model_viewer.cpp`; play test open). Since the same day every blow goes where
  the camera looks, whichever way he walks, and a held guard turns with the mouse
  (`turn_to_view` in the adapter; the owner's wish, as in Black Desert Online).
  The camera itself is a modern one since 2026-12-26: a wider view, sixty pictures a second while it turns,
  V and the wheel for its distance on hunts, a step back in a sprint, the Farm and the Kitchen like the village,
  walls that bring it in softly, and what stands in the way drawn see-through (LEARNINGS "Soft walls" and
  "Things in the way, see-through"; each with a setting in `keys.ini` or a test switch; play test open).
- **Living World** (milestones 01 and 02, 2026-12-19; 03 and the first part of
  04, 2026-12-22; a party met on a quest, 2026-12-23): four
  regions on the Snowy Mountains with camp travel, persistent large monsters,
  small-monster populations, regions that change on the quest clock while
  the hunter is elsewhere, nine hunters who hunt, win, lose, buy armour and
  get hurt in the background, with the outcome shown in Pokke and told by
  the people there when you talk to them, its own world
  save (`PSPRECOMP_MHFU_LIVING_WORLD=1`;
  [LIVING_WORLD.md](profiles/mhfu/LIVING_WORLD.md)).
- **Saves that cannot be lost** (2026-12-25): a save is written beside the old one and then takes its place, the one
  before stays as `.old` and is used if the last is empty or gone; the same for the mods' own files
  (`host/platform/safe_file.cpp`, for every game). With it, the guild's hunts no longer mix up (a party keeps to its
  hunt and its region, and stops when the quest's objects are freed).
- **Lively Pokke** (2026-12-19): villagers and NPC hunters in the game's real
  armour sets act out scenes in the village and the Guild Hall
  (`PSPRECOMP_MHFU_VILLAGE=1`); since 2026-12-20 they keep apart, take
  different routes and blend their motions, the plain hunter no longer
  shows inside the armour, and hunters face the way they walk; since the
  second play test they take their time, finish their gestures, face who
  they talk to, and shop at the store's counter. Since 2026-12-22 the
  village holds more than the game's 20 people, two parties go out on
  quests and come back together, no one can stand in or walk through
  another, and people keep to the sides of the plaza, using the middle only
  when the sides are full (play test open).
- **A bigger Pokke and a village editor** (2026-12-19/20): copies of the
  village's buildings, new walkable ground round the village, live layout
  files (`PSPRECOMP_MHFU_VILLAGE_LAYOUT`, [layouts](profiles/mhfu/layouts/README.md)),
  and an in-game editor on F6: move, turn, hide, pointer picking, undo,
  the ground's edges, doors for copied houses, and ground out to 50000.
- **The lower lane** (2026-12-22): nine homes on two levels with a work yard,
  the great steps (three big hot pools, each on a terrace of its own, beside a
  wide stone stairway with a stall and a bench on each landing) down to three
  old pools with a bathhouse, all behind a tall fence with one gate; basins for
  Felynes beside both stairs, a stream, a foot bath and eight stalls in all
  (each sells what lies on its counter, through the game's own store menu),
  south-east of the village, over a bridge from the ledge beside the Farm
  Lift. Stairs lead to the upper street; a palisade with a gate, a
  watchtower and a great bow guard it; woods, hills and mountains lie all
  round. **The hollow** (2026-12-25), two terraces under the lane's first stretch and down
  a stair: three homes, a bunkhouse for visiting hunters, a guesthouse, four Felyne homes, a well.
  **The top street** (2026-12-25), a third terrace behind the upper street, up a stair or round
  by a slope: two homes, a hunters' cottage, two Felyne homes, a yard, a bench at the edge.
  Some fifty people live, work or visit there (`PSPRECOMP_MHFU_VILLAGE_LANE=1`, LEARNINGS
  "The lower lane", "The upper street", "The hot spring", "More hot springs,
  visitors and clothes", "Basins down the stairs, and a stream", "The great steps", "Room at the springs", "The hollow", "The top street", "The cottages have their hunters").

**Pick up here (new session):** read this file, `git log -8`, and the last
LEARNINGS sections ("The village camera turns like a hunt's", "Village
hunters that move like people", "A camera with weight", "Looking at the
hunters"). Every recent piece passed its regressions with a control run.
The owner's play test of the hunters and the camera found three faults the
logs had not shown (the plain hunter inside the armour, bodies facing one
way, the camera's aim); fixed in 38320d1, which the owner played: it works,
but the people did not look real (fast repeated motions, talking sideways,
talking to the fence by the store). LEARNINGS "Villagers who take their
time" has that work (9dac710), which the owner played: talkers clipped,
some had their backs to others, hunters dropped to the ground mid-talk,
and the sound lagged. LEARNINGS "The third play test" has the fixes (d3a93b6),
which the owner played: the lag was still bad, one person talked to the
air, hunters nodded with their arms crossed, and walkers went through
walls (the school road, the market). LEARNINGS "The fourth play test"
has the fixes, and walkers now keep to the roads read off a ground map
(LEARNINGS "Where the village's roads are"); not yet played. The lag is
smaller, not gone: an exact faster vertex decode and the palette and
rounding fixes took a village picture from 54 to 44.6 ms (median, the game
alone) against 33.3 for full speed. Since then the GE runs on its own thread
by default (LEARNINGS "Drawing on its own thread"): the game alone in the
village now has a median picture of 29.6 ms against 34.0 with it off, 23%
of pictures over budget against 57%. The hitch every 20 vblanks in the
timing runs was the test harness's own log writes, not the game (LEARNINGS
"The hitch every 20 vblanks"), and the shaders now come from a cache: 8.3 s
off every start. Measured without that hitch, one game at a time: the
village averages 25.7 ms a picture (1.8% over 33.3 ms), a big monster hunt
14.7 ms (0.1%). Characters are now skinned and lit on the GPU, sparse
indexed draws included: the village averages 16.0 ms (none over), the big
monster hunt 10.0 ms. Textures are placed in shared heaps: the worst picture
entering the village fell from about 200 ms to about 90 ms, the Gathering
Hall's first picture from 116 ms to 15-24 ms (texture heaps, and worker threads
not needed for a texture go back to sleep). Runs of strips are now one draw
(2026-12-24, `host/psp/ge_join.hpp`, LEARNINGS "Nine draws in ten"): a full dining room
fell from 29 to 7 ms of drawing a picture, and hunts test almost twice as fast.
The town maps have their missing sky, house wall and hall front for the
free camera (2026-12-21, `host/mhfu_map_look.cpp`), and the village's houses
and its cliff have backs (2026-12-22, `host/mhfu_house_backs.cpp`, added
pieces only, the owner's choice; they fade in as the camera turns; the shops' doubled
walls and an open roof corner fixed 2026-12-24). **P takes a photo** with a text file that says
where (2026-12-24, `host/mhfu_photo.cpp`): the way to report a fault. Models have 1 MB of drawing
commands a picture (`host/mhfu_draw_room.cpp`, 2026-12-24): a crowded view ran over the game's 256 KB and stopped it. The lower lane is
built (2026-12-22) and waits for the owner's play test.

**Shared host tests (2026-12-22).** Four [standalone tests](docs/TESTING.md#shared-host-tests)
cover adapters, navigation, collision and transforms (merged from the
research branch). Empty navigation rebuilds now clear ledge links. Segment queries
return each triangle once even when several hits share a distance.
The shared PSP self-test now runs in both test-enabled game builds.
All 36 game scenarios passed.

**Regression stops.** A run keeps its first runtime stop, and a test
checks the exact target vblank. Rebuild both games with the
updated runner. The earlier abandon freeze near vblank 11500 remains
unexplained. Eight full repeats reached 16500 with async graphics on
or off. A deliberate stop at 16450 now fails. Semaphore 769 cleared
normally across the stage load in both traces. See the
[testing guide](docs/TESTING.md#running).

Pushed to the public repository on 2026-12-22 up to "Room at the springs"
(b718e99 here) and this note. GitHub's page for
an mp4 does not play it ("too big", at 4.5 MB too): the moving previews do
play, the clips download.

**Coded Arms.** Playable natively with mouse and keyboard, console, Lua
mods, Dragon Age content imports. Not being worked on right now; every
change to shared code is checked against it.

## Next up (in order)

**The road to the end of MHFU** (the owner, 2026-12-25: the whole project is finished before a third game starts): play
test and fixes at any time; attacks and shield towards the camera and a more modern camera (both built 2026-12-26,
no lock-on); hunters on the other maps (done: since 2026-12-26 six maps and fifteen monsters, since 2026-12-28 the Great
Forest too, `field_hypnoc`, `field_narga`, `field_great_night`), roaming without a quest (done 2026-12-26: by Pokke's gate to any of the hunting maps, seven since 2026-12-28, `roam_great`), an economy (first part done 2026-12-26: the hunters sell what they carve at a stall of the lane, `village_shelf`, and ask for what their armour lacks, `village_wanted`; they pay for their supplies, live on their carves and buy from each other and from what the player sells, `village_counter`, `village_money`; the lane's prices follow what they win and lose, `village_prices`; and beaten hunters leave a pack in the snow that the player can find and bring home, `pack_found`), quests that come out of the world (first kind done 2026-12-26: beaten hunters ask the player for help on the Elder's list, `ask_cleared`; second kind 2026-12-27: a keeper on the lane is out of something and asks for a few, `errand_iron`, `errand_seeds`), and cinematic lighting (on with the Living World since 2026-12-28, `lighting.ini` turns it off: colours, contrast and corners by place, a glow round fires and lava, and since 2026-12-27 soft shadows where things touch, `lighting`; more of the game's own distance fog was tried and dropped; since 2026-12-27 lamps and fires light what is near them, `fire_light`, and the sun throws real shadows in Pokke, on the farm and on hunting maps by day, `sun_shadows`, `sun_farm`, `sun_hunt`). Since 2026-12-26 each of the three characters has a Living World of its own, saved when the game saves (`slot_two`, `slot_unsaved`, `slot_saved`, `slot_new`, `slot_quick`).

1. **Village editor:** a copied house's door works both ways (2026-12-22);
   nothing else is open here.
   Round the village (2026-12-24, LEARNINGS "The village's open edges"): the valley, the
   bridge's piers, the lift's posts, two shops' walls and guard rails; play test open.
2. **The lower lane** (the owner's Pokke expansion): twenty-four houses on four
   levels, their defences, the country round them, seven hot spring
   pools one can wade into, basins and a stream, visitors and eight stalls are built (2026-12-22);
   play test open. The plan's
   later pockets: the smithy is built (2026-12-24, `village_smith`; the game's own forging
   menu); the homes, the bunkhouse, the Felyne homes and the guesthouse are built (2026-12-25, `village_hollow`), all in the
   hollow under the lane: the village's Hall side has no way out but through a wall of the game's. Every pocket of the plan has its first houses now, and the top street (2026-12-25, `village_top`)
   brings it to the plan's twelve family roofs, three hunters' cottages and six Felyne homes. All three
   cottages have hunters of the guild's: two pairs of Pokke's nine live in the two newer ones (2026-12-25, `village_cottages`,
   `village_cottage_home`, `village_cottage_alone`). The stalls
   sell (2026-12-24, `village_stall`): the store's and the trader's goods of the day, by counter; play test open.
3. **Lively Pokke:** the limit of 20 people, the busier crowd, the quest loop
   and the rule that keeps people apart are done (2026-12-22, LEARNINGS "More
   than 20 people in the village"); play test open. Hunters stop at the
   Guild Hall's item box before they leave on a quest (2026-12-24, `hall_box`).
   The Guild Hall holds up to 28 people now, not 20 (2026-12-24, `hall_crowd`);
   not yet played by a person.
4. **Living World milestone 04 (NPC hunter parties):** the owner's design
   (2026-12-22): hunters' choices and hunts run in the background, and Pokke
   shows the results after a load (new armour, a cheer, someone missing). A
   hunt goes from area to area as a real one does, for as long as the
   hunters' experience, gear and the monster make it. Background quests with
   results in Pokke are done (2026-12-22, LEARNINGS "Hunts nobody sees";
   play test open). The owner's idea of the same night is done too: people
   talk about what happened to them (new armour, a hunt, food, places;
   LEARNINGS "They talk about their lives"). Meeting a party in the
   field and fighting beside it, with one state of the fight handed over both
   ways, is built (2026-12-23, `mods/living_world/mhfu_field.cpp`, LEARNINGS "A hunter in
   the field"; tried with the Giadrome, play test open). Their blows
   land on the monster's parts by the game's own rules (blood, flinches), and
   they remember in Pokke whether the player helped, watched or left. All
   six of their monsters tried, by day and night. Archers and gunners shoot
   the game's own arrows and bullets (`field_ranged`). They read the
   monster's moves, any monster's, and roll or guard, each as well as its
   skill allows (`field_read`; learnt by the program itself, LEARNINGS
   2026-12-23). They take the weapon out and put it away as the player does.
   Most wear plain armour, chosen by map; a monster's set is earned.
   The player's captures count as their win too, and they hold back as the monster falls asleep (2026-12-23, `field_capture`).
   They have names and lives: a few die, some move on, beginners come, never
   more than nine; the list of them is on the Guild Hall's board, names show
   near by in the hall (`village_newcomer`, `hall_list`; play test open).
   The hall's south side opens into a dining room with a hearth, three tables, a
   kitchen with two Felynes, and the way out (2026-12-23, the owner's idea;
   the player can sit at its tables and comes in by its door; `hall_room`, `hall_cook`, `hall_seat`; seen from the hall again
   since 2026-12-28, `hall_doorway`: it was left out of the picture by mistake; play test open).
5. **Controls:** the leftovers are done (2026-12-24: wheel and 1-4 for items,
   gamepad layout, exact bow and bowgun aim, pointer on Yes/No and the item
   box; 2026-12-25: a click takes the row or language under it, and the view goes
   with the mouse at once; the player's keys in the game's prompts, keys for menus, and the
   smith's models with the mouse; 2026-12-30: the equipment box, its sets, selling and
   arranging, how many to take or put, the smithy's info pages, improving and decorations; the equipment
   counter's Sell grid not reached; play test open).
6. **Ways of working** (review of DS-930, 2026-12-20): next a backup
   remote. Done: a "Tested:" line in commits, fresh-context reviews, and the
   scratch tools worth keeping (2026-12-30: `cool_run.ps1`, `ram_dumps.js`,
   `mips_text.js`, `check_links.js`; docs/TESTING.md).

## Waiting on a person

- **Listen to MHFU's music**, which plays for the first time since 2026-12-28:
  Pokke, the Guild Hall, the Kitchen, the Farm, a hunt, and long enough in one
  place to hear a track start over. Is it too loud or too quiet beside the rest?
- Play MHFU with the modern keyboard and mouse controls and say how they
  feel (mouse speed, key spots), and now the key pictures, the smith's models, the direct mouse and the camera (distance, Farm and
  Kitchen, walls, see-through; its weight: trail, swing, wheel zoom) and the village hunters' movement. The "Test" character is in the game's
  save folder for that.
- Try MODS in the Game Menu, items on 1-4 and the wheel, and a gamepad.
- Walk the lower lane: its look, the houses' spacing, and the people there.
- Try the village editor (F6 with a layout file) by hand.
- Decide on a backup remote for the local history (a private GitHub
  repository or another drive), and when to push the finished pieces.

## Community check

Issues and Discussions are open on the public repository (2026-12-18).
AGENTS.md "Community submissions" says how to check them at the start of
each session; they are suggestions, not commitments.
- **Last checked:** 2026-12-30. No issues or pull requests updated since
  the previous check and no discussions.
- **Waiting on the owner:** none.

## Standing decisions

- **Testing shortcuts:** quests of a type already covered are cleared with
  test switches or a teleport instead of played again. Only a new monster,
  map or quest type gets a full natural run.
- **Parallel runs:** up to 3 game instances at once for independent tests.
  Chained progress stays serial, and nothing is built while runs are going.
- **Scope of "done":** a port is done when the game plays start to finish
  and the PC extras work (higher resolution, widescreen, mouse camera).
- **Controls:** the PSP control feel is not polished. Controls move to a
  modern scheme after the game is finished.
- **Parked ideas:** ideas raised in discussion (natural NPC pathfinding, the
  Living World plan, NPC hunters as spawned objects) wait until MHFU is
  finished.
- **Pushing:** commit locally as each piece passes its tests; push to
  the public repository only when a piece of work is finished, through
  `tools/export_for_github.sh`, and with the owner's OK. Upstream
  (`origin`, the project this grew from) is read-only: never push there.
- **What gets committed:** no game data, ever. Evidence screenshots stay
  small and are listed in [docs/evidence](docs/evidence/README.md).

## Log (newest first, about two weeks)

- **2027-01-01** One wild for the village's hunters and the player: what they bring down is gone from its map until another moves in,
  what beat them is there with its wounds, and the gate's page says what lives there and what is gone (LIVING_WORLD milestone 12;
  `lasting_hunted`, `lasting_hunted_quest`, `lasting_fallen`, CTest `mhfu_wild`; play test open).
- **2027-01-01** Every hunting map remembers its monsters, not only the Snowy Mountains: wounds stay and heal, the slain
  are gone until another moves in, herds grow back, and the village speaks of it. A quest always brings its monster
  (LIVING_WORLD milestone 11; `lasting_jungle`, `_twice`, `_desert`, `_great`, `_pair`, `_quest`, `village_wild`; play test open).
- **2026-12-31** Haze, skies and soft light without steps: the DX12 renderer rounded every draw to the PSP's 32 or 64 shades
  before blending it (`FullColor`, on for MHFU, off for Coded Arms until somebody has looked). The sharper textures looked at on
  the Volcano, Jungle, Swamp, Snowy Mountains and Great Forest; a smooth sky gets no grain now (LEARNINGS, "Haze without steps";
  `full_color`; play test open). Research 36a merged.
- **2026-12-31** Sharper textures: the world is drawn from copies of the game's own textures, four times as
  fine, made on the graphics card at run time (`SharperTextures`, on for MHFU, off for Coded Arms). Menus stay
  as they are (LEARNINGS, "Sharper textures"; `sharp_textures`; play test open).
- **2026-12-31** The skies of the other maps looked at for a line like the one in Pokke's clouds: only the
  Swamp's had one, thin and faint, and it is gone (LEARNINGS, "The skies of the other maps", with the areas not seen).
- **2026-12-31** Leftover faults in the look of Pokke: our own hills are no longer drawn out into
  streaks, the line and dark wedge in the clouds are gone (our soft shadows took the joint of two
  panels of sky for the corner of a room), and no mirrored hill outside the dining room.
- **2026-12-31** The last four areas with moonlight shadows (Desert 49, snow 105, 106, 109)
  seen in pairs with the final strengths: all stay as they are.
- **2026-12-30** Moonlight throws shadows: in the Desert away from its moon, in the Snowy
  Mountains by the game's own light (`moon_shadows`). On the way: the shaft of light in the Desert's
  gorge was a black spike, as the renderer drew the rarer ways of blending solid (`light_shaft`);
  the Swamp's mist by night ended before the picture's edge in our wider view (`mist_sheets`).
- **2026-12-30** Four working tools moved into the repository: regression runs
  for a computer that overheats, a search through RAM dumps, the game's code as
  text, and a check for dead links (docs/TESTING.md).
- **2026-12-30** The mouse works in all of the item box (gear, sets, selling, arranging,
  how many), in the smithy's info pages, improving and decorations (`equip_mouse`, `set_mouse`,
  `sell_mouse`, `take_mouse`, `combine_mouse`, `sort_mouse`, `info_mouse`, `improve_mouse`, `jewel_mouse`,
  `skill_mouse`), and still among the items
  after a change of gear, where it had gone dead.
- **2026-12-30** Hunters fish: a party may stop at a lake near its way. Two cast
  their lines side by side and the third keeps watch (`field_fishing`). When one
  of them is struck and runs, the others drop what they do and run too.
  Later that day: they net insects by themselves, parties show in areas where
  they were hidden (`field_back`), fishing seen by night and in Forest and
  Hills, and a hornet's sting no longer takes as much as a Tigrex's blow.
  And they fight off a small monster that strikes them, then go on (`field_small`).

- **2026-12-29** From the owner's look at the trailer: a hunter without legs in the
  Guild Hall (a texture in main memory taken for the screen, in the shared
  renderer), the village outside the hunter's house, feet that hold the ground,
  and room for each at a plant. Before that, the same day: hunters answer a roar
  as the player does, walk as a group, and stop to gather, mine and net on
  their way; more guard rails; lost packs on seven maps. The clips were
  filmed again with the names of the places.

- **2026-12-28** The trailer and the clips were filmed again, as the owner asked:
  the player is not in the trailer (`PSPRECOMP_MHFU_HIDE_PLAYER=1`), the people
  are seen from above, and the name "Hunter" is out of the moving pictures.
  A camera of our own (`PSPRECOMP_MHFU_VIEWS`) now shows everyone in its view,
  also whom the game's own camera does not see.
- **2026-12-28** MHFU's background music, silent since the port began, plays:
  FFmpeg's `avcodec-61.dll` rebuilt with ATRAC3, and tracks start, end and loop
  where the PSP does it (`atrac_timeline.hpp`, scene `village_music`).

- **2026-12-20** [Compatibility auditor](docs/COMPATIBILITY_AUDIT.md) added
  to the research branch. It matches imports by library and NID, reports
  fallback tables separately and scans executable ranges with our decoder.
  Removing only the offline registration loop in memory exposed all 61
  missing bindings even with their names present.

- **2026-12-20**
  - After a play test: village hunters keep apart (lanes, steering, free
    places to stand, a clear gate), take different routes (some by the
    Training School), blend motions with the game's own cross-fade, and
    keep their armour after a quest. The camera got weight: eased turns
    (hunts too), a trail, a swing in behind a running hunter, wheel zoom
    in town, and posts let through.
  - Village editor: marker on the selected piece and pointer picking (Ctrl),
    undo/redo (Z/Y), the new ground's edges (B), doors for copied houses
    (the stage's spot table, pointer 0x09D63640). The mod HUD list is now
    cleared once a vblank for every game mode. Ground out to 50000: the
    collision grid grows (up to 101 x 101 cells) and far ground is built
    in big quads. The camera follows on the new ground's edge hills (the
    zone's height band), and the hunter stops at the hills' foot.
  - The camera in the village, the hunter's house and the Guild Hall turns
    like a hunt's: the mouse moves the game's own follow camera round the
    hunter, and the eye comes in where something drawn is between it and
    the hunter. Found on the way: the house uses the village pack's second
    follow camera, and the first version left it 9 degrees off.
  - Pushed to the public repository up to the edge-hills camera (public
    main df9b1e2, CI passed).
  - Ways of working: DS-930 (Japan's AI-driven development guidebook)
    reviewed against our practice. Done: this file brought up to date,
    rules that lived only in the agent's private notes moved into
    AGENTS.md and TESTING.md, git hooks for the publish check, upstream
    push blocked, one build per worktree.

- **2026-12-19**
  - Controls layout 3; the START menu follows the pointer.
  - Living World milestones 01 (regions, camp travel, world save) and 02
    (dead stays dead, small-monster populations).
  - Lively Pokke: walking villagers, hunters in the Guild Hall, random
    visits, a scene director, NPC hunters in the game's real armour.
  - A bigger Pokke: copies of village buildings, new ground round the
    village with its camera zone, the cloud ring kept beyond it, layout
    files with "hide MESH", and the F6 editor.

- **2026-12-18:** modern keyboard and mouse controls (first MHFU mod,
  rounds 1 to 3: per-game key mapper in the shared window, mouse menus, free
  camera turned at the GE, weapon-drawn and weapon-class fields found); the
  "Test" character save; community submissions opened on the public repo.
- **2026-12-16:** ranged aim bot (`aim_at`, adapter version 7) and
  test-only warp; every test-bot leftover cleared at real HP (Remobra,
  Shakalaka, Hermitaur Buffet, A Troublesome Pair, Ioprey = kind 30).
- **2026-12-15:** the port declared finished: gathering, Felyne Comrade,
  every weapon type, PC extras (8x, widescreen, mouse camera), smithy
  crafting, audio and pacing confirmed, treasure quests, Kitchen and Farm,
  ending and staff roll, Training School, Fatalis, G Rank.
- **2026-12-14:** Guild Hall flags, HR and urgents; MONSTER_HP=0 kill test;
  giant monsters, Teostra and Kirin clear.
- **2026-12-13:** Quest-clear test switch; village LV3 quests all cleared;
  walker and hunt autopilot improvements.
- **2026-12-12:** LV2 urgent (Khezu) cleared; navmesh climbs, stalls and
  roaming fixes; faster testing (waits on game state).
- **2026-12-11:** LV1 urgent (Giadrome) and the Elder quests cleared by the
  autopilot; Jungle and Desert navmesh fixes.
- **2026-12-10:**
  - First big monster fight.
  - Regressions for shops, forge, Item Box, items, combine, abandoning,
    time-up and carting.
  - Gallery movies; minimap rendering; audio path mapped.
- **2026-12-09:** First quest through results and save; evidence
  screenshots; reference library; README rewrite.
