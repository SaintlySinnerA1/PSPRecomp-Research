# Escape Gate exit in Base 2-13 with RAM dumps: ramdump.play.bin (playing),
# .prompt.bin (gate prompt up), .exit1/.exit2.bin (after the final YES, in the
# white-out before the Terminal). The player is moved onto the gate (it is
# ~50 units from the start). Prints [input-diag] lines from the move on.
# Usage: gatedump.ps1 [-Tag gate]
param([string]$Tag = "gate")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$err = Join-Path $live "$Tag.err.txt"
$trigger = Join-Path $live "ramdump"
& (Join-Path $live "stagetest.ps1") -Sector 2 -Stage 1 -Level 12 -Tag $Tag -Wander 0 `
    -Extra @{PSPRECOMP_INPUT_DIAG = "1"; PSPRECOMP_RAM_DUMP_TRIGGER = $trigger} | Out-Null
function Dump([string]$name) {
    Remove-Item "$trigger.$name.bin" -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($trigger, $name)
    for ($i = 0; $i -lt 50 -and -not (Test-Path "$trigger.$name.bin"); $i++) { Start-Sleep -Milliseconds 50 }
}
$d = Get-Content $err | Where-Object { $_.StartsWith("[input-diag]") } | Select-Object -Last 1
if ($d -notmatch "gameplay=1" -or $d -notmatch "player=0x([0-9a-f]+)") { Write-Output "not in gameplay: $d"; exit 1 }
$p = [Convert]::ToUInt32($Matches[1], 16)
Write-Output ("player 0x{0:X8}" -f $p)
Dump "play"
$mark = (Get-Content $err).Count
Set-Content (Join-Path $live "poke.txt") -Encoding ascii -Value @(("{0:X8} 210.6" -f ($p + 0x1E0)), ("{0:X8} 0.0" -f ($p + 0x1E4)), ("{0:X8} 598.8" -f ($p + 0x1E8)))
& $press -Seq "wait,3000" -Shot "${Tag}_prompt" | Out-Null
Dump "prompt"
& $press -Seq "left,150;wait,600;cross,150;wait,1500;left,150;wait,600;cross,150;wait,600" | Out-Null
Dump "exit1"
& $press -Seq "wait,700" -Shot "${Tag}_exit" | Out-Null
Dump "exit2"
& $press -Seq "wait,6000" -Shot "${Tag}_after" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
Get-Content $err | Select-Object -Skip $mark | Where-Object { $_.StartsWith("[input-diag]") -or $_.StartsWith("[ram-dump]") }
