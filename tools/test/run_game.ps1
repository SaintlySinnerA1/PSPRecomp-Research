# One scripted, headless test run of any game (DX12, deterministic: the same
# script gives the same frames). See docs/TESTING.md.
#
#   .\tools\test\run_game.ps1 -Game mhfu -Name t1 -Stop 14000 -Script "200:0x4000;..." -ShotEvery 400
#   .\tools\test\run_game.ps1 -Game codedarms -Name boot -Stop 3000 -ShotAt "1000,2000,2990"
#
# Paths come from the machine's local game list (never committed):
#   $env:RECOMP_LOCAL, else C:\dev\recomp\local.games.psd1
# (template: tools/test/local.games.example.psd1).
#
# Output: <runs>\<Name>.err / .out, <runs>\shots_<Name>\*.png, <runs>\montage_<Name>.png.
# Saves: always a throwaway copy (-FromSave <folder under runs> or empty), never
# the player's real save.
param(
    [Parameter(Mandatory = $true)][string]$Game,
    [string]$Name = "t",
    [int]$Stop = 3000,
    [string]$Script = "",
    [int]$ShotEvery = 0,
    [string]$ShotAt = "",
    [string]$FromSave = "",
    [switch]$KeepSave,
    [hashtable]$Env = @{},
    [int]$TimeoutMin = 20,
    [string]$Exe = ""          # override the executable (e.g. a baseline build)
)
$ErrorActionPreference = "Stop"
$localFile = if ($env:RECOMP_LOCAL) { $env:RECOMP_LOCAL } else { "C:\dev\recomp\local.games.psd1" }
if (-not (Test-Path $localFile)) { throw "No local game list at $localFile (copy tools/test/local.games.example.psd1)" }
$games = Import-PowerShellDataFile $localFile
if (-not $games.ContainsKey($Game)) { throw "Game '$Game' is not in $localFile" }
$g = $games[$Game]
# A worktree with its own build (build_all.sh run inside it builds into
# <worktree>\build) runs that build, and its run names get the worktree's
# folder name in front, so runs from two worktrees never share files.
if (-not $Exe) {
    $tree = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
    $treeExe = Join-Path $tree ("build\$Game\profiles\$Game\" + (Split-Path -Leaf $g.Exe))
    if (Test-Path $treeExe) {
        $Exe = $treeExe
        $Name = "$(Split-Path -Leaf $tree)-$Name"
        Write-Host "run_game: this worktree's build ($treeExe); run name $Name"
    }
}
$exePath = if ($Exe) { $Exe } else { $g.Exe }
$runs = $g.Runs
New-Item -ItemType Directory -Force $runs | Out-Null

$saveDir = Join-Path $runs "savedata_$Name"
if (-not $KeepSave) { Remove-Item -Recurse -Force $saveDir -ErrorAction SilentlyContinue }
if ($FromSave) { Copy-Item -Recurse (Join-Path $runs $FromSave) $saveDir }
New-Item -ItemType Directory -Force $saveDir | Out-Null
$shots = Join-Path $runs "shots_$Name"
Remove-Item -Recurse -Force $shots -ErrorAction SilentlyContinue
New-Item -ItemType Directory $shots | Out-Null

# A clean environment for the run: only what the test sets.
Get-ChildItem env: | Where-Object { $_.Name -like "PSPRECOMP_*" } | ForEach-Object { Remove-Item "env:$($_.Name)" }
$env:PSPRECOMP_STOP_VBLANK = "$Stop"
$env:PSPRECOMP_CTRL_SCRIPT = $Script
$env:PSPRECOMP_SAVEDATA_DIR = $saveDir     # never the real save
$env:PSPRECOMP_HOST_INPUT = "0"            # the real keyboard and mouse cannot interfere
$env:PSPRECOMP_WINDOW_HOLD = "0"
$env:PSPRECOMP_MHFU_MODS_DIR = "0"         # the player's chosen mods do not change a test
$env:PSPRECOMP_MHFU_WORLD_QUESTS = "0"      # a request of the day would shift the Elder's list; its own scenes turn it on
$env:PSPRECOMP_MHFU_ERRANDS = "0"           # and a keeper's errand what the keepers say
$env:PSPRECOMP_SHOT_DIR = $shots
$env:PSPRECOMP_SHOT_EVERY = "$ShotEvery"
$env:PSPRECOMP_SHOT_VBLANKS = $ShotAt
# No frame limiter: game time then follows only the game's own work. With the
# limiter on, a host that falls behind (diagnostic logging, the software
# renderer, a second run) has game time pushed forward to match the wall clock,
# loading takes more vblanks, and scripted button/walk timings drift: MHFU's
# quest1 walk froze in the village that way (2026-12-10). Also ~30% faster.
# A scenario can set PSPRECOMP_FRAME_LIMIT=1 to test with the limiter. Audio
# checks need it: without it the game runs ~30x real time and the host mixer
# drops nearly every buffer as too far ahead (overrun_frames in the summary),
# so a PSPRECOMP_AUDIO_WAV capture is silent.
$env:PSPRECOMP_FRAME_LIMIT = "0"
# Test runs are silent: at that speed the game's sound comes out of the
# speakers as stutter (the person heard it from a batch on 2026-12-19, and
# took it for a lagging intro movie). An audio check sets PSPRECOMP_AUDIO=1
# (with PSPRECOMP_FRAME_LIMIT=1) in its -Env.
$env:PSPRECOMP_AUDIO = "0"
foreach ($k in $Env.Keys) { Set-Item -Path "env:$k" -Value $Env[$k] }

$err = Join-Path $runs "$Name.err"
$out = Join-Path $runs "$Name.out"
$t0 = Get-Date
# cmd does the redirection, as play_mhfu.cmd does. Start-Process's own
# -RedirectStandardError wrote each piece of every log line through to the
# disk: one fprintf line cost about 20 ms against 0.3 ms this way (measured
# 2026-12-21), so every logged line stalled the game. The position log
# (PSPRECOMP_MHFU_LOG_POS=20) put a 25 ms hitch on every 20th vblank of
# every timing run.
$cmdLine = "`"`"$exePath`" `"$($g.Boot)`" `"$($g.Root)`" > `"$out`" 2> `"$err`"`""
$shell = Start-Process -FilePath "$env:ComSpec" -ArgumentList '/d', '/s', '/c', $cmdLine -WorkingDirectory (Split-Path $exePath) `
    -PassThru -WindowStyle Hidden
$p = $null
$exeName = [System.IO.Path]::GetFileName($exePath)
for ($i = 0; $i -lt 100 -and -not $p; $i++) {
    $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($shell.Id) AND Name='$exeName'" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($child) { $p = Get-Process -Id $child.ProcessId -ErrorAction SilentlyContinue }
    if (-not $p) { if ($shell.HasExited) { break }; Start-Sleep -Milliseconds 100 }
}
if (-not $p) { $p = $shell }  # the game never started (or ended at once): wait on cmd
try { $p.PriorityClass = 'BelowNormal' } catch {}
$deadline = (Get-Date).AddMinutes($TimeoutMin)
while ((Get-Date) -lt $deadline -and -not $p.HasExited) {
    if ((Select-String -LiteralPath $out -Pattern '^Runtime stopped: ' -CaseSensitive -Quiet) -or
        (Select-String -Path $err -Pattern 'guest error' -Quiet)) { break }
    Start-Sleep -Seconds 2
}
Start-Sleep -Seconds 2
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue
$seconds = [int]((Get-Date) - $t0).TotalSeconds

$ppms = Get-ChildItem $shots -Filter *.ppm | Sort-Object { [int]($_.BaseName -replace '\D', '') }
if ($ppms.Count -gt 0) { node "$PSScriptRoot\montage.js" (Join-Path $runs "montage_$Name.png") ($ppms | ForEach-Object { $_.FullName }) | Out-Null }
foreach ($f in $ppms) { node "$PSScriptRoot\ppm2png.js" $f.FullName | Out-Null; Remove-Item $f.FullName }

$result = & "$PSScriptRoot\stop_result.ps1" -Log (Get-Content -LiteralPath $out -Raw) -Stop $Stop
[pscustomobject]@{
    Game = $Game; Name = $Name; Seconds = $seconds
    Stopped = $result.ReachedTarget
    StopReason = $result.Reason
    GuestError = [bool](Select-String -Path $err -Pattern 'guest error' -Quiet)
    Shots = (Get-ChildItem $shots -Filter *.png).Count
    Err = $err; Out = $out; ShotDir = $shots
}
