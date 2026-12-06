# Mouse capture in gameplay vs Alt+Tab and moving the window: starts City 1-1
# through the developer level select, then prints the cursor clip rectangle
# and the game window's client rectangle (screen coordinates) after each step.
# Captured = clip equals the client area; released = clip is the whole desktop.
# Usage: cliptest.ps1 [-Tag clip]
param([string]$Tag = "clip")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$si = Join-Path $live "sendinput.ps1"
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class CT {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern bool GetClipCursor(out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
}
"@ -ErrorAction SilentlyContinue
function Center {
    $h = (Get-Process CodedArmsNative | Select-Object -First 1).MainWindowHandle
    $r = New-Object CT+RECT; [void][CT]::GetClientRect($h, [ref]$r)
    $o = New-Object CT+POINT; [void][CT]::ClientToScreen($h, [ref]$o)
    [void][CT]::SetCursorPos($o.x + [int]($r.r / 2), $o.y + [int]($r.b / 2))
}
function Report([string]$what) {
    $p = Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Select-Object -First 1
    $h = $p.MainWindowHandle
    $c = New-Object CT+RECT; [void][CT]::GetClipCursor([ref]$c)
    $r = New-Object CT+RECT; [void][CT]::GetClientRect($h, [ref]$r)
    $o = New-Object CT+POINT; [void][CT]::ClientToScreen($h, [ref]$o)
    $front = [CT]::GetForegroundWindow() -eq $h
    $clipped = ([math]::Abs($c.l - $o.x) -le 1 -and [math]::Abs($c.t - $o.y) -le 1 -and [math]::Abs($c.r - ($o.x + $r.r)) -le 1 -and [math]::Abs($c.b - ($o.y + $r.b)) -le 1)
    Write-Output ("{0,-22} front={1,-5} captured={2,-5} clip=({3},{4})-({5},{6}) client=({7},{8}) {9}x{10}" -f $what, $front, $clipped, $c.l, $c.t, $c.r, $c.b, $o.x, $o.y, $r.r, $r.b)
}
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_POKE_FILE = (Join-Path $live "poke.txt"); PSPRECOMP_FPS_LOG = "1"} -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
Start-Sleep 1
& $press -Seq "up,150;wait,800;cross,150;wait,3000;r,150;wait,1500;cross,150;wait,32000" | Out-Null
& $si -Seq "wait,1500"
Report "gameplay"
& $si -Seq "key,MENU+TAB,150;wait,1500"
Report "after Alt+Tab"
& $si -Seq "wait,1500"
Report "focused again"
Center; & $si -Seq "click,L,80;wait,1000"
Report "click (grab)"
$h = (Get-Process CodedArmsNative | Select-Object -First 1).MainWindowHandle
[void][CT]::SetWindowPos($h, [IntPtr]::Zero, 140, 90, 0, 0, 0x0001 -bor 0x0004)
Start-Sleep 1.5
Report "moved to 140,90"
[void][CT]::SetWindowPos($h, [IntPtr]::Zero, 60, 40, 1000, 600, 0x0004)
Start-Sleep 1.5
Report "resized 1000x600"
& $si -Seq "key,F2,100;wait,1000"
Report "F2 (release)"
Center; & $si -Seq "click,L,80;wait,1000"
Report "click (grab again)"
& $press -Seq "wait,100" -Shot "${Tag}_end" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
