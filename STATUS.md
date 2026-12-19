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

*Last updated: 2026-12-18*

---

## Now

**Monster Hunter Freedom Unite (main work).** The game plays from boot to
the ending on the native build:
- **Story:** village Elder quests LV★ to LV★★★★★★, Guild Hall Low, High
  and G Rank, the urgents, all Fatalis quests, and the ending with the
  staff roll. Every new monster, map and quest type was played; repeats
  were cleared with test switches.
- **Village:** Felyne Kitchen, Pokke Farm, and treasure hunting all open in
  normal play. Treasure hunting is checked end to end.
- **PC extras:** up to 8x resolution, widescreen, right-drag mouse camera.
- **Test bot:** walks, hunts (melee and ranged, with an aim hack) and
  clears every quest on its leftover list on its own.

The game is finished (2026-12-15). Remaining yellow rows in the
[feature checklist](profiles/mhfu/COMPLETION.md) need a person (keyboard
or controller play), not port work. Modern controls come later.

**Modding MHFU has started (2026-12-18).** First mod: modern keyboard and
mouse controls (`profiles/mhfu/host/mhfu_controls.cpp`). The mouse always
turns the camera in the village, the halls and on hunts; WASD moves; left
click attacks, right click guards or aims, E is the second attack, Q and
the wheel move along the item bar; keys in `mhfu_keys.ini` beside the exe.
After the person's first play, layout 2: Shift runs, Esc and I open the
menu and back out, F interacts everywhere, attacks turn to the camera, and
the village's fixed views turn with the mouse (at the GE). Then a Black
Desert style pass: mouse menus (hover and click), Left Ctrl frees the
pointer, smooth tilt on hunts, bow/bowgun aim with the mouse. Checked in
scripted runs; the person has not played these yet. A desktop launcher
writes the game's output to the workspace's `runs/play_last.log`.

**Pick up here (new session):** read this file, the last LEARNINGS section
("Controls, round 2") and `git log -5`. The controls'
open items are listed there; ask the person how the controls feel before
more work on them.

**Coded Arms.** Playable natively with mouse and keyboard, console, Lua
mods, Dragon Age content imports. Not being worked on right now; every
change to shared code is checked against it.

## Next up (in order)

1. MHFU modding, controls first (2026-12-18): the modern layout is in.
   Left: 1-4 quick items (needs the item bar's RAM), a check that L+○ /
   L+□ scroll the item bar, a modern pad layout, the bow's mouse aim
   (bowgun checked), menus without a green bar, the person's verdict.
2. Test bot: the hunt autopilot now has a ranged mode with an aim hack
   (`PSPRECOMP_HUNT_AIM`, adapter `aim_at`; bow verified, regression
   `aimbow`). Its leftovers are all done; none was a port bug:
   - Cleared by the bot at real HP: Remobras (Tower), Shakalakas, Hermitaur
     Buffet (arena) and A Troublesome Pair (no summon switch). Hidden exit
     records are read, a test-only warp (`PSPRECOMP_HUNT_WARP`) gets past
     walls, ledges and nests, and the bot goes by the game's own slain
     count (`slain_count`).
   - Heavy bowgun: works once the pouch has ammo (reload is ○).
   - Ioprey Hunting cleared too: the Ioprey is kind 30; kind 25, noted as
     the Ioprey before, is a lava-area monster with 17 per quest.

## Waiting on a person

- Play MHFU with the modern keyboard and mouse controls and say how they
  feel (mouse speed, key spots). Scripted runs cannot judge feel. The
  "Test" character is in the game's save folder for that.

## Community check

Issues and Discussions are open on the public repository (2026-12-18).
AGENTS.md "Community submissions" says how to check them at the start of
each session; they are suggestions, not commitments.
- **Last checked:** 2026-12-18. Nothing submitted yet (0 issues, 0
  discussions, 0 pull requests).
- **Waiting on the owner:** none.

## Community check

Issues and Discussions are open on the public repository (2026-12-18).
AGENTS.md "Community submissions" says how to check them at the start of
each session; they are suggestions, not commitments.
- **Last checked:** 2026-12-18. Nothing submitted yet (0 issues, 0
  discussions, 0 pull requests).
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
- **What gets committed:** no game data, ever. Evidence screenshots stay
  small and are listed in [docs/evidence](docs/evidence/README.md).

## Log (newest first, about two weeks)

- **2026-12-18**
  - MHFU "Test" character: a save with every quest and story flag set,
    9,999,999z, a full Item Box (1,000 stacks of 99) and the strongest
    weapon of each class. Built by test switches and saved by the game;
    recipe and the weapon class table in profiles/mhfu/LEARNINGS.md.
  - MHFU modern controls: a per-game gameplay key mapper in the shared
    window (`display_window_set_gameplay_mapper`), Coded Arms unchanged.
    MHFU now tells the window when the hunter is in the field, so the
    pointer is grabbed and the mouse camera needs no button. Bowguns swap
    left click and E while drawn (○ fires, △ reloads).
  - MHFU controls round 2: Shift run, Esc/I menu with Esc as back (menu
    flags found: GameSys+0x10, and `[0x08A632C8]+0x12F` off a hunt), F as
    the one interact key (□ + ✕ in the village), attacks face the camera,
    and a village/hall free camera that turns each world matrix at the GE
    (shared hook `ge_set_world_adjust`; MHFU bakes its camera into the
    world matrices and sends an identity view).
  - Found: weapon drawn = bit 0x8 of hunter +1040; weapon classes 1 light
    bowgun, 4 sword and shield, 5 heavy bowgun, 10 bow. `player_weapon`
    goes by class now (a sword was being called ranged).
  - Test path for PC keys: `PSPRECOMP_MHFU_KEY_SCRIPT` through
    `display_window_set_test_keys` (the real keyboard is ignored then).

- **2026-12-16**
  - Ranged aim bot: `aim_at` (adapter version 7, capability `aim`) points
    the hunter's facing, aim heading and pitch at a target each frame
    (fields from Pokee, MIT). The bow kills at real HP, Remobras are shot
    down overhead, Shakalaka went from 2 to 4 kills. A no-damage watch
    closes in, then skips (`PSPRECOMP_HUNT_AIM_GIVEUP`).
  - Remobra quest ("Check the Ancient Tower") cleared by the bow bot,
    10/10 at real HP. The adapter now finds exits the Tower's areas don't
    list in their table (records just before it); test-only warp
    `PSPRECOMP_HUNT_WARP` (adapter `teleport`) gets past area 130's root.
  - Test bot leftovers: Shakalaka (warp beside a target on a ledge),
    Hermitaur Buffet (camp exits after its spots; waits in the arena) and A
    Troublesome Pair (no summon) cleared at real HP. Adapter version 8:
    `slain_count(kind)`, the game's own per-kind kill count. Heavy bowgun
    needed ammo in the pouch. Ioprey Hunting cleared once the bot hunted
    the right kind (30; the old note said 25).

- **2026-12-15**
  - Gathering complete: mining and bug catching (tool with □), fishing
    (□ to cast, ✕ on the bite). New switch PSPRECOMP_RTC_FIXED makes runs
    repeat exactly.
  - Felyne Comrade: a chef changed into a comrade at the Kitchen Board,
    set as partner, and went on a hunt (save `save_comrade`).
  - Bowguns fire with ○ (△ only reloads); every weapon type fights.
    Gestures work.
  - PC extras: up to 8x resolution, widescreen (WidenProjection),
    right-drag mouse camera.
  - Smithy armor crafting and weapon upgrades work (regressions
    `armorcraft`, `improve`).
  - Audio confirmed by ear: it sounds like the PSP. Frame pacing confirmed
    by watching many test runs: no stutter seen.
  - Added this STATUS page.
  - Treasure quests checked end to end: Treshi in the Guild Hall, contract,
    departure, gathering, treasure handed in for points, Quest Cleared,
    score, save.
  - Felyne Kitchen and Pokke Farm open naturally via two village NPCs (the
    Felyne Granny and the farm man).
  - Ending and staff roll verified.
  - Training School lists and Battle Training; all Fatalis quests; G Rank
    counter, with 21 G quests cleared.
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
