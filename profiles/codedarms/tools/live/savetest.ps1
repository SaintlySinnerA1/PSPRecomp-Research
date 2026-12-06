# Save round trip: loads the save to the Terminal, saves over it (Terminal >
# SAVE), restarts, loads again and screenshots the Terminal and Battle Log.
# Then puts the backup in -Backup back and checks it by hash. Overwrites the
# save while it runs: only with a backup.
# Usage: savetest.ps1 -Backup C:\dev\coded-arms\savedata_backup_2026-12-05 [-Tag save]
param([Parameter(Mandatory = $true)][string]$Backup, [string]$Tag = "save")
$live = $PSScriptRoot
$press = Join-Path $live "press.ps1"
$save = "C:\dev\coded-arms\build\codedarms\profiles\codedarms\SAVEDATA\ULUS10019000"
$bak = Join-Path $Backup "ULUS10019000"
if (-not (Test-Path (Join-Path $bak "CODED.ARM"))) { Write-Output "no backup at $bak"; exit 1 }
function Stamp { (Get-ChildItem $save -File | ForEach-Object { "$($_.Name) $($_.LastWriteTime.ToString('HH:mm:ss'))" }) -join "; " }
function ToTerminal([string]$t) {
    & (Join-Path $live "start.ps1") -Env @{PSPRECOMP_FPS_LOG = "1"} -Tag $t | Out-Null
    Start-Sleep 30
    & $press -Seq "start,300;wait,4000;start,300;wait,1500;down,150;wait,400;cross,150;wait,1200;cross,150;wait,4500" | Out-Null
}
try {
    Write-Output "before: $(Stamp)"
    ToTerminal "${Tag}_a"
    & $press -Seq "right,150;wait,500;right,150;wait,500" -Shot "${Tag}_sel" | Out-Null
    & $press -Seq "cross,150;wait,3000" -Shot "${Tag}_1" | Out-Null
    & $press -Seq "wait,5000" -Shot "${Tag}_2" | Out-Null
    & $press -Seq "cross,150;wait,6000" -Shot "${Tag}_3" | Out-Null
    & $press -Seq "wait,6000" -Shot "${Tag}_4" | Out-Null
    Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep 1
    Write-Output "after save: $(Stamp)"
    Get-Content (Join-Path $live "${Tag}_a.err.txt") | Select-String "savedata|SaveData|msgdialog" | Select-Object -Last 8
    ToTerminal "${Tag}_b"
    & $press -Seq "wait,500" -Shot "${Tag}_reload" | Out-Null
    & $press -Seq "down,150;wait,500;right,150;wait,500;right,150;wait,500;cross,150;wait,4000" -Shot "${Tag}_log" | Out-Null
    Write-Output ("reload alive={0}" -f [bool](Get-Process CodedArmsNative -ErrorAction SilentlyContinue))
} finally {
    Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep 1
    $kept = Join-Path $live "${Tag}_written"
    New-Item -ItemType Directory -Force $kept | Out-Null
    Copy-Item (Join-Path $save "*") $kept -Force
    Copy-Item (Join-Path $bak "*") $save -Force
    $same = Get-ChildItem $save -File | ForEach-Object { (Get-FileHash $_.FullName).Hash -eq (Get-FileHash (Join-Path $bak $_.Name)).Hash }
    Write-Output ("restored: all same={0}; {1}" -f (-not ($same -contains $false)), (Stamp))
}
