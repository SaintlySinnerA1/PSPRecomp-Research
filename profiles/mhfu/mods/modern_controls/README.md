# Modern controls

On until it is made inactive; then the PSP's own controls and camera are back.

| Files | What |
|---|---|
| `mhfu_camera` | the mouse and right stick turn the camera, on a hunt and in town |
| `mhfu_controls` | keyboard, mouse and gamepad layout, aiming |
| `mhfu_menu_mouse`, `mhfu_menu_mouse_rules` | the pointer in the game's menus: the row under it, and a click takes that row |
| `mhfu_key_caps`, `mhfu_key_caps_rules` | the player's keys where the game draws a button (PSP buttons again while a gamepad is used) |
| `mhfu_model_viewer` | the smith's armour and weapon models: drag to turn, wheel to zoom |
| `mhfu_item_bar`, `mhfu_item_bar_rules` | the wheel along the item bar, 1 to 4 for its first items |

The keys are in `mods/modern_controls/keys.ini` beside the game, written with
the defaults the first time (until 2026-12-24 `mhfu_keys.ini` beside the
executable, which is moved there). For the mouse it has `mouse_speed` (1),
`mouse_smooth` (off: the view goes with the mouse at once; on: it glides after
it), `camera_swing` (pad: only with a gamepad does the camera swing in behind a
running hunter) and `aim_speed`. A file from an older version gets the new
lines at its end. The `menu_` lines are the keys in menus; a key can be used
both there and in the field. Switches for tests:
`PSPRECOMP_MHFU_CONTROLS=psp`, `_MOUSE_CAMERA=0`, `_ITEM_BAR=0`, `_KEYS=<file>`,
`_MENU_MOUSE=0` (the old way to find the menus' rows), `_KEY_CAPS=0`,
`_MENU_KEYS=0`, `_MODEL_VIEWER=0`, `_MOUSE_SMOOTH=1`
and `_CAMERA_HOLD=0` (the game turns a hunt's view back from walls,
and the eye does not go up over the hunter there).
