# Developer console

Press **`** (the key left of 1) or **F1** in the game window. A translucent
panel drops over the top of the picture; the game keeps running underneath.
While it is open the keyboard types into it instead of playing, and the mouse
is released. **Esc**, **`** or **F1** closes it, and in a level the mouse is
captured again.

Commands run between two game frames, on the game's own thread, so they read
and change the game the way the game itself does. Separate several with `;`.

| Key | |
| --- | --- |
| Enter | run the line |
| Up / Down | history |
| Tab | complete a command name, or a symbol name after `peek`, `poke`, `call`, `sym`, `where` |
| PgUp / PgDn, mouse wheel | scroll the log |
| Ctrl+V | paste (several lines become `;`-separated commands) |
| Ctrl+L | clear the log |
| Ctrl+U, Ctrl+Backspace | delete to the start of the line / the previous word |

## Commands

| Command | |
| --- | --- |
| `help [command]` | list the commands, or explain one |
| `god [on\|off]` | keep your health full |
| `infammo [on\|off]` | keep every gun's reserve ammo full (you still reload) |
| `heal` | fill your health |
| `pos` | your position, heading, pitch and health |
| `tp <x> <y> <z>` | teleport; `~` is relative (`tp ~ ~ ~100`) |
| `face <degrees>` | turn to a heading; 0 is +Z, 90 is +X; `face ~180` turns around |
| `goto <id>` | teleport to an object |
| `ents [actors\|creatures\|items\|gimmicks\|all]` | list live objects: id, type, position, distance, health |
| `enemies` | the 93 creature types `spawn` takes (from the game's `kEnemyTypeWords`) |
| `spawn <index\|typeword> [dist] [count]` | spawn creatures in front of you (default 60 units, max 32 at once); index 0 is the player type and is refused |
| `remove <id\|enemies\|items>` | take objects out of the level |
| `sound <code>` | play a sound effect |
| `peek <addr\|symbol> [n] [b\|h\|w\|f\|s]` | read guest memory (`peek g_players 4`, `peek Player_Die+8`) |
| `poke <addr\|symbol> <value> [b\|h\|w\|f]` | write guest memory (a value with a `.` is a float) |
| `call <function> [args...]` | call a game function with up to six integer arguments (no return value yet) |
| `sym <prefix>`, `where <address>` | look up names in `re/symbols.txt` |
| `devflags [b0 b1 b2 b3]` | Konami's developer switches (sector select, level select, all weapons) |
| `exec <file>`, `echo`, `clear` | |

Addresses accept any name from `re/symbols.txt`, with `+`/`-` offsets.
`peek`/`poke`/`call` act directly on the running game: a wrong address or
argument can crash it, as it would on a PSP.

## Scripts

* `autoexec.cfg` next to `CodedArmsNative.exe` runs once at startup
  (`PSPRECOMP_CONSOLE_AUTOEXEC` names another file). One command per line;
  `#` and `//` start comments.
* `PSPRECOMP_CONSOLE_FILE=<path>`: whenever that file appears, its lines are
  run and the file deleted, so a script or test can drive the console
  without a keyboard.
* Every console line is also written to stderr as `[console] ...`.

The console never saves the game itself. What it changes in a level (ammo
from `infammo`, say) is carried over like anything else that happens there
if you clear the level and then save.
