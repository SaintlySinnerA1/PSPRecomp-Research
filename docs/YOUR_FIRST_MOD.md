# Your first mod

A mod is a small text file the game reads. Nothing in the game's own files
changes: take the file away and the mod is gone. This one is for Coded Arms.
[Build and run the game](../profiles/codedarms/README.md) first.

![Coloured sparks burst in a Coded Arms level](evidence/codedarms/fireworks.jpg)

## Fireworks

The mod is one file:
[`profiles/codedarms/mods/fireworks/mod.lua`](../profiles/codedarms/mods/fireworks/mod.lua).
It is there already. Start the game, enter a level and press **F8**.

(If there is a `mods` folder beside `CodedArmsNative.exe`, the game looks only
there: copy the `fireworks` folder into it.)

Eight bursts of coloured sparks go off in front of you. They are in the level,
not on the screen: turn away and they stay where they are.

**Now change it.** Leave the game running. Open `mod.lua` in any text editor,
change a number, save, and press F8 again a moment later.

| Try | What happens |
|---|---|
| `SPARKS = 200` | fuller bursts |
| `SECONDS = 6` | slow, lazy ones |
| `DISTANCE = 60` | further away, and bigger to match (a wall can hide them) |
| another colour in `COLOURS` | `"#ff8800"` is orange, as on a web page |

**If nothing happens,** press **F1** for the console, type `mods` and press
Enter. It lists every mod and says whether it loaded. A typing mistake shows
there as a line that starts with `lua error` and gives the line number. Fix it,
save, press **F1** again to close the console (F8 does not reach the mod while it
is open), then press F8.

**How it works.** The mod asks the game for three things: tell me every frame
(`hook.add`), tell me where the camera is (`render.camera`), and draw a spark
here (`render.sprite`).

**To start your own,** copy the folder, give it another name without spaces, and
change `f8` in the copy to another key, such as `f7` (or F8 starts both).
Everything else you can ask for is in
[MODDING.md](../profiles/codedarms/MODDING.md) and
[CONSOLE.md](../profiles/codedarms/CONSOLE.md).

**Only run mods from people you trust:** a Lua mod can read and write your files.

## And Monster Hunter Freedom Unite?

Lua mods do not run in it yet. What can be changed without programming is the
village: buildings are placed by a text file, which the game reads again when
you save it. See [the layouts guide](../profiles/mhfu/layouts/README.md).
