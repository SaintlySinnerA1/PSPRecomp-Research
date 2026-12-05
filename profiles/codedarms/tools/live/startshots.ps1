# Screenshots every second from picking a level until play starts, with the
# [input-diag] lines, to see what is on screen while the level comes in.
# -Dump "9,10": also dump RAM at those seconds (<live>\ram.<Tag>_<s>.bin).
# Usage: startshots.ps1 [-Sector 1] [-Stage 0] [-Level 0] [-Seconds 14] [-Tag ss] [-Dump ""]
param([int]$Sector = 1, [int]$Stage = 0, [int]$Level = 0, [int]$Seconds = 14, [string]$Tag = "ss", [string]$Dump = "")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
& (Join-Path $live "start.ps1") -Env @{PSPRECOMP_POKE_FILE = (Join-Path $live "poke.txt"); PSPRECOMP_INPUT_DIAG = "1"; PSPRECOMP_RAM_DUMP_TRIGGER = (Join-Path $live "ram")} -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500"
Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
Start-Sleep 1
& $press -Seq "cross,150;wait,3000"
for ($i = 0; $i -lt $Sector; $i++) { & $press -Seq "r,150;wait,1500" }
for ($i = 0; $i -lt $Stage; $i++) { & $press -Seq "right,150;wait,600" }
for ($i = 0; $i -lt $Level; $i++) { & $press -Seq "up,150;wait,400" }
& $press -Seq "cross,150;wait,100" | Out-Null
$err = Join-Path $live "$Tag.err.txt"
for ($s = 1; $s -le $Seconds; $s++) {
    Start-Sleep -Milliseconds 850
    & C:\dev\coded-arms\capture_window.ps1 -Out (Join-Path $live ("{0}_{1:00}.png" -f $Tag, $s)) | Out-Null
    if (($Dump -split ",") -contains "$s") { Set-Content -Path (Join-Path $live "ram") -Value "${Tag}_$s" -Encoding ascii }
    $last = Get-Content $err | Where-Object { $_.StartsWith("[input-diag]") } | Select-Object -Last 1
    Write-Output ("{0,2}s  {1}" -f $s, ($last -replace "^\[input-diag\] ", ""))
}
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
