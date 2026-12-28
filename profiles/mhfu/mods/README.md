# MHFU's mods

What this port adds to the game, a folder for each mod. In the game: **Game
Menu, MODS**, where each is Active or Inactive.

| Folder | Mod | What it is |
|---|---|---|
| [`living_world/`](living_world/README.md) | Living World | The people, the lower lane, the dining room, and hunters with lives of their own |
| [`modern_controls/`](modern_controls/README.md) | Modern controls | Mouse camera, PC keys, the item bar, a gamepad layout |

Beside the built game each has a folder of the same name, `mods/<id>/`, with
its `mod.ini` (`active = yes` or `no`) and its own settings. Take the folder
away and the mod is not installed. The code is compiled into the game: these
folders switch it, they do not carry it. Lua mods (a folder with a `mod.lua`)
do not run in this game yet; in Coded Arms they do.

The list of mods and the switches each sets: `../host/mhfu_mods_rules.cpp`.
The page: `../host/mhfu_mods_menu.cpp`. Used by both mods and so in
`../host`: stage editing, ground, letters, and the town maps' unbuilt sides.
