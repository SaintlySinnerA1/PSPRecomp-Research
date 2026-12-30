# Regression scenes one after another on a computer that gets too hot for it.
#
#   .\tools\test\cool_run.ps1 -Game mhfu -Only hall,village -Tag new
#   .\tools\test\cool_run.ps1 -Game mhfu -Only box_mouse -Exe C:\build\x.exe -Tag ctl -Env @{ PSPRECOMP_MHFU_BOX_MOUSE = '0' }
#
# Each scene goes through regress.ps1 as always; round it this
#   - waits until the hottest thermal zone is under -StartBelow (at most -WaitSeconds),
#   - puts the test game, and nothing else, in Windows' efficiency mode (slower clock,
#     same frames: a run counts vblanks, not seconds),
#   - stops that game after three readings in a row of -StopAt or more, and tries the
#     scene again, twice at most.
# Every result is added to -Results at once, so a computer that turns itself off loses
# one scene and not the round. No thermal zone to read: it says so and stops.
param(
    [Parameter(Mandatory = $true)][string]$Game,
    [Parameter(Mandatory = $true)][string[]]$Only,
    [string]$Exe = "",
    [string]$Tag = "cool",
    [hashtable]$Env = @{},
    [int]$StartBelow = 70,
    [int]$StopAt = 95,
    [int]$WaitSeconds = 150,
    [string]$Results = ""
)
$ErrorActionPreference = "Stop"
$localFile = if ($env:RECOMP_LOCAL) { $env:RECOMP_LOCAL } else { "C:\dev\recomp\local.games.psd1" }
$local = (Import-PowerShellDataFile $localFile)[$Game]
if (-not $Exe) { $Exe = $local.Exe }
$Exe = (Resolve-Path $Exe).Path
if (-not $Results) { $Results = Join-Path $local.Runs "cool_run.txt" }
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class EfficiencyMode {
    [StructLayout(LayoutKind.Sequential)] struct Throttling { public uint Version, ControlMask, StateMask; }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetProcessInformation(IntPtr process, int kind, ref Throttling state, int size);
    public static bool On(IntPtr process) { var s = new Throttling { Version = 1, ControlMask = 1, StateMask = 1 }; return SetProcessInformation(process, 4, ref s, 12); }
}
'@
function Get-Celsius {
    $zones = (Get-Counter '\Thermal Zone Information(*)\Temperature' -ErrorAction SilentlyContinue).CounterSamples
    if (-not $zones) { throw "no thermal zone to read here: use regress.ps1" }
    [int](($zones | Measure-Object CookedValue -Maximum).Maximum - 273.15)
}
function Get-TestGame { Get-Process ([IO.Path]::GetFileNameWithoutExtension($Exe)) -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe } }
if (Get-TestGame) { throw "$Exe is already running, and is not this script's to stop" }

# (powershell -File hands a list over as one word)
$scenes = $Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ }
foreach ($scene in $scenes) {
    foreach ($try in 1..3) {
        $until = (Get-Date).AddSeconds($WaitSeconds)
        while ((Get-Celsius) -ge $StartBelow -and (Get-Date) -lt $until) { Start-Sleep 4 }
        $job = Start-Job -ArgumentList "$PSScriptRoot\regress.ps1", $Game, $scene, $Exe, $Tag, $Env {
            param($script, $game, $scene, $exe, $tag, $settings) & $script -Game $game -Only $scene -Exe $exe -Tag $tag -Env $settings
        }
        $peak = 0; $hot = 0; $eased = $null; $read = [DateTime]::MinValue
        while ($job.State -eq 'Running') {
            $test = Get-TestGame | Select-Object -First 1
            if ($test -and $test.Id -ne $eased) { [void][EfficiencyMode]::On($test.Handle); $eased = $test.Id }
            if (((Get-Date) - $read).TotalSeconds -ge 5) {
                $read = Get-Date; $now = Get-Celsius; $peak = [Math]::Max($peak, $now)
                $hot = if ($now -ge $StopAt) { $hot + 1 } else { 0 }
                if ($hot -ge 3 -and $test) { Stop-Process -Id $test.Id -Force -ErrorAction SilentlyContinue; break }
            }
            Start-Sleep -Milliseconds 250
        }
        $said = ($job | Wait-Job | Receive-Job -ErrorAction SilentlyContinue | Out-String) -split "`r?`n" | Where-Object { $_ -match "^\s*$([regex]::Escape($scene))\s+(PASS|FAIL)" } | Select-Object -First 1
        Remove-Job $job -Force
        $line = if ($hot -ge 3) { "$scene $Tag stopped at $now C (try $try)" } elseif ($said) { "$($said.Trim())  [$Tag, peak $peak C]" } else { "$scene $Tag no result: is there such a scene?" }
        Write-Output $line; Add-Content -Encoding utf8 -Path $Results -Value "$(Get-Date -Format 'yyyy-MM-dd HH:mm') $line"
        if ($hot -lt 3) { break }
    }
}
