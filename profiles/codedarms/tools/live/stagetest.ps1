# Fresh boot -> Load Game -> Terminal -> enable dev flags -> Start Battle ->
# pick sector (R x Sector), stage (right x Stage), level (up x Level) -> play 40 s.
param([int]$Sector = 1, [int]$Stage = 0, [int]$Level = 0, [string]$Tag = "stage", [int]$Wander = 40, [hashtable]$Extra = @{})
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$envs = @{PSPRECOMP_POKE_FILE = (Join-Path $live "poke.txt"); PSPRECOMP_FPS_LOG = "1"}
foreach ($k in $Extra.Keys) { $envs[$k] = $Extra[$k] }
& (Join-Path $live "start.ps1") -Env $envs -Tag $Tag | Out-Null
Start-Sleep 30
& $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500"
Set-Content -Path (Join-Path $live "poke.txt") -Value "09E566B0 0x00000101" -Encoding ascii
Start-Sleep 1
& $press -Seq "cross,150;wait,3000"
for ($i = 0; $i -lt $Sector; $i++) { & $press -Seq "r,150;wait,1500" }
for ($i = 0; $i -lt $Stage; $i++) { & $press -Seq "right,150;wait,600" }
for ($i = 0; $i -lt $Level; $i++) { & $press -Seq "up,150;wait,400" }
& $press -Seq "wait,500" -Shot "${Tag}_select" | Out-Null
& $press -Seq "cross,150;wait,32000" -Shot "${Tag}_start" | Out-Null
& (Join-Path $live "wander.ps1") -Seconds $Wander -Prefix "${Tag}_w" | Out-Null
$alive = [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue)
$err = Join-Path $live "$Tag.err.txt"
$fps = Get-Content $err | Select-String -SimpleMatch "[fps]" | Select -Last 12 | % { ($_ -split " ")[2] }
Write-Output ("{0}: alive={1} fps(last)={2}" -f $Tag, $alive, ($fps -join ","))
Get-Content $err | Select-String "error|Error|unimplemented|Unsupported|Missing|deadlock|stopped" | Select -Last 5 | % Line
