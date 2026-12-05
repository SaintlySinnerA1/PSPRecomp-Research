# Checks the host's "player in control" decision through death: starts a
# level, sets the player's health to 1, wanders (walking/turning/shooting)
# until an enemy kills the player, then watches Game Over and picks RETRY.
# Prints every [input-diag] line from the poke on, with a screenshot every
# few seconds (<Tag>_NN.png).
# Usage: deathtest.ps1 [-Sector 1] [-Stage 0] [-Level 2] [-Tag death] [-Seconds 150]
param([int]$Sector = 1, [int]$Stage = 0, [int]$Level = 2, [string]$Tag = "death", [int]$Seconds = 150)
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$err = Join-Path $live "$Tag.err.txt"
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Stage $Stage -Level $Level -Tag $Tag -Wander 0 `
    -Extra @{PSPRECOMP_INPUT_DIAG = "1"} | Out-Null
function Last-Diag { Get-Content $err | Where-Object { $_.StartsWith("[input-diag]") } | Select-Object -Last 1 }
$diag = Last-Diag
if ($diag -notmatch "gameplay=1" -or $diag -notmatch "player=0x([0-9a-fA-F]+)") { Write-Output "not in gameplay: $diag"; exit 1 }
$player = [Convert]::ToUInt32($Matches[1], 16)
$mark = (Get-Content $err | Measure-Object -Line).Lines
Set-Content -Path (Join-Path $live "poke.txt") -Value ("{0:X8} 1.0" -f ($player + 0x188)) -Encoding ascii
Start-Sleep 1
$rng = New-Object System.Random 11
$end = (Get-Date).AddSeconds($Seconds)
$shot = 0
$deadAt = $null
$retried = $false
while ((Get-Date) -lt $end -and (Get-Process CodedArmsNative -ErrorAction SilentlyContinue)) {
    # Death keeps the player state but drops the pause-task slot (Game Over).
    if (-not $deadAt -and (Last-Diag) -match "gameplay=0") { $deadAt = Get-Date; Write-Output "out of gameplay at shot $($shot + 1)" }
    if ($deadAt) {
        # After death: watch Game Over, then Cross on RETRY and play again.
        $since = ((Get-Date) - $deadAt).TotalSeconds
        if ($since -gt 75) { break }
        $seq = if (-not $retried -and $since -gt 10) { $retried = $true; "cross,150;wait,2500" } else { "wait,2500" }
    } else {
        $turn = @("circle", "square")[$rng.Next(2)]
        $seq = "stick,{0},128,0;{1},{2};r,250;wait,150;r,250;wait,150;r,250" -f $rng.Next(1500, 3500), $turn, $rng.Next(200, 900)
    }
    $shot++
    & $press -Seq $seq -Shot ("{0}_{1:D2}" -f $Tag, $shot) | Out-Null
}
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
Get-Content $err | Select-Object -Skip $mark | Where-Object { $_.StartsWith("[input-diag]") } |
    ForEach-Object { $_ -replace "^\[input-diag\] ", "  " }
Write-Output ("died: {0} retried: {1}  shots: {2}_01..{2}_{3:D2}" -f [bool]$deadAt, $retried, $Tag, $shot)
