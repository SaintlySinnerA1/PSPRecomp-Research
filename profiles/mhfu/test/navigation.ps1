# Reproduce navigation probes in a private RECOMP_LOCAL test configuration.
# Run in a child PowerShell, as run_game.ps1 sets the process environment.
param(
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$Tag,
    [string]$Baseline,
    [string[]]$Cases = @(),
    [string]$Exe,
    [switch]$Json
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$localFile = if ($env:RECOMP_LOCAL) { $env:RECOMP_LOCAL } else { "C:\dev\recomp\local.games.psd1" }
$game = (Import-PowerShellDataFile -LiteralPath $localFile).mhfu
if (!$Exe) { $Exe = $game.Exe }
if (!(Test-Path -LiteralPath $Exe -PathType Leaf)) { throw "Missing MHFU executable" }
if ($Baseline -and ($Baseline -notmatch '^[a-zA-Z0-9_-]+$' -or $Baseline -eq $Tag)) { throw "Invalid baseline" }
$names = @($Cases | ForEach-Object { $_.Split(',') })
$raw = & node "$PSScriptRoot/navigation_cases.js" $game.Runs @names
if ($LASTEXITCODE) { throw "Could not prepare scenarios" }
$plans = @(ConvertFrom-Json -InputObject $raw)
$report = @($game.Runs, '--tag', $Tag)
if ($Baseline) { $report += @('--baseline', $Baseline) }
if ($Json) { $report += '--json' }
foreach ($p in $plans) {
    $name = "$Tag-$($p.name)"
    foreach ($file in "$name.err","$name.out","$name.inputs.json","savedata_$name","shots_$name") {
        if (Test-Path -LiteralPath (Join-Path $game.Runs $file)) { throw "Choose a fresh tag for $name" }
    }
    if ($Baseline) {
        $before = Join-Path $game.Runs "$Baseline-$($p.name).inputs.json"
        $inputs = Get-Content -LiteralPath $before -Raw | ConvertFrom-Json
        if ($inputs.signature -ne $p.signature -or $inputs.saveHash -ne $p.saveHash) { throw "Inputs changed for $name" }
    }
    $report += @('--case', $p.name)
}
foreach ($p in $plans) {
    $name = "$Tag-$($p.name)"
    $envs = @{ PSPRECOMP_WALK = $p.script }
    foreach ($item in $p.env.PSObject.Properties) { $envs[$item.Name] = $item.Value }
    $record = Join-Path $game.Runs "$name.inputs.json"
    $inputs = @{ signature = $p.signature; saveHash = $p.saveHash } | ConvertTo-Json
    $stream = [IO.File]::Open($record, [IO.FileMode]::CreateNew)
    try {
        $bytes = [Text.Encoding]::UTF8.GetBytes($inputs)
        $stream.Write($bytes, 0, $bytes.Length)
    } finally { $stream.Dispose() }
    $result = & "$root/tools/test/run_game.ps1" -Game mhfu -Name $name -Stop $p.stop -Script $p.buttons -FromSave $p.save -Exe $Exe -Env $envs
    if (!$result.Stopped -or $result.GuestError) { throw "Incomplete run $name. Inspect $($result.Err)" }
}
& node "$PSScriptRoot/../tools/navigation_report.js" @report
exit $LASTEXITCODE
