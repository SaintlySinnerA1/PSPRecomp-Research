# Per-game regression tests: runs every scenario in profiles/<game>/test/regress.psd1
# and checks its expectations. See docs/TESTING.md.
#
#   .\tools\test\regress.ps1 -Game mhfu                  # all scenarios
#   .\tools\test\regress.ps1 -Game codedarms -Only boot  # one
#   .\tools\test\regress.ps1 -Game mhfu -Exe C:\old\MHFUNative.exe -Tag base   # a baseline build
#   .\tools\test\regress.ps1 -Game mhfu -Only village -Env @{ PSPRECOMP_MHFU_CAMERA_AIM = '0' } -Tag ctl
#                                                        # a control run: one feature off
#
# Settings in the calling shell do not reach the game (run_game.ps1 clears
# every PSPRECOMP_ variable it inherits): pass them with -Env, which goes over
# the scenario's own Env.
#
# A scenario passes when the run stopped at its vblank (no hang, no guest
# error), every Expect pattern appears in stderr+stdout, and no Forbid pattern
# does. Screenshots are compared with a local golden set if one exists
# (<runs>\golden\<scenario>\shot_<v>.png, made with -MakeGolden); goldens are
# pictures of the game, so they stay on the machine and are never committed.
param(
    [Parameter(Mandatory = $true)][string]$Game,
    [string]$Only = "",
    [string]$Exe = "",
    [string]$Tag = "",
    [hashtable]$Env = @{},
    [switch]$MakeGolden
)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path "$PSScriptRoot\..\.."
$defs = & "$PSScriptRoot\read_scenes.ps1" (Join-Path $repo "profiles\$Game\test\regress.psd1")
$routes = Join-Path $repo "profiles\$Game\test"
$results = @()
# The player's real save (optional RealSave in the local game list): fingerprinted
# before and after, so a test that touched it fails loudly.
$localFile = if ($env:RECOMP_LOCAL) { $env:RECOMP_LOCAL } else { "C:\dev\recomp\local.games.psd1" }
$realSave = (Import-PowerShellDataFile $localFile)[$Game].RealSave
$runsDir = (Import-PowerShellDataFile $localFile)[$Game].Runs
$fingerprint = { param($dir) if ($dir -and (Test-Path $dir)) { (Get-ChildItem $dir -Recurse -File | Sort-Object FullName | ForEach-Object { "$($_.FullName)=$((Get-FileHash $_.FullName -Algorithm SHA1).Hash)" }) -join "`n" } else { "" } }
$saveBefore = & $fingerprint $realSave
# compare_shots.js on two folders: nothing when they agree, or what it said.
# (An error it prints must fail the scenario, not end the script, which is what
# 2>&1 does under "Stop" in Windows PowerShell.)
function Compare-Shots([string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    $said = & node "$PSScriptRoot/compare_shots.js" @Arguments 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE) { "exit ${LASTEXITCODE}: $($said -join ' ')" }
}
foreach ($s in $defs.Scenarios) {
    if ($Only -and $s.Name -ne $Only) { continue }
    # Script and Walk may name files in profiles/<game>/test (@file), joined with ';'.
    $expand = {
        param($text)
        if (-not $text) { return "" }
        ($text -split '\|' | ForEach-Object {
            if ($_.StartsWith('@')) { (Get-Content (Join-Path $routes $_.Substring(1)) -Raw).Trim() } else { $_ }
        }) -join ';'
    }
    $envs = @{}
    # {repo} in a value is the repository folder (e.g. a test Lua folder),
    # {runs} the game's runs folder (test output).
    if ($s.Env) { foreach ($k in $s.Env.Keys) { $envs[$k] = ($s.Env[$k] -replace "{repo}", $repo.Path -replace "{runs}", $runsDir) } }
    # Files: written fresh before the run (path -> text; {runs} as above), for
    # a scenario that changes a file, such as a layout the editor saves.
    if ($s.Files) { foreach ($f in $s.Files.Keys) {
        $file = $f -replace "{runs}", $runsDir
        New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
        Set-Content -Encoding ascii -Path $file -Value $s.Files[$f]
    } }
    if ($s.Walk) { $envs['PSPRECOMP_WALK'] = & $expand $s.Walk }
    foreach ($k in $Env.Keys) { $envs[$k] = $Env[$k] }
    $name = if ($Tag) { "$($s.Name)_$Tag" } else { $s.Name }
    $r = & "$PSScriptRoot\run_game.ps1" -Game $Game -Name $name -Stop $s.Stop -Script (& $expand $s.Script) `
        -ShotAt ($s.ShotAt -join ',') -FromSave ($s.FromSave) -Env $envs -Exe $Exe -TimeoutMin $(if ($s.TimeoutMin) { $s.TimeoutMin } else { 25 })
    $log = (Get-Content $r.Err -Raw) + (Get-Content $r.Out -Raw)
    $fail = @()
    if (-not $r.Stopped) { $fail += "expected vblank $($s.Stop), got $($r.StopReason)" }
    if ($r.GuestError) { $fail += "guest error" }
    foreach ($e in $s.Expect) { if ($log -notmatch $e) { $fail += "missing: $e" } }
    foreach ($f in $s.Forbid) { if ($log -match $f) { $fail += "forbidden: $f" } }
    # Golden screenshots (local only).
    $golden = Join-Path (Split-Path $r.Err) "golden\$($s.Name)"
    if ($MakeGolden -and $fail.Count -eq 0) {
        # Validate every capture and the requested vblanks before replacing a good set.
        $expected = @()
        if ($s.ShotAt) { $expected = @('--expected', ($s.ShotAt -join ',')) }
        $check = Compare-Shots (@($r.ShotDir, $r.ShotDir) + $expected)
        if ($check) { $fail += "invalid golden captures: $check" }
        else {
            Remove-Item -Recurse -Force $golden -ErrorAction SilentlyContinue
            Copy-Item -Recurse $r.ShotDir $golden
        }
    } elseif (-not $MakeGolden -and (Test-Path $golden)) {
        $check = Compare-Shots $golden, $r.ShotDir
        if ($check) { $fail += "golden check: $check" }
    }
    $results += [pscustomobject]@{
        Scenario = $s.Name; Result = if ($fail.Count -eq 0) { "PASS" } else { "FAIL" }
        Seconds = $r.Seconds; Shots = $r.Shots; Notes = ($fail -join '; ')
    }
}
if ($realSave) {
    $same = (& $fingerprint $realSave) -eq $saveBefore
    $results += [pscustomobject]@{ Scenario = "(real save untouched)"; Result = if ($same) { "PASS" } else { "FAIL" }; Seconds = 0; Shots = 0; Notes = $realSave }
}
$results | Format-Table -AutoSize | Out-String -Width 200
