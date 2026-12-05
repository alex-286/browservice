#!/bin/bash
# Installs the packages needed to build (and run) Browservice in WSL.
# Targets Ubuntu 24.04 or newer (package names with the t64 suffix). Must run as root:
#   wsl -u root -- bash tools/wsl/install_deps.sh [--accept-mscorefonts-eula]
#
# --accept-mscorefonts-eula: also install ttf-mscorefonts-installer (Verdana is needed at runtime
# for the Browservice UI text), accepting the Microsoft core fonts EULA non-interactively.

set -euo pipefail

FONTS=0
for arg in "$@"; do
    case "$arg" in
        --accept-mscorefonts-eula) FONTS=1 ;;
        *) echo "ERROR: unknown argument '$arg'" >&2; exit 1 ;;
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

apt-get update
apt-get install -y --no-install-recommends "${PACKAGES[@]}"

if [ "$FONTS" = "1" ] && ! [ -f /usr/share/fonts/truetype/msttcorefonts/Verdana.ttf ]; then
    echo "WARNING: Verdana.ttf is missing; the ttf-mscorefonts-installer download probably failed." >&2
    echo "         See BUILD.md for the workaround using the Debian package." >&2
fi

echo "Dependencies installed successfully"
