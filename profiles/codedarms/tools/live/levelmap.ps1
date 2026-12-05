# Maps the developer level select: boots to Start Battle with the developer
# switches on, then steps R (sector) and right (stage) and writes one contact
# sheet per sector (<Tag>_sector<N>.png) with the select screen for each stage,
# showing the sector number, stage name and "Level 00x/00N".
# Usage: levelmap.ps1 [-Sectors 6] [-Stages 6] [-Tag map]
param([int]$Sectors = 6, [int]$Stages = 6, [string]$Tag = "lmap")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
Add-Type -AssemblyName System.Drawing
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_POKE_FILE = (Join-Path $live "poke.txt")} -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500"
Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
Start-Sleep 1
& $press -Seq "cross,150;wait,3000"
for ($s = 0; $s -lt $Sectors; $s++) {
    $shots = @()
    for ($t = 0; $t -lt $Stages; $t++) {
        $shots += & $press -Seq "wait,700" -Shot ("{0}_s{1}_t{2}" -f $Tag, $s, $t)
        & $press -Seq "right,150;wait,600" | Out-Null
    }
    # Back to stage 0 of this sector is not needed: R resets the stage.
    $scale = 0.4
    $first = [System.Drawing.Image]::FromFile($shots[0])
    $w = [int]($first.Width * $scale); $h = [int](560 * $scale); $first.Dispose()
    $sheet = New-Object System.Drawing.Bitmap $w, ($h * $shots.Count)
    $g = [System.Drawing.Graphics]::FromImage($sheet)
    for ($i = 0; $i -lt $shots.Count; $i++) {
        $img = [System.Drawing.Image]::FromFile($shots[$i])
        $src = New-Object System.Drawing.Rectangle 0, 40, $img.Width, 560
        $dst = New-Object System.Drawing.Rectangle 0, ($i * $h), $w, $h
        $g.DrawImage($img, $dst, $src, [System.Drawing.GraphicsUnit]::Pixel)
        $img.Dispose()
    }
    $g.Dispose()
    $out = Join-Path $live ("{0}_sector{1}.png" -f $Tag, $s)
    $sheet.Save($out); $sheet.Dispose()
    foreach ($f in $shots) { Remove-Item $f }
    Write-Output $out
    & $press -Seq "r,150;wait,1500" | Out-Null
}
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
