# MHFU regression scenarios (tools/test/regress.ps1 -Game mhfu).
# Script / Walk: button script and autopilot route, literal or @file from this
# folder, pieces joined with '|'. Vblanks are deterministic: the same build
# and script reach the same frame. Routes and timings: LEARNINGS.md.
@{
    Scenarios = @(
        @{
            # Title -> new character -> first save -> intro movie (6800 the logo, 8200 a Tigrex;
            # shots read the RAM framebuffer while the CPU path shows the movie) -> village.
            Name   = 'newgame'
            Stop   = 12500
            Script = '@newgame_buttons.txt'
            ShotAt = @(2400, 5400, 6800, 8200, 9000, 12400)
            Expect = @('\[ovl\] task: edit_task -> lobby_task', '\[ovl\] sub: demo_sub -> game_sub', 'stage066')
            Forbid = @('Missing HLE import', 'Missing AOT')
        },
        @{
            # From the save made at the bed after the opening (runs\save_village,
            # local): Elder -> Training School -> Basic Training -> supply box ->
            # Area 1 -> kill and carve a Popo -> back to camp -> deliver.
            # 'Objective cleared!' is on screen at 20700; reward screen ~22800
            # (camp scene behind the menus) -> End -> Quest Results
            # (~23600) -> 'Would you like to save?' Yes (saves the test copy) -> back to the
            # Training School (game_task -> arcade_task) by ~25500 -> Finish Training -> Exit School
            # -> 'Return to Pokke Village?' YES -> village (arcade_task -> lobby_task) by ~27700.
            # The ways between the areas and to the box are planned ones: until
            # 2026-12-25 they were points that only led there by the turns the
            # game gave the view at walls.
            Name     = 'quest1'
            Stop     = 28000
            FromSave = 'save_village'
            Script   = '@quest1_buttons.txt'
            Walk     = '@quest1_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WALK_DETOUR_FROM = '19700'; PSPRECOMP_WALK_CAMERA_PROGRESS = '1' }
            ShotAt   = @(13400, 16590, 18270, 20700, 23600, 24800, 25900, 27350, 27900)
            Expect   = @('stage: stage139 -> stage098', 'stage: stage098 -> stage099', 'stage: stage099 -> stage098', '\[walk\] vblank=\d+ reached 37', 'task: game_task -> arcade_task', 'task: arcade_task -> lobby_task', 'stage: stage098 -> stage139')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 30
        }
        @{
            # The hunt autopilot (docs/DIAGNOSTICS.md): quest1's walk to area 1,
            # then no script: find, kill and carve Popos. It tries for two, but
            # Popos wander out of the area, so sometimes only one is left.
            # Event-driven, so it tolerates runs that are not exactly repeatable.
            Name     = 'hunt'
            Stop     = 23000
            FromSave = 'save_village'
            Script   = '@hunt_buttons.txt'
            Walk     = '@hunt_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WALK_DETOUR_FROM = '19700'
                          PSPRECOMP_HUNT = '17300'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_CARVE = '0x2000'
                          PSPRECOMP_HUNT_SHEATHE = '0x8000'; PSPRECOMP_HUNT_KIND = '70'; PSPRECOMP_HUNT_KILLS = '2'
                          PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(17000)
            Expect   = @('\[hunt\] vblank=\d+ killed .*\(kills 1\)', '\[hunt\] vblank=\d+ body carved out')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 30
        }
        @{
            # After Beginner Training (runs/save_trained = quest1's own save):
            # Elder -> 1500z -> quest levels (9100 shows LV★..LV★★★★★★) ->
            # "Mountain Herb Picking" -> gate (□) -> Snowy Mountains base camp.
            Name     = 'elderquest'
            Stop     = 30000
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@elderquest_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_HUNT = '15000'; PSPRECOMP_HUNT_ATTACK = '0x1000'
                          PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_HUNT_SHEATHE = '0x8000'; PSPRECOMP_HUNT_KILLS = '1'
                          PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9100, 10200, 13500, 16900, 19900)
            Expect   = @('\[walk\] vblank=\d+ reached 15 \(9562,8376\)', '\[ovl\] task: lobby_task -> game_task', '\[ovl\] stage: stage098 -> stage099', 'reached 18 \(12000,9000\) by route',
                         '\[hunt\] vblank=\d+ killed .*\(kills 1\)')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Ranged hunt with the aim bot (PSPRECOMP_HUNT_AIM): Hunter's Bow I
            # (gunner id 116) on the elderquest route. In range the hunter
            # stands still, the adapter points body, heading and pitch at the
            # Popo every vblank, R is held and triangle fires; the Popo (102
            # HP) dies to arrows alone (2026-12-16, vblank ~19600).
            # It died later as the village before the quest changed: 21915 on
            # 2026-12-20, 22107 with the village camera's aim (runs aimbow_on /
            # aimbow_off: the hunt the same to vblank 17400, then the Popo walks
            # elsewhere: the walk to the quest leaves state the hunt does not log
            # different). Stop 24000 leaves room.
            Name     = 'aimbow'
            Stop     = 24000
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@elderquest_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_RTC_FIXED = '1800000000'; PSPRECOMP_MHFU_HUNTER_HP = 'max'
                          PSPRECOMP_MHFU_GEAR = '6:116'; PSPRECOMP_HUNT = '16400'; PSPRECOMP_HUNT_KIND = '70'; PSPRECOMP_HUNT_KILLS = '1'
                          PSPRECOMP_HUNT_AIM = '1'; PSPRECOMP_HUNT_RANGE = '700'; PSPRECOMP_HUNT_ATTACK = '0x1000'
                          PSPRECOMP_HUNT_AIM_HOLD = '0x200'; PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_HUNT_SHEATHE = '0x8000'
                          PSPRECOMP_HUNT_LOG = '600' }
            ShotAt   = @(18000)
            Expect   = @('\[hunt\] vblank=\d+ aim on', '\[hunt\] vblank=\d+ killed .*\(kills 1\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'no damage on')
            TimeoutMin = 25
        }
        @{
            # The same quest delivered: walk into the camp red box (spot type
            # 0x21) with 10 Mountain Herbs from the test pouch and press circle:
            # "Account Item Delivery", then QUEST CLEARED (vblank ~16500).
            Name     = 'deliver'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@deliver_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_POUCH = '173:10' }
            ShotAt   = @(16500)
            Expect   = @('\[walk\] vblank=\d+ tapped 0x2000', '\[mhfu\] pouch: item 173 10 -> 0')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Abandon the Elder quest from camp: Start menu page 2, "Abandon
            # Quest", Yes; QUEST RETURN (~14400), "Would you like to save?" No,
            # back in the village.
            Name     = 'abandon'
            Stop     = 16500
            FromSave = 'save_trained'
            Script   = '@abandon_buttons.txt'
            Walk     = '@abandon_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04' }
            ShotAt   = @(13800, 14400, 16400)
            Expect   = @('\[ovl\] task: game_task -> lobby_task')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # First step to roaming without a quest: the Elder quest with 60 s left, its
            # program held (test switch), so neither time nor goal ends it. Out to area 1,
            # a Popo killed long after the time was up, then home by "Abandon Quest".
            # Control: PSPRECOMP_MHFU_QUEST_HOLD=0 runs out of time at about 17000.
            Name     = 'roam_hold'
            Stop     = 25000
            FromSave = 'save_trained'
            Script   = '@roam_buttons.txt'
            Walk     = '@elderquest_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_HUNT = '15000'; PSPRECOMP_HUNT_ATTACK = '0x1000'
                          PSPRECOMP_HUNT_SHEATHE = '0x8000'; PSPRECOMP_HUNT_KILLS = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'
                          PSPRECOMP_MHFU_QUEST_TIME = '60'; PSPRECOMP_MHFU_MONSTER_HP = '1'; PSPRECOMP_MHFU_QUEST_HOLD = '1' }
            ShotAt   = @(15000, 18400, 19400, 20000, 22900, 24900)
            Expect   = @('\[roam\] quest 10001: no goal, no end', '\[hunt\] vblank=1[6789]\d+ killed .*\(kills 1\)', '\[ovl\] stage: stage099 -> stage139')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # A pack beaten hunters left in area 1 of the Snowy Mountains: found on a trip without a quest, opened with
            # the game's own action button (three things), and brought home: the rest is on the counter.
            # Controls: the same with PSPRECOMP_MHFU_PACKS=0 (nothing there), and pack_given.
            Name     = 'pack_found'
            Stop     = 26000
            FromSave = 'save_trained'
            Script   = '@roamgate_buttons.txt'
            Walk     = '@roamgate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_PACK = '99,1,11891,0,8883'
                          PSPRECOMP_GATHER = '12200'; PSPRECOMP_GATHER_BUTTON = '0x2000'; PSPRECOMP_GATHER_KINDS = 'p' }
            ShotAt   = @(12900, 13000, 13100, 13180, 13250, 13420, 14600, 20350, 25900)
            Expect   = @('\[pack\] seen at \(11891, 0, 8883\)', '\[pack\] item \d+ taken, 3 of 3 taken', '\[pack\] the trip is over \(7\), 3 taken: brought home[\s\S]*goods are laid out[\s\S]*\[pack\] in the pouch at home: 177x1 342x1 161x1')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # Out, home and out again in one session: the pack is found on the second trip too. (Before the review of 2026-12-26 only the first trip of a session had one.)
            Name     = 'pack_again'
            Stop     = 36500
            FromSave = 'save_trained'
            Script   = '@pack_again_buttons.txt'
            Walk     = '@pack_again_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_PACK = '99,1,11891,0,8883'
                          PSPRECOMP_GATHER = '20300'; PSPRECOMP_GATHER_BUTTON = '0x2000'; PSPRECOMP_GATHER_KINDS = 'p' }
            ShotAt   = @(8900, 14800, 21500, 36400)
            Expect   = @('it lies there still[\s\S]*\[pack\] one lies in area 99[\s\S]*\[pack\] item \d+ taken, 3 of 3 taken[\s\S]*3 taken: brought home')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # The control of pack_found: the trip's finds are given back, as after any quest given up. The pack lies there still.
            Name     = 'pack_given'
            Stop     = 26000
            FromSave = 'save_trained'
            Script   = '@roamgate_buttons.txt'
            Walk     = '@roamgate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_ROAM_KEEP = '0'; PSPRECOMP_MHFU_PACK = '99,1,11891,0,8883'
                          PSPRECOMP_GATHER = '12200'; PSPRECOMP_GATHER_BUTTON = '0x2000'; PSPRECOMP_GATHER_KINDS = 'p' }
            ShotAt   = @(13250)
            Expect   = @('\[pack\] item \d+ taken, 3 of 3 taken', 'given back, it lies there still[\s\S]*\[pack\] in the pouch at home: 177x0 342x0 161x0')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'brought home')
            TimeoutMin = 20
        }
        @{
            # Three things out of the pack, then the quest's time runs out: what was gathered on a failed quest is kept (state 6), the game's own rule.
            Name     = 'pack_failed'
            Stop     = 34000
            FromSave = 'save_trained'
            Script   = '@pack_failed_buttons.txt'
            Walk     = '@elderquest_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_PACK = '99,1,11891,0,8883'; PSPRECOMP_MHFU_QUEST_TIME = '110'
                          PSPRECOMP_GATHER = '14500'; PSPRECOMP_GATHER_BUTTON = '0x2000'; PSPRECOMP_GATHER_KINDS = 'p' }
            ShotAt   = @(16500)
            Expect   = @('\[pack\] item \d+ taken, 3 of 3 taken', '\[pack\] the trip is over \(6\), 3 taken: brought home[\s\S]*brings the hunters'' pack home[\s\S]*slot 1 written[\s\S]*game_task -> lobby_task[\s\S]*\[pack\] in the pouch at home: 177x1 342x1 161x1', 'taken: brought home[\s\S]*\[pack\] in the pouch at home: 177x1 342x1 161x1')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # A weak party is carted three times before the player's eyes: the pack lies where the last one fell.
            Name     = 'pack_lost'
            Stop     = 24000
            FromSave = 'save_trained'
            Script   = '@pack_lost_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_PACK_CHANCE = '100'; PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99'
                          PSPRECOMP_MHFU_FIELD_PARTY = '0,99,1000,0,950'; PSPRECOMP_MHFU_FIELD_SKILL = '0'; PSPRECOMP_MHFU_FIELD_READ = '0'; PSPRECOMP_MHFU_FIELD_CLASS = '4' }
            ShotAt   = @(23900)
            Expect   = @('party 0 has lost to a low rank Giadrome in the Snowy Mountains: carted three times[\s\S]*party 0 leaves its pack at \(-?\d+, -?\d+, -?\d+\)')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # Out of the village's gate with no quest accepted: the Snowy Mountains, with
            # no goal and no end; a Popo hunted, herbs picked, home by the menu ("Return
            # Home"), and what was in the pouch is still there. Control: PSPRECOMP_MHFU_ROAM=0,
            # the gate does nothing and the hunter stays in the village.
            Name     = 'roam_gate'
            Stop     = 26000
            FromSave = 'save_trained'
            Script   = '@roamgate_buttons.txt'
            Walk     = '@roamgate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_HUNT = '13000'; PSPRECOMP_HUNT_KIND = '70'; PSPRECOMP_HUNT_ATTACK = '0x1000'
                          PSPRECOMP_HUNT_SHEATHE = '0x8000'; PSPRECOMP_HUNT_KILLS = '1'; PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(6900, 9600, 18000, 20350, 25900)
            Expect   = @('\[roam\] quest 10101: no goal, no end', '\[roam\] the menu says Return Home', '\[roam\] not counted as an abandoned quest')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # From the gate's page to each of the other maps, where the monster of the
            # quest underneath is (kind@area), and home by the menu. Control:
            # PSPRECOMP_MHFU_ROAM_PLACES=0, the page has the Snowy Mountains only.
            Name     = 'roam_jungle'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamjungle_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10109'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Jungle \(quest 10109 underneath\)', '\[ovl\] stage: stage139 -> stage110', 'quest state 2.* about:.* 27@117\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'roam_desert'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamdesert_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10116'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Desert \(quest 10116 underneath\)', '\[ovl\] stage: stage139 -> stage140', 'quest state 2.* about:.* 8@145\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'roam_swamp'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamswamp_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10213'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Swamp \(quest 10213 underneath\)', '\[ovl\] stage: stage139 -> stage016', 'quest state 2.* about:.* 20@67\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'roam_forest'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamforest_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10217'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Forest and Hills \(quest 10217 underneath\)', '\[ovl\] stage: stage139 -> stage021', 'quest state 2.* about:.* 6@36\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # The Great Forest: its monster is always about. Control: the build before 2026-12-28, six places.
            Name     = 'roam_great'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamgreat_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(7450, 9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Great Forest \(quest 11005 underneath\)', '\[ovl\] stage: stage139 -> stage247', 'quest state 2.* about:.* 82@251\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'field_hypnoc'
            Stop     = 32000
            FromSave = 'save_trained'
            Script   = '@roamgreat_hunt_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11005'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '15,251,1000,14'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '10200'; PSPRECOMP_HUNT_KIND = '82'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(16000, 20000, 24000, 28000)
            Expect   = @('with no quest: Great Forest \(quest 11005 underneath\)', 'party 0 is on this map, after a[n]? high rank Hypnocatrice in the Great Forest', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d', 'hunter \d+ drank, health \d+')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'field_narga'
            Stop     = 32000
            FromSave = 'save_trained'
            Script   = '@roamgreat_hunt_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11201'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '16,252,1000,19'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '10200'; PSPRECOMP_HUNT_KIND = '81'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(16000, 20000, 24000, 28000)
            Expect   = @('with no quest: Great Forest \(quest 11201 underneath\)', 'party 0 is on this map, after a[n]? high rank Nargacuga in the Great Forest', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        }
        @{
            # By night the forest's areas are numbered over 255: read as bytes they were 5 and 6 (control: the build before).
            Name     = 'field_great_night'
            Stop     = 32000
            FromSave = 'save_trained'
            Script   = '@roamgreat_hunt_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11102'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '15,261,1000,20'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '10200'; PSPRECOMP_HUNT_KIND = '82'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(16000, 20000, 24000, 28000)
            Expect   = @('about: 82@26\d 82@26\d', 'stage 26\d, map 31', 'with no quest: Great Forest \(quest 11102 underneath\)', 'party 0 is on this map, after a[n]? high rank Hypnocatrice in the Great Forest', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        }
        @{
            # The Shakalakas' cave is area 255, which was "no place" to the lighting: there it went out.
            # Control: the build before.
            Name     = 'light_great'
            Stop     = 20000
            FromSave = 'save_trained'
            Script   = '@roamgreat_hunt_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11201'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_HUNT = '10200'; PSPRECOMP_HUNT_KIND = '81'; PSPRECOMP_HUNT_WAIT_AREA = '255'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_NAV_AREA_GRACE = '300' }
            ShotAt   = @(11000, 19000)
            Expect   = @('stage 247, map 30: the Great Forest', 'stage 255, map 30: a cave')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            Name     = 'roam_volcano'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@roamvolcano_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10311'; PSPRECOMP_MHFU_HUNTER_HP = 'max' }
            ShotAt   = @(9400, 10600)
            Expect   = @('where to: 7 places', 'with no quest: Volcano \(quest 10311 underneath\)', '\[ovl\] stage: stage139 -> stage161', 'quest state 2.* about:.* 31@163\b', '\[roam\] home: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # The gate's page opened and closed again, twice: the hunter stays in the village.
            # Control: roam_gate, where a place is chosen.
            Name     = 'roam_once'
            Stop     = 10500
            FromSave = 'save_trained'
            Script   = '@roamonce_buttons.txt'
            Walk     = '@roamgate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(7150, 7350, 8300, 8700, 10400)
            Expect   = @('\[walk\] vblank=\d+ reached 13 \(9562,8376\)', '(?s)(where to: 1 places.*stays in the village.*){2}')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'out of the gate', 'lobby_task -> game_task')
            TimeoutMin = 20
        }
        @{
            # Out of the gate where a Giadrome is about (quest 10104 underneath): it is
            # hunted and carved, no quest ends, it is on the hunter's records, and home by
            # the menu. Control: PSPRECOMP_MHFU_ROAM_QUEST=10101, no such monster.
            Name     = 'roam_monster'
            Stop     = 34000
            FromSave = 'save_trained'
            Script   = '@roammonster_buttons.txt'
            Walk     = '@roammonster_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10104'; PSPRECOMP_HUNT = '12500'
                          PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_AT = '0,250'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_SHEATHE = '0x8000'
                          PSPRECOMP_HUNT_KILLS = '1'; PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_MONSTER_HP = '1' }
            ShotAt   = @(9600, 17000, 20000, 28350, 33900)
            Expect   = @('\[roam\] quest 10104: no goal, no end', '\[hunt\] vblank=\d+ killed .*\(kills 1\)', '\[roam\] 1 of kind 77 slain, on record',
                         '\[roam\] not counted as an abandoned quest')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # Fainting on such a trip costs nothing and never ends it: 'cart' with no goal
            # and no end. Control: 'cart', which fails at the third. (Long, as the test's hunter can stand
            # at a rock with the monster behind it: two faints by 29000 then, once in thirteen runs.)
            Name     = 'roam_faint'
            Stop     = 37000
            FromSave = 'save_trained'
            Script   = '@cart_buttons.txt'
            Walk     = '@giadrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_HUNTER_HP = '1'; PSPRECOMP_MHFU_QUEST_HOLD = '1'
                          PSPRECOMP_HUNT = '12500'; PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_HUNT_ATTACK = '0x1000' }
            ShotAt   = @(23000, 36900)
            Expect   = @('kind 77 moved from area 99 to 98', '(?s)(fainted: back to the camp.*){3}', '\[roam\] vblank 3660[01]: quest state 2')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'task: game_task ->')
            TimeoutMin = 30
        }
        @{
            # Files the disk lost (save_lost: the game's save all zeros, the
            # hunters' and the world's histories cut after 200 bytes; the copies
            # before, .old, are whole): everything comes back from the copies, and
            # the quest's end saves as ever. Control: the build of 2026-12-25
            # before host/platform/safe_file.cpp starts with making a new character.
            Name     = 'save_lost'
            Stop     = 18000
            FromSave = 'save_lost'
            Script   = '@timeup_buttons.txt'
            Walk     = '@abandon_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_QUEST_TIME = '20'; PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(4500, 17900)
            Expect   = @('MHP2NDG.BIN is empty; the save before it is used', 'read from the copy before \(guild.txt was lost or damaged\): 9 hunters', 'world save loaded \(1 monsters\) from the copy before', 'taken over from the one all characters shared[\s\S]*slot 1 written',
                         'wrote MHP2NDG.BIN \(1483008 bytes\)', '\[ovl\] task: game_task -> lobby_task')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'edit_task', 'NOT written', 'was not written')
            TimeoutMin = 20
        }
        @{
            # The game's save is not there at all, only the copy before it
            # (save_gone): that one is put back in its place. Control: the build
            # before finds no save and makes a new character.
            Name     = 'save_gone'
            Stop     = 5000
            FromSave = 'save_gone'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            ShotAt   = @(4950)
            Expect   = @('MHP2NDG.BIN is gone; the save before it is used', '\[ovl\] task: cont_task -> lobby_task')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'edit_task')
            TimeoutMin = 10
        }
        @{
            # Time up: the Elder quest with 20 s left (test switch) fails in
            # camp: QUEST FAILED, two score pages (cross each), save Yes, village.
            Name     = 'timeup'
            Stop     = 18000
            FromSave = 'save_trained'
            Script   = '@timeup_buttons.txt'
            Walk     = '@abandon_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_QUEST_TIME = '20' }
            ShotAt   = @(13700, 14200, 17900)
            Expect   = @('\[mhfu\] test quest time: 20 s left', '\[ovl\] task: game_task -> lobby_task')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # A big monster: Training School -> Beginner Train -> Basic
            # Practice 7/7 "Hunt the Giadrome" (right x6, cross, Left + cross),
            # tutorial closed with circle, area 1. The Giadrome stays in areas
            # the navmesh cannot reach yet (ledges), so MHFU_SUMMON moves it
            # to the hunter; the hunt autopilot fights it (god mode) to the kill.
            # Kills land anywhere from ~26000 to past 31500 (2026-12-12), so Stop is 40000.
            Name     = 'bigmonster'
            Stop     = 40000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@giadrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_HUNTER_HP = 'max'
                          PSPRECOMP_HUNT = '12500'; PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_HUNT_ATTACK = '0x1000'
                          PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_HUNT_SHEATHE = '0x8000'; PSPRECOMP_HUNT_LOG = '1000' }
            ShotAt   = @(14000, 39900)
            Expect   = @('task: arcade_task -> game_task', '\[mhfu\] test summon: kind 77 moved', '\[hunt\] vblank=\d+ killed .*\(kills 1\)')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 30
        }
        @{
            # Living World (milestone 01): in the Giadrome quest's camp, ten
            # trips by the travel menu through the four Snowy Mountains
            # regions; South, East and West get their own Giadrome HP (a test
            # write standing in for a fight) and the second lap must find each
            # region's own value again. The hunter stays in camp (the walk
            # only reaches the village gate).
            Name     = 'livingworld'
            Stop     = 13800
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;11900:T:6;11940:Enter:6;12100:T:6;12140:Enter:6;12300:T:6;12340:Enter:6;12500:T:6;12540:Enter:6;12700:T:6;12740:Enter:6;12900:T:6;12940:Enter:6;13100:T:6;13140:Enter:6;13300:T:6;13340:Enter:6;13500:T:6;13540:Enter:6;13650:F7:6'
                          PSPRECOMP_MHFU_WORLD_TEST = '11850:hp=150;12050:hp=120;12250:hp=90' }
            ShotAt   = @(13700)
            Expect   = @('\[world\] .*expedition starts in Snowy Mountains North', '\[world\] .*camp arrival point',
                         'in the game now: Giadrome #2: HP 150[\s\S]*in the game now: Giadrome #3: HP 120[\s\S]*in the game now: Giadrome #4: HP 90[\s\S]*in the game now: Giadrome #1: HP 240[\s\S]*in the game now: Giadrome #2: HP 150[\s\S]*travelled from Snowy Mountains South to Snowy Mountains East')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'Giadrome #5')
            TimeoutMin = 20
        }
        @{
            # Living World world save: save_lwpersist is save_trained plus the
            # world save of a run that left South's Giadrome at 150 HP and
            # East's at 200 (runs lwsA). A new quest must load it and find the
            # same individuals with the same HP; the character save is never
            # written (the quest is not finished).
            Name     = 'livingworld_save'
            Stop     = 12100
            FromSave = 'save_lwpersist'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;11900:T:6;11940:Enter:6' }
            ShotAt   = @(12090)
            Expect   = @('slot 1: taken over from the one all characters shared[\s\S]*\[world\] world save loaded \(4 monsters\)', 'Giadrome #1 is back in Snowy Mountains North',
                         'in the game now: Giadrome #2: HP 150[\s\S]*in the game now: Giadrome #3: HP 200')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'Giadrome #5', 'first seen')
            TimeoutMin = 20
        }
        @{
            # South's Giadrome was last seen by night: save_lwnight is save_lwpersist with
            # it in area 106. By day it is where the quest has its own. Control: the build
            # before 2026-12-26 12:00 puts the game's into area 106, which this map has not.
            Name     = 'livingworld_night'
            Stop     = 12100
            FromSave = 'save_lwnight'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;11900:T:6;11940:Enter:6' }
            ShotAt   = @(12090)
            Expect   = @('in the game now: Giadrome #2: HP 150, area (9\d|100)', 'in the game now: Giadrome #3: HP 200')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'area 106')
            TimeoutMin = 20
        }
        @{
            # A carcass stays behind: South's Giadrome falls, and the trip on to East does
            # not put East's living one into the body. Control: the same older build, where
            # Giadrome #3 is "in the game now" as the dead one.
            Name     = 'livingworld_carcass'
            Stop     = 12600
            FromSave = 'save_lwpersist'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;12100:T:6;12140:Enter:6;12400:T:6;12440:Enter:6'; PSPRECOMP_MHFU_WORLD_TEST = '11900:kill=77'; PSPRECOMP_MHFU_QUEST_HOLD = '1' }
            ShotAt   = @(12590)
            Expect   = @('in the game now: Giadrome #2: HP 150', 'is dead or caught: it stays behind', 'to Snowy Mountains East', 'to Snowy Mountains West')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'in the game now: Giadrome #[345]')
            TimeoutMin = 20
        }
        @{
            # Living World milestone 02, a dead region: save_lwdead is
            # save_lwpersist with North's Giadrome dead. The game's Giadrome
            # must stay out of the field in North (area 255) at the start and
            # after coming back, and be South's, East's and West's own in
            # between.
            Name     = 'livingworld_dead'
            Stop     = 12600
            FromSave = 'save_lwdead'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;11900:T:6;11940:Enter:6;12100:T:6;12140:Enter:6;12300:T:6;12340:Enter:6' }
            ShotAt   = @(12590)
            Expect   = @('Giadrome of Snowy Mountains North is dead: none in the field here[\s\S]*in the game now: Giadrome #2: HP 150[\s\S]*in the game now: Giadrome #3: HP 200[\s\S]*Giadrome of Snowy Mountains North is dead: none in the field here')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'Giadrome #5', 'first seen')
            TimeoutMin = 20
        }
        @{
            # Living World milestone 02, small-monster populations: area 99's
            # Popos are counted (5), two are killed by a test write, the hunter
            # leaves for camp and comes back; the game spawns 5 again and 2
            # must be kept out of the field (population 3).
            Name     = 'livingworld_pop'
            Stop     = 16000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@area99_return_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_WORLD_TEST = '13200:kill=70;13300:kill=70' }
            ShotAt   = @(15990)
            Expect   = @('took the exit to area 98', 'Popo in area 99 of Snowy Mountains North: 3 live here, 2 kept out of the field')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Living World milestone 03, time passing (mods/living_world/mhfu_ecology.cpp):
            # save_lwdead again, 40 minutes of expedition time at once in camp.
            # A newcomer (#5) takes the dead Giadrome's place in North and
            # South's is healed. Control PSPRECOMP_MHFU_WORLD_ECOLOGY=0: North
            # stays empty, South's has 150 HP (runs lwt_on, lwt_off).
            Name     = 'livingworld_time'
            Stop     = 12300
            FromSave = 'save_lwdead'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11900:T:6;11940:Enter:6'; PSPRECOMP_MHFU_WORLD_TEST = '11850:pass=2400' }
            ShotAt   = @(12290)
            Expect   = @('Giadrome of Snowy Mountains North is dead: none in the field here[\s\S]*Giadrome #5 has moved into Snowy Mountains North, where #1 died[\s\S]*in the game now: Giadrome #5: HP 240[\s\S]*in the game now: Giadrome #2: HP 240')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'Giadrome #6')
            TimeoutMin = 20
        }
        @{
            # Living World milestone 03, a herd growing back: livingworld_pop
            # with 20 minutes passing after the two kills, while the hunter is
            # in camp. All five Popos are there again on his return (there,
            # without the time, 3 live and 2 are kept out).
            Name     = 'livingworld_regrow'
            Stop     = 16000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@area99_return_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_WORLD_TEST = '13200:kill=70;13300:kill=70;14200:pass=1200'; PSPRECOMP_MHFU_WORLD_LOG = '15950' }
            ShotAt   = @(15990)
            Expect   = @('test: 1200 s pass[\s\S]*took the exit to area 99', '(world\] monster [0-9A-F]+ kind 70 hp [1-9]\d* area 99[\s\S]*?){5}')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'kept out of the field', 'kind 70 hp [1-9]\d* area 255')
            TimeoutMin = 20
        }
        @{
            # The lasting world on the other maps (2027-01-01): save_lwmaps is save_trained with a
            # world in which the Velocidrome of the Jungle has half its health, and others are dead.
            # It is met with half. Control: PSPRECOMP_MHFU_WORLD_MAPS=0, a whole one.
            Name     = 'lasting_jungle'
            Stop     = 13000
            FromSave = 'save_lwmaps'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10109'; PSPRECOMP_MHFU_WORLD_LOG = '600' }
            ShotAt   = @(9400, 12900)
            Expect   = @('expedition starts in Jungle', 'Velocidrome #11 is back in Jungle \(HP (\d+)/(?!\1,)\d+')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'Travel')
            TimeoutMin = 20
        }
        @{
            # The Cephadrome of the Desert is dead and stays out of a trip there, until half an hour
            # later another has come.
            Name     = 'lasting_desert'
            Stop     = 16000
            FromSave = 'save_lwmaps'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7140:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10116'; PSPRECOMP_MHFU_WORLD_LOG = '600'; PSPRECOMP_MHFU_WORLD_TEST = '12500:pass=2400' }
            ShotAt   = @(9400, 15900)
            Expect   = @('Cephadrome of Desert is dead: none in the field here[\s\S]*has moved into Desert, where #12 died[\s\S]*in the game now: Cephadrome #')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error')
            TimeoutMin = 20
        }
        @{
            # The same in the Great Forest, where 255 is a place and no mark. A bot looks for it in all areas.
            # One of area 249's two Mosswines falls, and is still missing on the second way through.
            Name     = 'lasting_great'
            Stop     = 28000
            FromSave = 'save_lwmaps'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7140:0x0040;7180:0x0040;7220:0x0040;7260:0x0040;7300:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11005'; PSPRECOMP_MHFU_WORLD_LOG = '600'; PSPRECOMP_HUNT = '10200'; PSPRECOMP_HUNT_KIND = '82'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_MHFU_WORLD_TEST = '13200:kill=4' }
            ShotAt   = @(9400, 16000, 27900)
            Expect   = @('Hypnocatrice of Great Forest is dead: none in the field here', 'Mosswine in area 249 of Great Forest: 1 live here, 1 kept out of the field')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', '\[hunt\] vblank=\d+ killed')
            TimeoutMin = 20
        }
        @{
            # Out to the Jungle, where the Velocidrome falls, home, and out there again: it is gone.
            # Control: PSPRECOMP_MHFU_WORLD_MAPS=0, a whole one is there.
            Name     = 'lasting_twice'
            Stop     = 20000
            FromSave = 'save_trained'
            Script   = '@lastingtwice_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10109'; PSPRECOMP_MHFU_WORLD_LOG = '600'; PSPRECOMP_MHFU_WORLD_TEST = '10500:kill=27' }
            ShotAt   = @(16800, 19900)
            Expect   = @('Velocidrome #1 lives in Jungle[\s\S]*Velocidrome #1 was slain in Jungle[\s\S]*expedition over[\s\S]*expedition starts in Jungle[\s\S]*Velocidrome of Jungle is dead: none in the field here')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'Velocidrome #2')
            TimeoutMin = 20
        }
        @{
            # The village's hunters slew the Jungle's Velocidrome while the player was away: the gate's page
            # says so, and out there is none. Control: PSPRECOMP_MHFU_WORLD_HUNTED=0, there is one.
            Name     = 'lasting_hunted'
            Stop     = 13000
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10109'; PSPRECOMP_MHFU_WORLD_LOG = '600'; PSPRECOMP_MHFU_GUILD_SEED = '6'; PSPRECOMP_MHFU_GUILD_TEST = '0:3600' }
            ShotAt   = @(7350, 12900)
            Expect   = @('hunters and a Velocidrome of the Jungle: it is gone from there[\s\S]*gone for now: [^\n]*Velocidrome[\s\S]*Velocidrome of Jungle is dead: none in the field here')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'Velocidrome #\d+ lives in')
            TimeoutMin = 20
        }
        @{
            # They slew the Giadrome of the Snowy Mountains; the Elder's quest for one brings another
            # all the same. Control: lasting_hunted, a trip without a quest.
            Name     = 'lasting_hunted_quest'
            Stop     = 12600
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '39'; PSPRECOMP_MHFU_GUILD_TEST = '0:3600' }
            ShotAt   = @(12590)
            Expect   = @('hunters and a Giadrome of the Snowy Mountains: it is gone from there[\s\S]*Giadrome #\d+ lives in Snowy Mountains North')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'none in the field here')
            TimeoutMin = 20
        }
        @{
            # The player meets a party at North's Giadrome and goes on to South; they bring it down
            # meanwhile. Back in North he finds it slain, and the quest is done. Control: field_regions, where he is back too soon.
            Name     = 'lasting_fallen'
            Stop     = 23000
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7100:0x8000;8200:0x4000;8320:0x4000;8440:0x4000;8600:0x2000;8800:0x20;9000:0x20;9200:0x20;9400:0x20;9600:0x20;9800:0x20;10000:0x4000;10150:0x80;10250:0x4000;11200:0x2000;11400:0x2000;20900:0x2000;21100:0x2000'   # (the last two close the game's word on a first Giadrome)
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,150,3'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;20000:T:6;20030:W:6;20060:W:6;20100:Enter:6' }
            ShotAt   = @(20700, 22900)
            Expect   = @("hunters and a Giadrome of the Snowy Mountains: it is gone from there[\s\S]*Giadrome #1 lies in area \d+ of Snowy Mountains North[\s\S]*the player's quest is cleared on map 0")
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'none in the field here')
            TimeoutMin = 20
        }
        @{
            # Two Hypnocatrices by night (quest 11102), of which one was felled before: save_lwpair. One is
            # there with its wounds, the other stays away. Control: the same without the check in
            # track() for one the game has already; the second came back as the first one's double.
            Name     = 'lasting_pair'
            Stop     = 11000
            FromSave = 'save_lwpair'
            Script   = '@roamgreat_hunt_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11102'; PSPRECOMP_MHFU_WORLD_LOG = '600' }
            ShotAt   = @(10900)
            Expect   = @('Hypnocatrice #17 is back in Great Forest \(HP (\d+)/(?!\1,)\d+', 'Hypnocatrice of Great Forest is dead: none in the field here', 'kind 82 hp \d+ area 98')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'in the game now', 'wounded: HP')
            TimeoutMin = 20
        }
        @{
            # On a quest the dead one does not count: save_lwquest is save_cleared27 with the Jungle's Daimyo
            # Hermitaur dead, and the quest brings another.
            Name     = 'lasting_quest'
            Stop     = 20000
            FromSave = 'save_lwquest'
            Script   = '@jungle_buttons.txt'
            Walk     = '@jungle_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_WORLD_FIELD = '0'
                          PSPRECOMP_MHFU_VILLAGE_LANE = '0'; PSPRECOMP_MHFU_WORLD_LOG = '600' }
            ShotAt   = @(19900)
            Expect   = @('Daimyo Hermitaur #31 lives in Jungle')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'guest error', 'none in the field here')
            TimeoutMin = 20
        }
        @{
            # The item bar from the keys (mhfu_item_bar.cpp), at the same camp:
            # the wheel steps past the Gunpowder (35, not on the bar) to the
            # Mega Potion; 3 drinks the Hot Drink; with the weapon out 1 puts it
            # away and drinks the Potion, and a step of the wheel meanwhile
            # changes nothing about that; the pad's D-pad steps back (past the
            # empty first slot, round to the last item) and uses.
            # Control PSPRECOMP_MHFU_ITEM_BAR=0: no step, no drink (the wheel
            # was L + circle: nothing sheathed, a swing with the weapon out).
            Name     = 'item_bar'
            Stop     = 14950
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_POUCH = '7:5,35:1,8:3,22:2,21:2,13:1'
                          PSPRECOMP_INPUT_DIAG = '1'   # the bar shows the keys (E, the wheel), and the PSP's again for the pad
                          PSPRECOMP_MHFU_KEY_SCRIPT = '13600:Wheel@-1:0;13650:3:8;13900:Q:8;14000:1:8;14130:Wheel@-1:0;14400:PadLeft:8;14440:PadRight:8;14500:PadDown:8' }
            ShotAt   = @(13630, 14100, 14940)
            Expect   = @('sprite 0x08845D98 button 3: key 0x45 E', 'sprite 0x08845DB4 button 4: key 0x1003', 'item bar: step, slot 2 item 8 x3\s[\s\S]*quick key, slot 3 item 22 x2[\s\S]*pouch: item 22 2 -> 1[\s\S]*quick key, slot 0 item 7 x1[\s\S]*step, slot 2 item 8[\s\S]*pouch: item 7 1 -> 0[\s\S]*step, slot 5 item 13 x1[\s\S]*step, slot 2 item 8[\s\S]*quick key, slot 2 item 8 x3[\s\S]*pouch: item 8 3 -> 2')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Aiming a bow with the mouse, then with the pad's right stick. The
            # camera turns first; right click turns the archer to its view and
            # the mouse (look file) aims 1.22 radians left, then down; a shot
            # does not move the aim. LT and the right stick the same way back.
            # The view turns by all the mouse gave (61 x 0.02 rad = 12724): until
            # 2026-12-25 the game took part of it back (5406, PSPRECOMP_MHFU_CAMERA_HOLD=0).
            # Control face_camera = off or no look file: other headings. Until
            # 2026-12-24 the mouse went through the game's stick: too little for
            # its dead zone, or the archer walked off.
            Name     = 'aim_keys'
            Stop     = 14700
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Files    = @{ '{runs}\aim_keys.look' = "0.02 0 13760 13700`n0.02 0 13960 13900`n0 0.003 14060 14000" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '6:116'; PSPRECOMP_MHFU_LOG_POS = '20'
                          PSPRECOMP_LOOK_FILE = '{runs}\aim_keys.look'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '13600:Q:8;13800:Mouse2:460;14100:Mouse1:8;14400:PadLT:200;14450:PadRS@0.7,0:60;14530:PadRT:8' }
            ShotAt   = @(13790, 13890, 13980, 14080, 14520)
            Expect   = @('aim: starts at heading 61895, turns 12[67]\d\d to the view[\s\S]*aim: ends at heading 21[78]\d\d pitch -5\d[\s\S]*aim: starts at heading 21[78]\d\d, turns 0[\s\S]*aim: ends at heading [67]\d\d\d pitch 0')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # The hunter against the camp's rocks with the view towards the open:
            # the eye goes up over his shoulders. Until 2026-12-25 it was in his
            # back. The mouse's tilt (0.71) is the same after the walls.
            # Control PSPRECOMP_MHFU_CAMERA_HOLD=0.
            Name     = 'camera_wall'
            Stop     = 16640
            FromSave = 'save_village'
            Script   = '@quest1_buttons.txt'
            Walk     = '4000@10300,11150;10380,11000;10520,10880;10400,10550;10330,10250;10320,9850;10310,9560;10400,9420;10285,9290;10170,9127;10195,8900;10150,8600;10250,8560;u7400;10150,8600;10027,8438;9800,8380;9660,8296;9500,8450;9450,8750;9250,9000;9126,9130;8900,9350;8650,9550;8400,9700;u13550;14546,16087;u14700;15000,15000;12500,15000;15000,15000;13232,13232;15000,15000;15000,12500'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_CAMERA_LOG = '100'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_LOOK_FILE = '{runs}\camera_wall.look' }
            Files    = @{ '{runs}\camera_wall.look' = '0 0.01 14760 14690' }
            ShotAt   = @(14690, 15400, 16590)
            Expect   = @('the eye is \d\d from him and goes up 1[5-8]\d', 'vblank=1650[01] .* tilt 0.71')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # The corner of the camp by the tent has a camera of its own, on a rail
            # (kind 2). It stood still under the mouse (found 2026-12-25); now the
            # turning camera (0) stays, and the picture goes round with the mouse
            # while he stands in that corner. Then the eye, clear of a wall at 14710,
            # comes out bit by bit, and comes in before the wall is there (soft walls, 14540).
            # Controls PSPRECOMP_MHFU_CAMERA_SOFT_WALLS=0, PSPRECOMP_MHFU_CAMERA_ZONES=1 (one heading
            # throughout) and PSPRECOMP_MHFU_CAMERA_EASE_OUT=0 (out in one picture).
            Name     = 'camera_corner'
            Stop     = 14760
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '4000@10300,11150;10380,11000;10520,10880;10400,10550;10330,10250;10320,9850;10310,9560;10400,9420;10285,9290;10170,9127;10195,8900;10150,8600;10250,8560;u10400;9900,8450;9562,8376;u13000;u13600;g15106,15606'
            Files    = @{ '{runs}\camera_corner.look' = '0.02 0 14714 14400' }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_LOG_POS = '10'; PSPRECOMP_MHFU_CAMERA_LOG = '2'
                          PSPRECOMP_LOOK_FILE = '{runs}\camera_corner.look' }
            ShotAt   = @(14390, 14480, 14560, 14640, 14715)
            Expect   = @('pos frame 1439[01] area 98 \(151\d\d, \d+, 155\d\d\)[\s\S]*vblank=1442[01] drawn: camera 0,[^\n]*heading 33\d\d\d[\s\S]*vblank=1450[01] drawn: camera 0,[^\n]*heading 49\d\d\d[\s\S]*vblank=1466[01] drawn: camera 0,[^\n]*heading 17\d\d\d'
                         'vblank=1471[23] drawn: camera 0,[^\n]*eye \(15\d\d\d, \d+, 15[23]\d\d\)'
                         'vblank=1450[01] sent: turned on by -0\.040'
                         'vblank=1454[01] walls: the game 491, ahead 1\d\d, shown (1[5-9]|2\d)\d of 491')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # Pokke, the mouse turning and tilting: each picture is turned, as the game
            # sends it to be drawn, by what the mouse did since the camera's update two
            # vblanks before (0.04 and 0.008 at this speed). By pictures: each is the
            # one the control shows two vblanks later (docs in LEARNINGS).
            # Control PSPRECOMP_MHFU_CAMERA_LATE=0.
            Name     = 'mouse_late'
            Stop     = 4100
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Files    = @{ '{runs}\mouse_late.look' = '0.02 0.004 4060 4000' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_LOOK_FILE = '{runs}\mouse_late.look' }
            ShotAt   = @(4030, 4032, 4034)
            Expect   = @('vblank=403[01] sent: turned on by -0\.040\d, tilt 0\.0080')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'vblank=40[7-9]\d sent: turned on by -?0\.0[1-9]')
            TimeoutMin = 10
        }
        @{
            # Pictures between the game's (smooth_camera), forced on, as the tests run
            # without the frame limiter: in a steady turn every picture, the game's or
            # one between, is 0.02 on from the one before; so too in a quick one, 0.045 (155
            # degrees a second), where the steps were uneven at first. Then the START menu is
            # opened with the mouse still turning: none there.
            # Control PSPRECOMP_MHFU_BETWEEN=0.
            Name     = 'smooth_camera'
            Stop     = 4420
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;4150:0x8'
            Files    = @{ '{runs}\smooth_camera.look' = "0.02 0.004 4060 4000`n0.045 0 4096 4070`n0.01 0 4400 4100" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_BETWEEN = '1'; PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_PRESENT_LOG = '1'; PSPRECOMP_LOOK_FILE = '{runs}\smooth_camera.look'; PSPRECOMP_SHOT_BETWEEN = '4026' }
            ShotAt   = @(4030, 4400)
            Expect   = @('vblank=4027 drawn on: turned on by -0\.0200, tilt 0\.0040; in all -0\.5600', 'vblank=402[89] between: turned on by -0\.0200, tilt 0\.0040; in all -0\.5800', 'vblank=402[89] us=\d+ kind=between', 'between 4026: drawn before', 'vblank=4085 drawn on: turned on by -0\.0450', 'vblank=408[67] between: turned on by -0\.0450', 'vblank=413\d between: turned on')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'vblank=4(2[5-9]|3\d)\d (us=\d+ kind=)?between')
            TimeoutMin = 10
        }
        @{
            # How far the camera stands on a hunt: camera_distance = 1.2, then V held and
            # the wheel out to the farthest (686 for the game's 490) and in to the nearest
            # (245); the wheel alone does nothing to it. Then out of the crouch the walk
            # leaves him in (the weapon out and away), nearer the game's own: 8 percent
            # further off while he sprints, back after. Controls PSPRECOMP_MHFU_CAMERA_DISTANCE=1
            # (starts at 490) and PSPRECOMP_MHFU_CAMERA_SPRINT=0.
            Name     = 'hunt_zoom'
            Stop     = 14420
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Files    = @{ '{runs}\hunt_zoom.ini' = "; MHFU keys, layout 3`ncamera_distance = 1.2"; '{runs}\hunt_zoom.look' = '0.0314159 0 13980 13880' }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '5:158'; PSPRECOMP_MHFU_CAMERA_LOG = '10'
                          PSPRECOMP_MHFU_KEYS = '{runs}\hunt_zoom.ini'; PSPRECOMP_LOOK_FILE = '{runs}\hunt_zoom.look'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '13600:V:80;13610:Wheel@-3:0;13620:Wheel@-3:0;13690:Wheel@5:0;13740:V:80;13750:Wheel@10:0;13810:Wheel@-6:0;13850:Q:8;14050:Q:8;14220:LShift+W:100' }
            ShotAt   = @(13600, 13680, 13800, 14310)
            Expect   = @('vblank=1360[01] drawn: camera 0,[^\n]*reach 588[\s\S]*vblank=1368[01] drawn: camera 0,[^\n]*reach 68\d[\s\S]*vblank=1373[01] drawn: camera 0,[^\n]*reach 68\d[\s\S]*vblank=1380[01] drawn: camera 0,[^\n]*reach 24\d'
                         'vblank=1421[01] stands: distance 0\.941, sprint 1\.000[\s\S]*vblank=1431[01] stands: distance 1\.01\d, sprint 1\.0[78]\d, [^\n]*his state 0 1F[\s\S]*vblank=1441[01] stands: distance 0\.94\d, sprint 1\.00')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # The hunt's wider view (camera_fov in keys.ini, here 65; the game's own is
            # 50): the game's own for as long as the bow is aimed, then wide again.
            # Control PSPRECOMP_MHFU_CAMERA_FOV=0: 50 throughout.
            Name     = 'wide_view'
            Stop     = 14400
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Files    = @{ '{runs}\wide_view.ini' = "; MHFU keys, layout 3`ncamera_fov = 65" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '6:116'; PSPRECOMP_MHFU_CAMERA_LOG = '10'
                          PSPRECOMP_MHFU_KEYS = '{runs}\wide_view.ini'; PSPRECOMP_MHFU_KEY_SCRIPT = '13600:Q:8;13800:Mouse2:200' }
            ShotAt   = @(13790, 13950, 14390)
            Expect   = @('vblank=1379[01] drawn: camera 0,[^\n]*fov 65\.0[\s\S]*vblank=1395[01] drawn:[^\n]*fov 50\.0[\s\S]*vblank=1420[01] drawn: camera 0,[^\n]*fov 65\.0')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # A bow aimed with the rocks right behind: the view is the game's
            # level one, not from over his shoulders down to the ground.
            Name     = 'aim_wall'
            Stop     = 14600
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '4000@10300,11150;10380,11000;10520,10880;10400,10550;10330,10250;10320,9850;10310,9560;10400,9420;10285,9290;10170,9127;10195,8900;10150,8600;10250,8560;u10400;9900,8450;9562,8376;u13000;15000,14900;15000,12500;u40000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '6:116'; PSPRECOMP_MHFU_CAMERA_LOG = '10'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '14000:Q:8;14150:Mouse2:300' }
            ShotAt   = @(14140, 14300, 14560)
            Expect   = @('vblank 141\d\d: the eye is \d\d from him and goes up 1[5-8]\d[\s\S]*aim: starts[\s\S]*aim: ends[\s\S]*vblank 145\d\d: the eye is \d\d from him and goes up 1[5-8]\d')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'vblank 14[23]\d\d: the eye is')
            TimeoutMin = 15
        }
        @{
            # A long aim: right click held for 10 s while the mouse turns the
            # archer by half a circle. The view stays at the press and then
            # follows him all the way. Control PSPRECOMP_MHFU_CAMERA_HOLD=0: it goes
            # behind his old heading at the press and comes back.
            Name     = 'aim_long'
            Stop     = 14500
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Files    = @{ '{runs}\aim_long.look' = "0.02 0 13760 13700`n0.005 0 14420 13850" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '6:116'; PSPRECOMP_MHFU_LOG_POS = '20'
                          PSPRECOMP_LOOK_FILE = '{runs}\aim_long.look'; PSPRECOMP_MHFU_CAMERA_LOG = '10'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '13600:Q:8;13800:Mouse2:640' }
            ShotAt   = @(13790, 13830, 14000, 14200, 14400)
            Expect   = @('vblank=1380[01] \S+ yaw target 418\d\d current 418[\s\S]*vblank=1382[01] \S+ yaw target 418\d\d current 418[\s\S]*vblank=1420[01] \S+ yaw target 58[2-6]\d\d[\s\S]*vblank=1428[01] \S+ yaw target 62[4-8]\d\d[\s\S]*aim: ends at heading 38[89]\d\d')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # The pad in Pokke: the right stick turns the camera and the left
            # one runs the hunter into the turned view. Control: without the
            # right stick he runs another way (z about 11870). Where he ends varies
            # by some 30 units with how often the stick is read (12117 to 12150 seen).
            Name     = 'pad_village'
            Stop     = 4640
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_LOG_POS = '40'; PSPRECOMP_MHFU_KEY_SCRIPT = '4200:PadRS@-0.6,0:60;4400:PadLS@0,-1:200' }
            ShotAt   = @(4320, 4630)
            Expect   = @('pos frame 432[01] area 139 \(11088, -4, 12121\) camera eye \(115\d\d, 376, 120\d\d\)', 'pos frame 452[01] area 139 \(10[78]\d\d, -?\d+, 121[0-6]\d\)')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Using an item: 5 Potions (test pouch, id 7) in the Elder quest;
            # in camp L+circle (8448) on the item bar, then square (32768)
            # drinks one (green aura; the count drops to 0 here).
            Name     = 'item'
            Stop     = 14000
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@item_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_POUCH = '7:5' }
            ShotAt   = @(13650, 13800)
            Expect   = @('\[walk\] vblank=\d+ tapped 0x8000', '\[mhfu\] pouch: item 7 1 -> 0')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Buying: the general store counter, 8 cross through the
            # first-visit talk, Buy, Herb, amount 1, "That will be 20z. OK?"
            # Yes. The money drops by 20 (save_trained has 257z).
            Name     = 'buy'
            Stop     = 8000
            FromSave = 'save_trained'
            Script   = '@buy_buttons.txt'
            Walk     = '4000@10300,11150;11120,9260'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LOG_ZENNY = '1' }
            ShotAt   = @(7100, 7900)
            Expect   = @('\[mhfu\] zenny: 257 -> 237')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # Forging: Iron Ore and other materials in the Item Box (test
            # box), 50,000z (test money). The Smithy stall, cross every 200
            # vblanks: first-visit talk, Weaponcraft, Great Swd/Long Swd,
            # Buster Sword (500z + 3 Iron Ore), Yes, "Equip this item now?"
            # Yes. The box loses 3 Iron Ore (id 202).
            Name     = 'craft'
            Stop     = 10400
            FromSave = 'save_trained'
            Script   = '@craft_buttons.txt'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_ZENNY = '50000'
                          PSPRECOMP_MHFU_BOX = '202:20,203:20,204:20,292:20,289:20,290:20,298:20' }
            ShotAt   = @(9300, 10300)
            Expect   = @('\[mhfu\] test box: item 202 x20', '\[mhfu\] box: item 202 20 -> 17')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # Armor: Smithy as in craft, then down to Armorcraft, Create
            # Armor, Helmet, down to Leather Helm (150z + Disk Stone, id 201),
            # Yes, "Equip this item now?" Yes.
            Name     = 'armorcraft'
            Stop     = 10600
            FromSave = 'save_trained'
            Script   = '@armorcraft_buttons.txt'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_BOX = '201:20,202:20,203:20,204:20,292:20,289:20,290:20,298:20' }
            ShotAt   = @(9800, 10500)
            Expect   = @('\[mhfu\] box: item 201 20 -> 19')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # Upgrade: forge a Buster Sword as in craft, back out twice,
            # Improve Weapon, right to the Bone Blade, Bone Blade+ (850z +
            # 3 Sm Monster Bone, id 281), Yes, equip Yes.
            Name     = 'improve'
            Stop     = 11800
            FromSave = 'save_trained'
            Script   = '@improve_buttons.txt'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_BOX = '281:20,201:20,202:20,203:20,204:20,292:20,289:20,290:20,298:20' }
            ShotAt   = @(11100, 11300)
            Expect   = @('\[mhfu\] box: item 281 20 -> 17')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # Combining: Herb (163) and Blue Mushroom (177) in the pouch (test
            # pouch); in camp Start, down to Combine, cross (Material A: Herb),
            # down + cross (Material B: Blue Mushroom), Combine: "Success:
            # Potion". The mushroom count drops.
            Name     = 'combine'
            Stop     = 14700
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@combine_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_POUCH = '163:5,177:5' }
            ShotAt   = @(14500)
            Expect   = @('\[mhfu\] pouch: item 177 5 -> 4')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 20
        }
        @{
            # Carting out: the Giadrome course with the hunter's HP held at 1
            # (any hit faints). Fainted and carted to camp three times (each
            # time the summon moves the Giadrome from area 1 to camp), then
            # Quest Failed; cross through the score pages and the save prompt
            # back to the Training School.
            # (Until 29000 before: as 'roam_faint' says, the hunter can stand behind a rock for long; that happened 2026-12-28.)
            Name     = 'cart'
            Stop     = 37000
            FromSave = 'save_trained'
            Script   = '@cart_buttons.txt'
            Walk     = '@giadrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_HUNTER_HP = '1'
                          PSPRECOMP_HUNT = '12500'; PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_HUNT_ATTACK = '0x1000' }
            ShotAt   = @(23000, 24000)
            Expect   = @('kind 77 moved from area 99 to 98', 'task: game_task -> arcade_task')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'killed 0x')
            TimeoutMin = 30
        }
        @{
            # The Living World's lighting, on: Pokke, then the Guild Hall, each with its own look, and
            # the 3D scene is lit from the first picture there. (That "neutral" changes nothing and
            # that the HUD stays is seen by comparing shots: LEARNINGS, "Cinematic lighting".)
            # It comes with the Living World and needs no switch of its own (since 2026-12-28).
            # Controls PSPRECOMP_MHFU_LIVING_WORLD=0 and PSPRECOMP_MHFU_LIGHTING=original: none of the lines.
            Name     = 'lighting'
            Stop     = 7000
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(5700, 6900)
            Expect   = @('\[lighting\] cinematic, strength 1\.00', 'stage 139, map 0: Pokke[\s\S]*stage 85, map 0: the Guild Hall', 'lit [1-9]\d*, shaded [1-9]\d*, between 0')
            Forbid   = @('picture look', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The light of the fires: in the Guild Hall, while the camera goes round, the renderer finds
            # the braziers, candles and hearth, and the map tells how the view moved (nearly all of it agrees).
            # Control PSPRECOMP_MHFU_FIRES=0: no light at all.
            Name     = 'fire_light'
            Stop     = 6198
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u9000'
            Files    = @{ '{runs}\fire_light.look' = '0.02 0 6190 6095' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_LOOK_FILE = '{runs}\fire_light.look'; PSPRECOMP_MHFU_LIGHTING = 'cinematic'; PSPRECOMP_GE_LIGHT_DIAG = '6140,6190' }
            ShotAt   = @(6140, 6195)
            Expect   = @('vblank 614[01]: \d+ pieces[^\n]*the camera''s has 3[56]\d\d\d of 3[56]\d\d\d\r?\n', '(?s)(vblank 614[01] lights: \([^\n]*reach \d+, 0\.[3-9][^\n]*\n.*?){8}', '(?s)(vblank 619[01] lights: \([^\n]*reach \d+, 0\.[1-9][^\n]*\n.*?){8}')
            Forbid   = @('vblank 6[0-9]+: [^\n]*: a cut', 'picture look', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The shadows of the sun: in Pokke, while the camera goes round twice, the place's pieces are
            # kept as they come into view, what moves is drawn each picture, and the sun stands where
            # the game's own first light on people comes from (the lighting table's 1, 1, -1; while the
            # camera turns, the game's light is a picture behind it, 3 degrees here).
            # Control PSPRECOMP_MHFU_SUN=0: no sun at all.
            Name     = 'sun_shadows'
            Stop     = 4640
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Files    = @{ '{runs}\sun_shadows.look' = '0.0261799 0 4630 4100' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_LOOK_FILE = '{runs}\sun_shadows.look'; PSPRECOMP_MHFU_LIGHTING = 'cinematic'; PSPRECOMP_GE_SUN_DIAG = '100' }
            ShotAt   = @(4160, 4280)
            Expect   = @('\[ge-sun\] vblank 39\d\d: \d+ pieces of the place, \d+ KB, [1-9]\d* moving, the far map drawn [1-9]\d* times, 0 textures missing, [1-9]\d* shaded; from \(0\.577 0\.577 -0\.577\); the first light on people: \(0\.577 0\.577 -0\.577\)', '(?s)(\[ge-sun\] vblank 4[1-6]\d\d: [6-9]\d+ pieces of the place, \d+ KB, [1-9]\d* moving, the far map drawn [1-9]\d* times, 0 textures missing, [1-9]\d* shaded; from \(0\.577 0\.577 -0\.577\); the first light on people: \(0\.5\d\d 0\.577 -0\.[56]\d\d\).*?){4}')
            Forbid   = @('dx12 sun', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The same on the farm, where the sun stands elsewhere (0, 1, -1) and most of what there is
            # (the gate, the shed, the carts, the flowers) has a matrix of its own: what stands still becomes
            # a piece, what sways or walks is drawn each picture, the ring of clouds casts nothing. The first
            # build took all of it for clouds: 26 pieces, 14 moving, and only the hunter had a shadow.
            Name     = 'sun_farm'
            Stop     = 7990
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_LIGHTING = 'cinematic'; PSPRECOMP_GE_SUN_DIAG = '100' }
            ShotAt   = @(7950)
            Expect   = @('\[ge-sun\] mesh [0-9A-F]+ tex [0-9A-F]+, 84 corners, 123\d\d across', '(?s)(\[ge-sun\] vblank 7[89]\d\d: (3[5-9]|[4-9]\d) pieces of the place, \d+ KB, [4-9]\d moving, the far map drawn [1-9]\d* times, 0 textures missing, [1-9]\d* shaded; from \(-?0\.000 0\.707 -0\.707\); the first light on people: \(-?0\.000 0\.707 -0\.707\).*?){2}')
            Forbid   = @('dx12 sun', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The Living World without its lighting: the player's lighting.ini says so.
            # Control: "cinematic" in the file.
            Name     = 'lighting_off'
            Stop     = 4600
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Files    = @{ '{runs}\mods_test_light\living_world\mod.ini' = "active = yes`n"; '{runs}\mods_test_light\living_world\lighting.ini' = "lighting = original`n" }
            Env      = @{ PSPRECOMP_MHFU_MODS_DIR = '{runs}\mods_test_light' }
            ShotAt   = @(4500)
            Expect   = @('\[mods\] active: living_world', '\[lighting\] original, strength 1\.00 \(lighting\.ini\)')
            Forbid   = @('\[lighting\] stage', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 5
        }
        @{
            # The Desert by night: the shadows fall away from the moon that hangs in the sky (0.647 0.187 0.739),
            # raised to 40 degrees, and not from where the game lights people (0 1 1), 45 degrees round.
            # Control PSPRECOMP_MHFU_SUN=0: none; the build before had none by night.
            Name     = 'moon_shadows'
            Stop     = 14100
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7140:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10307'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_WINDOW = '1'
                          PSPRECOMP_HUNT = '10700'; PSPRECOMP_HUNT_KIND = '250'; PSPRECOMP_HUNT_KILLS = '999'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_HUNT_ROAM_WAIT = '500'; PSPRECOMP_HUNT_SHEATHE = '0x8000'
                          PSPRECOMP_GE_SUN_DIAG = '100' }
            ShotAt   = @(12600, 14000)
            Expect   = @('stage 47: its light from \(-?0\.000 0\.707 0\.707\), in the sky \(0\.647 0\.187 0\.739\)', '(?s)stage 47, map 17: night.*?far map drawn (\d+) times, \d+ textures missing, (\d+) shaded.*?far map drawn (?!\1 )\d+ times, 0 textures missing, (?!\2 )\d+ shaded; from \(0\.504 0\.643 0\.576\); the first light on people: \(-?0\.000 0\.707 0\.707\)')
            Forbid   = @('dx12 sun', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The gorge in the Desert: the shaft of light from above is laid on top of the picture (GE factors
            # FIX and FIX, up to 0.7 of it). Until 2026-12-30 it was drawn solid, a black spike.
            # Control PSPRECOMP_GE_BLEND=0: solid again, no line.
            Name     = 'light_shaft'
            Stop     = 15100
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7140:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10103'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_WINDOW = '1'
                          PSPRECOMP_HUNT = '10700'; PSPRECOMP_HUNT_KIND = '250'; PSPRECOMP_HUNT_KILLS = '999'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_HUNT_ROAM_WAIT = '500'; PSPRECOMP_HUNT_SHEATHE = '0x8000' }
            ShotAt   = @(15000)
            Expect   = @('\[ge-blend\] equation 0, factors 10 and 10, fixed [0-9a-f]{6} and ffffff\s')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The village drawn from sharper copies of its textures (SharperTextures in the settings file):
            # by vblank 4600 most of them are made (60 of 90; the rest are menus and small ones), 43 MB of video memory.
            # Control PSPRECOMP_DX12_SHARP_TEXTURES=0: no such line, sharp=0.
            Name     = 'sharp_textures'
            Stop     = 4640
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_DX12_SHARP_TEXTURES = '1'; PSPRECOMP_DX12_FRAME_TRACE = '4600' }
            ShotAt   = @(4600)
            Expect   = @('\[sharp\] ready in \d+ ms', '\[frame-trace\] vblank=\d+ .* sharp=[4-9]\d sharp_bytes=[1-9]\d{7} ')
            Forbid   = @('\[sharp\] (not used|no more|.*too slow)', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The Swamp's camp by day: a fade from light to dark over the whole picture, in the framebuffer's 32
            # shades a step every 32 lines, right across the sky (FullColor in the settings file). The shot shows it.
            # Control PSPRECOMP_DX12_FULL_COLOR=0: no such line, and the steps are back.
            Name     = 'full_color'
            Stop     = 11040
            FromSave = 'save_trained'
            Script   = '@roamswamp_buttons.txt'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_WINDOW = '1' }
            ShotAt   = @(10980)
            Expect   = @('\[ge-color\] 8 bits a colour kept; the game''s framebuffer has format [012]\s', 'stage151')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The Swamp's mist by night, two sheets that go with the eye, made for the game's view of 50
            # degrees: with ours of 58 they ended before the right and the lower edge of the picture.
            # Control PSPRECOMP_MHFU_SHEETS=0: as the game has them, no line; the build before the same.
            Name     = 'mist_sheets'
            Stop     = 14100
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7140:0x0040;7180:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10213'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_WINDOW = '1'
                          PSPRECOMP_HUNT = '10700'; PSPRECOMP_HUNT_KIND = '250'; PSPRECOMP_HUNT_KILLS = '999'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_HUNT_ROAM_WAIT = '500'; PSPRECOMP_HUNT_SHEATHE = '0x8000'
                          PSPRECOMP_MHFU_CAMERA_LOG = '1000' }
            ShotAt   = @(14000)
            Expect   = @('\[camera\] a sheet before the eye, 1\.19 as wide and 1\.19 as high')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The same on a hunt, in the Desert by day: the sun stands elsewhere in each area, where the
            # game's own light on people says (the camp, the sands), and in the two caves after them there is none.
            # Control PSPRECOMP_MHFU_SUN=0: no sun at all; the build before had one in the village only.
            Name     = 'sun_hunt'
            Stop     = 30500
            FromSave = 'save_cleared6'
            Script   = '@gendrome_buttons.txt'
            Walk     = '@gendrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_WINDOW = '1'
                          PSPRECOMP_MHFU_LIGHTING = 'cinematic'; PSPRECOMP_GE_SUN_DIAG = '100'; PSPRECOMP_NAV_AREA_GRACE = '300'
                          PSPRECOMP_HUNT = '21720'; PSPRECOMP_HUNT_KIND = '999'; PSPRECOMP_HUNT_KILLS = '99'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1'; PSPRECOMP_HUNT_ROAM_WAIT = '500' }
            ShotAt   = @(20000, 25200, 29000)
            Expect   = @('(?s)stage 140, map 3: the Desert.*?far map drawn (\d+) times, \d+ textures missing, (\d+) shaded(?:(?!stage 141).)*?far map drawn (?!\1 )\d+ times, 0 textures missing, (?!\2 )\d+ shaded; from \(-0\.667 0\.667 0\.333\); the first light on people: \(-0\.667 0\.667 0\.333\).*?stage 141, map 3', '(?s)stage 141, map 3: the Desert.*?far map drawn (\d+) times, \d+ textures missing, (\d+) shaded(?:(?!stage 147).)*?far map drawn (?!\1 )\d+ times, 0 textures missing, (?!\2 )\d+ shaded; from \(0\.577 0\.577 -0\.577\); the first light on people: \(0\.577 0\.577 -0\.577\).*?stage 147, map 3', 'stage 147, map 3: a cave(?![\s\S]*\[ge-sun\] vblank)[\s\S]*stage 144, map 3: a cave')
            Forbid   = @('dx12 sun', 'picture shade', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The Guild Hall: save_cleared1 (made by finishing the Elder quest
            # delivery, End, Sell Yes, through the score pages, save Yes) lists
            # the Offline and Online Gathering Halls in the house door's Select
            # Destination. Offline loads stage085 and the Guild Manager talks.
            Name     = 'hall'
            Stop     = 7000
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04' }
            ShotAt   = @(5700, 6900)
            Expect   = @('stage: stage066 -> stage085')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        },
        @{
            # Lively Pokke (PSPRECOMP_MHFU_VILLAGE=1, mods/living_world/mhfu_village.cpp) with
            # seed 1 (the plan is random; a seed repeats it). The scene director
            # runs: hunters come in by the gate, chat, take quests from the
            # Elder. The opening pair (records 16, 17) is sent to chat at the
            # store front from 9000 (PSPRECOMP_MHFU_VILLAGE_OPENING); at 9800 the
            # hunter talks to whoever is there (seed 1: record 19), who stands
            # until the talk closes (a walker walks off mid-talk without the
            # hold, vtalkE).
            Name     = 'village'
            Stop     = 11500
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10380,11000;10520,10880;10400,10550;10330,10250;10320,9850;10380,9670'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_OPENING = 'chat@7/9000'; PSPRECOMP_MHFU_VILLAGE_CROWD = 'old' }
            ShotAt   = @(6000, 10250)
            Expect   = @('\[village\] seed 1', 'plan: 5 hunters \(2 in the plaza, 0 in 0 parties\), 2 more people', 'scene 1: record \d+ comes in', 'scene 1 record \d+ back in the village', 'scene 1: record 16 and record 17 chat', 'scene 1 record \d+ stops to talk', 'villager draw hooked \(0x09AB84B0\)', 'armour: 67/138/147 male sets', 'armour: body [0-9A-F]+, female, models 198,32,25,25,205')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 20
        },
        @{
            # The crowd (LEARNINGS 2026-12-22 "More than 20 people"): more than
            # the game's own list of 20 holds, parties who come back from a
            # quest, tell the Elder, shop and visit the smithy; into the house
            # and out again (everyone freed, the same number back). The
            # control is PSPRECOMP_MHFU_VILLAGE_CROWD=20: never more than 20.
            Name     = 'village_crowd'
            Stop     = 9500
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;b32768;u7600;10000,10500;10250,10150;10250,10000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '5'; PSPRECOMP_MHFU_VILLAGE_LOG = '300' }
            ShotAt   = @(5000, 9400)
            Expect   = @('plan: \d+ hunters \(2 in the plaza, \d in 2 parties\), [789] more people', 'vblank=450[01] n=3\d \(1\d on our list\)', 'people: 20 on the game''s list, 1\d on ours, all freed', 'vblank=900[01] n=3\d \(1\d on our list\)', 'tells the Elder of a quest')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The lower lane (mods/living_world/mhfu_lane.cpp, LEARNINGS 2026-12-22 "The
            # lower lane"): off the ledge beside the Farm Lift, over the
            # bridge, down the lane to its end and all the way back, the camera
            # following. Without the lane the same walk is stuck at the
            # ledge's end (12622, 11057) (run lane1c).
            Name     = 'village_lane'
            Stop     = 9700
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14950,11640;15500,11930;16200,11930;16900,11660;17600,11460;18200,11480;16900,11660;15500,11930;14420,11285;13450,11055;12600,11055;12080,11060;11700,11150'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(5500, 6600, 7300, 9600)
            Expect   = @('the lower lane: 24 houses', 'village walls at 0x[0-9A-F]+: \d+ triangles added, 2 left out', 'village camera zone at 0x[0-9A-F]+: x 4820..13796 [^\n]* -> x 4820..2[45]\d{3}', '\[walk\] vblank=\d+ reached 13 \(18200,11480\)', 'pos frame 726[01] area 139 \(181\d\d, -1\d\d, 114\d\d\) camera eye \(18[34]\d\d', '\[walk\] vblank=\d+ reached 20 \(11700,11150\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'stuck at', 'camera eye \(11088, 138, 12611\)')
            TimeoutMin = 15
        },
        @{
            # The lane's upper street (LEARNINGS 2026-12-22 "The upper
            # street"): up the first stair, along the street to the great bow,
            # back and down the second, to the gate. Then what must hold: the
            # terrace's edge from above, and the palisade. No villagers: one
            # standing on the lane stopped this walk (run village_upper_up).
            Name     = 'village_upper'
            Stop     = 11400
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15440,11560;15574,10798;15901,10827;16183,10769;16563,10636;17040,10433;17665,10311;18272,10334;17040,10433;16563,10636;16570,11091;16577,11541;17828,11450;18677,11583;18814,11611;18677,11583;17828,11450;16577,11541;16570,11091;16563,10636;16183,10769;15912,10827;15884,11180;15912,10827;15872,10530;15940,9400'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(6500, 7300, 9400)
            Expect   = @('the lower lane: 24 houses', '\[walk\] vblank=\d+ reached 17 \(18272,10334\)', '\[walk\] vblank=\d+ reached 24 \(18814,11611\)', '\[walk\] vblank=\d+ stuck at 158\d\d[^ ]* before 32 \(15884,11180\)', '\[walk\] vblank=\d+ stuck at [^ ]* before 35 \(15940,9400\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'reached (32|35) ', 'stuck at [^ ]* before ([1-9]|1\d|2\d|3[01]) ')
            TimeoutMin = 15
        },
        @{
            # The basins beside the stairs (LEARNINGS 2026-12-22 "Basins down
            # the stairs, and a stream"): past the egg stall and over the
            # planks, against the lowest basin, which holds, then up the stair
            # beside it to the stall on the upper street. Felynes bathe in
            # the basins (people did until the great steps; see village_bath).
            Name     = 'village_springs'
            Stop     = 7600
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14839,11512;15090,11675;15160,11501;15227,11199;15160,11501;15427,11635;15574,10798;15901,10827;15907,10752'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_LOG_POS = '30'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LOG = '30' }
            ShotAt   = @(6150, 6800, 7500)
            Expect   = @('the lower lane: 24 houses', '\[map\] hot spring: 5 groups added', '\[walk\] vblank=\d+ stuck at [^ ]* before 11 \(15227,11199\)', '\[walk\] vblank=\d+ reached 14 \(15574,10798\)', '\[walk\] vblank=\d+ reached 16 \(15907,10752\)', '= scene 1 record 12 \(type 0C[^\n]* at 15200,-165,11173', '= scene 1 record 12 \(type 0C[^\n]* at 16383,6,11057')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'reached 11 ', 'stuck at [^ ]* before ([1-9]|10|1[2-6]) ')
            TimeoutMin = 15
        },
        @{
            # The lane's hot springs (LEARNINGS 2026-12-22 "Room at the springs"):
            # the rail over them holds; under the arch, into the top pool, whose
            # far wall holds, all the way round it on its terrace, down the
            # three flights, round behind the stalls into the wide old pool,
            # whose far edge holds, and out. Bathers, visitors and pairs come
            # and go, keepers sit and get up, nobody stands in the ground or
            # in the air. The shot at 9700 is clear of the cloud wall.
            Name     = 'village_bath'
            Stop     = 11400
            FromSave = 'save_trained'
            # Not the file: its presses from 9800 on open a talk with whoever is by.
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16862,11677;17333,11513;17429,11943;17333,11513;16862,11677;16200,11960;16085,12100;16230,12565;16305,12695;16112,12889;15865,13052;15415,13312;15865,13052;16112,12889;15980,12732;15244,13157;15464,13538;16200,13113;16112,12889;16305,12695;16585,13180;16865,13664;17125,14034;17444,13827;17651,13546;17354,13071;17421,12524;17540,12574;17647,12643;17682,12830;17735,13115;17647,12643'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_LOG_POS = '30'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LOG = '30' }
            ShotAt   = @(7500, 8400, 9200, 9700, 10900)
            Expect   = @('the lower lane: 24 houses', '\[map\] hot spring: 5 groups added', '\[map\] the cloud wall: 60 points', '\[walk\] vblank=\d+ stuck at [^ ]* before 14 \(17429,11943\)', '\[walk\] vblank=\d+ reached 22 \(15865,13052\)', '\[walk\] vblank=\d+ stuck at [^ ]* before 23 \(15415,13312\)', '\[walk\] vblank=\d+ reached 28 \(15464,13538\)', '\[walk\] vblank=\d+ reached 34 \(17125,14034\)', '\[walk\] vblank=\d+ reached 41 \(17682,12830\)', '\[walk\] vblank=\d+ stuck at [^ ]* before 42 \(17735,13115\)', '\[walk\] vblank=\d+ reached 43 \(17647,12643\)', 'keeper \d+ gets up for a customer', 'keeper \d+ sits down', 'stop to talk by the springs', 'in plain clothes, bather: hair [0-9A-F]{6}, style \d+')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'reached (14|23|42) ', 'stuck at [^ ]* before ([1-9]|1[0-35-9]|2[0-24-9]|3[0-9]|4[013]) ')
            TimeoutMin = 15
        },
        @{
            # The hollow under the lane: down its stair, between the homes, down
            # the second stair to the well and the seat at its edge, and up again,
            # while its people go about. Control: the build before it (a53c148)
            # is stuck at the lane's rail on the same walk.
            Name     = 'village_hollow'
            Stop     = 14500
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;13970,11130;13970,11420;13970,12080;13840,12700;13775,13160;13770,13720;13780,14350;13660,14560;13800,15120;13660,14560;13780,14350;13770,13720;13775,13160;13840,12700;13970,12080;13970,11420;13970,11130;14420,11285'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LOG = '30'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(6050, 6900, 12000)
            Expect   = @('the hollow: 3 who live there, 2 hunters at the bunkhouse, 3 Felynes', '\[walk\] vblank=\d+ reached 15 \(13800,15120\)', '\[walk\] vblank=\d+ reached 24 \(14420,11285\)', 'come out of the bunkhouse', 'comes out of the guesthouse', 'comes out of a home in the hollow', 'stop to talk in the hollow', 'sits at the hollow''s edge', 'at the hollow''s woodpile|at the well')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', '\[walk\] [^\n]*stuck', 'record (72|73|74|75|76) stuck')
            TimeoutMin = 15
        },
        @{
            # The lane's top street: up the third stair, to its east end and back
            # west past the bench, whose rail holds, down the slope at its west
            # end and round behind the first home, while its people go about.
            # Control: the build before it (6d47056) stops at the palisade.
            Name     = 'village_top'
            Stop     = 14000
            FromSave = 'save_trained'
            # Not the file: its presses from 9800 on open a talk with whoever is by.
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15440,11560;15574,10798;15901,10827;16183,10769;16563,10636;17040,10433;17298,10126;17317,9271;17990,9234;18514,9259;19000,9285;17990,9234;17317,9271;16792,9356;16407,9508;15995,9690;15689,9640;15822,10049;15689,9640;15427,9388;14963,9037;14756,9069;14776,9270;14983,9410;15078,9776;14954,10307;15160,10440;15359,10590;15574,10740'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LOG = '30'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(8000, 9500, 11500)
            Expect   = @('the lower lane: 24 houses', 'the top street: 2 who live there, 1 Felyne', '\[walk\] vblank=\d+ reached 20 \(19000,9285\)', '\[walk\] vblank=\d+ stuck at [^ ]* before 27 \(15822,10049\)', '\[walk\] vblank=\d+ reached 38 \(15574,10740\)', 'comes out of a home on the top street', 'sits at the top street''s edge', 'looks at the snowman')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'reached 27 ', 'stuck at [^ ]* before ([1-9]|1\d|2[0-68-9]|3\d) ', 'record (77|78|79|80|81|82) stuck')
            TimeoutMin = 15
        },
        @{
            # The two who live in the cottage by the great bow, while they are at
            # home (lodgers): out of the door, one sees to the gear while the other
            # looks on, they talk, and in again; the hunter stands before it.
            # Control: the build before (11c8d16), where nobody has it.
            Name     = 'village_cottages'
            Stop     = 11700
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15440,11560;15574,10798;15901,10827;16183,10769;16563,10636;17040,10433;17326,10362;17664,10310;18035,10303;18420,10330'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '495'; PSPRECOMP_MHFU_GUILD_TEST = '0:4200'; PSPRECOMP_MHFU_GUILD_MORE = '0'; PSPRECOMP_MHFU_VILLAGE_LOG = '60' }
            ShotAt   = @(9800, 11000)
            Expect   = @('party 3: home, at its cottage, 2 of 2 fit', 'record 23 comes out of the cottage by the great bow \(2\)', 'record 2[34] sees to the gear before the cottage', 'record 23 and 1 more talk before the cottage by the great bow', 'record 23 goes indoors', 'record 24 goes indoors', '\[walk\] vblank=\d+ reached 19 \(18420,10330\)')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'record (23|24) stuck', 'record (23|24): no one left')
            TimeoutMin = 15
        },
        @{
            # Home from a hunt to the cottage on the top street: in by the gate, the
            # Elder hears of it, then all the way up the lane, a word before the
            # door, and in. Control: the build before; there they stay in the plaza.
            Name     = 'village_cottage_home'
            Stop     = 16800
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '823'; PSPRECOMP_MHFU_GUILD_MORE = '0'; PSPRECOMP_MHFU_GUILD_TEST = '0:1200'; PSPRECOMP_MHFU_VILLAGE_LOG = '60' }
            ShotAt   = @(7000)
            Expect   = @('party 1: back, won, 2 of 2 fit', 'record (19|20) tells the Elder of a quest done \(2 in the party\)', 'record (19|20) and 1 more talk before the cottage on the top street', 'record 19 goes indoors', 'record 20 goes indoors')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'record (19|20) stuck', 'record (19|20): no one left')
            TimeoutMin = 15
        },
        @{
            # One of the pair by the great bow is in bed for 170 s: the other comes
            # out to the gear and rests indoors for half a minute or more in between;
            # then both come out and go on their quest. Control: the build before the
            # review's fixes had it out again after 3 s, five times and more.
            Name     = 'village_cottage_alone'
            Stop     = 15600
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '8133'; PSPRECOMP_MHFU_GUILD_TEST = '0:6100'; PSPRECOMP_MHFU_GUILD_MORE = '0'; PSPRECOMP_MHFU_VILLAGE_LOG = '60' }
            ShotAt   = @(7000)
            Expect   = @('party 3: home, at its cottage, 1 of 2 fit', 'record 23 sees to the gear before the cottage', 'record 23 goes indoors', 'record 23 comes out of the cottage by the great bow \(2\)', 'record 23 (takes a quest from the Elder|goes into the Guild Hall) \(2 in the party\)')
            Forbid   = @('/(sunk|above)\d+', '(comes out of the cottage by the great bow \(1\)[\s\S]*?){5}', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'record (23|24) stuck')
            TimeoutMin = 15
        },
        @{
            # The lane's people (mods/living_world/mhfu_village.cpp, lane_people): the one in
            # the family home goes to the yard and back in, the cottage's two
            # hunters meet in the yard, cross the bridge, take a quest from the
            # Elder and leave by the gate. The hunter stands on the lane.
            Name     = 'village_lane_people'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LOG = '30' }
            ShotAt   = @(8000, 14400)
            # Control for the shadows: PSPRECOMP_MHFU_VILLAGE_SHADOWS=0.
            Expect   = @('\[village\] shadows: [1-9]\d* put under their owners', 'two of the hunters and one more live on the lower lane', 'record 18 comes out of the family home', 'record 19 and 1 more leave the cottage', 'record 18 at the woodpile', 'record 18 at the ore bins', 'record 18 goes indoors', 'comes out of a home on the upper street', 'looks out from the upper street|at the great bow|at the lane''s gate', 'record 19 takes a quest from the Elder \(2 in the party\)', 'record 19 out on a quest', 'record 20 out on a quest')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'record (18|19|20) stuck')
            TimeoutMin = 20
        },
        @{
            # New ground round Pokke (host/mhfu_ground.cpp, LEARNINGS 2026-12-19
            # "New ground round Pokke"): out past the old east edge, where the
            # same walk without the ground is stuck at 12089,11795 (runs ea0,
            # gr2 before the edge opened), to 16500,16000, with the camera
            # following (the grown camera zone; before it, the view froze on the
            # plaza past x 14000). Copies a house onto the new ground too (off the
            # route: a copy is solid), so both edits load together.
            Name     = 'village_ground'
            Stop     = 8600
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10600,11300;11500,11500;12400,11700;13500,11700;16500,12500;16500,16000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_GROUND = '1'; PSPRECOMP_MHFU_VILLAGE_BUILD = '7@4500,2000'; PSPRECOMP_MHFU_LOG_POS = '120' }
            ShotAt   = @(7200, 8500)
            Expect   = @('village camera zone at 0x[0-9A-F]+: x 4820..13796', 'new ground: \d+ quads drawn', 'village floor at 0x[0-9A-F]+: \d+ triangles added', '\[walk\] vblank=\d+ reached 6 \(16500,16000\)', 'pos frame \d+ area 139 \(16\d{3}, -?\d+, 1[3-5]\d{3}\) camera eye \(16\d{3}')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory')
            TimeoutMin = 15
        },
        @{
            # Ground past the old collision grid (host/mhfu_stage_edit.cpp,
            # LEARNINGS 2026-12-20 "Ground past the old grid"): ground out to
            # 30000, the grid grown to 61 x 61 cells, a walk west to x 31500.
            # The hunter follows the ground and stops at the wall at the foot
            # of the edge hills (27700), the camera following him all the way
            # (big2w). Controls: big2c (PSPRECOMP_MHFU_GRID_GROW=0) goes
            # through the hills at one height (y 135) and off the edge to
            # 31477; big2 (before the foot walls and the camera zone's height)
            # climbed to the edge wall (29952, y 3079) and the view cut to the
            # fixed plaza shot (eye 11088, 138, 12611) at y 1569.
            # The stop's z is any on the line (12400-12599): the camera's aim
            # (2026-12-20) moves the view, and W follows it, so the walk ends
            # 8 units below the line (z 12492; 12504 with
            # PSPRECOMP_MHFU_CAMERA_AIM=0, run village_far_ctl), at the same wall.
            Name     = 'village_far'
            Stop     = 12000
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10600,11300;11500,11500;12400,11700;13500,11700;16500,12500;31500,12500'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_GROUND = '1500,6000,30000,30000'; PSPRECOMP_MHFU_LOG_POS = '240' }
            ShotAt   = @(9000, 11900)
            Expect   = @('new ground: \d+ quads drawn \(\d+ of them big\)', 'village walls at 0x[0-9A-F]+: .* 61 x 61 cells', 'village floor at 0x[0-9A-F]+: \d+ triangles added, \d+ left out, 61 x 61 cells', 'pos frame \d+ area 139 \(27[5-6]\d\d, -?\d+, 12[45]\d\d\) camera eye \(27[89]\d\d')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'reached 6 \(31500', 'camera eye \(11088, 138, 12611\)')
            TimeoutMin = 20
        },
        @{
            # The village camera orbits like a hunt's (mods/modern_controls/mhfu_camera.cpp,
            # LEARNINGS 2026-12-20 "The village camera turns like a hunt's"):
            # a mouse turn of 1 radian to the left (look file, vblank
            # 4200..4300) turns the game's own follow camera round the hunter
            # (its eye from hunter + (267, 380, 378) to (462, 380, -25)): the
            # view turns left as the old picture turn's does, and W runs him
            # into the turned view (toward -x). Control orb11c
            # (PSPRECOMP_MHFU_VILLAGE_ORBIT=0, the old picture turn): the same
            # picture at 4320, but the game's eye never moves (11355, 376,
            # 12499).
            Name     = 'village_orbit'
            Stop     = 4640
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Files    = @{ '{runs}\village_orbit.look' = '0.01 0 4300 4200' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_LOG_POS = '40'; PSPRECOMP_MHFU_KEY_SCRIPT = '4400:w:200'; PSPRECOMP_LOOK_FILE = '{runs}\village_orbit.look' }
            ShotAt   = @(4320, 4630)
            Expect   = @('\[camera\] vblank \d+: field, village orbit', 
                           # The houses' backs (mhfu_house_backs.cpp): only the sky's piece in the
                           # game's own view, the backs once the view is turned (control
                           # PSPRECOMP_MHFU_MAP_LOOK=0: no [map] line).
                           '\[map\] village: 50 groups added', '\[map\] village: 1 of 50 pieces drawn', '\[map\] village: [12]\d of 50 pieces drawn',
                           'pos frame 4320 area 139 \(11088, -4, 12121\) camera eye \(115\d\d, 376, 120\d\d\)', 'pos frame 4640 area 139 \(10[78]\d\d, -?\d+, 120\d\d\) camera eye \(112\d\d')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'pos frame 4320 [^\n]* camera eye \(11355, 376, 12499\)')
            TimeoutMin = 10
        },
        @{
            # Room for the drawing commands (host/mhfu_draw_room.cpp): from the hot
            # spring's side of the plaza, turning, the village's people and the lane
            # behind them take more than the game's buffer of 256 KB. Control:
            # PSPRECOMP_MHFU_DRAW_ROOM=0, a crash near vblank 5215 (runs h2, yG).
            Name     = 'village_draw_room'
            Stop     = 5420
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10300,10000;9200,8900'
            Files    = @{ '{runs}\village_draw_room.look' = '0.0157 0 5400 5000' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LOG_POS = '40'; PSPRECOMP_LOOK_FILE = '{runs}\village_draw_room.look'
                          PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1' }
            ShotAt   = @(5200, 5400)
            Expect   = @('\[draw\] a picture''s commands: (2[5-9]\d|[3-9]\d\d) KB for models, \d+ KB of the game''s 256', 'pos frame 540[01] area 139')
            Forbid   = @('guest error', 'no room for more models', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 10
        },
        @{
            # The orbit eye stays out of the houses: at the hunter's door,
            # turned 4 radians (look file from vblank 4600), the eye would be
            # inside the house at its full distance (control orb13x,
            # PSPRECOMP_MHFU_ORBIT_CLEAR=0: eye (9907, 194, 11484) at 5000,
            # the picture all beams and roof); the drawn house between brings
            # it in to about (10217, 63, 11517) (run orb12).
            Name     = 'village_orbit_door'
            Stop     = 5020
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10350,11520'
            Files    = @{ '{runs}\village_orbit_door.look' = '0.01 0 5230 4600' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_LOG_POS = '40'; PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_LOOK_FILE = '{runs}\village_orbit_door.look' }
            ShotAt   = @(4990)
            Expect   = @('\[camera\] stage model 0x[0-9A-F]+: \d+ triangles', 'pos frame 500[01] area 139 \(10367, -186, 11533\) camera eye \(10[12]\d\d, \d\d, 11[45]\d\d\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'pos frame 5000 [^\n]* camera eye \(99\d\d, 194')
            TimeoutMin = 10
        },
        @{
            # The orbit in the hunter's house and the Guild Hall (the hall
            # route, a 1.9 radian turn in the hall from vblank 6095, before
            # the Guild Manager's talk opens). The house uses the village
            # pack's second follow camera: its eye at rest must be the game's
            # own, hunter + (223, 170, 228) = (2523, 170, 1428), not the
            # village's heading left in it (run hallcam2, before the fix:
            # (2484, 170, 1461)). In the hall the eye goes round the hunter
            # from (4421, 300, 6159) (control hallCc,
            # PSPRECOMP_MHFU_VILLAGE_ORBIT=0: it stays there), and the hall's
            # own model is read for the pull-in (the village's loaded at the
            # same address).
            Name     = 'hall_orbit'
            Stop     = 6198
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u9000'
            Files    = @{ '{runs}\hall_orbit.look' = '0.02 0 6190 6095' }
            # (All pieces, in sight or not: it is their fronts that are counted here.)
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_LOG_POS = '10'; PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_LOOK_FILE = '{runs}\hall_orbit.look'; PSPRECOMP_MHFU_MAP_CULL = '0' }
            ShotAt   = @(5000, 6195)
            Expect   = @('stage: stage066 -> stage085', 'pos frame 500[01] area 66 \(2300, -0, 1200\) camera eye \(2523, 170, 1428\)',
                         '\[camera\] stage model 0x[0-9A-F]+: 118\d\d triangles',
                         'pos frame 619[01] area 85 \(4322, 5, 5698\) camera eye \(47\d\d, 300, 54\d\d\)',
                         # The walls the maps lack (mhfu_map_look.cpp): the hall's only with the eye inside.
                         '\[map\] house: \d\d of 1\d\d pieces drawn, eye \(2523, 170, 1428\)', '\[map\] hall: 0 of 8 pieces drawn, eye \(4421, \d+, 6159\)', '\[map\] hall: 8 of 8 pieces drawn')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'camera eye \(2484, 170, 1461\)')
            TimeoutMin = 15
        },
        @{
            # The camera at the edge hills (host/mhfu_stage_edit.cpp,
            # host/mhfu_ground.cpp, LEARNINGS 2026-12-20 "The camera at the
            # edge hills"): the default ground, a walk south into the rim
            # hills. The hunter stops at the wall at the hills' foot (z 17200)
            # with the camera following (rimwall). Controls: rimdef (before
            # both fixes) climbed to y 2822 and the view cut to the fixed
            # plaza shot past y 1351, the camera zone's top; rimfix (zone
            # height only) climbed to the crest, the camera inside the hill
            # and the void past the area in view.
            Name     = 'village_rim'
            Stop     = 10200
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10600,11300;11500,11500;12400,11700;13500,11700;16500,12500;16500,16000;16500,19400'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_GROUND = '1'; PSPRECOMP_MHFU_LOG_POS = '240' }
            ShotAt   = @(10100)
            Expect   = @('village camera zone at 0x[0-9A-F]+: .* y -1729..1351 -> .* y -\d+..\d+', '\[walk\] vblank=\d+ reached 6 \(16500,16000\)', 'pos frame \d+ area 139 \(16\d{3}, -?\d+, 170\d\d\) camera eye \(16\d{3}, \d+, 174\d\d')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'reached 7 \(16500,19400', 'camera eye \(11088, 138, 12611\)')
            TimeoutMin = 15
        },
        @{
            # The in-game village editor (host/mhfu_stage_edit.cpp, LEARNINGS
            # 2026-12-19 "The in-game village editor"): F6 opens it on a
            # layout of new ground only, N adds a house in front of the hunter,
            # D moves it along the view's right, E turns it, Enter saves the
            # layout file, F6 closes. The saved line is checked through the log
            # (the editor's own rebuild and save messages). Run edit1.
            Name     = 'village_edit'
            Stop     = 4500
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Files    = @{ '{runs}\village_edit_layout.txt' = "# regression: village_edit`nground" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE_LAYOUT = '{runs}\village_edit_layout.txt'; PSPRECOMP_MHFU_KEY_SCRIPT = '4100:f6:3;4140:n:3;4220:d:60;4320:e:30;4400:enter:3;4440:f6:3' }
            ShotAt   = @(4090, 4300, 4480)
            Expect   = @('\[edit\] editing the village', '\[edit\] new piece: a copy of mesh 7', 'applied: 1 copies, 0 hidden, new ground \(kept\)', '\[edit\] saved to .*village_edit_layout\.txt: 1 copies, 0 hidden', '\[edit\] editor closed')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'could not save')
            TimeoutMin = 10
        },
        @{
            # The village editor's pointer (Ctrl): a press on the second piece
            # picks it, a press on the ground at (0.30, 0.50) brings it there,
            # Enter saves. Depends on the camera and the projection read from
            # the village draw (ge_gpu_backend_watch_model); without Ctrl the
            # presses do nothing.
            Name     = 'village_pointer'
            Stop     = 4800
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Files    = @{ '{runs}\village_pointer_layout.txt' = "# regression: village_pointer`nground`ncopy 7 4500 2000`ncopy 7 1489 -420 g 45" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE_LAYOUT = '{runs}\village_pointer_layout.txt'; PSPRECOMP_MHFU_KEY_SCRIPT = '4100:f6:3;4130:lctrl:3;4200:Down@0.88,0.30:0;4204:Up@0.88,0.30:0;4300:Down@0.30,0.50:0;4303:Up@0.30,0.50:0;4700:enter:3;4740:f6:3' }
            ShotAt   = @(4190, 4500)
            Expect   = @('\[edit\] pointer: click a piece', '\[edit\] piece 2 \(mesh 7\)', '\[edit\] piece 2 to 10700, 12091', '\[edit\] saved to .*village_pointer_layout\.txt: 2 copies, 0 hidden', '\[edit\] editor closed')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'could not save', 'nothing under the pointer')
            TimeoutMin = 10
        },
        @{
            # The village editor's undo and the ground's edges: N adds a
            # piece, D moves it, Z Z undo both, Y brings the piece back; B
            # selects the ground (the north edge, nearest the hunter), W
            # pushes it out from 6000 to 4774, the ground is rebuilt once
            # the edge rests, Enter saves.
            Name     = 'village_undo'
            Stop     = 4800
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Files    = @{ '{runs}\village_undo_layout.txt' = "# regression: village_undo`nground`ncopy 7 4500 2000" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE_LAYOUT = '{runs}\village_undo_layout.txt'; PSPRECOMP_MHFU_KEY_SCRIPT = '4100:f6:3;4140:n:3;4200:d:60;4300:z:3;4340:z:3;4380:y:3;4420:b:3;4460:w:100;4700:enter:3;4740:f6:3' }
            ShotAt   = @(4410, 4720)
            Expect   = @('\[edit\] undone \(1 to undo, 1 to redo\)', '\[edit\] undone \(0 to undo, 2 to redo\)', '\[edit\] redone \(1 to undo, 1 to redo\)', '\[edit\] the ground: north edge', '\[edit\] ground rebuilt: x 1500 to 19500, z 47[4-9]\d to 19500', '\[edit\] saved to .*village_undo_layout\.txt: 2 copies, 0 hidden')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory', 'could not save', 'nothing to undo', 'nothing to redo')
            TimeoutMin = 10
        },
        @{
            # A copied house's door (host/mhfu_stage_edit.cpp, LEARNINGS
            # 2026-12-20 "Doors for copied houses"): the village's spot table
            # gets a moved copy of the house door, so square at the copy enters
            # the house (stage066) and square inside comes back out, at the
            # copy's door. Control run door5c, PSPRECOMP_MHFU_VILLAGE_SPOTS=0
            # with the same walk, never leaves the village; control
            # PSPRECOMP_MHFU_VILLAGE_DOOR_BACK=0 comes out at the original
            # door, (10270, 11420).
            Name     = 'village_door'
            Stop     = 7900
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10600,11300;11500,11500;12400,11700;13500,11700;15100,12500;15100,13420;14850,13420;u7300;b32768;u7500;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE_GROUND = '1'; PSPRECOMP_MHFU_VILLAGE_BUILD = '7@4500,2000'; PSPRECOMP_MHFU_LOG_POS = '50' }
            ShotAt   = @(7250, 7400, 7850)
            Expect   = @('\[stage\] doors and signs at 0x[0-9A-F]+: 1 added \(mesh 7 at 14770, 13420\)', '\[walk\] vblank=\d+ reached 7 \(14850,13420\)', 'stage: stage139 -> stage066', 'stage: stage066 -> stage139', 'pos frame 785[01] area 139 \(147\d\d, -\d+, 134\d\d\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'no mod memory')
            TimeoutMin = 15
        },
        @{
            # The Guild Hall with PSPRECOMP_MHFU_VILLAGE=1: the hall route of
            # 'hall', the welcome pressed through (circle until the hall's
            # roaming byte), the hunter by the door. Seed 1: two hunters sit
            # at the table eating and talking (pose 609 and seated gestures),
            # parties come in by the door, read the quest board, check in at
            # the counter and sit down or go out on a quest. The table is empty
            # without the switch (vhallPlanC).
            # Visits last as long as a person's (30 s to 2 minutes at the board),
            # so a hunter goes out on a quest only well after 10000 vblanks;
            # the plan's numbers change with any change to the director's
            # rolls, so only its shape is checked (2026-12-20).
            Name     = 'hall_lively'
            Stop     = 24000
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4500,5450;4700,5700;5300,5720'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_VILLAGE_SEED = '1' }
            ShotAt   = @(7000, 9600)
            Expect   = @('stage: stage066 -> stage085', 'hall plan: [23] at the table, [01] at the quest board, [1-4] coming in', 'scene 4: a party comes in', 'scene 4 record \d+ back in the Guild Hall', 'scene 4 record \d+ out on a quest', 'armour: body [0-9A-F]+, female, models 198,32,25,25,205')
            # No one goes through a table nor stands stuck at one (2026-12-27); control PSPRECOMP_MHFU_VILLAGE_TABLES=0.
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'walks through a table', 'stuck beside a table')
            TimeoutMin = 20
        },
        @{
            # The background hunters (mods/living_world/mhfu_guild.cpp, LEARNINGS 2026-12-22
            # "Hunts nobody sees"): 43 minutes passed before the village is made
            # up. Party 0 lost and one of its three is laid up: two come in and
            # tell the Elder; the cottage's two won theirs. Control
            # PSPRECOMP_MHFU_WORLD_GUILD=0: none of these lines.
            Name     = 'village_guild'
            Stop     = 7600
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '5956'; PSPRECOMP_MHFU_GUILD_TEST = '0:2580'; PSPRECOMP_MHFU_GUILD_MORE = '0'; PSPRECOMP_MHFU_VILLAGE_LOG = '300' }
            ShotAt   = @(7500)
            Expect   = @('party 0: back, lost, 2 of 3 fit', 'party 2: back, won, 2 of 2 fit', 'tells the Elder of a quest failed \(2 in the party\)', 'tells the Elder of a quest done \(2 in the party\)')
            Forbid   = @('/(sunk|above)\d+', 'tells the Elder of a quest failed \(3', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # And of the monsters out there (save_lwmaps, mhfu_talk.cpp wild_lines): the Desert's
            # Cephadrome is dead, the Forest's Kut-Ku and the Swamp's Gypceros hurt.
            # Control PSPRECOMP_MHFU_WORLD_WORDS=0: no word of them.
            Name     = 'village_wild'
            Stop     = 8400
            FromSave = 'save_lwmaps'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820;b16384;u6900;b16384;u7050;b16384;u7200;b16384;u7350;b16384;u7500;b16384;u7700;b16384;u7850;b16384'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '37'; PSPRECOMP_MHFU_VILLAGE_STALLS = '0' }
            ShotAt   = @(7100)
            Expect   = @('says: [^\n]*(?:without that Cephadrome|That (?:Yian Kut-Ku|Gypceros) in the [^\n]* is still hurt)')
            Forbid   = @('no talk: ', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        }
        @{
            # What our own people say (mods/living_world/mhfu_talk.cpp, LEARNINGS 2026-12-22
            # "They talk about their lives"): at a stall of the lane, two lines
            # true of the world to a talk, and the next talk goes on from there.
            # A cat splashes in a basin near by: its sound's owner was once taken
            # for the one talked to, and the keeper kept the game's own story.
            # Control PSPRECOMP_MHFU_VILLAGE_TALK=0: that story, no "says".
            # Its stall is closed: an open one says one thing and shows its list.
            Name     = 'village_talk'
            Stop     = 8400
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820;b16384;u6900;b16384;u7050;b16384;u7200;b16384;u7350;b16384;u7500;b16384;u7700;b16384;u7850;b16384'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '37'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_VILLAGE_STALLS = '0' }
            ShotAt   = @(7100)
            Expect   = @('record (\d+) stops to talk[\s\S]*record \1 says: [^\n]+\n[\s\S]*record \1 says: [^\n]+\n[\s\S]*record \1 stops to talk[\s\S]*record \1 says: ', 'has (?:lost to|slain) a \w+ rank ([\w ]+) in the ([\w ]+): [\s\S]*says: (?:The hunters came back from the \2 without the \1\.|Did you hear\? Our hunters brought down a \1 in the \2!)')
            Forbid   = @('no talk: ', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The lane's stalls sell (LEARNINGS 2026-12-24 "The stalls are open"):
            # a word from the keeper, the store's own list with what lies on this
            # counter, a Herb for 20z, and a goodbye as the list is closed.
            # At the game's own prices (LANE_PRICES=0; village_prices has the others).
            # Control PSPRECOMP_MHFU_VILLAGE_STALLS=0: only talk, no zenny spent.
            Name     = 'village_stall'
            Stop     = 8900
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7500:0x4000;7700:0x4000;7900:0x4000;8100:0x4000;8300:0x2000;8450:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '872'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_LOG_ZENNY = '1'; PSPRECOMP_MHFU_LANE_PRICES = '0' }
            ShotAt   = @(7650, 8200, 8580)
            Expect   = @('stall 0 \(wares 0\) sells ([1-9]|[1-3]\d) of \d+: 163 [\s\S]*record \d+ says: [\s\S]*zenny: 257 -> 237[\s\S]*says: Thank you! Come again')
            Forbid   = @('zenny: 237 ->', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The same stall on a day without the trader's sale (day byte 0), after
            # hunts won in the Snowy Mountains and the Forest and Hills: 5% off. For
            # 257z the box gets thirteen Herbs at 19z, not one more. The keeper
            # says first why nothing came from the Volcano.
            # Control PSPRECOMP_MHFU_LANE_PRICES=0: twelve at 20z, 17z left.
            Name     = 'village_prices'
            Stop     = 8900
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7360:0x40;7420:0x40;7500:0x4000;7700:0x4000;7780:0x10;7800:0x10;7820:0x10;7840:0x10;7860:0x10;7880:0x10;7900:0x10;7920:0x10;7940:0x10;7960:0x10;7980:0x10;8000:0x10;8020:0x10;8040:0x10;8060:0x10;8080:0x10;8100:0x10;8120:0x10;8200:0x4000;8350:0x4000;8550:0x2000;8700:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '37'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_LOG_ZENNY = '1'; PSPRECOMP_MHFU_POKE = '0x44BD:00' }
            ShotAt   = @(7650, 8190, 8580)
            Expect   = @('the roads: Snowy Mountains -0% \(lost\), [\s\S]*prices at stall 0: 163:20>19 [\s\S]*says: No wagon from the Snowy Mountains. The hunters lost to a Blangonga there[\s\S]*zenny: 257 -> 10\D')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The same on the trader's third day (day byte 3), when all of that day's list
            # costs half: a Herb for 10z here too, and the keeper says so, asked again.
            # Control PSPRECOMP_MHFU_LANE_PRICES=0: 20z.
            Name     = 'village_sale'
            Stop     = 9300
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7500:0x4000;7700:0x4000;7900:0x4000;8100:0x4000;8300:0x2000;8450:0x2000;8700:0x4000;8900:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '872'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_LOG_ZENNY = '1'; PSPRECOMP_MHFU_POKE = '0x44BD:03' }
            ShotAt   = @(7650, 8200, 8580)
            Expect   = @('prices at stall 0, her sale: 163:20>10 [\s\S]*zenny: 257 -> 247[\s\S]*says: [^\n]*(her sale today|Half price at the trader|Sale day)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The hunters' goods at the keepsakes by the bridge (LEARNINGS "The
            # hunters' shelf"): the keeper's word about them, the first of them
            # bought at the game's price, one fewer left, whose it was paid, and
            # a goodbye with a name. MARKET=2: this hunter knows every item.
            # Control PSPRECOMP_MHFU_MARKET=0: the stall's own things only.
            Name     = 'village_shelf'
            Stop     = 8300
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6300:0x4000;6500:0x4000;6700:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7500:0x4000;7700:0x2000;7850:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14060,11060;14105,10960'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '872'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_MHFU_LOG_ZENNY = '1'; PSPRECOMP_MHFU_MARKET = '2' }
            ShotAt   = @(6400, 6600, 6800, 7000, 7200, 7400, 7600, 7800, 7950)
            Expect   = @('the stall opens: [\s\S]*the player buys 1 [\s\S]*says: ')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # A hunter's note filled at the same stall: five Congalala Fangs in
            # the village's pouch (GameSys+0x43C8), three asked for at twice the
            # price; the number stops there, the hunter pays and is glad.
            # Control PSPRECOMP_MHFU_MARKET=0: 770z each, and more than three go.
            Name     = 'village_wanted'
            Stop     = 8300
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6300:0x4000;6500:0x4000;6700:0x4000;6820:0x40;6900:0x4000;7040:0x4000;7090:0x10;7130:0x10;7170:0x10;7230:0x10;7300:0x4000;7450:0x4000;7850:0x2000;8000:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14060,11060;14105,10960'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '2'; PSPRECOMP_MHFU_GUILD_TEST = '0:36000'; PSPRECOMP_MHFU_POKE = '0x43C8:0c010500'; PSPRECOMP_MHFU_LOG_ZENNY = '1' }
            ShotAt   = @(7000, 7200, 7400, 7600)
            Expect   = @('2 Toxin Sac x2 at 384z[\s\S]*the player sells 2 Toxin Sac for 768z to hunter 2, 0 still wanted[\s\S]*zenny: 257 -> 1025[\s\S]*has been waiting for that!')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # An ordinary sale at the same stall: five Iodrome Hides nobody has
            # asked for, at the game's own price. One lay on the counter, two do
            # when the stall is opened again; she says so when it closes.
            # Control PSPRECOMP_MHFU_PURSES=0: sold the same, gone for good.
            Name     = 'village_counter'
            Stop     = 9400
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6300:0x4000;6500:0x4000;6700:0x4000;6820:0x40;6900:0x4000;7040:0x4000;7090:0x10;7130:0x10;7170:0x10;7230:0x10;7300:0x4000;7450:0x4000;7850:0x2000;8000:0x2000;8400:0x4000;8600:0x4000;8800:0x4000;8950:0x4000;9080:0x4000;9180:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14060,11060;14105,10960'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '2'; PSPRECOMP_MHFU_GUILD_TEST = '0:36000'; PSPRECOMP_MHFU_POKE = '0x43C8:72010500'; PSPRECOMP_MHFU_LOG_ZENNY = '1' }
            ShotAt   = @(7400, 9060, 9300)
            Expect   = @('the stall opens: 2 of the hunters. 8 kinds[\s\S]*the player sells 5 Iodrome Hide to the stall for 2800z, 1 more lie there[\s\S]*zenny: 257 -> 3057[\s\S]*says: I.ll put that on the counter[\s\S]*the stall opens: 3 of the hunters. 8 kinds')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # A quest, and a day passing meanwhile: the hunters who hunt buy
            # their potions, sell their carves, and one of them has bought what
            # another had on the counter when the player is back.
            # Control PSPRECOMP_MHFU_PURSES=0: no prices, no books, no deal.
            Name     = 'village_money'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '@abandon_buttons.txt'
            Walk     = '@abandon_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '1'; PSPRECOMP_MHFU_GUILD_TEST = '0:36000;5000:86400' }
            ShotAt   = @(17400)
            Expect   = @('prices: potion 66, whetstone 80, hot 250, cool 300, 49 bodies[\s\S]*test: 86400 s pass[\s\S]*hunter \d+ buys an? [^\n]* at the stall for \d+z, of hunter \d+[\s\S]*carves [1-9]\d*z, sales [1-9]\d*z; supplies [1-9]\d*z')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 20
        },
        @{
            # The smithy by the bridge: a word from the smith, the game's own
            # forging menu, a Buster Sword out of 3 Iron Ore as in craft, and a
            # goodbye. Control PSPRECOMP_MHFU_VILLAGE_STALLS=0: only talk.
            Name     = 'village_smith'
            Stop     = 9100
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5900:0x4000;6100:0x4000;6300:0x4000;6500:0x4000;6700:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7500:0x4000;7750:0x2000;7900:0x2000;8050:0x2000;8200:0x2000;8350:0x2000;8500:0x2000;8650:0x2000;8800:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;13655,10900;13655,10815'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '872'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_MHFU_BOX = '202:20,203:20,204:20,292:20,289:20,290:20,298:20' }
            ShotAt   = @(6250, 6850, 7650, 9000)
            Expect   = @('says: Mind the sparks![\s\S]*box: item 202 20 -> 17[\s\S]*says: Keep it dry')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The same in the Guild Hall, with a hunter at the table.
            Name     = 'hall_talk'
            Stop     = 8200
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4500,5450;4640,5460;4740,5460;b16384;u7400;b16384;u7550;b16384;u7700;b16384;u7850;b16384'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_GUILD_MORE = '0' }
            ShotAt   = @(7600)
            Expect   = @('scene 4 record (\d+) stops to talk[\s\S]*record \1 says: [^\n]+\n[\s\S]*record \1 says: ')
            Forbid   = @('no talk: ', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # Who sits in the Guild Hall is at home. A party that left between
            # the load and the player's first step in here is not at the table
            # (6 and 7 are, in the place of 4 and 5), and one whose next quest is
            # due waits while the player is here. Control: the build before
            # 2026-12-25's saves, hunters 4 and 5 sit there and are in the
            # Desert, and party 0 sets off from its seats at 3620 s.
            Name     = 'hall_seats'
            Stop     = 20000
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4500,5450;4640,5460'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '32435'; PSPRECOMP_MHFU_GUILD_TEST = '0:3480'; PSPRECOMP_MHFU_GUILD_MORE = '0' }
            ShotAt   = @(8150, 19950)
            Expect   = @('at 3510 s: party 1 \(2\) sets off[\s\S]*record 8 in the hall is hunter 6,[\s\S]*record 9 in the hall is hunter 7,[\s\S]*party 0 would go now, but sits in the hall', '(\d+) of \1 are dressed')
            Forbid   = @('at 36\d\d s: party 0 \(3\) sets off', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The guild's list on the hall's wall after 100 hours: square opens
            # it, right turns to those who left and those who died, cross closes
            # it. Control: PSPRECOMP_MHFU_GUILD_LIVES=0, where nobody goes.
            Name     = 'hall_list'
            Stop     = 8000
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4650,5000;4500,4720;b32768;u7300;b32;u7420;b32;u7540;b32;u7660;b32;u7780;b16384'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_GUILD_MORE = '0'; PSPRECOMP_MHFU_GUILD_TEST = '0:360000'; PSPRECOMP_MHFU_ERRANDS = '1'; PSPRECOMP_MHFU_ERRAND = '4,202,4' }
            ShotAt   = @(7900)
            Expect   = @('in the hall is hunter \d+, \w+', 'the list is open: 4 pages, 9 hunters', 'page 2 of 4, Wanted in Pokke, \d names', 'page 3 of 4, Hung up the Weapon, [1-9]\d* names', 'page 4 of 4, In Memory, [1-9]\d* names', 'page 1 of 4, Hunters of Pokke, 9 names', 'the list is closed')
            Forbid   = @('the list is open[\s\S]*the list is open', 'paper is not where it was', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The dining room through its doorway, from the hall. Its pieces were all left out there as
            # out of view (their bounds lacked the model's scale): a black hole with lamps in it.
            # Control: the build before 2026-12-28 (19 of the 71 it had then), or PSPRECOMP_MHFU_MAP_CULL=0 (57, all).
            Name     = 'hall_doorway'
            Stop     = 6320
            FromSave = 'save_cleared1'
            Script   = '@hall_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u9000'
            Files    = @{ '{runs}\hall_doorway.look' = '0.02 0 6262 6095' }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_LOOK_FILE = '{runs}\hall_doorway.look'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LOG_POS = '10'
                          PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1' }
            ShotAt   = @(6200, 6310)
            # The game's daylight on the old way out's floor is gone too: its white sheet, and what is baked into the stone.
            Expect   = @('hall: 7\d of 106 pieces drawn, eye \(46\d\d, 300, 53\d\d\), turned view', 'the old entrance: 179 corners without its daylight', 'the light on the old entrance''s floor is out: 15 corners')
            Forbid   = @('hall: [1-5]\d of 106 pieces drawn, eye \(4[67]\d\d, 300, 5[3-5]\d\d\)', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        }
        @{
            # The Guild Hall's dining room (mhfu_canteen.cpp): in through the
            # hall's south side, round a table, out by the new door, and in
            # again. Control: PSPRECOMP_MHFU_HALL_ROOM=0, where the hall's old
            # wall stops the hunter.
            # He comes in by the new door, and back in by it. Control: PSPRECOMP_MHFU_HALL_ARRIVE=0. (Scenes with
            # that switch in the hall walk from the game's own way in.)
            Name     = 'hall_room'
            Stop     = 8900
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4332,6855;4332,7500;u7350;b32768;u8000;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(6950, 7300, 8880)
            Expect   = @('\[canteen\] comes in by the new door: \(4322, 5698\) -> \(4322, 7401\)[\s\S]*stage139 -> stage085[\s\S]*comes in by the new door', 'dining room: [4-6] at two of its tables', '\[canteen\] flames lit', '\[map\] hall: 14 corners of papers go to their board', '\[canteen\] open: 2 walls of the hall gone, \d+ new, the way out moved', 'the camera''s zone: x 2858 to 7464',
                         'pos frame 714[01] area 85 \(43\d\d, \d, 7[2-5]\d\d\) camera eye \(\d+, \d+, 7[6-9]\d\d\)',
                         'stage: stage085 -> stage139[\s\S]*\[canteen\] open: 2 walls of the hall gone, \d+ new, the way out moved')
            Forbid   = @('the way out not found', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # Out on a Guild Hall quest (1001, gathering: cleared when its 15
            # seconds are up) and home by the quest gate, the game's own place:
            # HALL_ARRIVE must leave that alone. Control: PSPRECOMP_MHFU_HALL_ARRIVE=0
            # (no new door on the way in).
            Name     = 'hall_quest'
            Stop     = 17700
            FromSave = 'save_hall1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4332,6855;4332,5900;4350,5340;4200,5340;u8950;g4450,4700;g5300,4520;b32768;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_LOG_POS = '30'; PSPRECOMP_MHFU_QUEST_TIME = '15'
                          PSPRECOMP_CTRL_STEPS = '@7300:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;+150:0x4000;@15000:0x40;+60:0x40;+60:0x4000;+100:0x80;+60:0x4000;@15800:0x4000;+200:0x4000;@16250:0x80;+60:0x4000' }
            ShotAt   = @(16200, 16900, 17300, 17600)
            Expect   = @('comes in by the new door[\s\S]*stage085 -> stage098[\s\S]*stage098 -> stage085[\s\S]*area 85 \(5412, 5, 4460\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # To the Pokke Farm by the lift with the mod's people about, and back.
            # No switch makes it fail: its control is the build before 2026-12-24's
            # fix, which stopped as the village went (LEARNINGS "The Farm crash").
            Name     = 'village_farm'
            Stop     = 9400
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000;7900:0x8000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1' }
            ShotAt   = @(7850, 9300)
            Expect   = @('people: \d+ on the game.s list, \d+ on ours, all freed[\s\S]*stage139 -> stage046[\s\S]*stage046 -> stage139')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        }
        @{
            # The cave with the great sword, by its door on the Farm (stage046 -> stage017),
            # with the mod's people about: in, the view once round before the sword, out
            # again and home by the lift. First visited 2026-12-28; no switch makes it fail.
            Name     = 'farm_cave'
            Stop     = 10700
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000;7900:0x8000;9100:0x8000;9700:0x8000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Files    = @{ '{runs}\farm_cave.look' = '0.02 0 8954 8640' }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_LOOK_FILE = '{runs}\farm_cave.look'; PSPRECOMP_MHFU_LOG_POS = '60'
                          PSPRECOMP_MHFU_PUT = '7800:13000,60,10230;8500:15200,100,2400;9020:15200,100,3500;9600:11700,100,6550' }
            ShotAt   = @(7880, 8620, 8720, 8780, 8840, 8900, 9080, 9580, 10690)
            Expect   = @('stage139 -> stage046[\s\S]*stage046 -> stage017[\s\S]*pos frame 894[01] area 17 \(15200, -30, 2400\)[\s\S]*stage017 -> stage046[\s\S]*stage046 -> stage139')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        }
        @{
            # The Farm's camera. Put at a place with a camera on a rail, the game's is
            # used; at the mouse's first move there the camera that follows comes to him,
            # with the heading the picture had (23027), and stays with him where the
            # game has another camera. Turning, it has pictures between the game's.
            # Control PSPRECOMP_MHFU_FARM_ORBIT=0: the picture is turned, the eye stays.
            Name     = 'farm_orbit'
            Stop     = 8700
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Files    = @{ '{runs}\farm_orbit.look' = "0.0002 0 8101 8100`n0.01 0 8280 8250`n0.02 0 8657 8500" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_MHFU_BETWEEN = '1'; PSPRECOMP_LOOK_FILE = '{runs}\farm_orbit.look'
                          PSPRECOMP_MHFU_PUT = '8000:5800,40,10400;8400:15200,60,4100;8450:11700,20,6500' }
            ShotAt   = @(7950, 8240, 8300, 8490, 8580, 8690)
            Expect   = @('looks by the hunter.s matrix, height 185', 'vblank=795[01] drawn: camera 2, record 0x[0-9A-F]+ kind 3, eye \(11426, 310, 5940\)'
                         'vblank=824[01] drawn: camera 2, record 0x[0-9A-F]+ kind 2,[^\n]*heading 23027[\s\S]*the view is the player.s now[\s\S]*vblank=825[45] drawn: camera 2, record 0x[0-9A-F]+ kind 3,[^\n]*heading 230\d\d[\s\S]*vblank=830[01] drawn: camera 2, record 0x[0-9A-F]+ kind 3,[^\n]*reach 63\d'
                         'vblank=844[01] drawn: camera 2, record 0x[0-9A-F]+ kind 3', 'vblank=85[4-9]\d between: turned on by -0\.020')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'vblank=8[34]\d\d drawn: camera 2, record 0x[0-9A-F]+ kind [12]')
            TimeoutMin = 15
        }
        @{
            # Things in the way, see-through: at the Farm's gate the view is turned until
            # a post of it is before the hunter. In the trace of one picture his own draws
            # are marked and do not fade, and the rest of the scene may. The pictures: he is
            # seen through the post at 7940 and 8100. Control PSPRECOMP_MHFU_FADE=0: solid.
            Name     = 'fade_in_way'
            Stop     = 8150
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Files    = @{ '{runs}\fade_in_way.look' = "0.02 0 7930 7880`n0.002 0 8200 8000" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_LOOK_FILE = '{runs}\fade_in_way.look'; PSPRECOMP_DX12_FRAME_TRACE = '8100' }
            ShotAt   = @(7850, 7940, 8100)
            Expect   = @('vblank=794[01] fades: strength 0\.85', 'vblank=810[01] fades: strength 0\.85, he is 6\d\d away at \(-?\d+, -\d+\); \d+ marks, 0 not', 'mark=1 fades=0', 'mark=0 fades=1')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'mark=1 fades=1', 'vblank=78[0-7]\d fades')
            TimeoutMin = 15
        }
        @{
            # To the Farm with the view's distance changed in Pokke, and nothing touched
            # there: the game's own view, and its fixed camera at the second place.
            Name     = 'farm_brought_zoom'
            Stop     = 8300
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_MHFU_KEY_SCRIPT = '4500:Wheel@1:0'; PSPRECOMP_MHFU_PUT = '8000:5800,40,10400' }
            ShotAt   = @(7950, 8240)
            Expect   = @('zoom 0\.90', 'vblank=795[01] drawn: camera 2, record 0x[0-9A-F]+ kind 3, eye \(11426, 310, 5940\)', 'vblank=824[01] drawn: camera 2, record 0x[0-9A-F]+ kind 2,')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'the view is the player.s now')
            TimeoutMin = 15
        }
        @{
            # At the Farm with a gamepad, only running: the view does not swing in
            # behind him there until the player has turned it himself.
            Name     = 'farm_pad_run'
            Stop     = 8200
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5800:0x4000;5920:0x4000;6040:0x4000;6160:0x4000;6280:0x4000;6400:0x4000;6520:0x4000;6640:0x4000;6760:0x4000;6880:0x4000;7000:0x4000;7120:0x4000;7240:0x4000;7360:0x4000;7480:0x4000;7600:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11600,11500;11758,11792;11940,11900;12050,12090;12404,12117;u5600;b32768'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_MHFU_LOG_POS = '30'; PSPRECOMP_MHFU_KEY_SCRIPT = '7800:PadLS@0.5,-0.85:300' }
            ShotAt   = @(7790, 8100)
            Expect   = @('looks by the hunter.s matrix, height 185')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'the view is the player.s now')
            TimeoutMin = 15
        }
        @{
            # On the lane's first stair with the eye low and uphill of him: the stair
            # under him on the screen stays solid (look at the picture at 6800: before the fix the
            # steps below his feet were grass). Control PSPRECOMP_MHFU_FADE=0: the same there.
            Name     = 'fade_stair'
            Stop     = 6850
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15440,11560;15507,11163'
            Files    = @{ '{runs}\fade_stair.look' = '0.02 0 6718 6600' }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'; PSPRECOMP_MHFU_LOG_POS = '30'; PSPRECOMP_MHFU_CAMERA_LOG = '2'
                          PSPRECOMP_LOOK_FILE = '{runs}\fade_stair.look'; PSPRECOMP_DX12_FRAME_TRACE = '6800' }
            ShotAt   = @(6500, 6800)
            Expect   = @('vblank=680[01] fades: strength 0\.85')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        # One Living World per save slot (mods/living_world/mhfu_slots.hpp). runs\save_two (local) has two
        # characters, both named Hunter: slot 1 with 1074 s of hunters' life and four monsters, slot 2 with
        # 5000 s and none, and beside them a world.txt from when all characters shared one. Up to 2026-12-26
        # the hunters were read once, before the title.
        @{
            # The second character, one down in the list: its own world, not the first one's.
            Name     = 'slot_two'
            Stop     = 4600
            FromSave = 'save_two'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2300:0x40;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(2380, 4590)
            Expect   = @('\[world\] slot 2: read\s[\s\S]*world save loaded \(0 monsters\)[\s\S]*read from the save: 9 hunters in 4 parties, 5000 s played')   # (the opening film comes next)
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'was not written', 'slot 1', 'founded')
            TimeoutMin = 15
        }
        @{
            # Ten hours go by, then to bed: no save, "Exit without saving?", the title, Continue. The hours are gone.
            Name     = 'slot_unsaved'
            Stop     = 11800
            FromSave = 'save_two'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7200:0x8000;7450:0x2000;7550:0x4000;7650:0x20;7750:0x4000;8300:0x8;8700:0x4000;9100:0x8;9500:0x4000;10000:0x4000;10400:0x4000;10800:0x4000;11200:0x4000'
            Walk     = '4000@10300,11150;10270,11420;u4800;b32768;u5500;1830,945;2340,640'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_GUILD_TEST = '600:36000' }
            ShotAt   = @(7540, 7740, 11790)
            Expect   = @('slot 1: read\s[\s\S]*parties, 1074 s played[\s\S]*test: 36000 s pass[\s\S]*lobby_task -> demo_task[\s\S]*slot 1: read\s[\s\S]*world save loaded \(4 monsters\)[\s\S]*parties, 1074 s played[\s\S]*cont_task -> lobby_task')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'was not written', 'wrote MHP2NDG', 'slot . written', 'founded')
            TimeoutMin = 15
        }
        @{
            # The same with a save: they are kept.
            Name     = 'slot_saved'
            Stop     = 12400
            FromSave = 'save_two'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7200:0x8000;7500:0x4000;8110:0x80;8180:0x4000;8900:0x8;9300:0x4000;9700:0x8;10100:0x4000;10600:0x4000;11000:0x4000;11400:0x4000;11800:0x4000'
            Walk     = '4000@10300,11150;10270,11420;u4800;b32768;u5500;1830,945;2340,640'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_GUILD_TEST = '600:36000' }
            ShotAt   = @(7490, 8170, 12390)
            Expect   = @('parties, 1074 s played[\s\S]*wrote MHP2NDG.BIN[\s\S]*\[world\] slot 1 written, \d+ s played by its hunter\s[\s\S]*lobby_task -> demo_task[\s\S]*slot 1: read\s[\s\S]*world save loaded \(\d\d monsters\)[\s\S]*parties, 371\d\d s played')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'was not written', 'slot 2', 'founded')
            TimeoutMin = 15
        }
        @{
            # At the bed the character's file is written at 7640, and the game says so when the music is over, near 8000.
            # The game ends in between: the world must be there already, with the seconds of that save.
            Name     = 'slot_quick'
            Stop     = 7700
            FromSave = 'save_two'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7200:0x8000;7500:0x4000'
            Walk     = '4000@10300,11150;10270,11420;u4800;b32768;u5500;1830,945;2340,640'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(7690)
            Expect   = @('wrote MHP2NDG.BIN[\s\S]*\[world\] slot 1 written, \d+ s played by its hunter\s')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'was not written', 'written[\s\S]*slot 1 written')
            TimeoutMin = 15
        }
        @{
            # The keeper by the bridge is out of iron ore: three asked for, five in the pouch.
            Name     = 'errand_iron'
            Stop     = 8300
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6300:0x4000;6500:0x4000;6700:0x4000;6820:0x40;6900:0x4000;7040:0x4000;7090:0x10;7130:0x10;7170:0x10;7230:0x10;7300:0x4000;7450:0x4000;7850:0x2000;8000:0x2000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14060,11060;14105,10960'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '2'; PSPRECOMP_MHFU_ERRANDS = '1'; PSPRECOMP_MHFU_ERRAND = '1,202,3'; PSPRECOMP_MHFU_POKE = '0x43C8:ca000500'; PSPRECOMP_MHFU_LOG_ZENNY = '1' }
            ShotAt   = @(6450, 7000, 7200, 7400, 7600, 7950)
            Expect   = @('stall 1 wants 3 of 3 Iron Ore from the Snowy Mountains at 180z[\s\S]*says: No wagon from the Snowy Mountains, and I''m out of iron[\s\S]*brings stall 1 3 Iron Ore for 540z, 0 still to bring[\s\S]*zenny: 257 -> 797[\s\S]*says: That''s all I needed!')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        }
        @{
            # The greens stall lacks dragon seeds; afterwards its own wares are 10% cheaper.
            Name     = 'errand_seeds'
            Stop     = 10700
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;6900:0x4000;7100:0x4000;7300:0x4000;7420:0x40;7500:0x4000;7640:0x4000;7690:0x10;7730:0x10;7770:0x10;7900:0x4000;8050:0x4000;8400:0x2000;8550:0x2000;8800:0x4000;9000:0x4000;9200:0x4000;9400:0x4000;9600:0x4000;9800:0x4000;9950:0x4000;10100:0x4000;10250:0x4000'
            Walk     = '4000@10300,11150;10700,11150;11250,11130;11700,11150;12080,11060;12600,11055;13450,11055;14420,11285;14980,11672;15321,11589;15900,11960;16200,11930;16135,11820'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '2'; PSPRECOMP_MHFU_ERRANDS = '1'; PSPRECOMP_MHFU_ERRAND = '0,188,3'; PSPRECOMP_MHFU_POKE = '0x43C8:bc000500,0x44BD:00'; PSPRECOMP_MHFU_LOG_ZENNY = '1' }
            ShotAt   = @(7050, 7600, 7850, 8000, 8200, 8650, 8900, 9100, 9300, 9500, 9900, 10050, 10200, 10400)
            Expect   = @('brings stall 0 3 Dragon Seed for 702z[\s\S]*zenny: 257 -> 959[\s\S]*prices at stall 0, with thanks: 163:20>18 [\s\S]*says: Those dragon seeds came just in time![\s\S]*zenny: 959 -> 941\D')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        }
        @{
            # A new character in the place of the first ("Delete previously saved character?"): a new world, and
            # the old one is set aside, though the hunter has the same name.
            Name     = 'slot_new'
            Stop     = 6300
            FromSave = 'save_two'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1800:0x10;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x40;3240:0x40;3280:0x40;3320:0x40;3360:0x40;3400:0x40;3440:0x40;3600:0x4000;3750:0x80;3850:0x4000;4200:0x4000;4500:0x4000;4800:0x40;4900:0x4000;5050:0x80;5110:0x4000;5250:0x80;5310:0x4000;5450:0x80;5510:0x4000;5900:0x4000'
            Env      = @{ PSPRECOMP_MHFU_LIVING_WORLD = '1' }
            ShotAt   = @(4850, 5100, 6290)
            Expect   = @('demo_task -> edit_task[\s\S]*a new character: a new world[\s\S]*founded: 9 hunters in 4 parties, 0 s played[\s\S]*fresh world[\s\S]*wrote MHP2NDG.BIN[\s\S]*slot 1 written, 0 s played by its hunter; the other world there is kept as slot1.txt.bak')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'was not written', 'read from', 'world save loaded', 'taken over')
            TimeoutMin = 15
        }
        @{
            # Through the house into the Kitchen: the game's own view, then once round
            # the hunter (0.02 for 314 vblanks) at its own distance, 410, nearer only
            # by the walls. Control PSPRECOMP_MHFU_FARM_ORBIT=0. The front of the room
            # is ours: nothing of it in the game's own view, all of it from the hearth;
            # control PSPRECOMP_MHFU_MAP_LOOK=0.
            Name     = 'kitchen_orbit'
            Stop     = 7350
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;10270,11420;u4800;b32768;u5500;1830,945;u6400;b32768'
            Files    = @{ '{runs}\kitchen_orbit.look' = '0.02 0 7314 7000' }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_CAMERA_LOG = '2'; PSPRECOMP_MHFU_LOG_POS = '60'; PSPRECOMP_LOOK_FILE = '{runs}\kitchen_orbit.look' }
            ShotAt   = @(6990, 7060, 7160, 7240, 7340)
            Expect   = @('stage066 -> stage013', 'vblank=699[01] drawn: camera 2, record 0x[0-9A-F]+ kind 3, eye \(4803, 212, 6329\)[\s\S]*vblank=706[01] drawn: camera 2,[^\n]*heading 11\d\d\d, reach 410[\s\S]*vblank=712[01] drawn: camera 2,[^\n]*heading 24\d\d\d, reach 410', 'kitchen: 0 of \d+ pieces drawn, eye \(4803, 21\d, 6329\)[\s\S]*kitchen: [23]\d of \d+ pieces drawn')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT')
            TimeoutMin = 15
        }
        @{
            # The village's theme plays, comes to its end and goes back to its
            # loop point. Control: a build whose FFmpeg has no ATRAC3 decoder,
            # where the log says "cannot decode" and no block is decoded.
            Name     = 'village_music'
            Stop     = 13000
            FromSave = 'save_test'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_ATRAC_DIAG = '1' }
            ShotAt   = @(12990)
            Expect   = @('samples=721 [^\n]*position=2048 finish=0', 'position=6495232 finish=0[^\n]*\n[^\n]*position=598704 finish=0[^\n]*\n[^\n]*samples=336 [^\n]*position=599040 ')
            Forbid   = @('guest error', 'Missing HLE import', 'Missing AOT', 'cannot decode')
            TimeoutMin = 15
        }
        @{
            # The dining room's cook: two things to say, the box closes, and the
            # hunter walks on. Control: PSPRECOMP_MHFU_VILLAGE_TALK=0, where the
            # cook speaks the rival hunter's words.
            Name     = 'hall_cook'
            Stop     = 8600
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4332,5900;4332,6855;4290,7335;4200,7335;u7250;b16384;u7500;b16384;u7700;b16384;u7900;b16384;u8100;b16384;u8250;4332,6900'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373' }
            ShotAt   = @(7480, 7890, 8590)
            Expect   = @('says: Stew''s nearly done[^\n]*\n[\s\S]*says: ', 'reached \d+ \(4332,6900\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The player sits down at a table of the dining room (seated, the
            # walk to the hearth gets nowhere), drinks, stands up and goes.
            # Control: PSPRECOMP_MHFU_HALL_SEATS=0, where the hunter just walks off.
            Name     = 'hall_seat'
            Stop     = 8150
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4332,5900;4332,6855;5200,6860;5200,6690;5072,6690;u7430;b32768;u7600;b8192;u7700;5255,6890;u7850;b32768;u8000;5255,6900'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373' }
            ShotAt   = @(7420, 7590, 7690, 8140)
            Expect   = @('the seats are at table 1', 'stuck at [\d.]+,[\d.]+ before \d+ \(5255,6890\)', 'reached \d+ \(5255,6900\)')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The hall's own item box (LEARNINGS 2026-12-24 "The last stop before
            # a hunt"): two come in and go straight to it (=first), kneel at it
            # one after the other and leave by the door beside it. Control:
            # PSPRECOMP_MHFU_VILLAGE_BOX=0, no one does.
            Name     = 'hall_box'
            Stop     = 9900
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4560,5300;4620,4900;5000,4900;5330,5160;5310,5000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_HALL_ARRIVE = '0'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_VILLAGE_BOX = 'first' }
            ShotAt   = @(9080, 9480, 9720)
            Expect   = @('packs at the item box \(1 of 2\)[\s\S]*packs at the item box \(2 of 2\)[\s\S]*goes out on a quest by the hall''s door \(2 in the party\)[\s\S]*out on a quest[\s\S]*out on a quest')
            Forbid   = @('short of 5412', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The photo key (P, host/mhfu_photo.cpp): two photos in the
            # village, the picture and where it was taken. Control:
            # PSPRECOMP_MHFU_PHOTOS_DIR=0.
            Name     = 'photo'
            Stop     = 4700
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Env      = @{ PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '4200:p:12;4400:p:12'; PSPRECOMP_MHFU_PHOTOS_DIR = '{runs}\photo_test' }
            ShotAt   = @(4300)
            Expect   = @('\[photo\] photo_\d+_[-\d]+_\d+, \d{3,}x\d{3,}', 'hunter: area 139 at \d+', 'camera: eye ', 'lower lane up', 'people within 1500', '\[photo\] written')
            Forbid   = @('NOT written', 'terminating', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 10
        },
        @{
            # The photo key in the menus: O is START (it passes the title), P
            # takes a photo of the main menu and of the MODS page and presses
            # nothing there; Modern controls is inactive, so MODS is opened by
            # keyboard. Control: PSPRECOMP_MHFU_PHOTOS_DIR=0 (P is START
            # again, O nothing: the title stays).
            Name     = 'photo_menu'
            Stop     = 3400
            FromSave = 'save_trained'
            Script   = '200:0x4000;1100:0x4000'
            Files    = @{ '{runs}\mods_test_photo\living_world\mod.ini' = "active = no`n"; '{runs}\mods_test_photo\modern_controls\mod.ini' = "active = no`n" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_MODS_DIR = '{runs}\mods_test_photo'; PSPRECOMP_MHFU_PHOTOS_DIR = '{runs}\photo_test_menu'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '700:o:12;1500:o:12;2000:p:12;2120:Down:12;2170:Down:12;2220:Down:12;2300:Enter:12;2400:p:12;2650:Enter:12;2750:Enter:12;2900:Esc:12' }
            ShotAt   = @(1990, 2100, 2390, 2550, 3300)
            Expect   = @('(?s)\[photo\] photo_\d+_.*hunter: none.*\[photo\] written.*the page is open.*\[photo\] photo_\d+_.*\[photo\] written.*living_world active from the next start.*living_world inactive from the next start.*the page is closed')
            Forbid   = @('NOT written', 'terminating', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 5
        }
        @{
            # More than the game's 20 people in the Guild Hall: two parties more
            # stand about, others come in; out by the dining room's door and
            # back in, and all are freed and there again. Control:
            # PSPRECOMP_MHFU_HALL_CROWD=0.
            Name     = 'hall_crowd'
            Stop     = 11500
            FromSave = 'save_cleared1'
            Script   = '@hall_lively_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;4332,5900;4332,6855;4332,7500;u7350;b32768;u8300;b32768;u9900;4332,6100'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '43373'; PSPRECOMP_MHFU_VILLAGE_LOG = '60'; PSPRECOMP_MHFU_LOG_POS = '30' }
            ShotAt   = @(7100, 11400)
            Expect   = @('hall: 8 more hunters, [23] standing about, [23] at the last table', 'vblank=708[01] n=2[5-8] \([5-8] on our list\)', 'people: 20 on the game''s list, [5-8] on ours, all freed', 'vblank=1140[01] n=2[5-8] \([5-8] on our list\)')
            Forbid   = @('/(sunk|above)\d+', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # A hunter dies while the player is in the house, and the hours of
            # mourning pass. Outside again a beginner has the place. Control:
            # PSPRECOMP_MHFU_GUILD_TEST=2600:43200, the same without the death.
            Name     = 'village_newcomer'
            Stop     = 8300
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;b32768;u7600;10000,10500;10250,10150;10250,10000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '3'; PSPRECOMP_MHFU_GUILD_TEST = '2600:-1;2601:43200' }
            ShotAt   = @(8200)
            Expect   = @('stage: stage139 -> stage066[\s\S]*hunter 1 does not come back[\s\S]*stage: stage066 -> stage139[\s\S]*record \d+ is hunter \d+ now, \w+, in the place of hunter 1')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The same with a load in it: two hours pass while the player is in
            # the house. Outside again, hunters wear what they bought meanwhile.
            Name     = 'village_guild_gear'
            Stop     = 8600
            FromSave = 'save_trained'
            Script   = '@village_buttons.txt'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;b32768;u7600;10000,10500;10250,10150;10250,10000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '8'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '813'; PSPRECOMP_MHFU_GUILD_TEST = '2600:7200'; PSPRECOMP_MHFU_GUILD_MORE = '0' }
            ShotAt   = @(8500)
            Expect   = @('carries a weapon of class \d+', 'stage: stage139 -> stage066[\s\S]*test: 7200 s pass[\s\S]*buys armour, level \d+[\s\S]*stage: stage066 -> stage139[\s\S]*wears new armour: level \d+, was \d+')
            Forbid   = @('wears new armour[\s\S]*stage: stage139 -> stage066', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # A party of the guild (three hunters) after the same Giadrome as
            # the quest, which has 15% of its health left: they come after it
            # into the hunter's area (99), swing at it, are hit by it, slay it,
            # and that clears the quest's objective. Control:
            # PSPRECOMP_MHFU_WORLD_FIELD=0, no party and no kill;
            # PSPRECOMP_MHFU_FIELD_SEEN=0, the monster never hits them.
            Name     = 'field_party'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,220,3'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99'; PSPRECOMP_MHFU_FIELD_LOG = '600' }
            ShotAt   = @(13500, 15500)
            Expect   = @("this quest's monster is party 0's: health 52 of 240", 'party 0 in area 99, 3 of them, fighting', 'hunter \d+ strikes for \d+ at part \d', 'is hit \(attack [0-9A-F]{4}\)',
                         'party 0 has slain a low rank Giadrome in the Snowy Mountains: slain, with another hunter there.*the player watched',
                         "(?s)(hunter \d puts the weapon away.*?){3}", '(?s)(hunter \d has the weapon in the hand.*?){3}',
                         # The large creatures' round shadows, on this map's patches of snow too (since 2026-12-29).
                         # Control PSPRECOMP_MHFU_GROUND_SHADOW=0: 0 of them.
                         '[1-9]\d* round shadows laid on the ground')
            Forbid   = @('dx12 ground shadow', 'strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The quest is given up with a party on screen. The game frees its
            # objects and motions while its program still runs for the results;
            # ours must be gone by then. Control: PSPRECOMP_MHFU_FIELD_END=0,
            # they end only once the program has changed (it read freed motions).
            Name     = 'field_end'
            Stop     = 17000
            FromSave = 'save_trained'
            Script   = '@field_end_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,900,3'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99' }
            ShotAt   = @(14700, 16900)
            Expect   = @("party 0 in area 99, 3 of them, fighting[\s\S]*the game frees the quest's objects[\s\S]*the quest is over: \d bodies freed[\s\S]*task: game_task -> arcade_task")
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'task: game_task -> arcade_task[\s\S]*the quest is over: \d')
            TimeoutMin = 15
        },
        @{
            # A party that has lost to this quest's Giadrome is out again after
            # a Tigrex: the Giadrome is no longer theirs, and its death is not
            # their win. Control: PSPRECOMP_MHFU_FIELD_HUNTS=0, "party 0 has
            # slain a low rank Tigrex", which is not even on the map.
            Name     = 'field_again'
            Stop     = 15500
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,900,3'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99'
                          PSPRECOMP_MHFU_FIELD_AGAIN = '3000,5,92'; PSPRECOMP_MHFU_WORLD_TEST = '15200:kill=77' }
            ShotAt   = @(15400)
            Expect   = @("this quest's monster is party 0's: health 216 of 240", 'party 0 is on another hunt now, after a low rank Tigrex', 'Giadrome #1 was slain')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'slain a low rank Tigrex')
            TimeoutMin = 15
        },
        @{
            # A party after a Giadrome where this region's is dead: the game's
            # own is kept out of the field, and is not theirs to slay there.
            # Control: PSPRECOMP_MHFU_FIELD_HUNTS=0, it is, out of anyone's sight.
            Name     = 'field_dead'
            Stop     = 12700
            FromSave = 'save_lwdead'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,900,3' }
            ShotAt   = @(12600)
            Expect   = @('Giadrome of Snowy Mountains North is dead: none in the field here', 'party 0 is on this map, after a low rank Giadrome')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', "this quest's monster is party 0's")
            TimeoutMin = 15
        },
        @{
            # The player goes through the four regions while a party is at
            # North's Giadrome (40% left): the others' have all their health,
            # and back in North it is theirs again, of 240. Control:
            # PSPRECOMP_MHFU_FIELD_HUNTS=0, every region's Giadrome is cut down
            # to the party's figure.
            Name     = 'field_regions'
            Stop     = 13100
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@village_gate_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,400,3'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '11700:T:6;11740:Enter:6;11900:T:6;11940:Enter:6;12100:T:6;12140:Enter:6;12300:T:6;12340:Enter:6' }
            ShotAt   = @(13000)
            Expect   = @("this quest's monster is party 0's: health 96 of 240[\s\S]*party 0 and its monster stay in the region the player left[\s\S]*travelled from Snowy Mountains West to Snowy Mountains North[\s\S]*this quest's monster is party 0's: health \d\d of 240")
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'Giadrome #[234] wounded')
            TimeoutMin = 15
        },
        @{
            # The same monster caught by the player with a party there: the hunt
            # autopilot lays Shock Traps by it, the bar goes to the Tranq Bombs
            # once it is trapped (a byte of the monster), and two of them put it
            # to sleep. The hunters hold back then, the game counts a capture,
            # and that is the party's win. Control: PSPRECOMP_MHFU_CAPTURES=0,
            # a hunter's next blow wakes it and nothing is caught.
            # About one fight in three the monster never steps on the trap (LEARNINGS
            # 2026-12-24, "field_capture is a matter of luck"): on a failure, run it with
            # other starts (-Env @{PSPRECOMP_HUNT='13040'}) before looking for a fault.
            Name     = 'field_capture'
            Stop     = 21500
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '8'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,250,0'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99'
                          PSPRECOMP_MHFU_POUCH = '79:3,74:9'; PSPRECOMP_CTRL_STEPS = '0x090BDCA2.8=5:0x100>0x2000:50'; PSPRECOMP_MHFU_FIELD_LOG = '0'
                          PSPRECOMP_HUNT = '12620'; PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_HUNT_RANGE = '260'; PSPRECOMP_HUNT_ATTACK = '0x8000'; PSPRECOMP_HUNT_CARVE = '0x2000'; PSPRECOMP_HUNT_SHEATHE = '0' }
            ShotAt   = @(14000, 15500, 17000)
            Expect   = @('trap 5, hit by \d+, drugged \d+ of 100, state 1', 'monster [0-9A-F]+ \(kind 77\) is captured, health [1-9]', 'Giadrome #\d+ was captured in Snowy Mountains',
                         'party 0 has captured a low rank Giadrome in the Snowy Mountains: caught by the player, with them there.*the player helped')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'has slain a low rank Giadrome')
            TimeoutMin = 15
        },
        @{
            # MODS in the Game Menu: a click on it opens the page, clicks and keys
            # turn both mods round and back again, Esc leaves it; then up to CONTINUE
            # and into the village, so the menu's own lines still start what they name.
            # Control: PSPRECOMP_MHFU_MODS_DIR=0, the game's own menu of six.
            Name     = 'mods_menu'
            Stop     = 6200
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;3300:0x10;3360:0x10;3420:0x10;3600:0x4000;4100:0x4000;4500:0x4000;4900:0x4000;5300:0x4000'
            Files    = @{ '{runs}\mods_test\living_world\mod.ini' = "active = no`n"; '{runs}\mods_test\modern_controls\mod.ini' = "active = yes`n" }
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_MODS_DIR = '{runs}\mods_test'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '2150:Click@0.5,0.675:0;2400:Click@0.5,0.255:0;2600:Click@0.5,0.35:0;2750:Enter:4;2850:Up:4;2950:Right:4;3100:Esc:4' }
            ShotAt   = @(2300, 2700, 3200, 6100)
            Expect   = @('\[mods\] active: modern_controls; inactive: living_world', '\[lighting\] original'
                         '(?s)the page is open.*living_world active from the next start.*modern_controls inactive from the next start.*modern_controls active from the next start.*living_world inactive from the next start.*the page is closed.*demo_task -> (edit|lobby|cont)_task')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'cannot write', 'starting the game again', 'not the menu this knows')
            TimeoutMin = 5
        }
        @{
            # The language screen: the word under the pointer lights up and a click
            # takes it. Until 2026-12-25 a click there pressed Down: Italiano gave
            # French (run lang_old).
            Name     = 'language_click'
            Stop     = 620
            FromSave = 'save_trained'
            Script   = '1:0'
            Env      = @{ PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '300:Hover@0.5,0.65:0;360:Hover@0.5,0.35:0;420:Click@0.5,0.8:0' }
            ShotAt   = @(340, 400, 610)
            Expect   = @('language 3\s[\s\S]*language 1\s[\s\S]*language 4, taken[\s\S]*language screen went with choice 4')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 4
        }
        @{
            # The shop with the mouse alone: a click on Buy (an arrow and slabs, no
            # bar), then the pointer down the list and up again, a row a frame, and
            # a click on the fourth. Behind "How many" the list takes nothing, not even
            # a click (which would have answered). Beside the list: nothing; the page
            # arrow turns the page. Control: PSPRECOMP_MHFU_MENU_MOUSE=0.
            Name     = 'list_mouse'
            Stop     = 8200
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6800:0x4000'
            Walk     = '4000@10300,11150;11120,9260'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '6950:Hover@0.8,0.43:0;7010:Click@0.8,0.16:0;7300:Hover@0.75,0.61:0;7400:Hover@0.75,0.26:0;7500:Click@0.75,0.38:0;7600:Hover@0.75,0.61:0;7650:Click@0.75,0.20:0;7670:Click@0.476,0.20:0;7690:Click@0.476,0.20:0;7710:Click@0.476,0.32:0;7750:Esc:4;7800:Hover@0.2,0.7:0;7830:Click@0.2,0.7:0;7870:Click@0.892,0.143:0;7990:Hover@0.75,0.61:0;8100:Click@0.892,0.143:0' }
            ShotAt   = @(7000, 7200, 7360, 7460, 7705, 7740, 7860, 7970, 8180)
            Expect   = @('hover row 2 of 3, at 0\s[\s\S]*stops at row 2\s[\s\S]*stops at row 0, taken[\s\S]*hover row 7 of 8, at 0\s[\s\S]*stops at row 7\s[\s\S]*stops at row 1\s[\s\S]*stops at row 3, taken[\s\S]*how many: nothing there[\s\S]*how many: more\s[\s\S]*how many: more\s[\s\S]*how many: fewer\s[\s\S]*page arrow 1\s[\s\S]*stops at row 7\s[\s\S]*page arrow 1')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The player's keys where the game shows a button, and the armour's
            # model with the mouse: the Helmet list of Armorcraft; F shows the
            # model, the left button turns it (86 pixels, 1.38 radians), a hand
            # over the list leaves it open, the wheel makes it 1.52 times as big,
            # Esc closes it and stays in the list, and with it open again a click
            # on the second row goes there without buying. E asks for it; No, taken
            # with a long F, leads back to the list and must not open the model
            # (a third "open" fails). R sends square (Info).
            # Controls: PSPRECOMP_MHFU_KEY_CAPS=0, PSPRECOMP_MHFU_MENU_KEYS=0 and
            # PSPRECOMP_MHFU_MODEL_VIEWER=0 each fail.
            # The village behind the model keeps its shadows: as many pictures shaded as lit, counted after the last
            # look at one. Control: the build before 2026-12-28 01:20.
            Name     = 'key_caps'
            Stop     = 12000
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6600:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000;7600:0x4000;7800:0x4000;8000:0x4000;8200:0x4000;8400:0x4000;8600:0x4000;8740:0x40;8800:0x4000;9000:0x4000;9200:0x4000'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_CONTROLS_LOG = '1'
                          PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'; PSPRECOMP_MHFU_LIGHTING = 'cinematic'
                          PSPRECOMP_MHFU_BOX = '201:20,202:20,203:20,204:20,292:20,289:20,290:20,298:20'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '9700:F:6;9850:MDown@0.22,0.65:0;9860:MMove@0.30,0.65:0;9870:MMove@0.40,0.65:0;9880:MUp@0.40,0.65:0;9900:MMove@0.75,0.50:0;9920:MWheel@3:0;10050:Esc:6;10150:F:6;10330:Click@0.75,0.26:0;10400:E:6;10500:D:6;10560:F:30;10660:R:6' }
            ShotAt   = @(9680, 10020, 10320, 10390, 10640, 10730)
            Expect   = @('\[model-viewer\] closed(?![\s\S]*model-viewer\] open)[\s\S]*\[lighting\] lit ([1-9]\d*), shaded \1,', 'sprite 0x09A84358 button 3: key 0x52 R', 'sprite 0x09A843F8 button 5: key 0x58 X', 'text 0x08892134 button 7: key 0x46 F'
                         'menu buttons 0x0001 \(a model to look at\)[\s\S]*\[model-viewer\] open[\s\S]*drawn turned[\s\S]*turned to 1\.38, tilted 0\.00[\s\S]*1\.52 times as big[\s\S]*\[model-viewer\] closed[\s\S]*\[model-viewer\] open[\s\S]*\[model-viewer\] closed(?![\s\S]*model-viewer\] open)[\s\S]*stops at row 1\s[\s\S]*menu buttons 0x0020[\s\S]*menu buttons 0x4000[\s\S]*menu buttons 0x8000')
            Forbid   = @('row 1, taken', 'Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The view goes where the mouse goes, at once: in Pokke, then on a hunt.
            # On the hunt all 21 x 0.05 radians stay (29127 + 10951), also with the
            # tent and the cliff behind the eye, and while he runs.
            # Controls: PSPRECOMP_MHFU_MOUSE_SMOOTH=1, the glide of before 2026-12-25;
            # PSPRECOMP_MHFU_CAMERA_HOLD=0, the game turns the view back to 33225.
            Name     = 'mouse_camera'
            Stop     = 14020
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@keys_walk.txt'
            Files    = @{ '{runs}\mouse_camera.look' = "0.05 0.01 4220 4200`n0.05 0.01 13720 13700" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_LOOK_FILE = '{runs}\mouse_camera.look'
                          PSPRECOMP_MHFU_CAMERA_LOG = '20'; PSPRECOMP_MHFU_LOG_POS = '40'; PSPRECOMP_MHFU_KEY_SCRIPT = '13800:w:150' }
            ShotAt   = @(13690, 13730, 13940)
            Expect   = @('vblank 42\d\d: the view is with the mouse', 'vblank 137\d\d: the view is with the mouse', 'vblank=1376\d \S+ yaw target 400\d\d current 400', 'vblank=1400\d \S+ yaw target 400\d\d current 400')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'behind the mouse', 'the game turn')
            TimeoutMin = 20
        }
        @{
            # Blows go where the camera looks. He runs at the camera, LShift
            # held, and a click brings the sword out half a circle round, toward the view;
            # the next blow goes a quarter off, with A held. Then the shield: it
            # turns with the mouse while it is up, on the spot. LShift with the weapon out does nothing.
            # Control PSPRECOMP_MHFU_ATTACKS_TO_VIEW=0: he strikes where he ran.
            Name     = 'attack_view'
            Stop     = 18000
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@elderquest_walk.txt'
            Files    = @{ '{runs}\attack_view.look' = "0.02 0 17660 17600" }
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_MHFU_GEAR = '5:158'; PSPRECOMP_MHFU_CONTROLS_LOG = '1'
                          PSPRECOMP_LOOK_FILE = '{runs}\attack_view.look'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '16660:s:100;16680:LShift:80;16730:Mouse1:6;16950:a:120;17000:Mouse1:6;17200:LShift:60;17400:Mouse2:400' }
            ShotAt   = @(16725, 16760, 17500, 17760)
            Expect   = @('to view: swing 1010, facing 16384, view 49152[\s\S]*motion 1010 -> 1404, facing 49\d\d\d[\s\S]*to view: swing 1401, facing (0|65\d\d\d|\d{1,3}), view 49152[\s\S]*motion 1401 -> 1001, facing 49\d\d\d[\s\S]*motion 1005 -> 1006, facing 49152[\s\S]*motion 1006 -> 1007, facing 61877')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'motion 1001 -> 1005, facing \d+, frame 172')
            TimeoutMin = 20
        }
        @{
            # A click on No in "OK? [Yes] - No": the red word goes to No and the
            # money stays. Control: PSPRECOMP_MHFU_MENU_ANSWER=0.
            Name     = 'click_no'
            Stop     = 8000
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000'
            Walk     = '4000@10300,11150;11120,9260'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LOG_ZENNY = '1'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.469,0.325:0;7800:Click@0.80,0.26:0' }
            ShotAt   = @(7590, 7780)
            Expect   = @('click step=1 target=0.469,0.325 box=1 0.444444')
            Forbid   = @('Missing HLE import', 'Missing AOT', '\[mhfu\] zenny: 257 -> 237')
            TimeoutMin = 10
        }
        @{
            # The item box's grid under the mouse: a click takes the square it
            # is on, third in the first row; the list that opens then gets the pointer.
            # Control: PSPRECOMP_MHFU_BOX_MOUSE=0.
            Name     = 'box_mouse'
            Stop     = 8250
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u7520;b64;u7600;b16384;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7720:Hover@0.92,0.16:0;7820:Hover@0.669,0.17:0;7920:Click@0.669,0.17:0;8060:Hover@0.92,0.16:0' }
            ShotAt   = @(7800, 7900, 8040, 8240)
            Expect   = @('\[click-nav\] direct click 0.669,0.17 press 0x4000')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Dressing with the mouse alone: the list before the grid still takes its click;
            # a square asks, the same square again puts the sword on, "Confirm" the jacket,
            # "Cancel" leaves the mittens. The info's arrow turns nothing while the skills are
            # shown. Then the item box, which a change of gear had left deaf to the pointer.
            # Controls: PSPRECOMP_MHFU_BOX_MOUSE=0, and the build before 2026-12-30.
            Name     = 'equip_mouse'
            Stop     = 9120
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.33:0;7720:Click@0.5,0.265:0;7860:Click@0.085,0.352:0;7940:Click@0.085,0.352:0;8040:Click@0.127,0.41:0;8120:Click@0.27,0.18:0;8240:Click@0.17,0.41:0;8300:Click@0.40,0.18:0;8380:R:6;8440:Hover@0.21,0.352:0;8500:Click@0.965,0.86:0;8560:R:6;8620:Esc:6;8720:Esc:6;8820:Click@0.2,0.21:0;8960:Hover@0.669,0.17:0;9040:Click@0.669,0.17:0' }
            ShotAt   = @(8030, 8230, 8370, 9110)
            Expect   = @('direct click 0.085,0.352 press 0x4000[\s\S]*direct click 0.085,0.352 press 0x4000[\s\S]*direct click 0.127,0.41 press 0x4000[\s\S]*direct click 0.27,0.18 press 0x4000[\s\S]*direct click 0.17,0.41 press 0x4000[\s\S]*direct click 0.4,0.18 press 0x2000[\s\S]*direct click 0.965,0.86 press 0x0\s[\s\S]*direct click 0.669,0.17 press 0x4000')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Equipment sets with the mouse alone: the next set and back, a weapon and a jacket
            # for the first, the info's own page arrow beside the list, a blank row (nothing),
            # a click on the skills lying over the parts (nothing: "Register" is under them),
            # "Register", No under the pointer and then Yes taken, a click beside the words
            # (nothing), and, one step back and no further, the set put on from the other line.
            # Controls: PSPRECOMP_MHFU_BOX_MOUSE=0, and the build before 2026-12-30.
            Name     = 'set_mouse'
            Stop     = 9490
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.33:0;7720:Click@0.5,0.385:0;7850:Click@0.985,0.05:0;7920:Click@0.483,0.05:0;7990:Click@0.7,0.2:0;8070:R:6;8140:Click@0.965,0.949:0;8200:R:6;8260:Click@0.15,0.49:0;8340:Click@0.7,0.235:0;8410:Click@0.15,0.86:0;8470:Click@0.15,0.42:0;8530:R:6;8580:R:6;8630:Click@0.7,0.475:0;8690:R:6;8750:Click@0.7,0.475:0;8820:Hover@0.293,0.23:0;8880:Click@0.2,0.6:0;8940:Hover@0.2,0.23:0;9000:Click@0.293,0.23:0;9080:Esc:6;9170:Click@0.5,0.325:0;9290:Click@0.7,0.2:0;9370:Click@0.2,0.23:0' }
            ShotAt   = @(7910, 8190, 8330, 8460, 8520, 8680, 8810, 8870, 9070, 9360, 9480)
            Expect   = @('direct click 0.985,0.05 press 0x20[\s\S]*direct click 0.483,0.05 press 0x80[\s\S]*direct click 0.7,0.2 press 0x4000[\s\S]*direct click 0.965,0.949 press 0x200[\s\S]*direct click 0.15,0.49 press 0x4000[\s\S]*direct click 0.7,0.235 press 0x4000[\s\S]*direct click 0.15,0.86 press 0x0\s[\s\S]*direct click 0.15,0.42 press 0x4000[\s\S]*direct click 0.7,0.475 press 0x0\s[\s\S]*direct click 0.7,0.475 press 0x4000[\s\S]*direct click 0.2,0.6 press 0x0\s[\s\S]*direct click 0.293,0.23 press 0x4000[\s\S]*direct click 0.7,0.2 press 0x4000[\s\S]*direct click 0.2,0.23 press 0x4000')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The rest of the item box with the mouse alone: two Earth Crystals out (the number's
            # arrows, and the number itself for done), put in again; two sold for Yes; for a sword
            # No, then the page of its info turned, and a click on the grid behind (nothing); two
            # pieces of equipment change places.
            # Control: PSPRECOMP_MHFU_BOX_MOUSE=0.
            Name     = 'sell_mouse'
            Stop     = 10960
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u11000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.21:0;7720:Click@0.61,0.17:0;7820:Click@0.85,0.27:0;7920:Click@0.49,0.17:0;7980:Click@0.49,0.17:0;8040:Click@0.49,0.29:0;8100:Click@0.49,0.232:0;8180:E:6;8260:Esc:6;8340:Click@0.2,0.15:0;8440:C:6;8520:Click@0.93,0.795:0;8580:Click@0.93,0.905:0;8640:Click@0.93,0.795:0;8700:Click@0.93,0.85:0;8800:E:6;8900:Esc:6;9060:Click@0.2,0.444:0;9180:Click@0.45,0.38:0;9310:Click@0.61,0.17:0;9410:Click@0.49,0.17:0;9470:Click@0.2,0.8:0;9530:Click@0.49,0.232:0;9630:Click@0.2,0.29:0;9740:Esc:6;9820:Click@0.45,0.44:0;9950:Click@0.61,0.17:0;10040:Click@0.293,0.29:0;10120:R:6;10190:Click@0.95,0.79:0;10250:Click@0.61,0.17:0;10310:R:6;10370:Esc:6;10450:Esc:6;10530:Click@0.2,0.386:0;10650:Click@0.45,0.38:0;10780:Click@0.61,0.17:0;10860:Click@0.669,0.17:0' }
            ShotAt   = @(7910, 8090, 8170, 8430, 8570, 8690, 8790, 8890, 9400, 9620, 9730, 10030, 10110, 10240, 10300, 10770, 10940)
            Expect   = @('direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.49,0.17 press 0x10\s[\s\S]*direct click 0.49,0.17 press 0x10\s[\s\S]*direct click 0.49,0.29 press 0x40\s[\s\S]*direct click 0.49,0.232 press 0x4000\s[\s\S]*direct click 0.93,0.795 press 0x10\s[\s\S]*direct click 0.93,0.905 press 0x40\s[\s\S]*direct click 0.93,0.795 press 0x10\s[\s\S]*direct click 0.93,0.85 press 0x4000\s[\s\S]*direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.49,0.17 press 0x10\s[\s\S]*direct click 0.2,0.8 press 0x0\s[\s\S]*direct click 0.49,0.232 press 0x4000\s[\s\S]*direct click 0.2,0.29 press 0x4000\s[\s\S]*direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.293,0.29 press 0x4000\s[\s\S]*direct click 0.95,0.79 press 0x20\s[\s\S]*direct click 0.61,0.17 press 0x0\s[\s\S]*direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.669,0.17 press 0x4000\s')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # "Sort?" lies over the equipment grid: No, by a click, leaves the box as it was, and
            # the grid takes clicks again. Control: none of its own (the build of 2026-12-30 14:05
            # had the click on No do nothing, and one on a square say Yes).
            Name     = 'sort_mouse'
            Stop     = 8260
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.33:0;7720:Click@0.5,0.265:0;7860:Tab:6;7960:Click@0.33,0.18:0;8120:Click@0.127,0.41:0' }
            ShotAt   = @(7950, 8110, 8240)
            Expect   = @('click step=1 target=0.33,0.18[\s\S]*direct click 0.127,0.41 press 0x4000')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Attaching decorations with the mouse: the grid's pages and a piece under the
            # pointer, a page of its info, a click on the text (nothing), then a piece with
            # room for one, and beside the jewel to put on its pages, one on and one back.
            # Control: PSPRECOMP_MHFU_MENU_MOUSE=0.
            Name     = 'jewel_mouse'
            Stop     = 10120
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6600:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000;7600:0x4000;7800:0x4000;8000:0x4000;8200:0x4000;8400:0x4000;8600:0x4000'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '8760:S:6;8800:S:6;8860:E:6;9000:S:6;9060:E:6;9200:Hover@0.575,0.22:0;9270:Click@0.77,0.04:0;9340:Click@0.59,0.04:0;9410:R:6;9480:Click@0.95,0.757:0;9550:Click@0.6,0.3:0;9610:R:6;9680:Click@0.665,0.224:0;9820:R:6;9920:Click@0.95,0.478:0;10020:Click@0.84,0.478:0'
                          PSPRECOMP_MHFU_BOX = '944:3,945:3,946:3,947:3,950:3,951:3' }
            ShotAt   = @(9260, 9330, 9470, 9540, 9600, 9670, 9810, 9910, 10010, 10110)
            Expect   = @('info page on[\s\S]*direct click 0.6,0.3 press 0x0[\s\S]*piece 13\s[\s\S]*info page on[\s\S]*info page back')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Improving a piece with the mouse: the grid's pages, a page of the first piece's info,
            # then another piece, which asks "Improve this piece?" (the pointer slides on to the
            # next one a moment later: the jacket must stay, not the mittens).
            # Control: PSPRECOMP_MHFU_MENU_MOUSE=0.
            Name     = 'improve_mouse'
            Stop     = 9760
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6600:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000;7600:0x4000;7800:0x4000;8000:0x4000;8200:0x4000;8400:0x4000;8600:0x4000'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '8760:S:6;8860:E:6;9000:S:6;9080:E:6;9240:Click@0.77,0.04:0;9320:Click@0.59,0.04:0;9400:R:6;9480:Click@0.95,0.757:0;9560:R:6;9640:Click@0.62,0.224:0;9641:Hover@0.665,0.224:0' }
            ShotAt   = @(9310, 9390, 9470, 9550, 9630, 9750)
            Expect   = @('info page on[\s\S]*piece 12\s')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The smithy's skills page has pages of its own for a hunter in five odd pieces: on, on
            # and back with its arrows, and a click on the names (nothing).
            # Control: PSPRECOMP_MHFU_MENU_MOUSE=0.
            Name     = 'skill_mouse'
            Stop     = 10130
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6600:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000;7600:0x4000;7800:0x4000;8000:0x4000;8200:0x4000;8400:0x4000;8600:0x4000;8740:0x40;8800:0x4000;9000:0x4000;9200:0x4000'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'; PSPRECOMP_MHFU_GEAR = '0:2,1:1,2:229,3:4,4:23'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '9650:R:6;9730:R:6;9810:Click@0.985,0.135:0;9890:Click@0.985,0.135:0;9970:Click@0.485,0.135:0;10050:Click@0.7,0.6:0' }
            ShotAt   = @(9800, 9880, 9960, 10040, 10120)
            Expect   = @('info page on[\s\S]*info page on[\s\S]*info page back[\s\S]*direct click 0.7,0.6 press 0x0')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # Combining out of the box with the mouse: the grid is Take Out's, for the first
            # thing and for the second. Control: PSPRECOMP_MHFU_BOX_MOUSE=0.
            Name     = 'combine_mouse'
            Stop     = 8090
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u9000'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.27:0;7720:Hover@0.669,0.17:0;7790:Click@0.61,0.17:0;7890:Hover@0.73,0.17:0;7960:Click@0.669,0.17:0' }
            ShotAt   = @(7780, 7880, 7950, 8070)
            Expect   = @('direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.669,0.17 press 0x4000\s')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The skills beside the equipment with the mouse (five odd pieces have five pages of
            # them); a worn piece cannot be sold, and a click anywhere takes that away; an item
            # taken out twice, the second time with some in the bag already, after which the
            # grid still takes a click; and put in twice.
            # Control: PSPRECOMP_MHFU_BOX_MOUSE=0.
            Name     = 'take_mouse'
            Stop     = 11150
            FromSave = 'save_cleared1'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Walk     = '4000@10300,11150;9640,10440;b32768;u6500;2100,1300;u7300;b32768;u12500'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'; PSPRECOMP_MHFU_BOX = '202:20,203:5,204:3,289:2,290:1,292:9,298:2,340:4,382:6,163:9,177:5'; PSPRECOMP_MHFU_GEAR = '0:2,1:1,2:229,3:4,4:23'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '7600:Click@0.2,0.33:0;7720:Click@0.5,0.265:0;7860:R:6;7940:Click@0.985,0.05:0;8020:Click@0.985,0.05:0;8100:Click@0.485,0.05:0;8180:R:6;8260:Esc:6;8360:Esc:6;8460:Click@0.2,0.444:0;8580:Click@0.45,0.44:0;8720:Click@0.589,0.18:0;8800:Click@0.2,0.7:0;8880:Click@0.669,0.17:0;8960:Esc:6;9040:Esc:6;9140:Esc:6;9240:Click@0.2,0.21:0;9380:Click@0.61,0.17:0;9480:Click@0.85,0.27:0;9580:Click@0.49,0.17:0;9660:Click@0.49,0.232:0;9760:E:6;9860:Click@0.61,0.17:0;9960:Click@0.49,0.17:0;10040:Click@0.49,0.232:0;10140:E:6;10240:Click@0.669,0.17:0;10340:Esc:6;10420:Esc:6;10520:Click@0.2,0.15:0;10640:C:6;10740:Click@0.93,0.85:0;10860:E:6;10960:C:6;11060:Click@0.93,0.795:0' }
            ShotAt   = @(7930, 8010, 8090, 8170, 8790, 8870, 8950, 9650, 9750, 9850, 10030, 10130, 10230, 10330, 10730, 10950, 11140)
            Expect   = @('direct click 0.985,0.05 press 0x200\s[\s\S]*direct click 0.985,0.05 press 0x200\s[\s\S]*direct click 0.485,0.05 press 0x100\s[\s\S]*direct click 0.589,0.18 press 0x4000\s[\s\S]*direct click 0.2,0.7 press 0x4000\s[\s\S]*direct click 0.669,0.17 press 0x4000\s[\s\S]*direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.49,0.17 press 0x10\s[\s\S]*direct click 0.49,0.232 press 0x4000\s[\s\S]*direct click 0.61,0.17 press 0x4000\s[\s\S]*direct click 0.49,0.17 press 0x10\s[\s\S]*direct click 0.49,0.232 press 0x4000\s[\s\S]*direct click 0.669,0.17 press 0x4000\s[\s\S]*direct click 0.93,0.85 press 0x4000\s[\s\S]*direct click 0.93,0.795 press 0x10\s')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # What the smithy says about a helmet, with the mouse: the arrows of both halves
            # turn its pages, a click on the text does nothing. E asks, and a click on No
            # answers: only then does an arrow turn a page again (the fourth).
            # Controls: PSPRECOMP_MHFU_MENU_MOUSE=0, and the build before 2026-12-30.
            Name     = 'info_mouse'
            Stop     = 10520
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;5000:0x4000;5200:0x4000;5400:0x4000;5600:0x4000;5800:0x4000;6000:0x4000;6200:0x4000;6400:0x4000;6600:0x4000;6800:0x4000;7000:0x4000;7200:0x4000;7400:0x4000;7600:0x4000;7800:0x4000;8000:0x4000;8200:0x4000;8400:0x4000;8600:0x4000;8740:0x40;8800:0x4000;9000:0x4000;9200:0x4000'
            Walk     = '4000@10300,11150;11365,9415'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WINDOW = '1'; PSPRECOMP_INPUT_DIAG = '1'
                          PSPRECOMP_MHFU_ZENNY = '50000'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_BOX = '201:20,202:20,203:20,204:20,292:20,289:20,290:20,298:20'
                          PSPRECOMP_MHFU_KEY_SCRIPT = '9620:S:6;9700:R:6;9800:Click@0.95,0.92:0;9870:Click@0.95,0.48:0;9940:Click@0.84,0.92:0;10010:Click@0.7,0.7:0;10080:E:6;10200:Click@0.436,0.327:0;10400:Click@0.95,0.92:0' }
            ShotAt   = @(9860, 9930, 10000, 10070, 10190, 10390, 10510)
            Expect   = @('info page on[\s\S]*info page on[\s\S]*info page back[\s\S]*direct click 0.7,0.7 press 0x0[\s\S]*click step=0 target=0.436[\s\S]*info page on')
            Forbid   = @('Missing HLE import', 'Missing AOT')
            TimeoutMin = 10
        }
        @{
            # The same party with a bow, a light and a heavy bowgun: the game's
            # own arrows and bullets, from the hunters and into the monster.
            # The bow's twelve hits are the point: with the arrow's owner
            # looked up as the player (as it was at first) an archer hit 2 of 10
            # (run ar_a, against 43 of 44 in ar_b).
            Name     = 'field_ranged'
            Stop     = 16500
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,600,8'; PSPRECOMP_MHFU_FIELD_CLASS = '10,1,5'
                          PSPRECOMP_RTC_FIXED = '1800000000'   # the game's dice follow the clock: 9 to 25 hits by the time of day
                          PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99' }
            ShotAt   = @(13000, 14000)
            Expect   = @('hunter 1 of party 0 is on this map: .*weapon class 10', "(?s)(hunter 1's shot hits for .*?){12}", "(?s)(hunter 2's shot hits for .*?){6}", "(?s)(hunter 3's shot hits for .*?){6}")
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'strikes for')
            TimeoutMin = 15
        },
        @{
            # Three masters (skill 95 of 100) against the Giadrome, whose moves
            # the program learnt by itself (mhfu_moves.inc): they roll from its
            # attacks and are hit fewer than fifteen times (0 to 10 in seven runs of 2026-12-24, 23 in two of the control). In the same 85 seconds beginners (FIELD_SKILL=10) are hit
            # 19 times, and with PSPRECOMP_MHFU_FIELD_READ=0, the control, 27.
            Name     = 'field_read'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,1000,8'; PSPRECOMP_MHFU_FIELD_CLASS = '4,0,7'
                          PSPRECOMP_MHFU_FIELD_SKILL = '95'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99' }
            ShotAt   = @(13500, 15500)
            Expect   = @('party 0 in area 99, 3 of them, fighting', "(?s)(hunter \d rolls from \d+ at .*?){12}")
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', "(?s)(hunter \d is hit \(attack.*?){15}")
            TimeoutMin = 15
        },
        @{
            # They run up a ledge of 200 units and down again: up by the hands,
            # down with a jump (PSPRECOMP_MHFU_FIELD_LEDGE=0, the control, has
            # neither: they slide).
            Name     = 'field_ledge'
            Stop     = 14000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,600,8'; PSPRECOMP_MHFU_FIELD_RUN = '15330,0,8180;15760,200,7660'
                          PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99' }
            ShotAt   = @(13500)
            Expect   = @('hunter 1 climbs a ledge of 200', 'hunter 2 climbs a ledge of 200', 'hunter 3 climbs a ledge of 200', "(?s)(hunter \d jumps down a ledge of 200.*?){3}")
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 15
        },
        @{
            # The same party with the monster at 60%, and the hunt autopilot
            # fights it too: the hunters remember that the player helped.
            Name     = 'field_help'
            Stop     = 22000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_party_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,600,3'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99'
                          PSPRECOMP_HUNT = '13000'; PSPRECOMP_HUNT_KIND = '77'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_LOG = '1000' }
            ShotAt   = @(15000)
            Expect   = @('party 0 in area 99, 3 of them, fighting', 'party 0 has slain a low rank Giadrome.*the player helped')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'the player watched', 'the player left')
            TimeoutMin = 20
        },
        @{
            # A big monster, in the Desert by night: its areas have other
            # numbers than by day, and where it can be hit is listed in its own
            # overlay (above 0x09D00000). The hunt autopilot only leads the
            # player there (no attack).
            Name     = 'field_monoblos'
            Stop     = 28000
            FromSave = 'save_cleared36'
            Script   = '@monoblos_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '4,142,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '15700'; PSPRECOMP_HUNT_KIND = '26'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(27000)
            Expect   = @('monster is party 0''s: health \d+ of \d{4}', 'party 0 in area 48, 3 of them, fighting', 'hunter \d (is hit|blocks)', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The same with a Monoblos that one hit fells: the party cheers and goes home by
            # the exit on the way to the camp (mhfu_maps). Before 2026-12-26 they looked for one
            # straight to the camp and, where there is none, took the farthest from the player
            # (here the same one: the rule itself is checked in guild_test).
            # (30000 once ended the run four seconds after the kill, 2026-12-28.)
            Name     = 'field_return'
            Stop     = 36000
            FromSave = 'save_cleared36'
            Script   = '@monoblos_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '4,142,500,9'; PSPRECOMP_MHFU_MONSTER_HP = '60'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '15700'; PSPRECOMP_HUNT_KIND = '26'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_RANGE = '250'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26300)
            Expect   = @("the player's quest is cleared on map 1, 0 big ones, a party brought it down: no road opens by it", 'party 0 has slain a low rank Monoblos in the Desert', 'hunter \d goes back to camp from area 48, to area 143 at \(26\d\d, 2\d\d\d\)')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'that opens the road', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The player alone fells a Monoblos (one hit) and clears the quest: the
            # road from the Desert is open. Control: field_return, where a party
            # fells it and tells of it: no road opens by the player.
            # (The autopilot looks for it, so the kill comes at 26000 to 29000, once after 30000.)
            Name     = 'road_player'
            Stop     = 36000
            FromSave = 'save_cleared36'
            Script   = '@monoblos_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '11'; PSPRECOMP_MHFU_MONSTER_HP = '60'
                          PSPRECOMP_HUNT = '15700'; PSPRECOMP_HUNT_KIND = '26'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_RANGE = '250'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26300)
            Expect   = @("the player's quest is cleared on map 1, 1 big ones, by the player: that opens the road")
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The hunters' request for the Monoblos in the Desert is the first card of its level:
            # taken, done (one hit) and paid as the village's own quest 10307 underneath, and over at
            # home. 10307 has to be done before: the poke. Control: PSPRECOMP_MHFU_WORLD_QUESTS=0
            # (the first card is another quest), and ask_undone.
            Name     = 'ask_cleared'
            Stop     = 47000
            FromSave = 'save_cleared36'
            Script   = '@ask_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_MONSTER_HP = '4'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:ff'
                          PSPRECOMP_HUNT = '15700'; PSPRECOMP_HUNT_KIND = '26'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_RANGE = '250'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(7200, 7420, 7700, 26300, 41000, 46900)
            Expect   = @("on the Elder's list, level 4[\s\S]*request: quest 10307 underneath\r?\n[\s\S]*quest 10307 has the hunters' words[\s\S]*the player brought down the Monoblos they had asked for[\s\S]*\[asks\] \d+ losses heard of; nothing is asked for")
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The same, but the Monoblos is after a party's hunters too and falls to them: the
            # quest is cleared and paid, the request is over, and nobody thanks the player for it.
            Name     = 'ask_party'
            Stop     = 72000
            FromSave = 'save_cleared36'
            Script   = '@ask_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_MONSTER_HP = '60'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:ff'
                          PSPRECOMP_HUNT = '15700'; PSPRECOMP_HUNT_KIND = '26'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0x1000'; PSPRECOMP_HUNT_RANGE = '250'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26300)
            Expect   = @("quest 10307 has the hunters' words[\s\S]*cleared on map 1, 0 big ones, a party brought it down[\s\S]*\[asks\] \d+ losses heard of; nothing is asked for")
            Forbid   = @('the player brought down the', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The request is taken and given back to the Elder, then the village's own 10307, the
            # seventh card now, is taken: out in the field it has the game's words, not theirs.
            Name     = 'ask_given'
            Stop     = 19500
            FromSave = 'save_cleared36'
            Script   = '@ask_given_buttons.txt'
            Walk     = '@ask_given_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:ff' }
            ShotAt   = @(10200, 13150, 13550, 15500, 16400, 19400)
            Expect   = @("(on the Elder's list, level 4[\s\S]*){2}task: lobby_task -> game_task")
            Forbid   = @("out of the gate for the hunters' request", "has the hunters' words", 'out of the gate with no quest', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The request is taken; a party tells that it has done it; the Elder is asked again and it
            # is not given back: out of the gate it is still what it was. Control: the first build with
            # requests (2026-12-26, as1), which went out on the gathering quest 10101 instead.
            Name     = 'ask_over'
            Stop     = 18000
            FromSave = 'save_cleared36'
            Script   = '@ask_over_buttons.txt'
            Walk     = '@ask_over_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE = '0'; PSPRECOMP_MHFU_GUILD_TEST = '5150:4000'
                          PSPRECOMP_MHFU_GUILD_SEED = '12'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:ff' }
            ShotAt   = @(11650, 11800, 12150, 13000, 17900)
            Expect   = @("the request is over[\s\S]*request: quest 10307 underneath\r?\n[\s\S]*quest 10307 has the hunters' words")
            Forbid   = @('10101 underneath', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The time runs out on the request: it stays on the list. Control: ask_cleared.
            Name     = 'ask_failed'
            Stop     = 24000
            FromSave = 'save_cleared36'
            Script   = '@ask_failed_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'; PSPRECOMP_MHFU_QUEST_TIME = '20'
                          PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:ff' }
            ShotAt   = @(18000, 23900)
            Expect   = @("quest 10307 has the hunters' words[\s\S]*task: game_task -> lobby_task[\s\S]*losses heard of; a Monoblos in the Desert, party 0\r?\n")
            Forbid   = @('brought down the Monoblos', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # Quest 10307 is not done yet by this one: the request is not for them, and is not on
            # the list (the first meeting is the game's). Control: ask_cleared, with the bit set.
            Name     = 'ask_undone'
            Stop     = 7300
            FromSave = 'save_cleared36'
            Script   = '@ask_buttons.txt'
            Walk     = '@monoblos_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '1,4'; PSPRECOMP_MHFU_POKE = '0x4450:00' }
            ShotAt   = @(7200)
            Expect   = @('a Monoblos in the Desert, party 0; not for this character')
            Forbid   = @("on the Elder's list", 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        },
        @{
            # The Giadrome of the region the quests go to is dead: nobody is sent after it.
            # Control: ask_alive.
            Name     = 'ask_dead'
            Stop     = 5000
            FromSave = 'save_lwdead'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '0,0'; PSPRECOMP_MHFU_POKE = '0x4428:ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff' }
            Expect   = @('a Giadrome in the Snowy Mountains, party 0; not for this character, or none is left there')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        },
        @{
            # Its control: the same with the Giadrome alive, and the request is there.
            Name     = 'ask_alive'
            Stop     = 5000
            FromSave = 'save_lwpersist'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000'
            Env      = @{ PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_GUILD_SEED = '13'; PSPRECOMP_MHFU_WORLD_QUESTS = '1'; PSPRECOMP_MHFU_WORLD_QUEST = '0,0'; PSPRECOMP_MHFU_POKE = '0x4428:ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff' }
            Expect   = @('a Giadrome in the Snowy Mountains, party 0\r?\n')
            Forbid   = @('none is left there', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 10
        },
        @{
            # A monster that lives on two maps: the Daimyo Hermitaur in the Jungle by night
            # (quest 10206), a party after it there. The hunt autopilot only leads the player
            # to it. Control: the build before (a26ef5b), where nobody of the guild is ever on
            # this map. (Who goes where of itself: several_maps in guild_test.)
            Name     = 'field_jungle'
            Stop     = 29000
            FromSave = 'save_cleared27'
            Script   = '@jungle_buttons.txt'
            Walk     = '@jungle_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '1,113,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '15780'; PSPRECOMP_HUNT_KIND = '48'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(20000, 24000, 28000)
            Expect   = @('party 0 is on this map, after a \w+ rank Daimyo Hermitaur in the Jungle', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The same in the Swamp by night, after a Khezu. Control: the build before (a26ef5b).
            Name     = 'field_swamp'
            Stop     = 29000
            FromSave = 'save_cleared52'
            Script   = '@swamp_buttons.txt'
            Walk     = '@swamp_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '3,155,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '16100'; PSPRECOMP_HUNT_KIND = '15'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(20000, 24000, 28000)
            Expect   = @('party 0 is on this map, after a \w+ rank Khezu in the Swamp', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Velocidrome (since 2026-12-26), in the Jungle by day.
            Name     = 'field_velocidrome'
            Stop     = 34000
            FromSave = 'save_cleared6'
            Script   = '@velocidrome_buttons.txt'
            Walk     = '@velocidrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '6,117,1000,4'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '20520'; PSPRECOMP_HUNT_KIND = '27'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26000, 29000, 33000)
            Expect   = @('party 0 is on this map, after a \w+ rank Velocidrome in the Jungle', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # A party that only passes through an area without a large monster stops at a
            # plant on its way: all three gather there, wait for the last, and go on.
            # They walk, side by side. Controls: PSPRECOMP_MHFU_FIELD_STOPS=0 (nobody gathers),
            # PSPRECOMP_MHFU_FIELD_TOOLS=0 (they do, but nobody mines),
            # PSPRECOMP_MHFU_FIELD_GROUP=0 (at a run, one behind the other, as before 2026-12-29).
            Name     = 'field_gathering'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '200:0x4000;700:0x8;1100:0x4000;1500:0x8;1900:0x4000;2400:0x4000;2800:0x4000;3200:0x4000;3600:0x4000;7000:0x8000;7100:0x0040;7500:0x4000'
            Walk     = '@roamplace_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10109'; PSPRECOMP_MHFU_HUNTER_HP = 'max'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '7,111,1000,4'; PSPRECOMP_MHFU_FIELD_LOG = '60'; PSPRECOMP_MHFU_PACKS = '0'
                          PSPRECOMP_GATHER = '10700'; PSPRECOMP_GATHER_BUTTON = '0x0'; PSPRECOMP_GATHER_KINDS = 'p'; PSPRECOMP_GATHER_ROAM = '1' }
            ShotAt   = @(12200)
            Expect   = @('party 0 in area 111, 3 of them, looking for their monster', 'party 0 walks, 3 of them, [23]\d\d wide, (\d\d|1[0-3]\d) deep', 'hunter 1 gathers at', 'hunter 2 gathers at', 'hunter \d mines at', 'pickaxe lands, sparks fly', 'hunter 3 gathers at', 'party 0 is out of sight')
            Forbid   = @('has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        },
        @{
            # The Swamp's first area has no way across for hunters: a party comes in, gathers,
            # nets insects and leaves by the exit it came by. The player is put at the exit
            # (PSPRECOMP_WALK_WARP). Control: PSPRECOMP_MHFU_FIELD_BACK=0 (nobody is seen there).
            Name     = 'field_back'
            Stop     = 15300
            FromSave = 'save_trained'
            Script   = '@roamswamp_stay_buttons.txt'
            Walk     = '@roamplace_swamp_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WALK_WARP = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '10201'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '5,152,1000,14'; PSPRECOMP_MHFU_FIELD_LOG = '60'; PSPRECOMP_MHFU_PACKS = '0'; PSPRECOMP_RTC_FIXED = '1800000000' }
            ShotAt   = @(13250)
            Expect   = @('warped to the exit to area 152', 'party 0 in area 152, 3 of them, in and out the same way', 'hunter 1 gathers at', 'hunter 1 swings a net at', 'hunter 2 swings a net at', 'hunter 1 goes out by the exit at', 'hunter 2 goes out by the exit at', 'party 0 is out of sight')
            Forbid   = @('finds no way out', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        },
        @{
            # A Conga of the Great Forest strikes a party on its way to the lake: they turn on
            # it, fell it, put the weapons away and go on to fish.
            # Control: PSPRECOMP_MHFU_FIELD_SMALL=0 (they run from it, out of the area).
            Name     = 'field_small'
            Stop     = 14600
            FromSave = 'save_trained'
            Script   = '@roamgreat_stay_buttons.txt'
            Walk     = '@roamplace_great_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_WALK_WARP = '1'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_ROAM_PLACES = '1'; PSPRECOMP_MHFU_ROAM_QUEST = '11201'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '3'; PSPRECOMP_MHFU_FIELD_PARTY = '5,251,1000,14'; PSPRECOMP_MHFU_FIELD_FISH = '2'; PSPRECOMP_MHFU_FIELD_LOG = '60'; PSPRECOMP_MHFU_PACKS = '0'; PSPRECOMP_RTC_FIXED = '1800000000' }
            ShotAt   = @(11900)
            Expect   = @('warped to the exit to area 251', 'party 0 in area 251, 3 of them, looking for their monster', 'party 0 turns on a small one \(kind 57', 'party 0 has felled it \(kind 57\), and goes on', 'hunter 2 puts the weapon away', 'hunter \d fishes at')
            Forbid   = @('has had enough of it', 'finds no way out', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        },
        @{
            # A party stops at a plant and then at the lake of the Snowy Mountains: two of them
            # fish side by side, the third keeps watch. Whether a fish bites is chance.
            # Control: PSPRECOMP_MHFU_FIELD_FISH=0 (they take the plant and go on).
            Name     = 'field_fishing'
            Stop     = 17300
            FromSave = 'save_trained'
            Script   = '@elderquest_buttons.txt'
            Walk     = '@fishing_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_RTC_FIXED = '1800000000'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,1000,4'; PSPRECOMP_MHFU_FIELD_LOG = '60'; PSPRECOMP_MHFU_PACKS = '0' }
            ShotAt   = @(16300)
            Expect   = @('hunter 1 gathers at', 'hunter 1 fishes at', 'hunter 2 fishes at', "hunter 1's float lies on the water", "hunter 2's float lies on the water", 'hunter 1 (lands item|pulls the line in)', 'hunter 2 (lands item|pulls the line in)', 'hunter 3 keeps watch')
            Forbid   = @('has no float', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 15
        },
        @{
            # A party that only passes (its Congalala is not on this quest) comes in at one exit
            # and walks through the area to another. Control: the build before, where
            # they were gone after 12 vblanks when both were the same exit, or stood still.
            # The Velocidrome is there, so nobody stops for a plant (field_gathering).
            Name     = 'field_passing'
            Stop     = 32000
            FromSave = 'save_cleared6'
            Script   = '@velocidrome_buttons.txt'
            Walk     = '@velocidrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '7,117,1000,4'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '20520'; PSPRECOMP_HUNT_KIND = '27'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26800, 27400)
            Expect   = @('party 0 in area 117, 3 of them, looking for their monster', 'hunter 1: doing 18 for (9\d\d|1\d\d\d), motion 3')
            Forbid   = @('gathers at', 'strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Gendrome (since 2026-12-26), in the Desert by day.
            Name     = 'field_gendrome'
            Stop     = 35000
            FromSave = 'save_cleared6'
            Script   = '@gendrome_buttons.txt'
            Walk     = '@gendrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '8,141,1000,4'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '21720'; PSPRECOMP_HUNT_KIND = '28'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(27000, 30000, 34000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Gendrome in the Desert', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Iodrome (since 2026-12-26), in the Swamp by day. It is waited for in
            # area 158, where it comes by: chasing it, one run in three never met it. In the
            # middle: by the way in the hunter was sometimes knocked out of the area.
            Name     = 'field_iodrome'
            Stop     = 29000
            FromSave = 'save_cleared27'
            Script   = '@iodrome_buttons.txt'
            Walk     = '@iodrome_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '9,155,1000,5'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '16500'; PSPRECOMP_HUNT_KIND = '31'; PSPRECOMP_HUNT_WAIT_AREA = '158,10000,30,7500'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(20000, 24000, 28000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Iodrome in the Swamp', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Volcano (since 2026-12-26), with the Iodrome there.
            Name     = 'field_volcano'
            Stop     = 29000
            FromSave = 'save_cleared36'
            Script   = '@volcano_buttons.txt'
            Walk     = '@volcano_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '9,163,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '15940'; PSPRECOMP_HUNT_KIND = '31'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(20000, 24000, 28000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Iodrome in the Volcano', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Basarios (since 2026-12-26), in the Volcano.
            Name     = 'field_basarios'
            Stop     = 29000
            FromSave = 'save_cleared36'
            Script   = '@basarios_buttons.txt'
            Walk     = '@basarios_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '11,167,1000,8'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '16020'; PSPRECOMP_HUNT_KIND = '22'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(24000, 25000, 26000, 27000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Basarios in the Volcano', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Gravios (since 2026-12-26).
            Name     = 'field_gravios'
            Stop     = 29000
            FromSave = 'save_cleared52'
            Script   = '@gravios_buttons.txt'
            Walk     = '@gravios_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '12,163,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '15940'; PSPRECOMP_HUNT_KIND = '17'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(24000, 25000, 26000, 27000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Gravios in the Volcano', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Rathian (since 2026-12-26), on a quest that has the Rathalos too.
            Name     = 'field_rathian'
            Stop     = 42000
            FromSave = 'save_cleared59'
            Script   = '@raths_buttons.txt'
            Walk     = '@raths_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '13,35,1000,9'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '18380'; PSPRECOMP_HUNT_KIND = '1'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26000, 30000, 34000, 38000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Rathian in the Forest and Hills', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Rathalos, on the same quest.
            Name     = 'field_rathalos'
            Stop     = 42000
            FromSave = 'save_cleared59'
            Script   = '@raths_buttons.txt'
            Walk     = '@raths_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '14,35,1000,12'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '18380'; PSPRECOMP_HUNT_KIND = '11'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(26000, 30000, 34000, 38000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Rathalos in the Forest and Hills', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # Forest and Hills (since 2026-12-26), and a monster that flies: the Yian Kut-Ku.
            Name     = 'field_kutku'
            Stop     = 42000
            FromSave = 'save_cleared27'
            Script   = '@kutku_buttons.txt'
            Walk     = '@kutku_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '10,35,1000,6'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '16580'; PSPRECOMP_HUNT_KIND = '6'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(28000, 33000, 38000)
            Expect   = @('party 0 is on this map, after a[n]? \w+ rank Yian Kut-Ku in the Forest and Hills', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The Congalala (since 2026-12-26), in the Swamp by day. It wanders, and the
            # way to it is long: some runs meet it only at the second try.
            Name     = 'field_congalala'
            Stop     = 34000
            FromSave = 'save_cleared22'
            Script   = '@congalala_buttons.txt'
            Walk     = '@congalala_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'; PSPRECOMP_MHFU_VILLAGE_LANE = '0'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '7,155,1000,5'; PSPRECOMP_MHFU_FIELD_LOG = '60'
                          PSPRECOMP_HUNT = '16260'; PSPRECOMP_HUNT_KIND = '52'; PSPRECOMP_HUNT_WARP = '1'; PSPRECOMP_HUNT_ATTACK = '0'; PSPRECOMP_HUNT_RANGE = '900'; PSPRECOMP_HUNT_ROAM = '1' }
            ShotAt   = @(20000, 24000, 28000)
            Expect   = @('party 0 is on this map, after a \w+ rank Congalala in the Swamp', 'monster is party 0''s: health \d+ of \d+', 'party 0 in area \d+, 3 of them, fighting', 'strikes for \d+ at part \d')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'guest error')
            TimeoutMin = 20
        },
        @{
            # The player watches for a while and goes back to camp: the
            # background finishes the hunt on the same health, the quest's
            # monster falls with it, and the hunters remember who left.
            Name     = 'field_left'
            Stop     = 24000
            FromSave = 'save_trained'
            Script   = '@giadrome_buttons.txt'
            Walk     = '@field_left_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_HUNTER_HP = 'max'; PSPRECOMP_MHFU_LIVING_WORLD = '1'
                          PSPRECOMP_MHFU_GUILD_SEED = '7'; PSPRECOMP_MHFU_FIELD_PARTY = '0,99,400,3'; PSPRECOMP_MHFU_SUMMON = '77'; PSPRECOMP_MHFU_SUMMON_IN = '99' }
            ShotAt   = @(14200, 23900)
            Expect   = @('party 0 in area 99, 3 of them, fighting', 'party 0 is out of sight', 'party 0 has slain a low rank Giadrome.*the player left them')
            Forbid   = @('strikes with the weapon on the back', 'has no motion', 'Missing HLE import', 'Missing AOT', 'VCSNative error', 'the player helped')
            TimeoutMin = 20
        },
        @{
            # 'abandon' with PSPRECOMP_MHFU_VILLAGE=1: the armoured hunters'
            # bodies leave the object groups before the game frees them on the
            # way out to the quest (it freed one into its own heap and crashed,
            # abArm1), and lobby_task's next load frees them and builds new ones.
            # Any outfits will do: which ones changes with the dice. Control:
            # PSPRECOMP_MHFU_VILLAGE=0.
            Name     = 'village_return'
            Stop     = 17500
            FromSave = 'save_trained'
            Script   = '@abandon_buttons.txt'
            Walk     = '@abandon_walk.txt'
            Env      = @{ PSPRECOMP_WALK_CAMERA = '89CBD04'; PSPRECOMP_MHFU_VILLAGE = '1'; PSPRECOMP_MHFU_VILLAGE_SEED = '1' }
            ShotAt   = @(5000, 13800, 17400)
            Expect   = @('armour: body [0-9A-F]+, (fe)?male, models \d+(,-?\d+){4}', '\[ovl\] task: game_task -> lobby_task', 'armour: [12]\d bodies freed')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'VCSNative error')
            TimeoutMin = 20
        }
    )
}
