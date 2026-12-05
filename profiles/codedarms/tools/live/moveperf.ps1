# Boots into a level (stagetest numbering), then measures standing still vs
# walking vs walking+turning. Prints per-phase vblank timing and game fps.
# Usage: moveperf.ps1 [-Sector 1] [-Tag mp] [-Extra @{ENV="value"}]
param([int]$Sector = 1, [int]$Stage = 0, [string]$Tag = "mp", [hashtable]$Extra = @{}, [int]$Seconds = 8)
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$envs = @{PSPRECOMP_FRAME_TIME_DIAG = "1"; PSPRECOMP_FPS_LOG = "1"}
foreach ($k in $Extra.Keys) { $envs[$k] = $Extra[$k] }
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Stage $Stage -Tag $Tag -Wander 0 -Extra $envs | Out-Null
$err = Join-Path $live "$Tag.err.txt"
function Mark { (Get-Content $err | Measure-Object -Line).Lines }
$ms = $Seconds * 1000
$m0 = Mark
& $press -Seq "wait,$ms" | Out-Null
$m1 = Mark
& $press -Seq "stick,$ms,128,0" | Out-Null
$m2 = Mark
& $press -Seq "stick,$ms,128,0;circle,$ms" | Out-Null
& $press -Seq ("stick,{0},0,128" -f $ms) | Out-Null
$m3 = Mark
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
function Summ([string]$name, [int]$a, [int]$b) {
    $ft = $lines[$a..($b - 1)] | Where-Object { $_.Contains("[frame-time]") } | ForEach-Object {
        $f = @{}; foreach ($kv in ($_ -split " ")) { $p = $kv -split "="; if ($p.Count -eq 2) { $f[$p[0]] = $p[1] } }
        [pscustomobject]@{ frame = [double]$f["frame_us"]; ge = [double]$f["ge_us"]; present = [double]$f["present_us"]; guest = [double]$f["guest_cpu_us"]; sleep = [double]$f["sleep_us"]; gap = [double]$f["present_gap_us"] } }
    $fps = $lines[$a..($b - 1)] | Where-Object { $_.StartsWith("[fps]") } | ForEach-Object { [double](($_ -split " ")[2]) }
    if (-not $ft) { Write-Output "$name : no data"; return }
    $n = @($ft).Count
    $slow = @($ft | Where-Object { $_.frame -gt 18000 }).Count
    $avg = { param($p) [Math]::Round((($ft | Measure-Object -Property $p -Average).Average) / 1000, 2) }
    $max = [Math]::Round((($ft | Measure-Object -Property frame -Maximum).Maximum) / 1000, 1)
    # Jitter: spread of vblank lengths. Even 16.7 ms steps are what make the
    # 60 Hz interpolated motion look smooth; a 40/5/5 split judders.
    $mean = ($ft | Measure-Object -Property frame -Average).Average
    $sd = [Math]::Round([Math]::Sqrt((($ft | ForEach-Object { ($_.frame - $mean) * ($_.frame - $mean) }) | Measure-Object -Average).Average) / 1000, 2)
    # Present gaps: spacing of the images on screen (60 Hz motion wants 16.7).
    $gaps = @($ft | Where-Object { $_.gap -gt 0 } | ForEach-Object { $_.gap })
    $gapText = "n/a"
    if ($gaps.Count -gt 0) {
        $gm = ($gaps | Measure-Object -Average).Average
        $gsd = [Math]::Sqrt((($gaps | ForEach-Object { ($_ - $gm) * ($_ - $gm) }) | Measure-Object -Average).Average)
        $gapText = "avg={0} sd={1} >25ms={2}" -f [Math]::Round($gm / 1000, 2), [Math]::Round($gsd / 1000, 2), @($gaps | Where-Object { $_ -gt 25000 }).Count
    }
    Write-Output ("{0,-10} vblanks={1} frame_ms avg={2} sd={9} max={3} slow(>18ms)={4} | ge={5} present={6} guest+sleep={7} sleep={10} | game fps={8} | present gap {11}" -f `
        $name, $n, (& $avg "frame"), $max, $slow, (& $avg "ge"), (& $avg "present"), (& $avg "guest"),
        (($fps | ForEach-Object { [Math]::Round($_, 1) }) -join ","), $sd, (& $avg "sleep"), $gapText)
}
Summ "standing" $m0 $m1
Summ "walking" $m1 $m2
Summ "walk+turn" $m2 $m3
