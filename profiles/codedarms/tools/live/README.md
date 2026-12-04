# Live test scripts

Drive the real game window for testing (PowerShell; run from anywhere).
Outputs (`*.err.txt`, `*.out.txt`, screenshots `*.png`, `ctrl.txt`) land in
this folder and are git-ignored.

| Script | What it does |
|---|---|
| `start.ps1 [-Env @{...}] [-Tag t]` | Kill any running game, start it in the background with the live control file and extra env vars; logs to `<t>.err.txt`. |
| `press.ps1 -Seq "cross,150;wait,500;stick,2000,128,0" [-Shot name]` | Press PSP buttons (select start up right down left l r triangle circle cross square, `+` to combine; `stick,ms,x,y` analog) and optionally screenshot. |
| `to_training.ps1` | From a fresh start: Load Game -> Terminal -> Training, past the tutorial pop-ups (needs a save). |
| `stagetest.ps1 -Sector 1 -Stage 0 -Level 5 -Tag t` | Enable the developer switches, pick any sector/stage/level, play 40 s of random wandering, report alive/fps. |
| `wander.ps1 -Seconds 120` | Random walking, turning and shooting with periodic screenshots. |
| `speedtest.ps1 -Fps 0/60`, `steps.js` | Walk/turn and log per-frame movement (`PSPRECOMP_POS_TRACE`) to compare game speed. |
| `pitchtest.ps1 -Smooth 0/1` | Pitch the view and screenshot with/without smooth mouse look. |

Uses `C:\dev\coded-arms\capture_window.ps1` for screenshots.
