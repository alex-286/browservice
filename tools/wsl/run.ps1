<#
.SYNOPSIS
    Runs the WSL build of Browservice; open http://localhost:8080/ on Windows to use it.
    Extra arguments are passed to browservice. Stop it with Ctrl+C.

.EXAMPLE
    .\tools\wsl\run.ps1
    .\tools\wsl\run.ps1 -Config debug --vice-opt-http-listen-addr=127.0.0.1:8081
#>
param(
    [ValidateSet('release', 'debug')]
    [string]$Config = 'release',
    [string]$Distro,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$BrowserviceArgs
)

$ErrorActionPreference = 'Stop'

$wslBase = @()
if ($Distro) { $wslBase = @('-d', $Distro) }

$scriptsWsl = (& wsl.exe @wslBase --exec wslpath -a $PSScriptRoot | Select-Object -First 1).Trim()
$wslUser = (& wsl.exe @wslBase --exec whoami | Select-Object -First 1).Trim()

$ErrorActionPreference = 'Continue'
& wsl.exe @wslBase -u root --exec bash "$scriptsWsl/run.sh" $wslUser $Config @BrowserviceArgs
exit $LASTEXITCODE
