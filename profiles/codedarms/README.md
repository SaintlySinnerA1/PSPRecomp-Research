# Coded Arms (USA) profile

A native Windows build of **Coded Arms** (PSP, ULUS-10019), made by statically recompiling the game's own code with PSPRecomp. No emulator runs while you play. A good dump has ISO SHA-1 `a6674bc7e62feaffcf75b6f318c26cc5d33056f4`; other regions and versions won't work, because every address in this profile is for that build.

Nothing from the game is in this repository. You build it from your own disc, and everything the steps below produce stays in your workspace.

**Status:** playable start to finish, played by a person and covered by scripted tests. PC extras: mouse aiming, 60 FPS motion, mouse menus, a developer console, and Lua mods (including Dragon Age: Origins content running in the game). Ad hoc multiplayer is not supported.

More about this game:

- [MODDING.md](MODDING.md): Lua mods, importing models and sounds.
- [CONSOLE.md](CONSOLE.md): the developer console (`` ` `` or F1 in the game).
- [LEARNINGS.md](LEARNINGS.md): the porting journal, how each problem was found and fixed.
- [re/README.md](re/README.md) and [re/engine_notes.md](re/engine_notes.md): the code database and engine internals.

## Build

The commands below run from your workspace folder and expect this repository in a folder called `PSPRecomp` inside it: `git clone https://github.com/SaintlySinnerA1/PSPRecomp-Research PSPRecomp`.

The paths are examples; any directory outside the repo works. You need llvm-mingw, CMake, Ninja and Node.js on `PATH`.

```bash
W=/c/dev/coded-arms                            # workspace: never inside the repo

# 1. Disc contents (any ISO tool works too)
node PSPRecomp/profiles/mhfu/tools/extract_iso.js "<your Coded Arms ISO>" $W/gameroot
B=$W/gameroot/PSP_GAME/SYSDIR/BOOT.BIN

# 2. Generate C++ from BOOT.BIN (a plain, unencrypted PRX; one module, no overlays).
#    The recompiler comes from a framework-only build.
cmake -S PSPRecomp -B $W/build/framework -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE=""
cmake --build $W/build/framework --target psp_recomp
$W/build/framework/psp_recomp.exe $B --auto $W/generated 0x08804000

# 3. Build the game. Each compile job needs ~0.7 GB RAM; cap -j accordingly.
cmake -S PSPRecomp -B $W/build/codedarms -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE=codedarms \
      -DCODEDARMS_GENERATED_DIR=$W/generated -DPSPRECOMP_GENERATED_OPT_LEVEL=2
cmake --build $W/build/codedarms --target CodedArmsNative -j5
```

A full build of the generated code at `-O2` takes about an hour; host-only changes rebuild in seconds.

## Play

```bash
cd $W/build/codedarms/profiles/codedarms
./CodedArmsNative.exe $W/gameroot/PSP_GAME/SYSDIR/BOOT.BIN $W/gameroot
```

- **Saves** go in `SAVEDATA` next to the exe. Save from the pause menu or the Terminal, and back that folder up.
- **Settings** are in `CodedArmsNative.ini` next to the exe (window size, renderer, resolution, mouse sensitivity), copied from [`config/`](config/) by the build.
- **F11** or **Alt+Enter** toggles fullscreen.

## Controls

The keys switch automatically between a shooter layout while you play and a menu layout everywhere else (title, Terminal, pause screen, map, dialogs).

**Playing**

| Action | Keyboard / mouse | Gamepad (Xbox layout) |
|---|---|---|
| Move | W A S D (Left Alt: walk) | Left stick |
| Aim | Mouse, arrow keys | Right stick |
| Attack | Left mouse, Left Ctrl | Right trigger |
| Jump | Space | Left trigger |
| Zoom in/out | Right mouse, Z | D-pad up |
| Reload | R | D-pad down |
| Previous / next arm | Q / E, mouse wheel | LB / RB, D-pad left/right |
| Pause | Esc | Start |
| Map | Tab or M (Esc also closes it) | Back |

**Menus**

| Action | Keyboard / mouse | Gamepad |
|---|---|---|
| Move the selection | Arrow keys, W A S D, mouse wheel, pointing at an item | D-pad, sticks |
| Choose an item | Left click on it | |
| Confirm | Enter, Space | A |
| Back / resume | Esc, Backspace, right click | B |
| Skip a movie | Enter, Space, Esc or any click | Start |
| START button | P | Start |

- **Mouse menus.** The game only knows up, down, left and right, so a click walks the game's orange highlight to the item (about a fifth of a second per step) and then opens it. Resting the pointer on an item moves the highlight there without opening it. On a screen without the orange highlight, a click just confirms.
- **Mouse aiming** turns the player directly, 1:1, with no acceleration. The mouse is grabbed while you play and let go on menus, the console and when you switch windows; click in the window to take it back. Sensitivity is `MouseSensitivity` in the ini (default 12, about 11 cm per full turn at 800 DPI). `InvertCameraY=true` or the game's own Invert Y-axis option inverts up/down.
- **Every in-game control type (A to D)** keeps the same PC keys: the host moves each key to the PSP input that type uses for the same job.
- **Zoomed in** (the visor), mouse turning is divided by the zoom factor, so the crosshair moves at the same speed as unzoomed.
- **Mods:** F2 lists the mods' scenarios, F3 opens the mod menu (on a pad, SELECT + L and SELECT + R). F1 or `` ` `` opens the console.

## Frame rate and smooth mouse look

The game logic runs at 20 frames a second in levels (30 in menus), as on the PSP. Its movement is counted per frame, so running it faster would make everything 3x too fast. What's modern instead:

- **60 FPS motion** (`FrameInterpolation=true` under `[Rendering]`, on by default). Each refresh blends the newest game frame with the one before, the way RT64 and Ship of Harkinian do for N64 games: the camera, enemies, objects and weapon by position, rotation and scale, animated characters vertex by vertex. Aiming uses the live mouse angle, so it's never delayed; everything else is shown one 60 Hz refresh later. Teleports and camera cuts aren't blended.
- **Smooth mouse look** (`SmoothMouseLook=true`, on by default). Between game frames the last frame is redrawn on the GPU from wherever the mouse has turned the camera, using the game's own camera maths.
- **One frame less lag.** A finished frame appears the moment the game flips to it.

## Multiplayer

Ad hoc (PSP-to-PSP wireless) play isn't supported. Host Game and Find Game answer the way a PSP with its WLAN switch off does: the game's own "WLAN switch is turned off" message, then back to the multiplayer Terminal.

## Developer switches

The game still contains Konami's developer switches. With `PSPRECOMP_POKE_FILE=<file>` (a text file of `address value` lines, applied when it appears), `09E566B0 0x00000101` adds a hidden level selector and sector selection to the Start Battle screen. Nothing is saved; restart to turn it off.

Diagnostic switches (environment variables):

| Variable | What it does |
|---|---|
| `PSPRECOMP_GUEST_PROFILE=<s>` | Every `<s>` seconds, print where real time went, by game function name. |
| `PSPRECOMP_FPS_LOG=1` | Game frames per second every 2 s, with player angles and position. |
| `PSPRECOMP_SMOOTH_LOOK=0/1` | Override `SmoothMouseLook`. |
| `PSPRECOMP_FRAME_INTERPOLATION=0/1` | Override `FrameInterpolation`. `PSPRECOMP_INTERP_DIAG=1` prints its timing and match statistics. |
| `PSPRECOMP_GAME_FPS=60` | Experiment only: 60 FPS game logic (runs 3x fast). |
| `PSPRECOMP_LOOK_FILE=<f>` | Scripted aiming: add `yaw pitch` radians every vblank. |
| `PSPRECOMP_INPUT_DIAG=1` | Log how the host chooses between the shooter and menu key layouts. |

The full list of switches is in [`docs/env_switches.tsv`](../../docs/env_switches.tsv), and [`docs/DIAGNOSTICS.md`](../../docs/DIAGNOSTICS.md) explains them.
