# Training: pitch the view, then keep a tiny continuous turn so every frame is
# reprojected (or not, with -Smooth 0), and screenshot.
param([string]$Smooth = "1", [string]$Tag = "pt", [string]$Pitch = "0.004", [int]$PitchMs = 2000)
$live = $PSScriptRoot
$look = Join-Path $live "look.txt"
Set-Content $look "0 0" -Encoding ascii
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_LOOK_FILE = $look; PSPRECOMP_SMOOTH_LOOK = $Smooth} -Tag $Tag | Out-Null
& (Join-Path $live "to_training.ps1") -BootWait 30 | Out-Null
Set-Content $look "0 $Pitch" -Encoding ascii
Start-Sleep -Milliseconds $PitchMs
Set-Content $look "0.0005 0" -Encoding ascii
Start-Sleep 2
& (Join-Path $live "press.ps1") -Shot "${Tag}_a" | Out-Null
Start-Sleep -Milliseconds 700
& (Join-Path $live "press.ps1") -Shot "${Tag}_b" | Out-Null
Set-Content $look "0 0" -Encoding ascii
