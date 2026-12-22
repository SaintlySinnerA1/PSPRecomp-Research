# Living World mod: milestone handoffs

The owner's brief ("MHFU PC: Living World Mod") builds a persistent world one
playable milestone at a time. Code: `host/mhfu_world.cpp`. Measurements and
wrong turns: [LEARNINGS.md](LEARNINGS.md), 2026-12-19 sections.

## Milestone 01: regions and travel (2026-12-19)

**Behaviour.** With `PSPRECOMP_MHFU_LIVING_WORLD=1`, a Snowy Mountains quest
becomes four regions (North, South, East, West) on the same scenery. At camp,
T opens a travel menu (W/S, Enter, Esc). A trip fades out, writes the
destination's own large monsters into the game (HP, area, position), returns
the hunter to the camp start, fades in and shows the region name. The quest
clock keeps running. F7 shows every region's monsters and a journal. The
regions are saved between quests in `SAVEDATA/LivingWorld/world.txt`.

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
with the game off). Rules in `host/mhfu_ecology.cpp`, numbers in its header:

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

**Next (milestone 04, NPC hunter parties).** One party first: hunters as
their own objects (never party slots), with a region of their own to hunt in
off screen by the same rules, and news of it in the village. The owner's
design (2026-12-22):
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
