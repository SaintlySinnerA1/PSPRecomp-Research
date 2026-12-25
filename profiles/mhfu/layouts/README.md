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
lane
copy MESH DX DZ [DY|g [TURN]]
hide MESH
```

- **`ground`**: new ground over the area x0..x1, z0..z1 (game units; the
  default is 1500 6000 19500 19500), in quads of `step` (default 125; keep
  it a divisor of 500 so the texture repeats without seams). The area may
  reach out to 50000 in x and z; it cannot go below 0 (the game's
  collision grid starts there, and is made bigger when the ground goes past
  20040). Far from the village (over 2000 units), blocks of quads are built
  as one 500-unit quad where that keeps the ground's shape within 60 units,
  so a big area still fits in the game's memory. The ground continues the
  village's own floor at its height, rolls into hills away from it, rises into snowy hills at the east, west and
  south edges and drops away at the north edge, so the mountain view stays
  open. The hunter walks to the hills' foot (2300 in) and the cliff's top
  (900 in); the hills and the cliff are scenery. It is drawn with the
  village's own grass and snow and is walkable; the village's edge walls
  with new ground behind them open, and the
  camera follows the hunter over it. The cloud bank that rings the
  village is pushed out to stay beyond the new ground.
- **`lane`**: the lower lane: a street of homes with a work yard, hot springs, a hollow and a top street with more homes, on
  land of its own south-east of the village, over a bridge from the ledge
  beside the Farm Lift. It takes no numbers, and does not go together with
  `ground`. The village itself stays as it is, but for the one wall that
  closes that ledge. The switch `PSPRECOMP_MHFU_VILLAGE_LANE=1` does the
  same without a layout file. Keep to its rules when adding to it: new
  buildings, collision and camera room stay outside the village (x over
  13000); no `hide` and no `ground` to open other ways; roofs and timber
  like the village's own; the path trodden, snow in the corners nobody
  uses; the open side low, so the village and the mountains stay in view.
- **`copy`**: a copy of village mesh `MESH` (0..21; 7 is the hunter's
  house), moved by `DX`, `DZ`. `DY` moves it up; `g` or nothing sets it on
  the ground where it lands. `TURN` turns it, in degrees, about its middle.
  The copy is solid (a box of walls round its footprint). A copy of a
  piece with a door or sign has it too: □ at a copy of the hunter's house
  enters the house (you come back out there too, 2026-12-22).
- **`hide`**: village mesh `MESH` is not drawn. Copies of it still are,
  and its walls and floor stay, so a hidden piece is still solid. Its door
  or sign goes with it.

## In-game editor

With a layout file set (it may not exist yet), press **F6** in the village.
The keys stop moving the hunter and edit the layout instead; F6 again gives
them back. A panel at the top left shows the selected piece and the keys.

| Key | |
|---|---|
| W A S D, or hold the left mouse button and move the mouse | move the piece (W is away from the camera) |
| Q E, or hold the right mouse button and move the mouse | turn it |
| R F | raise, lower (it then keeps that height) |
| G | back on the ground |
| Shift | faster |
| Tab (Shift+Tab) | next (previous) piece |
| X | the piece nearest the hunter |
| N | a new piece in front of the hunter (a copy of the selected piece's mesh, or of the hunter's house) |
| [ ] | change the piece's mesh, in the same place |
| Delete | remove the piece |
| H | hide the village's own mesh nearest the hunter, or show it again |
| Ctrl | the pointer (see below), on or off |
| B | the ground's edges (see below), or back to the pieces; turns the new ground on if it is off |
| Z, Y | undo, redo |
| Enter | save to the layout file |
| U | back to the layout file as saved |

**The pointer.** Ctrl lets the mouse go: press on a piece to select it and
drag it over the ground (the point taken stays under the pointer), or press
on the ground to bring the selected piece there (the middle of its footprint
under the pointer). While the pointer is free, Q and E turn the piece (the
mouse drags do not). Ctrl again gives the mouse back to the camera. The
selected piece has a dotted yellow footprint and an arrow over it; the other
pieces show their numbers.

**Undo.** Z undoes one step and Y does it again. A step is one key press
(N, H, Delete, [ ], G), one pointer press with its drag, or a run of
held-key moves with no pause longer than a third of a second. U (back to
the file) is a step too. Up to 200 steps are kept while the game runs.

**The ground.** B selects the edge of the new ground nearest the hunter;
Tab goes to the next edge. W A S D (or a left-drag) move it as they move a
piece; with the pointer, a press on the ground brings the nearest edge to
it, and dragging moves it on. The edges stay within 0 to 50000 on both axes
(the default area can grow about 1500 east and 6000 north, and up to 30000
west and south), at least 4000 apart, and 2500 from the hunter, who would
otherwise be left beyond the walls at the hills' foot. The outline is drawn
dotted; the new ground is built once the edge rests (about
50 ms), not while it moves.

The village is rebuilt about ten times a second while a piece moves (about
15 ms each). Saving keeps the comment lines at the top of the file and
writes the rest from the layout: other comments are not kept. Editing the
file by hand while the editor is open replaces unsaved changes.

How it works, and what is still missing, is in `../LEARNINGS.md` ("A bigger
Pokke", "New ground round Pokke" and "The in-game village editor").

`pokke_bigger.txt` is an example. `pokke_lower_lane.txt` is the lower lane.
