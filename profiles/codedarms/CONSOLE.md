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

## Lua

The console runs Lua 5.5 (`third_party/lua`, unmodified, MIT licence). Lua
runs on the game thread between frames, like every other command.

| Command | |
| --- | --- |
| `lua <code>` | run a line of Lua |
| `=<expression>` | print a value: `=game.pos()`, `=#game.ents("enemies")` |
| `luafile <name>` | run `<lua folder>/<name>.lua` (`luafile examples/arena`) |
| `exec <file>.lua` | the same, for any path |
| `lua_reset` | throw the Lua state away and start again (re-runs `autorun/`) |

A line starting with `lua ` or `=` goes to Lua whole, so `;` inside it is
Lua's, not the console's. A word the console does not know is tried as a
script command (`command.add` below); `help` lists those too.

**The lua folder** is `PSPRECOMP_LUA_DIR` if set, else `lua/` next to
`CodedArmsNative.exe`, else the profile's `lua/` folder in the source tree.
`require` looks there. Every `autorun/*.lua` in it runs, in name order, when
the game starts and after `lua_reset`. `examples/` has `basics.lua` (`regen`,
`nearest`) and `arena.lua` (`arena [waves] [enemy indexes...]`, `arena_stop`).

**Safety.** `os.execute`, `os.exit` and `io.popen` are removed (the rest of
`io` and `os` are there, so a script can still read and write files). A
script that runs for 3 seconds without returning to the game is stopped with
an error, so `while true do end` cannot hang the game -- loop with `async`
and `wait` instead. An error in a hook or timer prints a traceback and removes
that hook or timer; the others keep running.

### `game`

Objects are passed as an id (the number `ents` shows) or a pointer; leaving
one out means the player. Positions are game units; yaw is radians, 0 = +Z,
π/2 = +X.

| Function | |
| --- | --- |
| `game.read8/16/32(addr)`, `game.readf(addr)`, `game.readstr(addr [, max])` | read guest memory; `addr` is a number or a name from `re/symbols.txt` (`"g_players+4"`) |
| `game.write8/16/32(addr, v)`, `game.writef(addr, v)` | write guest memory |
| `game.sym(name)`, `game.name(addr)` | name → address, address → `name+offset` |
| `game.call(fn, ...)` | call a game function now and get its result (see [MODDING.md](MODDING.md)) |
| `game.call_later(fn, ...)` | queue a call for the next frame, up to six integer arguments (no result) |
| `game.player()` | the player object's pointer, or nil outside a level |
| `game.ents([filter])` | a list of tables `{ptr, id, typeword, type, variant, kind, player, x, y, z, hp}`; filter `actors` (default), `creatures`, `enemies`, `items`, `gimmicks`, `all` |
| `game.ent(obj)` | one such table |
| `game.find(id)` | the object's pointer, or nil once it is gone |
| `game.pos([obj])`, `game.setpos([obj,] x, y, z)` | position |
| `game.yaw([obj])`, `game.setyaw([obj,] yaw)` | heading |
| `game.health([obj])`, `game.sethealth([obj,] v)` | health (for the player, also its maximum) |
| `game.spawn(kind, x, y, z [, yaw])` | spawn a creature; `kind` is an `enemies` index or a typeword; returns its id |
| `game.spawn_front(kind [, distance])` | spawn in front of you, facing you |
| `game.remove(obj)` | take an object out of the level |
| `game.forward(yaw)` | the unit vector `x, z` for a heading |
| `game.sound(code)` | play a sound effect |
| `game.time()` | the game clock, in seconds |
| `game.command(line)` | run a console line (`game.command("god on")`) |

`print` writes to the console.

Mods (folders of scripts with their own models and sounds), hooks on game
functions, models, HUD drawing and sound are in [MODDING.md](MODDING.md).

### Hooks, timers, coroutines, commands

```lua
hook.add("frame", "name", fn)       -- every game frame
hook.add("level_start", "name", fn) -- the player is placed in a level
hook.add("level_end", "name", fn)   -- the level is left (cleared, quit, died and retried)
hook.add("death", "name", fn)       -- the player dies
hook.remove(event, "name")
hook.run(event, ...)                -- raise your own events

timer.simple(seconds, fn)
timer.create("name", seconds, reps, fn)  -- reps 0 repeats forever
timer.remove("name"); timer.exists("name")

async(function()        -- a coroutine; wait() lets the game run on
  print("now")
  wait(2)
  print("two seconds later")
end)

command.add("name", function(arg1, arg2, ...) end, "help text")
command.remove("name")
```

Adding a hook or timer with a name already in use replaces it, so running a
script twice does not double it up. `level_start` is not raised for the level
you are already in when a script loads (or on `lua_reset`); check
`game.player()` for that.

The console never saves the game itself. What it changes in a level (ammo
from `infammo`, say) is carried over like anything else that happens there
if you clear the level and then save.
