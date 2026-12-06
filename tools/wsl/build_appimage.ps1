<#
.SYNOPSIS
    Builds a Browservice AppImage with tools/build_appimage.sh in WSL (see tools\wsl\README.md).

.DESCRIPTION
    The AppImage is built from a committed branch, commit or tag (not from uncommitted changes) in
    an Ubuntu 22.04 QEMU machine. x86_64 builds use KVM if the WSL user can access /dev/kvm; ARM
    builds are emulated and take many hours. The result is written to out\.

.EXAMPLE
    .\tools\wsl\build_appimage.ps1 -InstallDeps -Cef out\patched_cef_x86_64.tar.bz2   # first time
    .\tools\wsl\build_appimage.ps1 -Cef out\patched_cef_x86_64.tar.bz2 -Ref v0.9.13.0
    .\tools\wsl\build_appimage.ps1 -Arch aarch64 -Cef out\patched_cef_aarch64.tar.bz2
#>
param(
    [ValidateSet('x86_64', 'aarch64', 'armhf')]
    [string]$Arch = 'x86_64',
    # Patched CEF tarball for the architecture (Windows or WSL path).
    [Parameter(Mandatory = $true)]
    [string]$Cef,
    # Git branch, commit or tag to build (default: the current commit).
    [string]$Ref = 'HEAD',
    # CPUs and memory (MiB) of the QEMU machine. The build runs one compiler per CPU, and the CEF
    # tests need about 1 GiB per compiler, so the memory defaults to 1 GiB per CPU (at least 4 GiB).
    # Too little memory makes the build hang, as the VM has no swap.
    [int]$Cpus = 16,
    [int]$MemoryMiB = 0,
    # Install QEMU and cloud-image-utils in WSL (as root) and add the default WSL user to the kvm
    # group first.
    [switch]$InstallDeps,
    # WSL distribution to use (default: the default distribution).
    [string]$Distro
)

$ErrorActionPreference = 'Stop'

$wslBase = @()
if ($Distro) { $wslBase = @('-d', $Distro) }

function ConvertTo-WslPath([string]$path) {
    if (Test-Path -LiteralPath $path) { $path = (Resolve-Path -LiteralPath $path).Path }
    # Select-Object -First in the pipeline would stop wsl.exe early and fail with exit code 255.
    $out = & wsl.exe @wslBase --exec wslpath -a $path
    if ($LASTEXITCODE -ne 0 -or -not $out) { throw "wslpath failed for '$path'" }
    return ($out | Select-Object -First 1).Trim()
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$repoWsl = ConvertTo-WslPath $repoRoot
$cefWsl = if ($Cef.StartsWith('/')) { $Cef } else { ConvertTo-WslPath $Cef }

if ($InstallDeps) {
    $user = (& wsl.exe @wslBase --exec whoami) -join '' | ForEach-Object { $_.Trim() }
    & wsl.exe @wslBase -u root --exec bash "$repoWsl/tools/wsl/install_deps.sh" --appimage $user
    if ($LASTEXITCODE -ne 0) { throw "install_deps.sh failed with exit code $LASTEXITCODE" }
}

# Name the output like the release assets: browservice-<ref>-<arch>.AppImage.
$refName = if ($Ref -eq 'HEAD') {
    (& git -C $repoRoot rev-parse --short HEAD).Trim()
} else {
    $Ref -replace '[/\\]', '-'
}
$outDir = Join-Path $repoRoot 'out'
New-Item -ItemType Directory -Force $outDir | Out-Null
$outWsl = "$(ConvertTo-WslPath $outDir)/browservice-$refName-$Arch.AppImage"

if ($MemoryMiB -le 0) { $MemoryMiB = [Math]::Max(4096, $Cpus * 1024) }
$envAssign = "BUILD_APPIMAGE_CPUS=$Cpus BUILD_APPIMAGE_MEM=$MemoryMiB"

# Windows PowerShell turns stderr output of native commands into errors under
# ErrorActionPreference=Stop; rely on the exit code instead.
$ErrorActionPreference = 'Continue'
& wsl.exe @wslBase --exec env $envAssign.Split(' ') bash "$repoWsl/tools/build_appimage.sh" $Arch $Ref $cefWsl $outWsl
if ($LASTEXITCODE -ne 0) { throw "AppImage build failed with exit code $LASTEXITCODE" }
Write-Host "AppImage written to $outWsl"
