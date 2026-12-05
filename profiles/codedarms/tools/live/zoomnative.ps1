# In visor (zoom) mode, what do the PSP's own controls do? Presses the look
# buttons and the stick while zoomed and logs the player's yaw/pitch/position.
# Usage: zoomnative.ps1 [-Sector 1] [-Tag zoomn]
param([int]$Sector = 1, [string]$Tag = "zoomn")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$envs = @{PSPRECOMP_INPUT_DIAG = "1"; PSPRECOMP_FPS_LOG = "1"; PSPRECOMP_POS_TRACE = "1"}
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Tag $Tag -Wander 0 -Extra $envs | Out-Null
$err = Join-Path $live "$Tag.err.txt"
$marks = @()
function Mark([string]$what) { $script:marks += ,@($what, (Get-Content $err | Measure-Object -Line).Lines) }
Mark "zoom in"
& $press -Seq "up,200;wait,1500" | Out-Null
Mark "circle (look right) 2 s"
& $press -Seq "circle,2000;wait,300" -Shot "${Tag}_circle" | Out-Null
Mark "triangle (look up) 1 s"
& $press -Seq "triangle,1000;wait,300" | Out-Null
Mark "stick forward 2 s"
& $press -Seq "stick,2000,0,-128;wait,300" -Shot "${Tag}_stick" | Out-Null
Mark "R (fire) 0.5 s"
& $press -Seq "r,500;wait,500" -Shot "${Tag}_fire" | Out-Null
Mark "zoom out"
& $press -Seq "up,200;wait,1500" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
$marks += ,@("end", $lines.Count)
for ($i = 0; $i -lt $marks.Count - 1; $i++) {
    Write-Output ("== " + $marks[$i][0])
    $seg = $lines[$marks[$i][1]..($marks[$i + 1][1] - 1)]
    $seg | Where-Object { $_.StartsWith("[input-diag]") -or $_.StartsWith("[fps]") }
    $pos = @($seg | Where-Object { $_.StartsWith("[pos") })
    if ($pos.Count -gt 0) { Write-Output ("  first: " + $pos[0]); Write-Output ("  last:  " + $pos[-1]) }
}
