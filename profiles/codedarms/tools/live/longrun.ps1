# Long play session for leaks and slowdowns: starts a level, then walks,
# turns and shoots for -Minutes, printing once a minute the game's private
# memory, handle count and the lowest / average [fps] of that minute.
# Usage: longrun.ps1 [-Sector 2] [-Stage 0] [-Level 0] [-Minutes 20] [-Tag long]
param([int]$Sector = 2, [int]$Stage = 0, [int]$Level = 0, [int]$Minutes = 20, [string]$Tag = "long")
$live = $PSScriptRoot
$err = Join-Path $live "$Tag.err.txt"
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Stage $Stage -Level $Level -Tag $Tag -Wander 0 | Out-Null
$mark = (Get-Content $err).Count
for ($m = 1; $m -le $Minutes; $m++) {
    if (-not (Get-Process CodedArmsNative -ErrorAction SilentlyContinue)) { Write-Output "GAME EXITED at minute $m"; break }
    & (Join-Path $live "wander.ps1") -Seconds 60 -Prefix ("{0}_m{1:D2}" -f $Tag, $m) | Out-Null
    $p = Get-Process CodedArmsNative -ErrorAction SilentlyContinue
    $lines = Get-Content $err
    $fps = @($lines | Select-Object -Skip $mark | Where-Object { $_.StartsWith("[fps]") } | ForEach-Object { [double](($_ -split " ")[2]) })
    $mark = $lines.Count
    $min = if ($fps.Count) { ($fps | Measure-Object -Minimum).Minimum } else { "" }
    $avg = if ($fps.Count) { [math]::Round(($fps | Measure-Object -Average).Average, 2) } else { "" }
    if ($p) {
        Write-Output ("minute {0}: private={1} MB handles={2} threads={3} fps min/avg={4}/{5}" -f $m,
            [int]($p.PrivateMemorySize64 / 1MB), $p.HandleCount, $p.Threads.Count, $min, $avg)
    }
}
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
Get-Content $err | Where-Object { $_ -match "^\[guest\]|unimplemented|Unsupported|exception|deadlock|abnormal|fault|atrac3plus" } | Select-Object -First 5
