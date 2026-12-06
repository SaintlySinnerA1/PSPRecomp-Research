# Title -> New Game -> Multiplayer -> user ID "AA" (YES) -> the multiplayer
# Terminal, then Cross on one Terminal entry (-Right moves along the top row
# first: 0 Host Game, 1 Find Game; never 2, which is Save) and screenshots
# what follows, then backs out. Checks the game is alive and reports the net
# session state (needs -Dump for that). Multiplayer is stubbed as "WLAN switch
# off". The user ID entry itself does not write the save; Save would.
# Usage: multitest.ps1 [-Right 0] [-Tag multi] [-Dump]
param([int]$Right = 0, [string]$Tag = "multi", [switch]$Dump)
if ($Right -ge 2) { Write-Output "refusing: entry $Right is Save"; exit 1 }
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$err = Join-Path $live "$Tag.err.txt"
$trigger = Join-Path $live "ramdump"
$envs = @{PSPRECOMP_FPS_LOG = "1"}
if ($Dump) { $envs["PSPRECOMP_RAM_DUMP_TRIGGER"] = $trigger }
& (Join-Path $live "start.ps1") -Env $envs -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,2500;cross,150;wait,2000;down,150;wait,500;cross,150;wait,5000" | Out-Null
& $press -Seq "cross,150;wait,600;cross,150;wait,600;start,150;wait,1200;left,150;wait,500;cross,150;wait,5000" -Shot "${Tag}_term" | Out-Null
for ($i = 0; $i -lt $Right; $i++) { & $press -Seq "right,150;wait,600" | Out-Null }
& $press -Seq "cross,150;wait,4000" -Shot "${Tag}_1" | Out-Null
& $press -Seq "wait,6000" -Shot "${Tag}_2" | Out-Null
if ($Dump) { [IO.File]::WriteAllText($trigger, "${Tag}_2"); Start-Sleep 2 }
& $press -Seq "cross,150;wait,4000" -Shot "${Tag}_3" | Out-Null
& $press -Seq "circle,150;wait,4000" -Shot "${Tag}_4" | Out-Null
& $press -Seq "circle,150;wait,4000" -Shot "${Tag}_5" | Out-Null
$fps = Get-Content $err | Where-Object { $_.StartsWith("[fps]") } | Select-Object -Last 1
Write-Output ("alive={0} last: {1}" -f [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue), $fps)
Get-Content $err | Where-Object { $_ -match "stop|error|msgdialog|Runtime" -and -not $_.StartsWith("[fps]") } | Select-Object -Last 10
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
