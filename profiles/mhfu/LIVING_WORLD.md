# Living World mod: milestone handoffs

The owner's brief ("MHFU PC: Living World Mod") builds a persistent world one
playable milestone at a time. Code: `mods/living_world/mhfu_world.cpp`. Measurements and
wrong turns: [LEARNINGS.md](LEARNINGS.md), 2026-12-19 sections.

## Milestone 01: regions and travel (2026-12-19)

**Behaviour.** With `PSPRECOMP_MHFU_LIVING_WORLD=1`, a Snowy Mountains quest
becomes four regions (North, South, East, West) on the same scenery. At camp,
T opens a travel menu (W/S, Enter, Esc). A trip fades out, writes the
destination's own large monsters into the game (HP, area, position), returns
the hunter to the camp start, fades in and shows the region name. The quest
clock keeps running. F7 shows every region's monsters and a journal. The
regions are part of the character's own world (milestone 09, one per save slot).

**Acceptance criteria, with evidence** (runs under `C:\dev\mhfu\runs`, local):

| Criterion | Evidence |
|---|---|
| Repeated North → South → North transfers are reliable | lw7: 10 trips over 4 regions, every one completed; regression `livingworld` repeats it |
| State recorded for North is not applied to South | lw6: South set to 150 HP, North came back at 240; lw7: 240/150/120/90 found again on the second lap |
| Control run differs | lw6ctl (same script, no travel): HP stays 150, hunter stays where he walked |
| No loss or duplication of carried state | one individual per region (#1..#4, never #5) in lw7 and lwsB; hunter HP, items and timer not written by the mod |
| Same running quest timer | 50:00 → 49:18 across lw7 with no jumps |
| Bad destinations fail safely | the current region, away from camp and during a dialogue are refused (lw3) |
| Separate, versioned world save; character save untouched | lwsA→lwsB carried 150/200 into a new quest; lwsC (fresh, control) did not; lwE set a v9 save aside; MHP2NDG.BIN byte-identical |
| Regressions | MHFU 19/19 pass (`livingworld`, `livingworld_save` new) |

**Limits.**
- A region whose large monster died gets a new one on the next trip. The
  game's monster object can be overwritten but not yet removed.
- Small monsters respawn as the game does; only slain counts are kept.
- Only the Snowy Mountains map; positions of a day quest are not carried into
  a night quest (different area numbers).
- The region banner and menus are drawn by the mod HUD, which the test
  screenshots do not include; window captures are the evidence for them.

**Next (milestone 02, persistent large monsters).** Find how the game removes
a monster (or keeps one out of the field) so a dead region stays empty;
part breaks; small-monster populations without free respawn. Each starts
with a write against a control run.

## Milestone 02: persistent monsters (2026-12-19)

**Behaviour.** Each region keeps its own large monsters as individuals
(alive or dead, HP, area, position) across trips and quests, and its small
monsters as populations per area. A region whose large monster died stays
without one: the game's monster of that kind is kept out of the field there.
A region's small monsters are counted on its first visit to an area and only
go down with kills; whatever the game spawns beyond that is kept out of the
field. "Out of the field" is the area byte set to 255, which the game neither
draws nor lets anyone hit.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Damage a monster, leave, return: same monster, same state | M1 runs lw6/lw7 (within a quest), lwsB/lwD (across quests, wounds kept) |
| Dead stays dead | deadA: North's dead Giadrome out of the field from the first frame and after coming back; regression `livingworld_dead` |
| A kept-out monster is really out | hide2A vs hide2C: no damage taken from the hunter, not in the picture; the control fought on |
| No free respawn of small monsters | popA2 vs popC2: after 2 kills and a re-entry, 3 Popos in the field against the control's 5; regression `livingworld_pop` |
| Regressions | MHFU suite (21 scenarios) |

**Limits.**
- The game makes only the quest's own monsters, so a region's roster grows
  with the quests played there; it cannot hold a kind the quest did not
  spawn.
- If the quest's target is dead in the starting region, the quest is won
  only by travelling to a region where it lives.
- Part breaks are not tracked yet (not located in memory).
- An animal first met after an area's count (a late spawn) is free until the
  next visit counts it.

## Milestone 03: ecosystem (2026-12-22)

**Behaviour.** The regions the hunter is not in go on living on expedition
time (the quest clock, added up over all quests; nothing happens in town or
with the game off). Rules in `mods/living_world/mhfu_ecology.cpp`, numbers in its header:

- a wounded large monster heals 5% a minute, from two minutes after the
  hunter left;
- it moves to another area every 3 to 7 minutes, only to places where its own
  kind has been seen standing (learned from the game while playing);
- two in one area fight until one is down to 40% and leaves;
- each takes one animal from a herd in its area every ten minutes, never the
  last;
- a herd gets one back every 5 minutes, up to what the game puts there; an
  emptied area is found again after 15;
- a dead large monster is followed by a newcomer (a new individual) after 30.

The large monsters of the hunter's own region and the herd in his own area
are the game's. Herds elsewhere in his region, and newcomers, are not.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Time changes the regions, and only it | lwt_on against lwt_off (`PSPRECOMP_MHFU_WORLD_ECOLOGY=0`), same script, 40 minutes at once: North's dead Giadrome followed by #5, South's 150 HP healed to 240; without it North empty, 150 HP; regression `livingworld_time` |
| Herds grow back | lwt_pop: 2 of 5 Popos killed, 20 minutes, all 5 there on return; without it 3 live and 2 are kept out; regression `livingworld_regrow` |
| Places come from the game | lwt_roam: a Giadrome left alone taught nine places in areas 96, 97 and 100 |
| A moved monster goes on in the game | lwm_100, lwm_96: put into areas 100 and 96 on arrival, then back on the game's own rounds with its HP |
| The same time gives the same world, however it is cut | CTest `mhfu_ecology`, with every rule and its limits |
| Older world saves | save_lwdead and save_lwpersist (milestone 02) load; the file keeps version 1 with lines an older build skips |

**Limits.**
- For 5 to 12 seconds after a trip, a monster moved to another area walks the
  route of the area it was in before (the game's route state is not located).
  The hunter is in camp then, more than one area away.
- A kind moves only once the game has shown it in more than one area.
- Newcomers are of the kind that died; no kind arrives that a quest never
  brought. Fights and feeding between large monsters need two in one region,
  which the training quests used so far do not have: tested by rule only.
- What happens unseen goes to the log, not to the journal, except newcomers
  and returning herds. How the hunter hears of it is a later question.

**Milestone 04, the owner's design (2026-12-22)**, hunters as their own
objects, never party slots:
- What hunters decide (armour, quests) happens in the background, and the
  village shows it after the next load. Walking about stays live.
- A party's quest is a real one, in a real area. The background moves the
  fight from area to area as a hunt goes, for as long as the hunters'
  experience, weapons, armour and the monster make it last.
- When the player comes to that area, the background only watches: whether the
  player helps or not, and whether the hunters win or lose. When the player
  goes, it takes over again from there.
- Pokke shows how it went: a cheer, sad hunters, someone missing.

In order: background quests with their results in Pokke; meeting a party in
the field; fighting beside it. One state of the fight (the monster's health
and area, the hunters' wounds) is handed over both ways.

## Milestone 04, first part: hunts in the background (2026-12-22)

**Behaviour.** Nine hunters in four parties (three, two, two, two; one pair
lives in the lower lane's cottage). Rules in `mods/living_world/mhfu_guild.cpp`, the
clock, save and F7 list in `mods/living_world/mhfu_guild_host.cpp`:

- time is play time (village, hall, quests), in 10 s ticks; nothing happens
  while the game is off;
- a party picks a monster of about its gear's level, now and then one too
  strong. The monsters and the maps each lives on are `guild_targets()`, the maps
  `hunt_maps()`; since 2026-12-26 there are six maps and fifteen monsters,
  since 2026-12-28 the Great Forest with Hypnocatrice and Nargacuga, which are
  hunted at high rank and above only (a party near the top of low rank may try a Hypnocatrice now and then)
  (`PSPRECOMP_MHFU_GUILD_MORE=0`: the first six monsters, on the Snowy Mountains
  and the Desert only);
- it finds the monster, fights, loses it when it moves along the map's own
  links between areas, and follows. Potions, carts (the third ends it) and 50
  minutes as in a quest. A hunt takes 3 to 34 minutes, 17 on average;
- a win pays, a loss hardly does; money goes into the next step of weapon or
  armour; skill grows with wins. After a loss, one who went down may be laid
  up for 15 minutes;
- in Pokke a party sets off when its last member is out of the gate and comes
  back when the hunt is over. What they wear changes only at a load.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| The outcome is the hunt's, not dice at the Elder | `village_guild`: a lost hunt is told as lost by the two of three who are fit, a won one as won; control `PSPRECOMP_MHFU_WORLD_GUILD=0` has no such lines (gl_c) |
| New gear shows after a load, not before | `village_guild_gear`: two hours pass in the house, new armour outside again; gu_b2: the same over a quest |
| A hunt begins when they have left | gu_a2: each "sets off" follows the last "out on a quest" of its party |
| The hunters outlast the program | gs_a: a new run reads them from the save, two parties still out |
| Strength counts; the same time gives the same guild | CTest `mhfu_guild`: better gear, more people and skill win more and sooner; one step or thousands, same result |

**Limits.**
- How strong a monster is here is the mod's measure, not the game's HP. What
  is left of it is kept as a share, to be handed to the game's own monster.
- The parties' monsters were their own, not the individuals of the four regions; since milestone 12 they are the regions' animals
  (what happens when a quest has one of the same kind: next part).
- They come and go since 2026-12-23: next.

**Lives** (2026-12-23, the owner's design: hunters may die, progress is slower,
and their number stays what a small mining village has). Each has a name and a
record: monsters slain, and the hardest of them. On a hunt that is lost, one who
went down may die or be hurt for good; never when the player helped, never two of
a party, never while a place is free. A seasoned hunter may move on to a bigger
town. The place stays empty for a few hours; then a beginner in plain gear comes,
seen in Pokke after the next load. There are never more than nine. Pokke speaks
of all of it: the mates mourn, the newcomer says so.

| Criterion | Evidence |
|---|---|
| Few die, the village stays small | CTest `mhfu_guild`, 20 worlds of 500 hours: about 8 dead, 10 hurt for good, 13 moved on in each; never more than nine |
| Progress is slow | the same: after 300 to 500 hours about half are high rank, 1 to 2% G rank |
| A beginner takes the place, after a load | `village_newcomer`; without the death no one is in hunter 1's place |
| The guild keeps a list | `hall_list`; with `PSPRECOMP_MHFU_GUILD_LIVES=0` both other pages are empty |

**The list and the names.** Square before the board on the Guild Hall's wall
opens the guild's record, on the game's own quest paper: who is here (rank,
slain, where they are now), who hung up the weapon and why, who died and to what.
To read only; left and right turn the pages. In the hall a hunter's name shows
when one is near. Those at the table are the village's own, when a party of
theirs is home; the others are visitors with names of their own.
`mods/living_world/mhfu_guild_board.cpp`; `PSPRECOMP_MHFU_GUILD_BOARD=0` turns both off.

**The dining room** (2026-12-23, the owner's idea). The Guild Hall's south side,
where the game has nothing, opens through a doorway and two open windows into a
second room: a great hearth with a red rug before it, three long tables with fire
bowls hung over them, a kitchen along the west wall, the board and the horned
skull, blue banners, and the way out to Pokke at its far end. A Felyne cooks at
the stove and another carries the food; both have something to say. Hunters eat there,
two tables are taken when you come in, and parties come and go by the new door. The hall itself, and the picture the
game's own camera gives of it, stays as it was; only the Exit prompt has moved to
the new door. You can sit at any table with a free
seat (□, then ○ or ✕ to drink), not only the hall's own; a seat one of our people has gives no prompt.
Meals are still the house kitchen's. `mods/living_world/mhfu_canteen.cpp`; `PSPRECOMP_MHFU_HALL_ROOM=0` leaves it out.
Regressions `hall_room` (in, round, out, and in again; its control stops at the
hall's old wall), `hall_cook` and `hall_seat`.

**The last stop before a hunt** (2026-12-24). A party that is done in the hall
goes over to the game's own item box by the north door, kneels at it one after
another while the others wait, and leaves by that door, the one the player takes
on a quest. If the player is at the box they wait behind, for a minute at most,
then go without. Regression `hall_box`; `PSPRECOMP_MHFU_VILLAGE_BOX=0`: they
leave by the way they came, as before.

**What people say** (2026-12-22, the owner's idea). Talk to anyone of ours in
Pokke or the Guild Hall and they speak of what is true: the set they wear and
what it cost, the hunt they won or lost and who was carried home, who is laid
up, what a monster cannot stand, what the stall sells, the springs. Two things
to a talk; the next talk goes on from there. The game's own villagers keep
their words. `mods/living_world/mhfu_talk.cpp`; `PSPRECOMP_MHFU_VILLAGE_TALK=0` turns it off.

## Milestone 04, second part: a party in the field (2026-12-23)

**Behaviour.** On a quest in the Snowy Mountains, the Desert, the Jungle, the
Swamp, the Volcano, Forest and Hills (the last four since 2026-12-26) or the Great Forest (since 2026-12-28), the parties that are out there are there too (`mods/living_world/mhfu_field.cpp`):

- **Their monster is on your quest** when it is of the same kind. There is one
  state of the fight then: its health starts at what they left of it, and where
  the game says it is, there they are. In your area they fight before your
  eyes; elsewhere the background takes its share off the same health.
- **On screen** each hunter walks to a side of the monster, faces it, swings one
  to three times with its own weapon's motions, moves to another side. A swing
  counts at the moment it lands, on the part of the body nearest to the hunter,
  if that is within reach: there is blood, and the game itself takes it off the
  part and the health, so the monster flinches by its own rules. How much it is
  is what the background would have given for that time.
- **The monster fights back** by the game's own rules: it notices the three
  nearest of them, turns to them, charges them, and its attacks are tested
  against them as against the player. They stagger, or are thrown and get up,
  drink when badly hurt, away from it, and are carted; the third cart ends
  their hunt and they leave.
- **When it moves on** they run after it to the exit it took. When you go to
  another area the background goes on; when you come back they are at it, with
  the health it has by then. When your quest ends, so does the sharing.
- **Whoever kills it,** the objective is cleared, and you carve as ever. The party
  cheers, then leaves for the camp, and tells the Elder of a hunt won.
- **Their monster is not on your quest:** they pass through your area looking
  for it.

They are never in a party slot: the quest, the screen and the multiplayer code
do not know them.

**Acceptance criteria, with evidence** (with the training quest's Giadrome, but
for the row on the other five):

| Criterion | Evidence |
|---|---|
| A party hunts the quest's own monster beside the player | `field_party` (three hunters, monster at 52 of 240; 36 until the scene was made longer): slain, objective cleared; control `PSPRECOMP_MHFU_WORLD_FIELD=0`, same script (ph_d): no party, not slain |
| The monster fights them, not only the player | pi_v: 19 blows on them in 2,600 vblanks; control `PSPRECOMP_MHFU_FIELD_SEEN=0` (pi_s): none |
| One state, both ways | `field_left`: 74 at vblank 2400, 51 at 4200, the player goes back to camp at 4555, the party slays it without them on the same health; killed out of sight, the quest is cleared too (pf_f) |
| Their blows are the game's | pm_g, pm_w: the monster flinches (motion 1030) each time their blows add up to 80: 166 to 82, 82 to 2, 218 to 138 |
| They remember the player | `field_party` watched, `field_help` helped (the hunt autopilot fights too; control without it: not), `field_left` left; CTest `mhfu_guild`, `mhfu_talk` |
| The other five, each in a village quest of its own | blows given / taken: Hermitaur 38 / 14, Blangonga 5 / 12, Khezu 96 / 61, Monoblos 25 / 50, Tigrex 43 / 30; the Hermitaur and the Blangonga brought in by `PSPRECOMP_MHFU_SUMMON`, the others met where they live. `field_monoblos`: 5 / 16; control without the fix of the hit list: 0 / 19 |
| Archers and gunners shoot the game's own arrows and bullets | `field_ranged` (bow, light and heavy bowgun): 62 of 66 shots hit, and a Monoblos too (fm_monoblos2_rh); control with the arrow's owner looked up as the player: the bow hits 2 of 10 (ar_a) |
| A roar makes them cover their ears, wings and tremors hold them, and none of these wounds (the game's own table of blows) | `moves_test`; seen in Tigrex hunts; control `PSPRECOMP_MHFU_FIELD_ANSWERS=0` |
| A party that only passes stops at plants on its way: all of them gather, wait for the last, and go on | `field_gathering`; control `PSPRECOMP_MHFU_FIELD_STOPS=0`; not beside a large monster (`field_passing`) |
| At ore they take a pickaxe, at insects a net, with the player's motions, sounds and sparks | `field_gathering`: "mines at", "pickaxe lands, sparks fly"; control `PSPRECOMP_MHFU_FIELD_TOOLS=0`: plants only. The net was seen on a posed hunter only |
| At a lake near their way two of them fish, side by side, with the player's rod, a float each and the lake's own fish; the third keeps watch. A fish bites or none does | `field_fishing`: "fishes at", "float lies on the water", "lands item"; control `PSPRECOMP_MHFU_FIELD_FISH=0`: they go on. Two side by side seen in the Snowy Mountains and the Swamp, in Forest and Hills and by night in the Great Forest, one alone in the Jungle and Desert (all but the first with the test switch `=2`) |
| Hunters net insects in a meadow near their way. Where an area has no way across, a party comes in, gathers and leaves by the same exit | `field_back`: "swings a net", "in and out the same way"; control `PSPRECOMP_MHFU_FIELD_BACK=0`: nobody is seen there. Seen in the Swamp, the Jungle and, with a test switch, the Snowy Mountains |
| A small monster that strikes a party on its way is fought off, with others of its kind close by; then they go on | `field_small`: "turns on a small one", "has felled it"; control `PSPRECOMP_MHFU_FIELD_SMALL=0`: they run |
| A party under way goes side by side, at a walk unless it is far or something is after it; where it is narrow they follow one another | `field_gathering`: "walks, 3 of them, 217 wide, 98 deep"; control `PSPRECOMP_MHFU_FIELD_GROUP=0`: a file, at a run |
| They walk with the village's own walk, which a hunt does not have: copied into memory when first seen in the village | `field_gathering`: "the village's walk" twice, and never "has no motion", which all field scenes forbid |
| They take a ledge as the player does: by the hands and a pull up, down with a jump | `field_ledge`: 12 up, 11 down; control `PSPRECOMP_MHFU_FIELD_LEDGE=0` (le_f): none, they slide |
| They read the monster's moves, any monster's: masters roll out of most, new ones guard, freeze or roll late or the wrong way | `field_read`. Hits taken for 100 attacks, three hunters with sword and shield, great sword and long sword, skill 10 against 95 (one or two fights each; single fights differ a lot): Giadrome 90 / 18, Khezu 31 / 17, Daimyo Hermitaur 77 / 53, Tigrex 42 / 24, Monoblos 33 / 26, Blangonga 20 / 12. Giadrome with `PSPRECOMP_MHFU_FIELD_READ=0`, the control: 130 |
| They take the weapon out near the monster and put it away before they run far, climb, drink, cheer or leave, with the player's motions | `field_party`; the control, `PSPRECOMP_MHFU_FIELD_HANDS=0`, has it in the hand or on the back at once |
| The weapon is seen in the hand while they fight (until 2026-12-27 it was drawn on the back) | the 27 field scenes forbid a blow with the weapon on the back; with `PSPRECOMP_MHFU_FIELD_WEAPON=0` every hunter's is |
| They get onto the snowy peak, whose way in ends below a cliff | `PSPRECOMP_MHFU_FIELD_DOOR=1` with the Tigrex: 18 blows given (fm_tigrex_yc); control without the climb: 0, they stand at the bottom (fm_tigrex_nc) |
| They can lose | pg_b (weak and wounded): three carts, "has lost", the two still there leave |
| The player's capture is their win too | `field_capture`, three of three: they hold back as it falls asleep, "party 0 has captured", the player helped; with `PSPRECOMP_MHFU_CAPTURES=0` (cap_d3) a hunter strikes it two vblanks later and nothing is caught |
| Nothing is left behind | pj_c: quest cleared, reward, save prompt, "the quest is over: 5 bodies freed" |

**Limits.**
- Hammers and horns draw the same blood as blades, and stun no one.
- Gunners shoot normal shots only, and archers arrows of the first charge; no
  coatings. They wear any armour, not only a gunner's.
- An archer steps back from a monster only between volleys: some arrows are
  let go at its very skin.
- How soon a hunter sees a move, and how often it errs, are our figures, not
  the game's.
- Captures were tested with a Giadrome in a Shock Trap; a Pitfall Trap and other
  monsters are not. An arrow already in the air may still wake one.
- Travelling between the four regions in one quest changes the individual, and
  with it the health a party finds; not tested together.
- The Khezu and Tigrex fights were watched for two to three minutes, not to the
  end; the Monoblos carted its party three times (gear level 9), and a Khezu the
  background had nearly finished died to their blows (fm_khezu2_end).
- In the field a party is slower than in the background: it is thrown, runs and
  drinks (Tigrex, fm_tigrex: 1.6 of its health a second, 2.2 out of sight).
- Where the way in ends below a cliff (the snowy peak), they are at the top a
  few seconds later: that climb is not shown (a ledge of up to 320 is).
- Under a fifth of its health the game gives a monster 15% back as it picks its
  next move. With a party at it that is taken away again: at their pace it
  would never fall.
- The cart is not shown: who is carted lies there for five seconds and is gone.

**Reading the monster.** As a fighting game's computer reads the player's
buttons, they read the monster's moves (the owner's idea). Each attack hits at
the same moment after it begins, so there is something to learn. A hunter sees
it after a delay, then rolls so that the harmless part of the roll meets the
blow, or guards if the weapon can (great sword, lance, gunlance, sword and
shield), or stands there. How good it is comes from its own skill, the same
against every monster (the owner's decision); a badly hurt hunter is worse at it.
When and where each move hits, nobody writes down: the game keeps a list of the
attacks that are live, with their shapes, and the program learns from it as it
watches (`mods/living_world/mhfu_moves.cpp`), any monster, small ones too. It comes with
what test runs have learnt and goes on learning in the player's own hunts. A good one also waits with its own blow while the
monster is about to strike. Hunts out of sight use the same figure: there a
master is hit a third as often as a beginner, as on screen.

**What they wear** (the owner's design, `guild_outfit`). Most have plain
clothes: in Pokke and on the snowy maps nearly all of those the village's own
Mafumofu, in the desert Leather, Chain or Hunter's. Some who are better off have
forged armour (Bone, Battle, Vespoid, Hi-Metal). A monster's armour takes three
kills of that monster and twice the money, and only a third of them care for one.
In a new world, in the snow: 60% Mafumofu, 10% other plain, 13% forged, 17% a
monster's (600 worlds). In town a hunter has the weapon it hunts with on its back. Each keeps its own
way with helmets for life (`guild_head`): about a third go bareheaded in town and
put the helmet on for a hunt, some wear another plain helmet, the rest their
set's; twenty hairs in ten colours. They get richer, slowly; after
500 hours 60 to 70% still wear plain armour. Archers and gunners have the gunner's cut. Kept in the save.

**What the player did.** Whoever took a tenth of the monster's health has
helped; who was there for 20 seconds without that has watched, or left if they
went before the end. The hunters say so for an hour of play: thanks, a "did you
like the show?", or "you left us alone with that Giadrome". Pokke hears of the
help too. Kept in the save.

**Captures.** A monster the player catches is a hunt won for the party after it,
and counts as the player's help. They and Pokke tell it as a capture, not a kill.
In the region's record the animal is gone, as a slain one is.

## Milestone 05: out without a quest (2026-12-26)

**Behaviour.** With no quest accepted, Pokke's gate says "Leave the Village", and
a page of the game's quest paper asks where to: the Snowy Mountains, and each
other map where the player has done a quest of the village's, with who of the
village is hunting there. The hunter is out there with no goal and no end:
gather, hunt, meet the parties; in the Snowy Mountains also travel between the
regions. Fainting costs nothing. "Return Home" in the menu ends it, and what was
found is kept. What large monster is about comes from the world: the one a
party is after, else one the region has, else perhaps another passing through,
only of kinds whose quest the player has done.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Out by the gate, home with the finds | `roam_gate`: a Popo hunted and carved, the meat in the pouch in Pokke; with `PSPRECOMP_MHFU_ROAM=0` the gate does nothing |
| Keeping them is the mod's doing | `PSPRECOMP_MHFU_ROAM_KEEP=0`: pouch, money and points back to the start, one abandoned quest more |
| No quest is marked | the save's fields before and after compared: only pouch, money, points and records |
| It does not end by itself | `roam_faint`: still going after faints that fail the quest in `cart` |
| A large monster, and nothing ends when it falls | `roam_monster`; with `PSPRECOMP_MHFU_ROAM_QUEST=10101` there is none |
| The page closes again, and one stays | `roam_once` |
| Each of the other maps, its monster there, and home | `roam_jungle`, `_desert`, `_swamp`, `_forest`, `_volcano`; with `PSPRECOMP_MHFU_ROAM_PLACES=0` the page has the first map only |
| Every quest underneath brings its monster | all 28 tried once, 2026-12-26: the right kind on the right map |

**Limits.**
- Day or night is the quest's underneath, and there is one kind of large monster a
  trip (Rathalos and Rathian come together). No elder dragons.
- English only: in other languages the gate stays as it was.
- The way home is the menu, not a walk back to the camp.

## Milestone 06, first part: the hunters' shelf (2026-12-26)

**Behaviour.** Pokke's hunters leave a few things from their hunts with the keeper
of the keepsakes by the lane's bridge. They stand in the game's own Buy list, two
of a kind at most, at the game's price. The money goes to who brought them, who
thanks the player; the keeper says whose they are. New things come home with the
hunts that are won. Hunters who save for a monster's armour sell nothing.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Bought like anything else, and then gone | `village_shelf`; with `PSPRECOMP_MHFU_MARKET=0` only the stall's own things |
| Only what hunters won, and never bare for long | `market_test`: 20 guilds for 500 hours |
| New things after hunts, none without | a trip to the Jungle, with 20,000 s of hunts meanwhile and with none |
| Only what the player's hunter knows | `village_shelf` with `PSPRECOMP_MHFU_MARKET=1`: two small things instead of five |
| No other shop is touched | `village_stall`, `village_smith` and `hall_box` as before |

## Milestone 06, second part: "Wanted in Pokke" (2026-12-26)

**Behaviour.** Up to three hunters who save for a monster's armour hang up a note for
a piece of it: a page of the Guild's list in the hall. The keeper of the keepsakes
by the bridge speaks of it and buys it in the game's own Sell list, at twice a
shop's price and no more than the hunter asked for. The hunter pays, says thanks
and is one step nearer to the armour. A note hangs for four hours of play.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Sold at the note's price, up to the number asked, then the shop's price again | `village_wanted`; with `PSPRECOMP_MHFU_MARKET=0` 1300z each and all five go |
| Never more than the hunter can pay, never for what lies on the counter | `market_test` |
| The hall, the keeper and the hunter say the same | `talk_test`, `hall_list` |
| The hunts are the same while the player sells nothing | `market_test`: 20 guilds for 500 hours |

## Milestone 06, third part: the hunters' own money (2026-12-26)

**Behaviour.** A hunt costs a hunter potions, a whetstone and a drink against heat or
cold, and brings carves, all at the game's own prices. The Guild helps who cannot
pay. Hunters buy what they need from each other at the keeper's counter by the
bridge. What the player sells there lies on the counter afterwards, and a hunter
may take it. They and the keeper speak of it.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Every zenny comes from somewhere and goes somewhere | `purse_test`: a trip, a deal and 500 hours, purse by purse |
| Hunters get on as well as before | `purse_test`: 60 guilds for 500 hours, with and without |
| The player cannot spoil it | `purse_test`: a player who trades each hour |
| It is there in the game | `village_money`, `village_counter`; with `PSPRECOMP_MHFU_PURSES=0` neither |

## Milestone 06, fourth part: prices on the lane (2026-12-26)

**Behaviour.** Each thing on the lane's stalls comes from one of the six hunting maps.
Where the hunters won of late, a wagon gets through and it costs 5, 10 or 20% less;
a hunt that is lost shuts the road until somebody wins there again, the player too.
The keepers say why. They go along with the trader's half-price days. What the
hunters sell costs more when one of them needs it and less when two lie there.
The village's own shops, and the game's data, stay as they are.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| No price tells what the Elder has not heard | `prices_test`: 60 guilds, each party's return, and the last piece of a thing on the counter |
| Every map is dear and cheap by turns | `prices_test`: each price on 10 to 45% of the looks, on each map |
| Nothing can be sold at a gain | `prices_test`: never under what a shop pays |
| What is shown is what is paid, to the last zenny | `village_prices`; with `PSPRECOMP_MHFU_LANE_PRICES=0` the game's price |
| The player can open a road, and a party's kill is not the player's | `road_player`; `field_return`; `prices_test` |
| The trader's half-price days hold on the lane | `village_sale`; with `PSPRECOMP_MHFU_LANE_PRICES=0` the full price |
| Hunters get on as before | `purse_test` |

**Armour from the game's own recipes, counted only.** With what a body gives when carved, a whole
set takes 21 hunts of its monster (the median), the first piece about three. Hunters need three wins
now. Whether that should be more is the owner's to say.

## Milestone 06, fifth part: a pack left behind (2026-12-26; every hunting map since 2026-12-29)

**Behaviour.** One party in three that is carted for the third time leaves its pack there, whichever of the
seven maps it hunts on, with things from that map in it. Once they
have told the Elder, the village talks about it. It lies in the area where they fell: a sack with a bedroll, a horn,
a pickaxe and a net, and it glints like what a monster drops. The player kneels at it, on a quest there or on a trip,
and may take three things. Brought home, the rest is sold at the hunters' stall, and one
of them gets the money. It lies there for three hours; then nobody finds it any more.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Found, opened with the game's own action button, three things kept | `pack_found`; with `PSPRECOMP_MHFU_PACKS=0` nothing lies there |
| It is the game's own rule what a quest lets one keep | `pack_failed` (kept), `pack_given` (given back: the pack lies there still) |
| It is there on every trip of a session, not only the first | `pack_again` |
| A hunt lost before the player's eyes leaves it where the last one fell | `pack_lost` |
| Nothing is lost to a full pouch | by hand in the game: "Discard", and the thing is still in the pack |
| A level place the player can reach, in every area | Snowy Mountains: seen in seven of the eight. The six other maps: a tour of each: every area a hunt may end in, but those of the Desert it could not get to; four of Forest and Hills with the test warp. Brought home from one area of each map |
| No line says what the speaker cannot know, or what is not so | `pack_test`; also with two packs of one party, on two maps |
| Hunts and the counter go on as before without packs | `pack_test`: 60 guilds, the same results |

## Milestone 07, first part: "The One That Beat Us" (2026-12-26)

**Behaviour.** Hunters who lost a low rank hunt and told the Elder may ask the player for help. The
Elder's list then has one card more, the first of its level: that monster, in that place, with the hunters
as the client. Goal, time, fee, pay and rewards are those of the village's own quest for it, and only a quest this
character has done before is asked for. The village and the hunters speak of it, and give thanks. If the hunters
bring the monster down themselves first, or two and a half hours go by, the request is gone. There is one at a
time, with an hour and a half between two. Hunting parties still choose their own quests.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Taken, done and paid like the game's own quest, and over at home | `ask_cleared`; with `PSPRECOMP_MHFU_WORLD_QUESTS=0` the card is not there |
| Given back, it is gone, and the game's own quest is the game's | `ask_given` |
| Failed, it stays on the list | `ask_failed` |
| It stays what it was, once taken, whatever the hunters tell meanwhile | `ask_over` |
| No thanks for what a party did | `ask_party` |
| Nobody is sent to a first meeting, or after a monster that is dead in its region | `ask_undone`, `ask_dead` |
| Never before the Elder was told; one at a time; the hunts are the same without | `asks_test` |
| Now and then, not all the time | `asks_test`, 40 guilds for 50 hours: one in 5 hours with five stars done, one in 10 with three, one in 27 with two |

There are 17 pairs of monster and place (`mhfu_asks.cpp`). Rathian and Rathalos have no quest of their own in the
village's list. English only, like the way out without a quest.

## Milestone 08: cinematic lighting (2026-12-26, 2026-12-27)

**Behaviour.** On whenever the Living World is active (since 2026-12-28; before, only if chosen). `mods/living_world/lighting.ini`, written at the
first start, turns it off (`lighting = original`) or changes its strength from 0 to 2. The 3D scene has warmer light, cooler shadows, a little more contrast and slightly
darker corners, by place (Pokke, houses, the Guild Hall, each hunting map, caves, the snowy peak) and gentler by night.
Snow stays white. Fires, torches, bright windows and lava throw a soft glow (`glow` in the file, 0 to 2), next to none on snow. Since 2026-12-27 things that touch have soft shadows (`shadows`), and flames and
lamps light the floor, walls and people near them, flickering (`fires`). By day the sun throws real shadows of houses, trees, rocks, monsters and people (`sun`): in Pokke, on its farm and in the open areas of the Snowy Mountains, the Jungle, the Forest and Hills, the Desert and the Volcano. By night the Desert and the Snowy Mountains have weaker, bluish ones; in the Desert they fall away from the moon in the sky. None in caves, under dense leaves, in the Swamp's rain and the Volcano's smoke. HUD, menus, the title and movies are as they were.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Each place has its look, from the first picture there | `lighting`; with `original` none of it |
| It comes with the Living World and goes with it | `lighting` (no switch of its own), `mods_menu` (mod inactive: original), `lighting_off` (the file says original) |
| Off is the old game | `roam_desert`, build before and after: 0 pixels differ |
| The pass alone changes nothing | `neutral` on `roam_desert`: 0 pixels without edge smoothing; with it 1 of 255 on 0.8% of the pixels, along edges |
| The HUD stays | `roam_desert`: bars and letters have the same colours; only what shows through them is lit |
| The pictures between look the same | `smooth_camera` with `PSPRECOMP_MHFU_BETWEEN=2`: 0 pixels differ |
| The glow is as wide at every resolution | `hall_seat` at `InternalScale` 1, 3 and 8: 5.8, 7.1 and 7.1 of 255 brighter beside a fire; the first build, a fixed number of pixels wide: 1.3, 7.0, 13.8 |
| Little cost | village, on the graphics card, with a wait after each picture: 1.68 ms without, 2.03 with all of it (0.12 of that is the glow) |
| Every place has a row, a slip in the file does no harm | `lighting_test` |
| Soft shadows in the picture | `lighting` counts the shaded pictures; with `PSPRECOMP_MHFU_SHADE=0` none |
| A large monster's round shadow lies on the slope it stands on | `field_party` counts them; with `PSPRECOMP_MHFU_GROUND_SHADOW=0` none. Pictures of one moment: `docs/evidence/mhfu/monster_shadow.jpg` |
| Fires light what is near them and stay in their place while the camera turns | `fire_light`; with `PSPRECOMP_MHFU_FIRES=0` no light |
| Little cost | Guild Hall's dining room, on the graphics card: 3.16 ms without the light of the fires, 3.38 with; the processor 0.15 to 0.3 ms |
| The sun's shadows lie where the game's own sun puts them, and stay while the camera turns | `sun_shadows`, `sun_farm`, `sun_hunt` (the Desert: another sun in each area, none in its caves), `moon_shadows` (the Desert by night: away from the moon); with `PSPRECOMP_MHFU_SUN=0` none |
| Little cost | Pokke, on the graphics card: 2.39 ms without the sun, 2.62 with; in the crowd 3.36 and 3.81; a picture between two of the game's 0.1 ms more; the processor 0.1 ms. On a hunt in the Desert 3.0 without, 3.4 to 3.6 with |

## Milestone 09: one world per save slot (2026-12-26)

**Behaviour.** Each of the game's three characters has a Living World of its own: Pokke's hunters with their money, gear and
goods, what they lost and ask for, and the monsters of the regions. A new character gets a new one. It is written when the
game itself saves (bed, a quest's end, a new character) and at no other time, so leaving without saving takes back both, and
putting the save before back finds the world of its time (one is kept, `.old`; worlds set aside are kept as `.bak`). The files are
`SAVEDATA/LivingWorld/slot1.txt` to `slot3.txt`. Until now all characters shared `guild.txt` and `world.txt`: each character
that was there takes a copy of it, and the old files are only read. What hunters have learnt of the monsters' moves
(`moves.txt`) is a fact about the game and stays shared.

**Acceptance criteria, with evidence** (the build before fails each scene):

| Criterion | Evidence |
|---|---|
| The second character has its own world | `slot_two` |
| Leaving without saving takes the world back too | `slot_unsaved`: ten hours gone by, "Exit without saving?", Continue: 1074 s as before |
| A save keeps it | `slot_saved` |
| A new character over an old one: a new world, the old one set aside, though the name is the same | `slot_new` |
| The world from before is taken over, lost files too | `livingworld_save`, `save_lost` |
| A pack brought home is home in the same save as its things | `pack_failed` |
| Between two hunts nothing is read or lost | `pack_again` |
| The game closed right after a save at the bed, while the music still plays | `slot_quick` |
| A file held, read-only, cut short, of a later build, or another hunter's | `slot_file_test` |

## Milestone 10: errands for the lane's keepers (2026-12-27)

**Behaviour.** No wagon came from a hunting map of late: then one of the Lower Lane's keepers may be out of something that lies about
there, and asks the player for three to five of it (iron ore, honey, bones, frogs, spiderwebs, ice, dragon seeds). It is sold at that
stall, in the game's own Sell list, for three times what a shop pays, and no more than was asked for. Who brought it all buys that keeper's own wares 10%
cheaper for two and a half hours. One errand at a time, an hour between two, four hours to do it in. The village speaks of it, and it is on the Guild
Hall's page "Wanted in Pokke". Only from maps this character can go to. No monster is needed, so it is something to do for a new hunter, and a reason to go
out by the gate without a quest.

**Acceptance criteria, with evidence:**

| Criterion | Evidence |
|---|---|
| Asked, sold at that stall for that price, thanked | `errand_iron`; with `PSPRECOMP_MHFU_ERRANDS=0` nobody asks and the ore sells for 60z |
| At another stall than the hunters', and its wares are cheaper afterwards | `errand_seeds` |
| Never what a shop sells, never from where the player cannot go, first from where the hunters lost | `errand_test` |
| Two errands within the time of thanks: both keepers keep their word | `errand_test` |
| Every line fits the talk box and is true when the road opens meanwhile | `errand_test` |
| Saved half done and done | `errand_test` |
| On the hall's page, with the stall's place, inside the paper | `hall_list`, `errand_test` |

What a trip brings was read from the village's own gathering quests (10101 to 10301): a thing is asked for only where about three or more of it can be expected.

## Milestone 11: every hunting map remembers (2027-01-01)

**Behaviour.** Milestones 02 and 03 for the other six maps: the Jungle, Desert, Swamp, Volcano, Forest and Hills and the Great
Forest are one region each. A monster that got away hurt is met with its wounds, healing as expedition time goes by. One that was
slain or caught is gone: out there without a quest its place stays empty until another moves in, half an hour of expedition time later.
The herds are counted, grow back and are fed on. The Snowy Mountains keep their four regions, and only they have the camp's travel menu.
And the village speaks of it: who is gone, who has come, who is still hurt (the two newest).

**Different from the Snowy Mountains, on purpose:**
- **A quest can always be done.** With one region there is nowhere to travel to. So a quest whose monster is dead there
  brings a new one (the Guild would not have sent for a hunter otherwise), and the herds are kept small only on a trip without a quest.
- **Only health is put back, not the place.** The monster begins where the quest puts it, so nothing stands where its map has no floor for it.
- **Elder dragons and others of which there is one** are not touched, on any map.

**Acceptance criteria, with evidence** (controls by `PSPRECOMP_MHFU_WORLD_MAPS=0`, the Snowy Mountains only):

| Criterion | Evidence |
|---|---|
| Wounds are there again | `lasting_jungle`: a Velocidrome with half its health; the control has a whole one |
| Felled, home, out again: gone | `lasting_twice`, in one run; the control has a whole one both times |
| Another moves in | `lasting_desert`: 40 minutes later, in the field |
| The Great Forest, where area 255 is a place and no mark | `lasting_great`: nothing of the dead one in seven areas; one of two Mosswines felled, one there on the second way through |
| Two of a kind in one quest | `lasting_pair`: one there with its wounds, one away; the build before the fix made the dead one the living one's double |
| A quest brings its monster all the same | `lasting_quest`, the Jungle's Daimyo Hermitaur |
| A kind that lives on two maps stays on its own | CTest `mhfu_ecology` |
| The village's words, each in the talk box | `village_wild`, CTest `mhfu_talk`, `mhfu_ecology` |

**Limits.**
- What the village's hunters slew in the background was not taken from the regions. Since milestone 12 it is.
- A monster hurt and left comes back hurt on the next quest too, so a quest tried again at once is easier. It was so in the Snowy Mountains.
- Walked by a test hunter and by day for the most part, not yet by a person.

## Milestone 12: one wild for the village's hunters and the player (2027-01-01)

**Behaviour.** The village's hunters hunt the very animals the player meets. One they bring down is gone from its map until another
moves in, 40 minutes of play later or after half an hour on expeditions, whichever is first. One that beat them is there with the wounds
they gave it, and heals. They set off only after one that is there and that no other party is after (but see the limits). And the gate's page "Where to?" says of the map chosen what lives there, what
is hurt and what is gone for now, as far as the village knows.

**Rules:**
- **A quest can still always be done.** If the village's hunters had the last one, the quest brings another, in the Snowy Mountains too.
  What the player felled himself in the Snowy Mountains stays gone, as since milestone 02.
- **Whose kill it was** is kept: a monster they had hurt and the player finishes is the player's; one they finish before his eyes
  without his help is theirs.
- **Brought down while the player is in another region** of the Snowy Mountains: if he had met it with them, he finds it slain there
  when he comes back, and it counts for his quest.
- **The page lists as living there only what a trip can bring**, a kind whose quest is done; as gone also one whose quest is still to come.
  It goes by the region one sets out to, and by the others only for a kind never known in that one.
- **Two clocks.** Play time runs in the village too, expedition time only out there. Hunts go by the first, so what comes of them goes on at
  home as well; out there wounds heal by the regions' own clock.

**Acceptance criteria, with evidence** (control `PSPRECOMP_MHFU_WORLD_HUNTED=0`: their hunts leave the wild alone):

| Criterion | Evidence |
|---|---|
| Slain in the background, gone on a trip, and the page says so | `lasting_hunted`, a Velocidrome of the Jungle; the control meets a living one |
| A quest brings its monster all the same | `lasting_hunted_quest`, the Giadrome |
| Slain while the player was in another region | `lasting_fallen`: it lies there; **not shown yet: that the quest is cleared** (STATUS.md) |
| The wild does not run empty | CTest `mhfu_wild`, 24 worlds of 200 hours: 16% of the monsters gone at a time, 33% at most |
| The hunters do as well as before | the same test: 27025 hunts won against 27098, gear level 9.7 against 9.9 |
| Never two parties after one animal, nor one after a dead one | the same test, 28800 looks |

**Limits.**
- A party that finds everything gone goes after one that has just come, so a few hunts are of an animal nobody has seen.
- Of a kind a party has just come home from the page says nothing for a while: they have not told yet.
- Herds are not touched by their hunts.
- The page has room for two or three names of each, and " ..." for the rest.
- Seen by a test hunter, not yet by a person.

**Next:** the owner's word on the lighting.
