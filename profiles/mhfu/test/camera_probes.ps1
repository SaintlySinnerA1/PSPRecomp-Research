# Run from a child PowerShell. The standard harness sets process variables.
param(
    [Parameter(Mandatory)][ValidateSet("corner","wide","moon","smoke","flowers")][string]$Case,
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$Tag,
    [string]$Work,
    [string]$Exe,
    [switch]$Trace,
    [switch]$Control
)
$ErrorActionPreference = "Stop"
$test = @{ corner="camera_corner"; wide="wide_view"; moon="field_monoblos"; smoke="item"; flowers="kitchen_orbit" }[$Case]
$scenes = (& "$PSScriptRoot/../../../tools/test/read_scenes.ps1" "$PSScriptRoot/regress.psd1").Scenarios
$scene = $scenes | Where-Object Name -eq $test
if (!$scene -or !$scene.FromSave) { throw "Missing scenario $test" }
$localFile = if ($env:RECOMP_LOCAL) { $env:RECOMP_LOCAL } else { "C:\dev\recomp\local.games.psd1" }
$game = (Import-PowerShellDataFile -LiteralPath $localFile).mhfu
if (!$Exe) { $Exe = $game.Exe }
$runs = $game.Runs
if (!(Test-Path -LiteralPath $Exe -PathType Leaf)) { throw "Missing MHFU executable" }
$required = @{ smoke="0x09C6CF9C"; flowers="0x09AF9374" }[$Case]
$projection = $Case -eq "moon" -or $required
if ($required -and $game.RealSave) { throw "Use private test saves for effect probes" }
if ($projection -and !$Work) { throw "Pass -Work with the prepared overlay workspace" }
$name = if ($required) { "$Tag-$($Case.ToLowerInvariant())" } else { "$Tag-$test" }
foreach ($file in "$name.err","$name.out","savedata_$name","shots_$name","$name.ini","$name.look") {
    if (Test-Path -LiteralPath (Join-Path $runs $file)) { throw "Choose a fresh tag for $name" }
}
function Read-CameraInput([string]$value) {
    if ($value.StartsWith("@")) {
        return (Get-Content -LiteralPath (Join-Path $PSScriptRoot $value.Substring(1)) -Raw).Trim()
    }
    return $value
}
$scripted = Read-CameraInput $scene.Script
$options = $scene.Env.Clone()
$options.PSPRECOMP_WALK = Read-CameraInput $scene.Walk
$options.PSPRECOMP_WINDOW = "0"
$options.PSPRECOMP_AUDIO = "0"
$options.PSPRECOMP_HOST_INPUT = "0"
if ($Case -in "corner","wide") {
    $key = if ($Case -eq "wide") { "PSPRECOMP_MHFU_KEYS" } else { "PSPRECOMP_LOOK_FILE" }
    $content = $scene.Files[$options[$key]]
    if (!$content) { throw "Missing scenario input for $key" }
    $options[$key] = Join-Path $runs ($name + [IO.Path]::GetExtension($options[$key]))
    Set-Content -LiteralPath $options[$key] -Value $content -Encoding ascii
}
if ($Case -eq "wide") {
    # The PC key script needs a window. Send Triangle and R to the guest.
    $options.Remove("PSPRECOMP_MHFU_KEY_SCRIPT")
    $scripted += ";13600:0x1000:8;13800:0x200:200"
}
if ($Case -eq "smoke") {
    $options.PSPRECOMP_MHFU_POUCH = "70:5"
}
if ($Case -eq "flowers") {
    # The chef celebrates if the player declines the dismissal prompt.
    $scene.FromSave = "save_comrade"
    $scene.Stop = 12200
    $options.Remove("PSPRECOMP_LOOK_FILE")
    $options.PSPRECOMP_WALK += ";u7000;4760,5520;4700,5450;u8200;b32768"
    $scripted += ";8900:0x10;9100:0x4000;9310:0x40;9500:0x4000;9900:0x4000;11300:0x4000"
}
if ($Control) {
    if ($Case -eq "corner") { $options.PSPRECOMP_MHFU_CAMERA_EASE_OUT = "0" }
    else { $options.PSPRECOMP_MHFU_CAMERA_FOV = "0" }
}
if ($projection) { $options.PSPRECOMP_MHFU_CAMERA_LOG = "30" }
if ($required) {
    # Lobby effects never need a hunt override. Collect the caller even at stock FOV.
    $options.PSPRECOMP_COUNT_PC = "0x088144B4"
    $options.PSPRECOMP_COUNT_PC_ARGS = "100000"
}
if ($Trace) {
    $options.PSPRECOMP_TRACE_PC = "0x088144B4"
    $options.PSPRECOMP_COUNT_PC = "0x088144B4"
    $options.PSPRECOMP_COUNT_PC_ARGS = "100000"
}
$harness = Join-Path $PSScriptRoot "../../../tools/test/run_game.ps1"
$result = & $harness -Game mhfu -Name $name -Stop $scene.Stop -Script $scripted -FromSave $scene.FromSave -Env $options -Exe $Exe
if (!$result.Stopped -or $result.GuestError) { throw "Incomplete run $name" }
if ($projection) {
    $extra = @()
    if ($required) { $extra = @("--require-site", $required) }
    & node "$PSScriptRoot/../tools/projection_coverage.js" $Work $runs $name @extra
} else {
    & node "$PSScriptRoot/../tools/camera_report.js" $runs "--$($Case.ToLowerInvariant())" $name
}
exit $LASTEXITCODE
