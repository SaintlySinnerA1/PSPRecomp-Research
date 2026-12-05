# Checks the host's "player in control" decision (gameplay/menu key layout,
# mouse look) through a level: start, visor, pause, map, and Jack Out to the
# title. Prints the
# [input-diag] lines logged during each step, with a screenshot per step.
# Usage: ctltest.ps1 [-Sector 1] [-Stage 0] [-Level 0] [-Tag ctl]
param([int]$Sector = 1, [int]$Stage = 0, [int]$Level = 0, [string]$Tag = "ctl")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$poke = Join-Path $live "poke.txt"
$err = Join-Path $live "$Tag.err.txt"
$marks = @()
function Mark([string]$what) { $script:marks += ,@($what, (Get-Content $err | Measure-Object -Line).Lines) }
function Step([string]$what, [string]$seq) {
    Mark $what
    & $press -Seq $seq -Shot ("{0}_{1:00}" -f $Tag, $script:marks.Count) | Out-Null
}
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Stage $Stage -Level $Level -Tag $Tag -Wander 0 `
    -Extra @{PSPRECOMP_INPUT_DIAG = "1"} | Out-Null
$marks += ,@("boot .. level start", 0)
Step "playing" "wait,500"
Step "visor on" "up,200;wait,1500"
Step "visor off" "up,200;wait,1500"
Step "pause" "start,200;wait,1500"
Step "resume" "start,200;wait,1500"
Step "map" "select,200;wait,2000"
Step "map off" "select,200;wait,2000"
Step "pause, up to JACK OUT" "start,200;wait,3000;up,150;wait,800"
Step "cross" "cross,150;wait,2000"
Step "YES" "left,150;wait,600;cross,150;wait,6000"
Step "wait" "wait,6000"
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
$marks += ,@("end", $lines.Count)
for ($i = 0; $i -lt $marks.Count - 1; $i++) {
    Write-Output ("== {0} (shot {1}_{2:00})" -f $marks[$i][0], $Tag, ($i))
    $lines[$marks[$i][1]..([math]::Max($marks[$i][1], $marks[$i + 1][1] - 1))] |
        Where-Object { $_.StartsWith("[input-diag]") } | ForEach-Object { $_ -replace "^\[input-diag\] ", "  " }
}
