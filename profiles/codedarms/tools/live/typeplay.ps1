# Sets Options > Control type to A/B/C/D (by pressing Right -Type times and
# backing out), then starts a level through the developer level select and
# holds real PC keys (sendinput.ps1) to see what each does under that type:
# prints the player's yaw/position before and after each key. Not saved.
# Usage: typeplay.ps1 [-Type 1] [-Tag tplay] [-Keys "D,W,RIGHT,Q"]
param([int]$Type = 1, [string]$Tag = "tplay", [string]$Keys = "D,W,RIGHT,R", [switch]$Dump)
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$err = Join-Path $live "$Tag.err.txt"
$trigger = Join-Path $live "ramdump"
$envs = @{PSPRECOMP_POKE_FILE = (Join-Path $live "poke.txt"); PSPRECOMP_FPS_LOG = "1"; PSPRECOMP_INPUT_DIAG = "1"}
if ($Dump) { $envs["PSPRECOMP_RAM_DUMP_TRIGGER"] = $trigger }
& (Join-Path $live "start.ps1") -Env $envs -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
# Terminal -> OPTIONS -> Control type -> Right x Type -> back out twice.
& $press -Seq "down,150;wait,600;cross,150;wait,3000;cross,150;wait,2500" | Out-Null
for ($i = 0; $i -lt $Type; $i++) { & $press -Seq "right,150;wait,1200" | Out-Null }
& $press -Seq "wait,500" -Shot "${Tag}_type" | Out-Null
& $press -Seq "circle,150;wait,2000" -Shot "${Tag}_options" | Out-Null
& $press -Seq "circle,150;wait,2500;up,150;wait,800" -Shot "${Tag}_terminal" | Out-Null
if ($Dump) { [IO.File]::WriteAllText($trigger, "${Tag}_terminal"); Start-Sleep 2 }
# Same as stagetest.ps1 from the Terminal on: City 1-1.
Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
Start-Sleep 1
& $press -Seq "cross,150;wait,3000" | Out-Null
& $press -Seq "r,150;wait,1500" | Out-Null
& $press -Seq "cross,150;wait,32000" -Shot "${Tag}_start" | Out-Null
if ($Dump) { [IO.File]::WriteAllText($trigger, "${Tag}_play"); Start-Sleep 2 }
function State { $l = Get-Content $err | Where-Object { $_.StartsWith("[fps]") } | Select-Object -Last 1; $l -replace '.*yaw (\S+) pos (\S+) (\S+) (\S+).*', 'yaw=$1 pos=$2,$3,$4' }
foreach ($k in ($Keys -split ",")) {
    Start-Sleep 2.5
    $before = State
    & (Join-Path $live "sendinput.ps1") -Seq "key,$k,1500;wait,2500"
    Write-Output ("{0}: {1}  ->  {2}" -f $k, $before, (State))
}
& $press -Seq "wait,100" -Shot "${Tag}_end" | Out-Null
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
