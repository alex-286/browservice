<#
.SYNOPSIS
    Builds Browservice for Linux in WSL and copies the result back to out\ (see tools\wsl\README.md).

.EXAMPLE
    .\tools\wsl\build.ps1 -InstallDeps          # first time: install build dependencies in WSL, then build
    .\tools\wsl\build.ps1 -InstallDeps -WithDocker   # also install Docker (CEF build, Docker images)
    .\tools\wsl\build.ps1                       # incremental release build
    .\tools\wsl\build.ps1 -Config debug -Package
    .\tools\wsl\build.ps1 -Cef C:\cef\patched_cef_x86_64.tar.bz2
    .\tools\wsl\build.ps1 -DockerImage browservice:cef158 -SaveImage   # image + out\browservice_cef158.tar.gz
#>
param(
    [ValidateSet('release', 'debug')]
    [string]$Config = 'release',
    # Patched CEF tarball (Windows or WSL path). Default: prebuilt tarball from config.sh.
    [string]$Cef,
    # Parallel make jobs (default: number of CPUs in WSL).
    [int]$Jobs = 0,
    [switch]$Clean,
    [switch]$NoCopyBack,
    [switch]$Package,
    # Build the Docker image tools/docker/Dockerfile with this tag instead of building natively.
    [string]$DockerImage,
    # With -DockerImage: also save the image to out\<tag>.tar.gz for "docker load" elsewhere.
    [switch]$SaveImage,
    # Install the build dependencies in WSL (as root) before building.
    [switch]$InstallDeps,
    # With -InstallDeps: also install the MS core fonts (Verdana, needed at runtime), accepting their EULA.
    [switch]$AcceptMsFontsEula,
    # With -InstallDeps: also install Docker in WSL and add the default WSL user to the docker group.
    [switch]$WithDocker,
    # WSL distribution to use (default: the default distribution).
    [string]$Distro
)

$ErrorActionPreference = 'Stop'

$wslBase = @()
if ($Distro) { $wslBase = @('-d', $Distro) }

function Invoke-Wsl {
    param([string[]]$WslArgs)
    # Windows PowerShell turns stderr output of native commands into terminating errors under
    # ErrorActionPreference=Stop when output is redirected; rely on the exit code instead.
    $ErrorActionPreference = 'Continue'
    & wsl.exe @wslBase @WslArgs
    if ($LASTEXITCODE -ne 0) { throw "WSL command failed with exit code $LASTEXITCODE" }
}

function ConvertTo-WslPath([string]$Path) {
    $out = & wsl.exe @wslBase --exec wslpath -a $Path
    if ($LASTEXITCODE -ne 0) { throw "wslpath failed for '$Path'" }
    return ($out | Select-Object -First 1).Trim()
}

$scriptsWsl = ConvertTo-WslPath $PSScriptRoot

if ($InstallDeps) {
    $depArgs = @('-u', 'root', '--exec', 'bash', "$scriptsWsl/install_deps.sh")
    if ($AcceptMsFontsEula) { $depArgs += '--accept-mscorefonts-eula' }
    if ($WithDocker) {
        $wslUser = (& wsl.exe @wslBase --exec whoami | Select-Object -First 1).Trim()
        $depArgs += @('--docker', $wslUser)
    }
    Invoke-Wsl $depArgs
}

$buildArgs = @('--exec', 'bash', "$scriptsWsl/build.sh", '--config', $Config)
if ($Cef) {
    # A path that exists on Windows (absolute or relative, e.g. out\patched_cef_x86_64.tar.bz2) is
    # converted to its WSL path; anything else is passed on as a WSL path.
    if (Test-Path -LiteralPath $Cef -PathType Leaf) { $Cef = ConvertTo-WslPath (Resolve-Path -LiteralPath $Cef).Path }
    $buildArgs += @('--cef', $Cef)
}
if ($Jobs -gt 0) { $buildArgs += @('--jobs', "$Jobs") }
if ($Clean) { $buildArgs += '--clean' }
if ($NoCopyBack) { $buildArgs += '--no-copy-back' }
if ($Package) { $buildArgs += '--package' }
if ($DockerImage) { $buildArgs += @('--docker-image', $DockerImage) }
if ($SaveImage) { $buildArgs += '--save-image' }

Invoke-Wsl $buildArgs
