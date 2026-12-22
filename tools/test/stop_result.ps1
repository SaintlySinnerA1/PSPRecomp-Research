# Match the host's final reason, not progress, screenshots or a count of presents.
param([AllowEmptyString()][string]$Log, [int]$Stop)
$reasons = [regex]::Matches($Log, '(?m)^Runtime stopped: ([^\r\n]*)\r?$')
$reason = if ($reasons.Count -eq 1) { $reasons[0].Groups[1].Value }
          elseif ($reasons.Count -eq 0) { "no runtime stop reported" }
          else { "multiple runtime stops reported" }
[pscustomobject]@{
    ReachedTarget = $Stop -gt 0 -and $reason -ceq "VBlank diagnostic stop at $Stop"
    Reason = $reason
}
