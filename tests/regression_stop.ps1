# No game files required. In particular, a genuine wait failure cannot pass
# just because the test reached all expected events before it stopped.
$ErrorActionPreference = 'Stop'
$parser = Join-Path $PSScriptRoot '../tools/test/stop_result.ps1'
$target = 'Runtime stopped: VBlank diagnostic stop at 16500'
foreach ($text in @($target, "boot`r`n$target`r`nstats`r`n", "boot`n$target`n")) {
    $result = & $parser -Log $text -Stop 16500
    if (-not $result.ReachedTarget) { throw "Rejected target stop in '$text'" }
}
foreach ($text in @(
    '',
    'Runtime stopped: VBlank diagnostic stop at 16450',
    'Runtime stopped: VBlank diagnostic stop at 165001',
    'Runtime stopped: VBlank diagnostic stop at 16500 extra',
    'Runtime stopped: PSP scheduler deadlock while waiting for semaphore 769',
    'Runtime stopped: PSP scheduler deadlock while delaying thread',
    'Runtime stopped: Dispatch limit reached at 0x08804000',
    'Runtime stopped: Exit after save at 16500',
    "guest output $target",
    "$target`nRuntime stopped: unexpected failure"
)) {
    $result = & $parser -Log $text -Stop 16500
    if ($result.ReachedTarget -or -not $result.Reason) { throw "Incorrect stop result for '$text'" }
}
