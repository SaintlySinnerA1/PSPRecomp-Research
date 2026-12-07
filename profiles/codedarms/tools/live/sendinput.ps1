# Real keyboard/mouse input to the game window through SendInput, for testing
# the host's PC controls (the ctrl file used by press.ps1 bypasses them).
# Brings the game window to the front first.
# Usage: sendinput.ps1 -Seq "key,ESCAPE,100;wait,500;down,RETURN;key,MENU+RETURN,100;wheel,-120;click,L,80;move,200,0"
#   key,<VK names joined by +>,<hold ms>   press together, hold, release in reverse
#   down,<VK> / up,<VK>                    press or release only
#   wheel,<delta>                          one WM_MOUSEWHEEL-style event (120 = a notch up)
#   click,L|R,<hold ms>                    mouse button
#   move,<dx>,<dy>                         relative raw mouse motion
#   wait,<ms>
param([string]$Seq = "")
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class SI {
    [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx, dy; public uint mouseData, dwFlags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Explicit)] public struct U { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public U u; }
    [DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    public static void Key(ushort vk, bool up) {
        var i = new INPUT[1]; i[0].type = 1; i[0].u.ki.wVk = vk; i[0].u.ki.dwFlags = up ? 2u : 0u;
        SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
    }
    public static void Mouse(uint flags, int dx, int dy, uint data) {
        var i = new INPUT[1]; i[0].type = 0; i[0].u.mi.dwFlags = flags; i[0].u.mi.dx = dx; i[0].u.mi.dy = dy; i[0].u.mi.mouseData = data;
        SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
    }
}
"@ -ErrorAction SilentlyContinue
$vk = @{ ESCAPE = 0x1B; RETURN = 0x0D; SPACE = 0x20; TAB = 0x09; MENU = 0x12; LMENU = 0xA4; F2 = 0x71; F11 = 0x7A;
         UP = 0x26; DOWN = 0x28; LEFT = 0x25; RIGHT = 0x27; LCONTROL = 0xA2; BACK = 0x08;
         F1 = 0x70; OEM_3 = 0xC0; PRIOR = 0x21; NEXT = 0x22; OEM_PERIOD = 0xBE; OEM_MINUS = 0xBD }
function VK([string]$n) { if ($vk.ContainsKey($n)) { return [uint16]$vk[$n] } return [uint16][char]$n.ToUpper() }
$p = Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { Write-Output "game not running"; exit 1 }
# Alt tap first: Windows only lets a process take the foreground right after input.
[SI]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [SI]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
[void][SI]::ShowWindow($p.MainWindowHandle, 9)
[void][SI]::SetForegroundWindow($p.MainWindowHandle)
Start-Sleep -Milliseconds 300
if ([SI]::GetForegroundWindow() -ne $p.MainWindowHandle) { Write-Output "warning: game window is not in front" }
foreach ($step in ($Seq -split ";")) {
    if (-not $step.Trim()) { continue }
    $a = $step.Trim() -split ","
    switch ($a[0]) {
        "key"   { $keys = $a[1] -split "\+" | ForEach-Object { VK $_ }
                  foreach ($k in $keys) { [SI]::Key($k, $false) }
                  Start-Sleep -Milliseconds ([int]$a[2])
                  [array]::Reverse($keys); foreach ($k in $keys) { [SI]::Key($k, $true) } }
        "down"  { [SI]::Key((VK $a[1]), $false) }
        "up"    { [SI]::Key((VK $a[1]), $true) }
        "wheel" { [SI]::Mouse(0x0800, 0, 0, [BitConverter]::ToUInt32([BitConverter]::GetBytes([int]$a[1]), 0)) }
        "click" { $d, $u = if ($a[1] -eq "R") { 0x0008, 0x0010 } else { 0x0002, 0x0004 }
                  [SI]::Mouse($d, 0, 0, 0); Start-Sleep -Milliseconds ([int]$a[2]); [SI]::Mouse($u, 0, 0, 0) }
        "move"  { [SI]::Mouse(0x0001, [int]$a[1], [int]$a[2], 0) }
        "wait"  { Start-Sleep -Milliseconds ([int]$a[1]) }
    }
}
