# Starts the game in the background for scripted testing.
# Usage: start.ps1 [-Env @{NAME="value"}] [-Tag name]
param([hashtable]$Env = @{}, [string]$Tag = "run")
$live = $PSScriptRoot
Get-Process CodedArmsNative -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$ctrl = Join-Path $live "ctrl.txt"
Set-Content -Path $ctrl -Value "0" -Encoding ascii
$env:PATH = "C:\dev\coded-arms\toolchain\llvm-mingw-20261020-ucrt-x86_64\bin;" + $env:PATH
$env:PSPRECOMP_CTRL_FILE = $ctrl
$env:PSPRECOMP_WINDOW_HOLD = "0"
# Always a fresh copy of the player's save: a test that wanders into a menu
# that saves must never write the real one (it did once, 2026-12-07).
$testSave = Join-Path $live "savedata"
if (Test-Path $testSave) { Remove-Item -Recurse -Force $testSave }
Copy-Item -Recurse "C:\dev\coded-arms\build\codedarms\profiles\codedarms\SAVEDATA" $testSave
$env:PSPRECOMP_SAVEDATA_DIR = $testSave
# The window neither takes the focus nor reads the real keyboard and mouse, so
# using the computer during a test cannot press buttons in the game (it did,
# 2026-12-07). sendinput.ps1 tests pass -Env @{PSPRECOMP_HOST_INPUT = "1"}.
$env:PSPRECOMP_HOST_INPUT = "0"
foreach ($k in $Env.Keys) { Set-Item -Path "env:$k" -Value $Env[$k] }
$d = "C:\dev\coded-arms\build\codedarms\profiles\codedarms"
$p = Start-Process -FilePath "$d\CodedArmsNative.exe" -ArgumentList "C:\dev\coded-arms\gameroot\PSP_GAME\SYSDIR\BOOT.BIN C:\dev\coded-arms\gameroot" `
    -WorkingDirectory $d -PassThru -WindowStyle Normal `
    -RedirectStandardOutput (Join-Path $live "$Tag.out.txt") -RedirectStandardError (Join-Path $live "$Tag.err.txt")
# Below-normal priority so the laptop stays responsive.
try { $p.PriorityClass = 'BelowNormal' } catch {}
Write-Output "started pid $($p.Id)"
