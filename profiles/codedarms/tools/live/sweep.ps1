# Plays every level for a short while: fresh boot -> developer level select
# (stagetest.ps1) -> random walking/turning/shooting. One line per level in
# <Tag>_results.tsv (resumes: levels already listed are skipped), and contact
# sheets <Tag>_sheet<N>.png pairing each level's select screen (to check the
# right level was picked) with a screenshot from inside it.
#
# Level select layout (levelmap.ps1): sector 0 Training (3 levels); sectors 1
# and 2 have stages City/Base/Ruins with 6 and 13 levels; sector 3 is
# Infinity (99 levels, sampled).
# Usage: sweep.ps1 [-Wander 30] [-Tag sweep] [-Only "1/2/5"]
param([int]$Wander = 30, [string]$Tag = "sweep", [string]$Only = "")
$live = $PSScriptRoot
Add-Type -AssemblyName System.Drawing
$levels = @()
for ($l = 0; $l -lt 3; $l++) { $levels += ,@(0, 0, $l) }
foreach ($sec in @(@(1, 6), @(2, 13))) {
    for ($st = 0; $st -lt 3; $st++) { for ($l = 0; $l -lt $sec[1]; $l++) { $levels += ,@($sec[0], $st, $l) } }
}
foreach ($l in @(0, 1, 9, 49, 98)) { $levels += ,@(3, 0, $l) }
if ($Only) { $levels = @(,($Only -split "/" | ForEach-Object { [int]$_ })) }
$stageNames = @{0 = @("Training"); 1 = @("City", "Base", "Ruins"); 2 = @("City", "Base", "Ruins"); 3 = @("Infinity")}

$results = Join-Path $live "${Tag}_results.tsv"
if (-not (Test-Path $results)) {
    "sector`tstage`tlevel`tname`tattempts`tin_game`talive`tfps_min`tfps_avg`terrors" | Set-Content $results
}
$done = @{}
Get-Content $results | Select-Object -Skip 1 | ForEach-Object { $c = $_ -split "`t"; $done["$($c[0])/$($c[1])/$($c[2])"] = $true }

function Crop([string]$file, [int]$y0, [int]$y1) {
    if (-not (Test-Path $file)) { return $null }
    $img = [System.Drawing.Image]::FromFile($file)
    $out = New-Object System.Drawing.Bitmap 360, ([int](($y1 - $y0) * 360 / $img.Width))
    $g = [System.Drawing.Graphics]::FromImage($out)
    $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $out.Width, $out.Height),
                 (New-Object System.Drawing.Rectangle 0, $y0, $img.Width, ($y1 - $y0)), [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose(); $img.Dispose()
    return $out
}

foreach ($lv in $levels) {
    # The results file numbers levels from 1, like the game.
    $key = "$($lv[0])/$($lv[1])/$($lv[2] + 1)"
    if ($done.ContainsKey($key)) { continue }
    $name = "{0} {1}-{2} ({3})" -f $stageNames[$lv[0]][$lv[1]], $lv[0], ($lv[2] + 1), $key
    $t = "{0}_{1}_{2}_{3}" -f $Tag, $lv[0], $lv[1], $lv[2]
    $attempt = 0
    do {
        $attempt++
        & (Join-Path $live "stagetest.ps1") -Sector $lv[0] -Stage $lv[1] -Level $lv[2] -Tag $t -Wander $Wander `
            -Extra @{PSPRECOMP_INPUT_DIAG = "1"} | Out-Null
        $alive = [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue)
        $shot = Join-Path $live "${t}_inside.png"
        if ($alive) { & C:\dev\coded-arms\capture_window.ps1 -Out $shot | Out-Null }
        Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
        $log = Get-Content (Join-Path $live "$t.err.txt")
        $inGame = [bool]($log | Where-Object { $_.StartsWith("[input-diag]") -and $_.Contains("gameplay=1") })
        # The developer switches sometimes miss the menu (slow boot): the
        # level never starts. Try once more.
    } while (-not $inGame -and $attempt -lt 2)
    $fps = @($log | Where-Object { $_.StartsWith("[fps]") -and $_.Contains(" gameplay yaw") } | ForEach-Object { [double](($_ -split " ")[2]) })
    $fpsMin = if ($fps.Count) { ($fps | Measure-Object -Minimum).Minimum } else { "" }
    $fpsAvg = if ($fps.Count) { [math]::Round(($fps | Measure-Object -Average).Average, 2) } else { "" }
    $errors = @($log | Where-Object { $_ -match "^\[guest\]|unimplemented|Unsupported|exception|deadlock|abnormal|fault" } |
                Select-Object -First 3) -join " | "
    "{0}`t{1}`t{2}`t{3}`t{4}`t{5}`t{6}`t{7}`t{8}`t{9}" -f $lv[0], $lv[1], ($lv[2] + 1), $name, $attempt, $inGame, $alive, $fpsMin, $fpsAvg, $errors |
        Add-Content $results
    Write-Output ("{0}: in_game={1} alive={2} fps min/avg={3}/{4} {5}" -f $name, $inGame, $alive, $fpsMin, $fpsAvg, $errors)
    # Thumbnails for the contact sheet; full screenshots are dropped.
    $sel = Crop (Join-Path $live "${t}_select.png") 40 600
    $ins = Crop $shot 40 860
    foreach ($pair in @(@($sel, "${t}_thumb_select.png"), @($ins, "${t}_thumb_inside.png"))) {
        if ($pair[0]) { $pair[0].Save((Join-Path $live $pair[1])); $pair[0].Dispose() }
    }
    Get-ChildItem $live -Filter "${t}_*.png" | Where-Object { $_.Name -notlike "*_thumb_*" } | Remove-Item
}

# Contact sheets, 10 levels each: select screen | inside the level.
$rows = @(Get-Content $results | Select-Object -Skip 1)
for ($s = 0; $s * 10 -lt $rows.Count; $s++) {
    $chunk = $rows[($s * 10)..([math]::Min($rows.Count, ($s + 1) * 10) - 1)]
    $sheet = New-Object System.Drawing.Bitmap 720, (190 * $chunk.Count)
    $g = [System.Drawing.Graphics]::FromImage($sheet)
    $g.Clear([System.Drawing.Color]::Black)
    $font = New-Object System.Drawing.Font "Arial", 11
    for ($i = 0; $i -lt $chunk.Count; $i++) {
        $c = $chunk[$i] -split "`t"
        $t = "{0}_{1}_{2}_{3}" -f $Tag, $c[0], $c[1], ([int]$c[2] - 1)
        $x = 0
        foreach ($f in @("${t}_thumb_select.png", "${t}_thumb_inside.png")) {
            $p = Join-Path $live $f
            if (Test-Path $p) { $img = [System.Drawing.Image]::FromFile($p); $g.DrawImage($img, $x, $i * 190 + 18, 360, [math]::Min(170, $img.Height)); $img.Dispose() }
            $x += 360
        }
        $g.DrawString(("{0}  in_game={1} alive={2} fps={3}" -f $c[3], $c[5], $c[6], $c[8]), $font, [System.Drawing.Brushes]::Yellow, 2, $i * 190)
    }
    $g.Dispose()
    $sheet.Save((Join-Path $live ("{0}_sheet{1}.png" -f $Tag, $s))); $sheet.Dispose()
}
Write-Output "results: $results"
