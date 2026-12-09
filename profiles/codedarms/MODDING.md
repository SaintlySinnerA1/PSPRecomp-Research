# Modding

The port can run mods: folders of Lua scripts plus their own models,
textures and sounds. A mod can hook or replace the game's own functions,
call any game function, put new models in the world, draw on the HUD and
play sounds. The Lua basics (the console, `game.*`, hooks, timers,
commands) are in [CONSOLE.md](CONSOLE.md); this file covers mods and the
modding API on top of them. Engine facts mods rely on (addresses, object
layout, messages) are in [re/engine_notes.md](re/engine_notes.md).

Nothing here changes the game's own files, and nothing is saved by it:
mods live in their own folder and only run while the game runs.

## Mod folders

```
mods/
  disabled.txt          names of mods not to load, one per line
  mymod/
    mod.lua             runs when the game starts and after every reload
    boss.glb            anything else the mod loads
    sounds/roar.wav
```

**The mods folder** is `PSPRECOMP_MODS_DIR` if set, else `mods/` next to
`CodedArmsNative.exe`, else the profile's `mods/` folder in the source tree.

Each mod runs in its own environment (globals it sets stay its own; it still
sees everything global). It gets `MOD`:

| | |
| --- | --- |
| `MOD.name`, `MOD.dir` | the folder's name and full path |
| `MOD.file(path)` | a path inside the mod's folder |
| `MOD.require(name)` | `require` for the mod's own `name.lua` files |

Paths given to `model.load`, `render.texture` and `sound.load` may also be
relative to the mods folder (`"mymod/boss.glb"`).

| Console command | |
| --- | --- |
| `mods` | list the mods, loaded or not, with any load error |
| `mod_enable <name>`, `mod_disable <name>` | (writes `disabled.txt`) and reloads |
| `mod_autoreload [on\|off]` | reload all scripts when one changes (on by default) |
| `lua_reset` | reload everything now |

A reload removes every hook, override, model, texture and sound the scripts
made, and frees the mod memory, before running the scripts again.

## Hooking the game

```lua
-- Before: see/change arguments, or skip the function by returning a value.
game.hook("Actor_ApplyDamage", "half_damage", function(call)
  call.a2 = call.a2 // 2          -- argument registers a0..t3, f12..f15
end)

-- After: see the result (call.v0, call.v1, call.f0) and replace it.
game.hook(0x088EDF58, "log", function(call) print(call.v0) end, "after")

game.unhook("Actor_ApplyDamage", "half_damage")
```

A function is an address or a name from `re/symbols.txt`. Returning a value
from a "before" handler skips the game's function: an integer becomes v0, a
float f0, `true` skips leaving v0 alone. Several mods can hook one function;
handlers run in name order and the first non-nil result wins. A handler that
errors is removed.

Hooks work on any game function, however it is called (the recompiler
checks hooked addresses even on direct jumps inside a code unit).

### One object's behaviour

```lua
-- This enemy's message handler slot 9 (damage, message 4) runs our code.
game.override(enemy, 9, function(call)
  print("hit!", call.object)
  -- return nil: the game's own handler runs afterwards; anything else skips it
end)
game.override(enemy, "state", function(call) ... end)   -- its per-frame state
game.restore(enemy [, slot])
```

The object gets its own copy of its vtable, so other objects of the same
kind are unaffected. Overrides go away with the object.

## Calling the game

| Function | |
| --- | --- |
| `game.call(fn, ...)` | call a game function now and get `v0, f0, v1` back. Integers (and symbol names) go in a0..t3 and then on the stack; Lua floats go in f12..f19 |
| `game.call_later(fn, ...)` | queue a call for the next frame (no result) |
| `game.alloc(size)`, `game.free(ptr)` | memory for mods (about 15 MB, zeroed, outside the game's heap) |
| `game.vec(x, y, z [, w])` | a temporary vector in guest memory (valid this frame), for functions taking `float*` |
| `game.readvec(ptr)` | `x, y, z, w` from a vector |
| `game.raycast(x1, y1, z1, x2, y2, z2 [, mask [, exclude]])` | nearest hit on the line: `x, y, z, nx, ny, nz, id, typeword` (nil if clear) |
| `game.ground(x, y, z [, down])` | floor height below a point |
| `game.los(a, b [, height])` | true when nothing solid is between two objects |
| `game.damage(target, attack [, attacker [, kind]])` | send the game's own damage message |

A called function must not wait for another thread (sleep, wait for a
vblank, load a file): `game.call` raises an error instead of letting it
switch threads. Short game functions (maths, queries, spawning, messages)
are fine.

## Models

```lua
local boss = model.load(MOD.file("boss.glb"))   -- .glb, .gltf or .obj
print(boss:info().triangles, table.concat(boss:animations(), ", "))
local inst = boss:instance()
inst:play("idle")                               -- loops, 0.2 s cross-fade
inst:play("attack", {loop = false, fade = 0.1, speed = 1.5})

hook.add("frame", "boss", function()
  inst:update()                                 -- advances by game.dt()
  inst:draw(x, y, z, yaw, scale, {tint = "#ff8080"})
  local hx, hy, hz = inst:node("hand_R")        -- a bone, in the world
  if inst:finished() then inst:play("idle") end
end)
```

* glTF 2.0: meshes, materials (base colour, base colour texture, alpha
  blend), node hierarchy, skins (4 weights), animations (translation,
  rotation, scale; step and linear, cubic-spline keys sampled linearly).
  Textures in PNG, TGA, BMP or DDS; embedded or external buffers and images.
* OBJ with MTL (`Kd`, `map_Kd`, `d`).
* Not yet: JPEG textures (the mesh draws untextured with a warning), morph
  targets, sparse accessors.

Models are skinned and lit on the GPU by a compute shader (one directional
light plus ambient; `{lit = false}` for flat colour) and drawn into the game's 3D scene with its
camera, depth buffer and fog, before the weapon and HUD. They follow smooth
mouse look and frame interpolation like the game's own geometry. Draw calls
last one game frame, so draw every frame.

`inst:animation()` returns the current name, time and duration;
`inst:time(t)` jumps, `inst:speed(s)` changes the rate, `inst:play(nil)`
returns to the bind pose.

`item:draw_on(holder, node[, {tint, lit, at, rot}])` draws an instance
placed by a node of another instance as of the holder's last draw (its scale
carries over): a sword in a hand, a shield on an arm. `at = {x, y, z}`
(model units) and `rot = {x, y, z}` (degrees about the node's own X, then Y,
then Z) shift it from the node: `dao_dragon` hangs DAO's quivers on `Prop09`
this way. One instance of a prop can be drawn on many holders in a frame.
A DAO prop (a `dao:` model) goes on in DAO's own axes, as the game attaches
it: its Z-up to Y-up root turn is left out, since the hard point already
carries it (with it, a bow lay flat along the arm).

`inst:draw(x, y, z, yaw, scale, {pitch = a})` tilts the model's +Z end up by
`a` radians before the yaw turns it (an arrow along its flight).
`model:bounds()` covers rigid meshes as well as skinned ones, so a prop's
long axis can be read off. `model:support(dx, dy, dz)` returns the vertex
farthest along a direction (in the same model space), and `inst:to_world(x,
y, z)` places a model point in the world as of the instance's last `draw` or
`draw_on`: `dao_dragon` finds a bow's tips this way and strings it with
`render.line` (DAO draws bowstrings apart from the bow model, which has
none).

Crowds: a model outside the camera's view is not skinned or drawn. On the
GPU a mesh is uploaded once and each draw sends only its joint matrices, so
a hundred 10,000-vertex DAO soldiers hold 60 fps and three hundred about 50;
what is left is the Lua that moves them, so a far-off instance can be updated
every second or fourth frame with the summed time.
`PSPRECOMP_GPU_SKIN=0` falls back to skinning on the CPU (about 15 ns a
vertex, spread over `PSPRECOMP_SKIN_THREADS` worker threads; 0 = none),
where an instance whose pose has not changed since its last draw reuses its
last skinned vertices.
`render.model_stats()` tells where model drawing spent its time since the
last call.

### Dragon Age: Origins models

If Dragon Age: Origins is installed, its creatures load straight from the
game's own files: nothing is extracted or copied. The install is found in the
usual Steam folders, or set `PSPRECOMP_DAO_DIR` (the folder holding
`packages/`), or call `dao.root(path)`.

```lua
local ogre = model.load("dao:cn_bdy_ogra_0.mmh", {
  parts = {"cn_hed_ogra_0", "cn_eye_ogra_0"},   -- head, eyes: same skeleton
  animations = "c_dsogre.*",                     -- glob(s) over .ani names
})
local inst = ogre:instance()
inst:play("c_dsogre.tal_roar")
-- in the frame hook: about 6 game units per DAO metre looks right
inst:draw(x, y, z, yaw, 6)
```

* `dao.find("*ogr*.mmh")` lists resource names (glob, sorted, 200 by
  default); `dao.count()` is how many were indexed; `dao.root()` returns
  the install in use.
* Archives are read from `packages/core` (override, patch, data, textures)
  and then `Addins/` and `modules/` (encrypted DLC archives are skipped).
  A loose file with the same name in your mod folder wins.
* Body pieces are `.mmh` (`cn_bdy_*`, `cn_hed_*`, `cn_eye_*`,
  `dm_har_*`...); the `_0` files are the full-detail ones. Animations are
  named after the file without `.ani`.
* `render.texture("dao:name.dds")` loads a DAO texture for the HUD; plain
  `.dds` files work anywhere images do.
* Diffuse textures only (no normal or specular maps); hair and other alpha
  materials draw blended. Packed hair textures are tinted with
  `hair = {r, g, b}` (default a mid brown). Root motion in the animations
  moves the model. Formats: [re/dao_formats.md](re/dao_formats.md).
* `model:bounds()` returns the bind-pose box (min x, y, z, max x, y, z) in the
  model's own units (DAO metres, Z up), for measuring.

### Dragon Age: Origins levels

```lua
local lvl = dao.level("lak403d")             -- the Mountain Top
-- level point (lx, ly, lz) lands on game point (gx, gy, gz), 8.557 game
-- units per DAO metre (Coded Arms eye height / DAO eye height)
lvl:place(gx, gy, gz, 8.557, lx, ly, lz, yaw)
lvl:collide(true)                             -- the player walks on it
hook.add("frame", "level", function() lvl:draw() end)
```

* `dao.level(name [, options])` loads every room (`.rml`), its props, the
  collision (`.opf`) and the area settings (`.arl`). Options: `water`
  (false), `vistas` (true: distant mountains), `collision` (true), `sky`
  (true), `sky_brightness` (1), `area_light` (true: lit by the area's sun
  with sky-coloured shadows), `light = {x, y, z}` and `ambient` (0.5) to
  override the lighting, `terrain_detail` (true), `terrain_collision`
  (true: the terrain itself is also solid; DAO's own physics mesh has gaps,
  as its characters walk on a navigation mesh instead).
* Sky: DAO draws its sky in a shader, so the importer builds one from the
  area settings: a scattering dome for the sun's position and colour, a sun
  disc and a drifting cloud layer at the area's cloud cover.
  `lvl:sky(on)` turns it off and on.
* Terrain is drawn like DAO does it: a palette of tiling textures blended per
  pixel by the sector's weight masks (`terrain_detail = false` falls back
  to the blurry baked map).
* `lvl:to_game(x, y, z)` / `lvl:to_level(x, y, z)` convert points,
  `lvl:ground(x, z [, from_y])` finds the floor, `lvl:raycast(...)` hits the
  collision, `lvl:info()` (counts, bounds, sky name, sun) and
  `lvl:pieces()` describe it, `lvl:free()` drops it early.
* `dao.gff3(name)` reads an area (`.are`), creature (`.utc`) or other
  GFF 3.2 file as a Lua table: waypoints, creature placements and so on.

The `dao_dragon` mod is a worked example: the High Dragon on the Mountain
Top. It adds four scenarios to F2 (the dragon alone, with 20 soldiers,
Dragon War: 150 soldiers against a dragon fifteen times as tough, and
Darkspawn Horde: 60 soldiers against 75 hurlocks and genlocks, no dragon)
and four pages to the F3 mod menu. Up to 300 fighters can be on the field.
The darkspawn fight the soldiers and you; your gun hits them through a few
hitbox proxies that stand on the darkspawn nearest your aim each frame
(F3 > Debug > Spectate makes them leave you alone). Archers on both sides
carry DAO quivers and shoot DAO's arrow model on a shallow arc; arrows stay
in whoever they hit, and misses in the ground. The fighting sounds like DAO:
sword, axe and mace swings and hits and bows from its weapon bank, and
grunts, pain and death cries from the hurlock and genlock voice sets and,
for Ferelden, the guard's and the Redcliffe knights' (their wordless lines).
Only fighters within 45 m are heard, at most about 25 sounds a second.
The stage's own props, hidden in the arena, ignore your shots.

### Sharing animations between skeletons

```lua
local soldier = model.load("dao:hm_arm_meda_0.mmh", {animations = {"mh_c.sw_*"}})
local ca, n = model.retarget(model.load("C:/dev/coded-arms/exports/PH001_A.glb"),
  soldier, {Hips = "Pelvis", Head = "Head", LeftUpLeg = "LeftHip", ...},
  {in_place = true})
ca:play("mh_c.sw_rdy")
```

* `model.retarget(target, source, map [, options])` returns a copy of
  `target` carrying the source's animations, and how many it made. `map`
  pairs joints: `{target name = source name}`. Unpaired target joints keep
  their rest pose. Each paired joint follows the source joint's rotation away
  from its rest pose, corrected for how the two rest poses point their bones,
  so a T-pose and an A-pose skeleton still line up. The root's movement is
  scaled by the ratio of hip heights.
* Options: `root` (target joint name; default the first paired one), `up`,
  `left`, `right` (target joints that show which way is up and left; default
  `Head`, `LeftUpLeg`, `RightUpLeg`), `fps` (30), `filter` (only source
  animations whose name contains this), `prefix` (added to the new names),
  `in_place` (the root keeps its rest x and z, so walks stay on the spot),
  `props` (`{source node = target joint}`: source nodes such as DAO's
  `Prop01`/`Prop02` weapon hard points become new nodes on that target joint,
  animated so they keep the source's grip, for `item:draw_on`).
* The copy shares the target's textures.

### Coded Arms' own characters

`tools/ca_model_export.js` turns a character from the game's `MAIN.ARC` into a
`.glb` with its skeleton, skin weights and texture, for `model.load` or
Blender (File > Import > glTF 2.0):

```
node tools/ca_model_export.js --list
node tools/ca_model_export.js PH001_A C:/dev/coded-arms/exports/PH001_A.glb
```

* `PH001_A` to `_D` are the multiplayer soldier; `EH001`..`EH013` (`_A`/`_B`/
  `_C`) the humanoid enemies. `--arc path` reads another `MAIN.ARC` (the
  default is `C:/dev/coded-arms/gameroot/PSP_GAME/USRDIR/Arc/MAIN.ARC`).
* Units are metres, Y up. The 22 joints get Blender/Mixamo-style names
  (`Hips`, `Spine`, `Chest`, `LeftUpLeg`, `RightForeArm`, ...), bound with the
  game's own inverse bind matrices. The game skins with up to 8 weights a
  vertex; the file keeps the 4 strongest, renormalised.
* The file holds the game's art: write it outside the repository and don't
  share it.

The `ca_puppets` mod is the worked example: F3 > Puppets spawns a row of
Coded Arms soldiers playing Dragon Age: Origins soldier animations (sword,
bow, war cry, run), holding DAO's sword and kite shield or longbow on the
retargeted `Prop01`/`Prop02`, next to a DAO soldier for comparison; the
console command is `puppets [animation patterns...]`.

### Scale

One conversion for everything imported from Dragon Age: the Coded Arms eye
(15 game units) over the measured eye height of DAO's adult human male.

| | Dragon Age | Game units |
| --- | --- | --- |
| Human, soles to scalp (idle) | 1.83 m (`apr_base` HEIGHT 1.75) | 15.66 |
| Eye height (idle) | 1.753 m | 15.0 (camera) |
| Shoulder joints | 0.39 m apart | 3.34 |
| Personal space radius | 0.35 m (`apr_base` PERSPACE) | 2.99 |
| Run speed | 6.0 m/s (combat 4.66) | Coded Arms' 5.05 m/s kept |
| High Dragon, ready pose | pelvis 4.3 m, head 5.3 m up; 31 m wingspan | 37, 45; 266 |

So 1 m = 8.557 units. In the dragon arena the player's collision becomes
1.83 m by 0.35 m and the jump 0.6 m.

## Drawing

| Function | |
| --- | --- |
| `render.line(x1, y1, z1, x2, y2, z2 [, colour [, width]])` | a line in the world |
| `render.box(x, y, z, sx, sy, sz [, colour [, yaw]])` | a solid box (centre, full size) |
| `render.sprite(texture, x, y, z, size [, {colour, rotation, frame, grid = {cols, rows}, additive = true}])` | a square facing the camera: particles, fire, smoke. `frame` picks a cell of a flipbook texture (0-based, row by row); additive adds light (fire, sparks), `additive = false` blends over (smoke) |
| `render.texture(path)` | load an image for `hud.image` and `render.sprite`, returns an id |
| `render.camera()` | `{x, y, z, fx, fy, fz, rx, ry, rz, ux, uy, uz, near, far}` -- position, forward, right, up, and the view distances drawn |
| `render.far(distance)` | draw mod geometry out to this view distance (game units; 0 = the game's own far plane, 1209 units in most stages). Only while the game's own world is hidden: depth no longer matches the game's |
| `render.to_screen(x, y, z)` | the HUD position of a world point (nil behind the camera) |
| `render.stats()` | what was drawn last frame |
| `render.model_stats()` | models drawn, culled and reused, vertices skinned and milliseconds spent since the last call |
| `render.camera_hint(x, y, z)` | roughly where the scene camera is, when the game's level is hidden |
| `hud.rect(x, y, w, h [, colour])` | |
| `hud.image(texture, x, y, w, h [, colour [, u0, v0, u1, v1]])` | |
| `hud.text(x, y, text [, size [, colour [, align [, font]]]])` | align `"left"`, `"center"`, `"right"`; font below |
| `hud.text_width(text [, size [, font]])` | |
| `hud.font_ready()` | whether the game's own font is loaded yet |

Fonts: `"default"` (or nil), or the game's own: `"game"` (its menu
face), `"game_title"` (the big wide one of its titles) and
`"game_small"` (its 8 px HUD digits). They are read out of the game's
memory once it has loaded its font, which it does with the first menu;
until then the default font draws instead. ASCII only. Size 10 is the
game's own size for them.

The HUD uses the game's picture coordinates: 480 x 272, x right, y down. It
is drawn over the finished picture at the window's full resolution.

Colours are `{r, g, b [, a]}` (0..1), `"#rrggbb"`, `"#rrggbbaa"` or
`0xRRGGBB`. Anything with alpha below 1 is blended.

## Sound

```lua
local roar = sound.load(MOD.file("roar.wav"))
local v = sound.play(roar, {volume = 0.8, pitch = 1.0, x = x, y = y, z = z})
sound.move(v, x, y, z); sound.stop(v, 0.3)          -- fade out 0.3 s
sound.music(sound.load(MOD.file("theme.wav")), 0.7, 2.0)  -- cross-fades
sound.music(nil, 0, 2.0)                              -- music off
```

| Function | |
| --- | --- |
| `sound.load(path)` | WAV (PCM 8/16/24/32-bit or float, any rate, mono or stereo) |
| `sound.load("dao:bank.fsb/sample")` | a Dragon Age: Origins sound, decoded from the FMOD bank in the install (IMA ADPCM, or MP3 through the MP3 codec that comes with Windows). The sample name may leave off `.wav` |
| `sound.bank("bank.fsb")` | the sample names in a DAO bank (banks are found anywhere under the install, e.g. `ss_dragon.fsb`, `vfx_spells.fsb`) |
| `sound.length(snd)` | seconds |
| `sound.play(snd [, {volume, pitch, loop, x, y, z, near, far}])` | a voice id. With `x` it is in the world: panned and quieter with distance (full inside `near`, silent past `far`) |
| `sound.stop(v [, fade])`, `sound.playing(v)`, `sound.volume(v, x)`, `sound.pitch(v, x)`, `sound.move(v, x, y, z)` | |
| `sound.music(snd \| nil [, volume [, fade]])` | one looping music track |
| `sound.master(x)`, `sound.stop_all()` | |

Mod sound is mixed into the game's output after its own channels. The
listener is the game camera. Up to 64 voices; the oldest one-shot gives way.

## Menus

Coded Arms-style menus that every mod shares: **F2** lists the scenarios,
**F3** is the mod menu, with a tab per page (on a pad SELECT + L and
SELECT + R). Arrows, Enter and Esc work them, as do the mouse (point,
click, wheel; right click backs out) and the pad. The game sees no buttons
while one is open; mods can hold their own action still with
`ui.is_open()`, as `dao_dragon` does.

```lua
ui.scenario{
  id = "my_arena", title = "My Arena", subtitle = "Sector 7",
  text = "A line or three about it.",
  image = MOD.file("arena.png"),             -- optional, the band across the top
  start = function() ... end,
  -- available = function() return ok, "why not" end  (default: a stage is running)
}

ui.page{id = "my_mod", title = "My Mod", help = "Shown at the foot of the page.", items = {
  {label = "Spawn a crate", help = "...", run = function() ... end, close = true},
  {label = "Gravity", value = function() return ("%.1f"):format(g) end,
   left = function() g = g - 0.1 end, right = function() g = g + 0.1 end},
  {label = "Leave", run = leave, enabled = function() return active end, why = "Not running."},
}}
```

An item's `label`, `value`, `help` and `enabled` may be functions
(read every frame). Enter calls `run` (or `right` when there is no
`run`); left and right call `left` / `right`; `close = true` closes
the menu after `run`. An item with no value shows its help in the value
box, like the game's pause screen. `items` may also be a function that
returns the list.

| Function | |
| --- | --- |
| `ui.open("menu" | "scenarios" [, id])`, `ui.close()`, `ui.toggle(which)` | |
| `ui.is_open()`, `ui.which()` | |
| `ui.toast(text [, seconds])` | a notice over the game in the same style |
| `ui.message(text [, seconds])` | a line at the foot of an open menu |
| `ui.remove(id)` | drops a page or scenario |
| `ui.text`, `ui.text_width`, `ui.box` (notched), `ui.triangle`, `ui.keycap`, `ui.colors` | the pieces, to draw your own HUD to match |

The console commands `scenarios` and `mods_menu` open them too.

## Input

| Function | |
| --- | --- |
| `input.buttons()` | the PSP button bits held |
| `input.down(name)` | `"cross"`, `"select"`, `"up"`... held |
| `input.capture(on)` | while on the game sees no buttons (mod menus) |
| `input.pointer()` | while captured: the mouse pointer on the HUD (x, y), once it has moved |
| `input.click()` | while captured: x, y of a left click since the last call, or nil |

`hook.add("key", name, function(key) ... end)` gets the function keys
F2..F9 and F12 as `"f2"` ... (F1 opens the console, F11 is fullscreen;
the menus use F2 and F3).

## Other

`game.dt()` is the real time of the last frame in seconds (at most 0.1).
`game.clock()` is a steady wall clock in seconds (high resolution), for
timing a mod's own work.

## Rules of the playground

* Mods run on the game thread. A script that does not return for 3 seconds
  is stopped. Errors in hooks, overrides and timers remove that one handler.
* Mod memory (`game.alloc`) is 0x0B000000-0x0BEBFFFF, outside the game's
  heap; 0x0BEC0000-0x0BEFFFFF is the stack `game.call` runs on. Writing
  elsewhere is your own lookout.
* Do not ship the game's files or anyone else's models, sounds or music with
  a mod. Make your own, or use what you have the rights to.
