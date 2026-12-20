# Village layouts

A layout says what to change in Pokke Village: new ground round it and
copies of its own buildings. It is a short text file of our own. It holds
mesh numbers, moves and areas, never game data, so layouts can be shared and
published. Everyone who has the game gets the same village from the same
layout.

Point the game at one with `PSPRECOMP_MHFU_VILLAGE_LAYOUT=<path>`. The file is
read again whenever it is saved, while you play: edit it in any text editor
next to the game, save it, and the village changes (about half a second).
A line it cannot read is reported in the log, and the layout in use stays as
it was. An empty layout gives the village back as the game has it.

The same changes can be made with switches instead of a file:
`PSPRECOMP_MHFU_VILLAGE_GROUND` (`1`, or `x0,z0,x1,z1[,step]`) and
`PSPRECOMP_MHFU_VILLAGE_BUILD` (`mesh@dx,dz[,dy|g[,turn]];...`). With a layout
file the file wins.

## Lines

One change a line; `#` starts a comment.

```
ground [x0 z0 x1 z1 [step]]
copy MESH DX DZ [DY|g [TURN]]
hide MESH
```

- **`ground`**: new ground over the area x0..x1, z0..z1 (game units; the
  default is 1500 6000 19500 19500), in quads of `step` (default 125; keep
  it a divisor of 500 so the texture repeats without seams). The village's
  collision grid covers 0..20040 on both axes, so the area must stay inside
  it. The ground continues the village's own floor at its height, rolls
  into hills away from it, rises into snowy hills at the east, west and
  south edges and drops away at the north edge, so the mountain view stays
  open. It is drawn with the village's own grass and snow and is walkable;
  the village's edge walls with new ground behind them open, and the
  camera follows the hunter over it. The cloud bank that rings the
  village is pushed out to stay beyond the new ground.
- **`copy`**: a copy of village mesh `MESH` (0..21; 7 is the hunter's
  house), moved by `DX`, `DZ`. `DY` moves it up; `g` or nothing sets it on
  the ground where it lands. `TURN` turns it, in degrees, about its middle.
  The copy is solid (a box of walls round its footprint).
- **`hide`**: village mesh `MESH` is not drawn. Copies of it still are,
  and its walls and floor stay, so a hidden piece is still solid.

How it works, and what is still missing, is in `../LEARNINGS.md` ("A bigger
Pokke" and "New ground round Pokke").

`pokke_bigger.txt` is an example.
