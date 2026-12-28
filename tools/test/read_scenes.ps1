# Reads a scenario list (profiles/<game>/test/regress.psd1) and returns its table.
#
# Import-PowerShellDataFile refuses a file of more than about 5000 values
# ("Cannot generate a Windows PowerShell object for a ScriptBlock evaluating
# dynamic expressions"), and the MHFU list passed that on 2026-12-26. This
# keeps the same promise, that a data file holds data and no commands
# (CheckRestrictedLanguage throws on any), without the limit.
param([Parameter(Mandatory = $true)][string]$Path)
$ErrorActionPreference = 'Stop'
$list = [scriptblock]::Create((Get-Content -LiteralPath $Path -Raw -Encoding UTF8))
$list.CheckRestrictedLanguage([string[]]@(), [string[]]@(), $false)
& $list
