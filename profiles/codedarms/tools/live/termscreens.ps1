# Loads the save to the Terminal, then opens DATABASE and BATTLE LOG and pokes
# around in each (Cross into the first item, Right a few times), screenshots,
# backs out. Never touches SAVE. Checks the game is alive at the end.
# Usage: termscreens.ps1 [-Tag term]
param([string]$Tag = "term")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$err = Join-Path $live "$Tag.err.txt"
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_FPS_LOG = "1"} -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
& $press -Seq "wait,500" -Shot "${Tag}_t" | Out-Null
# START BATTLE -> down = OPTIONS -> right = DATABASE
& $press -Seq "down,150;wait,500;right,150;wait,500;cross,150;wait,4000" -Shot "${Tag}_db1" | Out-Null
& $press -Seq "cross,150;wait,3000" -Shot "${Tag}_db2" | Out-Null
& $press -Seq "right,150;wait,1500;right,150;wait,1500" -Shot "${Tag}_db3" | Out-Null
& $press -Seq "cross,150;wait,3000" -Shot "${Tag}_db4" | Out-Null
& $press -Seq "circle,150;wait,2000;circle,150;wait,2000;circle,150;wait,3000" -Shot "${Tag}_db5" | Out-Null
# -> BATTLE LOG (right of DATABASE)
& $press -Seq "right,150;wait,500;cross,150;wait,4000" -Shot "${Tag}_bl1" | Out-Null
& $press -Seq "cross,150;wait,3000" -Shot "${Tag}_bl2" | Out-Null
& $press -Seq "right,150;wait,1500;down,150;wait,1500" -Shot "${Tag}_bl3" | Out-Null
& $press -Seq "circle,150;wait,2000;circle,150;wait,2000;circle,150;wait,3000" -Shot "${Tag}_bl4" | Out-Null
$fps = Get-Content $err | Where-Object { $_.StartsWith("[fps]") } | Select-Object -Last 1
Write-Output ("alive={0} last: {1}" -f [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue), $fps)
Get-Content $err | Where-Object { $_ -match "stop|unsupported|unknown import|missing|Runtime" -and -not $_.StartsWith("[fps]") } | Select-Object -Last 10
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
