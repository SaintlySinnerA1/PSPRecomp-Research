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
