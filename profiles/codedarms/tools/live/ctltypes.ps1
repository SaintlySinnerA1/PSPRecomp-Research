# Screenshots the Options > Control type screen for every control type
# (<Tag>_A.png ...), from a fresh boot, then backs out without saving. With
# -Dump also writes a RAM dump per type (PSPRECOMP_RAM_DUMP_TRIGGER =
# tools\live\ramdump, files ramdump.<Tag>_<type>.bin).
# Usage: ctltypes.ps1 [-Tag ctype] [-Dump]
param([string]$Tag = "ctype", [switch]$Dump)
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$trigger = Join-Path $live "ramdump"
$envs = @{PSPRECOMP_INPUT_DIAG = "1"}
if ($Dump) { $envs["PSPRECOMP_RAM_DUMP_TRIGGER"] = $trigger }
& (Join-Path $live "start.ps1") -Env $envs -Tag $Tag | Out-Null
Start-Sleep 30
# Title -> Load Game -> Terminal.
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
# Terminal: OPTIONS is below START BATTLE.
& $press -Seq "down,150;wait,600;cross,150;wait,3000" -Shot "${Tag}_options" | Out-Null
& $press -Seq "cross,150;wait,2500" -Shot "${Tag}_A" | Out-Null
foreach ($t in @("B", "C", "D")) {
    & $press -Seq "right,150;wait,1500" -Shot "${Tag}_$t" | Out-Null
    if ($Dump) { [IO.File]::WriteAllText($trigger, "${Tag}_$t"); Start-Sleep 2 }
}
& $press -Seq "right,150;wait,1500" -Shot "${Tag}_wrap" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
