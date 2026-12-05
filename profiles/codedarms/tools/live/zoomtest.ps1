# Boots into a level, then checks that aiming still turns the player while
# zoomed in (PSP Up = right mouse). Logs the game's control-state word
# ([input-diag]) and the player's yaw ([fps] lines) around the zoom, with
# screenshots. Usage: zoomtest.ps1 [-Sector 0] [-Tag zoom]
param([int]$Sector = 0, [string]$Tag = "zoom", [hashtable]$Extra = @{})
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$look = Join-Path $live "look.txt"
Set-Content -Path $look -Value "0 0" -Encoding ascii
$envs = @{PSPRECOMP_INPUT_DIAG = "1"; PSPRECOMP_LOOK_FILE = $look; PSPRECOMP_FPS_LOG = "1"}
foreach ($k in $Extra.Keys) { $envs[$k] = $Extra[$k] }
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Tag $Tag -Wander 0 -Extra $envs | Out-Null
$err = Join-Path $live "$Tag.err.txt"
# The game holds its log open, so phases are marked by line count instead.
$marks = @()
function Mark([string]$what) { $script:marks += ,@($what, (Get-Content $err | Measure-Object -Line).Lines) }
Mark "turn unzoomed"
Set-Content -Path $look -Value "0.02 0" -Encoding ascii
& $press -Seq "wait,3000" -Shot "${Tag}_a_turn" | Out-Null
Set-Content -Path $look -Value "0 0" -Encoding ascii
Mark "zoom (tap up)"
& $press -Seq "up,200;wait,1500" -Shot "${Tag}_b_zoomed" | Out-Null
Mark "turn zoomed"
Set-Content -Path $look -Value "0.02 0" -Encoding ascii
& $press -Seq "wait,3000" -Shot "${Tag}_c_zoomed_turn" | Out-Null
Set-Content -Path $look -Value "0 0.01" -Encoding ascii
Mark "pitch zoomed"
& $press -Seq "wait,2000" -Shot "${Tag}_d_zoomed_pitch" | Out-Null
Set-Content -Path $look -Value "0 0" -Encoding ascii
Mark "pause while zoomed (expect gameplay=0)"
& $press -Seq "start,200;wait,1500" -Shot "${Tag}_g_zoomed_pause" | Out-Null
Mark "resume (expect gameplay=1)"
& $press -Seq "start,200;wait,1500" | Out-Null
Mark "map while zoomed (expect gameplay=0)"
& $press -Seq "select,200;wait,2000" -Shot "${Tag}_h_zoomed_map" | Out-Null
Mark "map off"
& $press -Seq "select,200;wait,2000" | Out-Null
Mark "hold up 3 s"
& $press -Seq "up,3000;wait,1000" -Shot "${Tag}_e_after_hold" | Out-Null
Mark "zoom out (tap up)"
& $press -Seq "up,200;wait,1500" -Shot "${Tag}_f_unzoomed" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
$marks += ,@("end", $lines.Count)
for ($i = 0; $i -lt $marks.Count - 1; $i++) {
    Write-Output ("== " + $marks[$i][0])
    $lines[$marks[$i][1]..($marks[$i + 1][1] - 1)] |
        Where-Object { $_.StartsWith("[input-diag]") -or $_.StartsWith("[fps]") }
}
