#!/bin/bash
# Installs the packages needed to build (and run) Browservice in WSL.
# Targets Ubuntu 24.04 or newer (package names with the t64 suffix). Must run as root:
#   wsl -u root -- bash tools/wsl/install_deps.sh [--accept-mscorefonts-eula] [--docker USER]
#       [--appimage USER]
#
# --accept-mscorefonts-eula: also install ttf-mscorefonts-installer (Verdana is needed at runtime
# for the Browservice UI text), accepting the Microsoft core fonts EULA non-interactively.
# --docker USER: also install Docker (needed for building the patched CEF and Docker images) and
# add USER to the docker group. Requires systemd in WSL ([boot] systemd=true in /etc/wsl.conf).
# --appimage USER: also install QEMU and the other tools needed by tools/build_appimage.sh and
# tools/qemu_smoke_test.sh, and add USER to the kvm group, so that x86_64 builds and smoke tests
# can use KVM.

set -euo pipefail

FONTS=0
DOCKER_USER=""
APPIMAGE_USER=""
while [ $# -gt 0 ]; do
    case "$1" in
        --accept-mscorefonts-eula) FONTS=1; shift ;;
        --docker) DOCKER_USER="${2:-}"; shift 2 || { echo "ERROR: --docker needs a user name" >&2; exit 1; } ;;
        --appimage) APPIMAGE_USER="${2:-}"; shift 2 || { echo "ERROR: --appimage needs a user name" >&2; exit 1; } ;;
        *) echo "ERROR: unknown argument '$1'" >&2; exit 1 ;;
    esac
done

if [ "$(id -u)" != "0" ]; then
    echo "ERROR: must run as root (use 'wsl -u root -- bash $0')" >&2
    exit 1
fi

export DEBIAN_FRONTEND=noninteractive

PACKAGES=(
    # Tooling used by the build scripts
    rsync wget ca-certificates bzip2 python3
    # Build dependencies
    cmake make g++ pkg-config libxcb1-dev libx11-dev libpoco-dev libssl-dev libjpeg-dev zlib1g-dev
    libpango1.0-dev
    # Runtime dependencies (Xvfb + CEF shared library dependencies)
    xvfb xauth libatk-bridge2.0-0t64 libasound2t64 libgbm1 libxi6 libcups2t64 libnss3 libxcursor1
    libxrandr2 libxcomposite1 libxss1 libxkbcommon0 libgtk-3-0t64
)

if [ "$FONTS" = "1" ]; then
    echo "ttf-mscorefonts-installer msttcorefonts/accepted-mscorefonts-eula select true" | debconf-set-selections
    PACKAGES+=(ttf-mscorefonts-installer)
fi

if [ -n "$DOCKER_USER" ]; then
    id "$DOCKER_USER" >/dev/null || { echo "ERROR: unknown user '$DOCKER_USER'" >&2; exit 1; }
    PACKAGES+=(docker.io docker-buildx docker-compose-v2)
fi

if [ -n "$APPIMAGE_USER" ]; then
    id "$APPIMAGE_USER" >/dev/null || { echo "ERROR: unknown user '$APPIMAGE_USER'" >&2; exit 1; }
    # QEMU and cloud-init images for build_appimage.sh, plus what qemu_smoke_test.sh needs
    PACKAGES+=(git qemu-system-x86 qemu-system-arm qemu-utils cloud-image-utils qemu-efi-aarch64
        p7zip-full xz-utils openssl)
fi

apt-get update
apt-get install -y --no-install-recommends "${PACKAGES[@]}"

if [ -n "$DOCKER_USER" ]; then
    usermod -aG docker "$DOCKER_USER"
    systemctl enable --now docker
    echo "Docker installed; '$DOCKER_USER' is in the docker group (takes effect in new WSL sessions)"
fi

if [ -n "$APPIMAGE_USER" ]; then
    usermod -aG kvm "$APPIMAGE_USER"
    echo "QEMU installed; '$APPIMAGE_USER' is in the kvm group (takes effect in new WSL sessions)"
fi

if [ "$FONTS" = "1" ] && ! [ -f /usr/share/fonts/truetype/msttcorefonts/Verdana.ttf ]; then
    echo "WARNING: Verdana.ttf is missing; the ttf-mscorefonts-installer download probably failed." >&2
    echo "         See BUILD.md for the workaround using the Debian package." >&2
fi

echo "Dependencies installed successfully"
