# Presses PSP buttons via the live control file, then optionally screenshots.
# Usage: press.ps1 -Seq "cross,500;wait,2000;down,200" [-Shot name]
# Names: select start up right down left l r triangle circle cross square,
# combine with +; "wait" = release for N ms; "stick:x,y" analog (0-255).
param([string]$Seq = "", [string]$Shot = "")
$live = $PSScriptRoot
$ctrl = Join-Path $live "ctrl.txt"
function Write-Ctrl([string]$v) { for ($i = 0; $i -lt 20; $i++) { try { [IO.File]::WriteAllText($ctrl, $v); return } catch { Start-Sleep -Milliseconds 5 } } }
$bits = @{ select=0x1; start=0x8; up=0x10; right=0x20; down=0x40; left=0x80; l=0x100; r=0x200;
           triangle=0x1000; circle=0x2000; cross=0x4000; square=0x8000 }
foreach ($step in ($Seq -split ";")) {
    if (-not $step.Trim()) { continue }
    $parts = $step.Trim() -split ","
    $name = $parts[0]; $ms = [int]$parts[1]
    $lx = 128; $ly = 128
    if ($parts.Count -ge 4) { $lx = [int]$parts[2]; $ly = [int]$parts[3] }
    $b = 0
    if ($name -ne "wait" -and $name -ne "stick") { foreach ($n in $name -split "\+") { $b = $b -bor $bits[$n] } }
    Write-Ctrl ("{0} {1} {2}" -f $b, $lx, $ly)
    Start-Sleep -Milliseconds $ms
    Write-Ctrl "0"
    Start-Sleep -Milliseconds 150
}
if ($Shot) {
    $out = Join-Path $live "$Shot.png"
    & C:\dev\coded-arms\capture_window.ps1 -Out $out | Out-Null
    Write-Output $out
}
