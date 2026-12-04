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
foreach ($k in $Env.Keys) { Set-Item -Path "env:$k" -Value $Env[$k] }
$d = "C:\dev\coded-arms\build\codedarms\profiles\codedarms"
$p = Start-Process -FilePath "$d\CodedArmsNative.exe" -ArgumentList "C:\dev\coded-arms\gameroot\PSP_GAME\SYSDIR\BOOT.BIN C:\dev\coded-arms\gameroot" `
    -WorkingDirectory $d -PassThru -WindowStyle Normal `
    -RedirectStandardOutput (Join-Path $live "$Tag.out.txt") -RedirectStandardError (Join-Path $live "$Tag.err.txt")
# Below-normal priority so the laptop stays responsive.
try { $p.PriorityClass = 'BelowNormal' } catch {}
Write-Output "started pid $($p.Id)"
