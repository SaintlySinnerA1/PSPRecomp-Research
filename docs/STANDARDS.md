# Standards: what every game and every mod agrees on

These conventions make a mod written for one game work in another. They are
the contract between the shared mod SDK and each game's adapter
([FRAMEWORK.md](FRAMEWORK.md) §3). When a game does something differently,
its adapter converts; the SDK and mods never see the difference.

Status words: **standard** (use it), **planned** (agreed, not built yet).

## 1. Measurements and coordinates — standard

| Quantity | Standard | Why |
|---|---|---|
| Length | metres | the one unit every source agrees on |
| Axes | right-handed, **+Y up** | glTF, MHFU and Coded Arms are Y-up |
| A model's front | **+Z** | glTF convention |
| Angles | radians in code, degrees only in data files meant for people | |
| Yaw | about +Y, 0 = facing +Z, positive turns +Z towards +X | |
| Time | seconds (game logic still steps at the game's own rate) | |
| Mass | kilograms (planned: only mod physics uses it) | |
| Colour | sRGB, `"#rrggbb"` or `{r, g, b[, a]}` 0..1 | |

Each adapter declares its **game units per metre** and axis order, measured,
not guessed, and recorded with how it was measured:

| Game | Units per metre | Up | Measured from |
|---|---|---|---|
| Coded Arms | 8.557 | +Y | eye height 15 units ÷ DAO human eye height 1.753 m (profiles/codedarms/MODDING.md) |
| MHFU | not measured yet | +Y | to do: hunter height or a known prop |
| Dragon Age: Origins (asset source) | 1 | +Z | file format (converted (x, y, z) → (−x, z, y)) |

**Lua:** functions that existed before this standard take game units and stay
as they are (`inst:draw(x, y, z, ...)`, `render.box`). New code will read
`game.units_per_metre()` (planned, not in Lua yet) instead of hard-coding a number, so the same mod
scales correctly in every game. Functions added from now on take metres
(planned: a `world.*` table that converts at the boundary).

## 2. Assets — standard

| Kind | Interchange format | Notes |
|---|---|---|
| Models | **glTF 2.0** (`.glb`/`.gltf`), OBJ for static meshes | metres, +Y up, +Z front; base colour textures; skins |
| Textures | PNG (TGA, BMP, DDS read) | sRGB colour, linear data |
| Sound | WAV; game banks read in place (DAO FSB4) | |
| Animation | glTF animations on a glTF skin | sampled at the clip's rate |
| Levels | glTF scene + collision mesh | planned |

**Importers** read a game's own files straight from the user's install or disc
(`dao:` prefix for Dragon Age: Origins today) and produce the same in-memory
model as a glTF file. A new game's formats become a new importer, and every
other game can then load them. Imported or extracted files are never
committed.

## 3. Skeletons and animation — standard

- **Canonical humanoid joint names:** Blender/Mixamo style (`Hips`, `Spine`,
  `Spine1`, `Neck`, `Head`, `LeftShoulder`, `LeftArm`, `LeftForeArm`,
  `LeftHand`, `LeftUpLeg`, `LeftLeg`, `LeftFoot`, the same with `Right`).
  These are already what the exporter writes (profiles/codedarms/MODDING.md).
- **Retargeting:** `model.retarget` maps any skeleton onto another through
  joint pairs, corrects for different rest poses (T versus A pose) and scales
  root travel by hip height. Each skeleton source ships one **joint map** to the
  canonical names (planned: `profiles/<game>/skeletons/*.map` and
  `host/mod/skeletons/` for importers), so any pair of games converts through
  the canonical skeleton instead of N×N hand-written maps.
- **Props:** weapon and hand attach points are named nodes (`Prop01` → right
  hand). Attachments use `draw_on` with offsets in the holder's own space.

## 4. Physics and collision — standard interface, partly built

| Query | Meaning |
|---|---|
| `ground(x, z)` | height of the walkable surface below a point |
| `ray(from, to)` | first hit: point, normal, what was hit |
| `sweep(from, to, radius)` | a moving sphere (characters) |
| collision world | mods add triangle soups (`mod_collision`) that the game's own queries also see (through game hooks, `mod_collision_hooks` in Coded Arms) |

The game's own collision is reached through the adapter (capability
`collision`); mod collision is shared code. Planned: a navigation mesh built
from the game's collision per area, for mod AI and for the test autopilot.

## 5. Gameplay interface — standard names, adapters fill them in

**Entities** have: `id`, position, yaw, velocity, health / max health, team,
alive. The player is entity 0.

**Capabilities** (a mod will check `game.has(name)` before using one; planned, not in Lua yet):

| Capability | Gives |
|---|---|
| `player` | player position and yaw (read) |
| `camera` | camera eye, target, field of view |
| `teleport` | set player position |
| `health` | read and set player health |
| `damage` | damage events in and out (hit the player, be told of hits) |
| `actors` | list the game's own characters (read position, health) |
| `area` | the current level / area id and change events |
| `gameplay` | whether the player is in control (not a menu, movie or load) |
| `collision` | the queries in §4 against the game's world |
| `pause` | freeze / step the game's simulation |

**Events** (planned names): `area_changed`, `gameplay_started`,
`gameplay_stopped`, `damaged(entity, amount, source)`, `died(entity)`.

## 6. AI behaviours — what can move between games

- **Mod-owned actors** (spawned and drawn by the SDK, like the DAO dragon and
  soldiers in Coded Arms) run SDK behaviours: perception (`nearby`, line of
  sight through `ray`), steering (`move_to`, `face`), and actions (animations,
  hits through `damage`). These are fully portable: they need only the
  capabilities they use.
- **The game's own AI** (an MHFU monster's brain) is game code and does not
  move between games. A game can expose its actors (`actors`) and accept
  commands where its adapter supports them.

## 7. Versioning and evidence

- The adapter interface carries a version number; a mod can ask for a minimum
  (`game.sdk_version()`; planned, not in Lua yet).
- Claims in journals and docs say how they were verified: **built**,
  **booted**, **scripted run with screenshots**, or **played by a person**.
