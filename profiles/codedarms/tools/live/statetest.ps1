# Logs the game's control-state word (0x08A8C710) on the screens that take
# control away from the player: visor (zoom), pause, map, and pause while
# zoomed. Dumps RAM in each state for diffing (<live>\ram.<name>.bin).
# Usage: statetest.ps1 [-Sector 1] [-Tag st]
param([int]$Sector = 1, [string]$Tag = "st")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$trigger = Join-Path $live "ram"
$envs = @{PSPRECOMP_INPUT_DIAG = "1"; PSPRECOMP_RAM_DUMP_TRIGGER = $trigger}
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Tag $Tag -Wander 0 -Extra $envs | Out-Null
$err = Join-Path $live "$Tag.err.txt"
function Dump([string]$name) { Set-Content -Path $trigger -Value $name -Encoding ascii; Start-Sleep -Milliseconds 800 }
$marks = @()
function Mark([string]$what) { $script:marks += ,@($what, (Get-Content $err | Measure-Object -Line).Lines) }
Mark "playing"; Dump "play"
Mark "visor"; & $press -Seq "up,200;wait,1500" | Out-Null; Dump "visor"
Mark "visor -> pause"; & $press -Seq "start,200;wait,1500" -Shot "${Tag}_visor_pause" | Out-Null; Dump "visorpause"
Mark "resume"; & $press -Seq "start,200;wait,1500" | Out-Null
Mark "visor off"; & $press -Seq "up,200;wait,1500" | Out-Null; Dump "play2"
Mark "pause"; & $press -Seq "start,200;wait,1500" | Out-Null; Dump "pause"
Mark "resume"; & $press -Seq "start,200;wait,1500" | Out-Null
Mark "map"; & $press -Seq "select,200;wait,2000" -Shot "${Tag}_map" | Out-Null; Dump "map"
Mark "map off"; & $press -Seq "select,200;wait,2000" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
$marks += ,@("end", $lines.Count)
for ($i = 0; $i -lt $marks.Count - 1; $i++) {
    Write-Output ("== " + $marks[$i][0])
    $lines[$marks[$i][1]..($marks[$i + 1][1] - 1)] | Where-Object { $_.StartsWith("[input-diag]") }
}
