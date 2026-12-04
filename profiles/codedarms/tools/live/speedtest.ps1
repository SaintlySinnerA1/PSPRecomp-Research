# Boots into training at the given fps, walks forward 10.5 s from spawn, then turns 8.5 s, logging [fps] lines.
param([string]$Fps = "0", [string]$Tag = "speed")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_FPS_LOG="1"; PSPRECOMP_GAME_FPS=$Fps} -Tag $Tag | Out-Null
& (Join-Path $live "to_training.ps1") -BootWait 30 | Out-Null
$err = Join-Path $live "$Tag.err.txt"
$n0 = (Get-Content $err | Measure-Object -Line).Lines
Write-Output "== walk forward"
& $press -Seq "stick,10500,128,0"
$n1 = (Get-Content $err | Measure-Object -Line).Lines
Get-Content $err | Select -Skip $n0 -First ($n1 - $n0) | Select-String -SimpleMatch "[fps]" | % Line
Write-Output "== turn (circle)"
& $press -Seq "circle,8500"
Get-Content $err | Select -Skip $n1 | Select-String -SimpleMatch "[fps]" | % Line
