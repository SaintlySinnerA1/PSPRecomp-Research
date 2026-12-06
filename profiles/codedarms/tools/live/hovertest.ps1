# Menu hover: loads the save to the Terminal, then moves the real pointer
# (SetCursorPos, so the window gets ordinary WM_MOUSEMOVEs) to places on the
# game picture and screenshots after each. Steps are "u,v,name" (0..1 across
# the game picture) or "click,u,v,name" (move there, then left click); the
# picture is assumed to fill the client area. Logs [click-nav] lines.
# "key,<VK>,name" presses a key (sendinput.ps1 names) and "look,dx,dy,name"
# moves the mouse by raw motion. -Level starts City 1-1 instead of stopping
# at the Terminal; -Keep uses the running game.
# Never clicks SAVE on its own; don't pass a click on it.
# Usage: hovertest.ps1 -Steps "0.5,0.22,db;0.82,0.22,log" [-Tag hover] [-Keep] [-Level]
param([string]$Steps = "", [string]$Tag = "hover", [switch]$Keep, [switch]$Level)
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$si = Join-Path $live "sendinput.ps1"
$err = Join-Path $live "$Tag.err.txt"
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class HT {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
}
"@ -ErrorAction SilentlyContinue
[void][HT]::SetThreadDpiAwarenessContext([IntPtr](-4))
function MoveTo([double]$u, [double]$v) {
    $h = (Get-Process CodedArmsNative | Select-Object -First 1).MainWindowHandle
    $r = New-Object HT+RECT; [void][HT]::GetClientRect($h, [ref]$r)
    $o = New-Object HT+POINT; [void][HT]::ClientToScreen($h, [ref]$o)
    # Two moves a few pixels apart, like a real pointer arriving.
    $x = $o.x + [int]($u * $r.r); $y = $o.y + [int]($v * $r.b)
    [void][HT]::SetCursorPos($x - 6, $y - 3); Start-Sleep -Milliseconds 30
    [void][HT]::SetCursorPos($x, $y)
}
if (-not $Keep) {
    $envs = @{PSPRECOMP_INPUT_DIAG = "1"}
    if ($Level) { $envs["PSPRECOMP_POKE_FILE"] = (Join-Path $live "poke.txt") }
    & (Join-Path $live "start.ps1") -Env $envs -Tag $Tag | Out-Null
    Start-Sleep 30
    & $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
    if ($Level) {
        # Developer level select -> City 1-1, as cliptest.ps1.
        Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
        Start-Sleep 1
        & $press -Seq "up,150;wait,800;cross,150;wait,3000;r,150;wait,1500;cross,150;wait,32000" | Out-Null
    }
}
& $si -Seq "wait,200"
& $press -Seq "wait,100" -Shot "${Tag}_0" | Out-Null
foreach ($s in ($Steps -split ";")) {
    if (-not $s.Trim()) { continue }
    $a = $s.Trim() -split ","
    if ($a[0] -eq "click") {
        MoveTo ([double]$a[1]) ([double]$a[2]); Start-Sleep -Milliseconds 2500
        & $si -Seq "click,L,80;wait,3500"
        $name = $a[3]
    } elseif ($a[0] -eq "look") {
        & $si -Seq "move,$($a[1]),$($a[2]);wait,100;move,$($a[1]),$($a[2]);wait,2500"
        $name = $a[3]
    } elseif ($a[0] -eq "key") {
        & $si -Seq "key,$($a[1]),120;wait,2500"
        $name = $a[2]
    } else {
        MoveTo ([double]$a[0]) ([double]$a[1]); Start-Sleep -Milliseconds 3000
        $name = $a[2]
    }
    & $press -Seq "wait,100" -Shot "${Tag}_$name" | Out-Null
    $nav = Get-Content $err | Where-Object { $_.StartsWith("[click-nav]") }
    Write-Output ("{0}: {1} nav lines, last: {2}" -f $name, $nav.Count, ($nav | Select-Object -Last 1))
}
Write-Output ("alive={0}" -f [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue))
