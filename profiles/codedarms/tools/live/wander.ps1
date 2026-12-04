# Random wandering with shooting for N seconds; screenshots every ~20 s.
param([int]$Seconds = 120, [string]$Prefix = "wander")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$rng = New-Object System.Random 7
$end = (Get-Date).AddSeconds($Seconds)
$i = 0
while ((Get-Date) -lt $end) {
    if (-not (Get-Process CodedArmsNative -ErrorAction SilentlyContinue)) { Write-Output "GAME EXITED"; break }
    $turn = @("circle", "square")[$rng.Next(2)]
    & $press -Seq ("stick,{0},128,0;{1},{2};r,250;wait,150;r,250;wait,150;r,250" -f $rng.Next(1500, 3500), $turn, $rng.Next(200, 900))
    $i++
    if ($i % 4 -eq 0) { & $press -Seq "down,150" -Shot ("{0}_{1:D2}" -f $Prefix, [int]($i / 4)) | Out-Null }
}
Write-Output "done $i loops"
