<#
.SYNOPSIS
    Builds the patched CEF for Browservice in Docker inside WSL (see tools\wsl\README.md).

.EXAMPLE
    .\tools\wsl\build_cef.ps1 -CheckOnly    # check out CEF/Chromium, compile only the patched files
    .\tools\wsl\build_cef.ps1 -Resume       # then the full build in the same build directory
    .\tools\wsl\build_cef.ps1 -Clean        # full build from scratch
    .\tools\wsl\build_cef.ps1 -Arch aarch64 -CheckOnly
#>
param(
    [ValidateSet('x86_64', 'aarch64', 'armhf')]
    [string]$Arch = 'x86_64',
    # Check out CEF and Chromium, apply the Browservice patches and compile only the patched files.
    [switch]$CheckOnly,
    # Continue in the existing build directory instead of starting over.
    [switch]$Resume,
    # Delete the build directory and output of the architecture first.
    [switch]$Clean,
    # WSL distribution to use (default: the default distribution).
    [string]$Distro
)

$ErrorActionPreference = 'Stop'

$wslBase = @()
if ($Distro) { $wslBase = @('-d', $Distro) }

# Select-Object -First in the pipeline would stop wsl.exe early and fail with exit code 255.
$scriptsWslOut = & wsl.exe @wslBase --exec wslpath -a $PSScriptRoot
if ($LASTEXITCODE -ne 0 -or -not $scriptsWslOut) { throw "wslpath failed for '$PSScriptRoot'" }
$scriptsWsl = ($scriptsWslOut | Select-Object -First 1).Trim()

$buildArgs = @('--exec', 'bash', "$scriptsWsl/build_cef.sh", '--arch', $Arch)
if ($CheckOnly) { $buildArgs += '--check-only' }
if ($Resume) { $buildArgs += '--resume' }
if ($Clean) { $buildArgs += '--clean' }

# Windows PowerShell turns stderr output of native commands into errors under
# ErrorActionPreference=Stop; rely on the exit code instead.
$ErrorActionPreference = 'Continue'
& wsl.exe @wslBase @buildArgs
if ($LASTEXITCODE -ne 0) { throw "CEF build failed with exit code $LASTEXITCODE" }
