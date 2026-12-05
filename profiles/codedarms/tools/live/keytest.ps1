# Drives the real keyboard path (SendInput into the focused game window, not
# the control file) to check keys held across a layout switch: a long Escape
# pauses and must not resume at once, a long Escape on the pause screen
# resumes and must not pause again, and a long Space confirming on a menu
# must not jump. Logs [input-diag] around each step.
# Usage: keytest.ps1 [-Sector 1] [-Tag keys]
param([int]$Sector = 1, [string]$Tag = "keys")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Kb {
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
}
"@
function Focus-Game {
    $p = Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $p) { return }
    [Kb]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Kb]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)  # Alt unlocks SetForegroundWindow
    [Kb]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
    [Kb]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
    Start-Sleep -Milliseconds 300
}
function Key([byte]$vk, [int]$ms) {
    [Kb]::keybd_event($vk, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds $ms
    [Kb]::keybd_event($vk, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 1500
}
$envs = @{PSPRECOMP_INPUT_DIAG = "1"}
& (Join-Path $live "stagetest.ps1") -Sector $Sector -Tag $Tag -Wander 0 -Extra $envs | Out-Null
$err = Join-Path $live "$Tag.err.txt"
$marks = @()
function Mark([string]$what) { $script:marks += ,@($what, (Get-Content $err | Measure-Object -Line).Lines) }
Focus-Game
Mark "Escape held 600 ms (expect one pause, gameplay=0 and stays 0)"
Key 0x1B 600
& $press -Seq "wait,10" -Shot "${Tag}_a_paused" | Out-Null
Mark "Escape held 600 ms on pause (expect resume, gameplay=1 and stays 1)"
Key 0x1B 600
& $press -Seq "wait,10" -Shot "${Tag}_b_resumed" | Out-Null
Mark "Escape tap, then Space held 600 ms on pause (expect resume, no jump)"
Key 0x1B 120
Key 0x20 600
& $press -Seq "wait,10" -Shot "${Tag}_c_space" | Out-Null
Mark "Tab tap twice (map on, off)"
Key 0x09 120
Key 0x09 120
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
$lines = Get-Content $err
$marks += ,@("end", $lines.Count)
for ($i = 0; $i -lt $marks.Count - 1; $i++) {
    Write-Output ("== " + $marks[$i][0])
    $lines[$marks[$i][1]..($marks[$i + 1][1] - 1)] | Where-Object { $_.StartsWith("[input-diag]") }
}
