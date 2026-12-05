#!/bin/bash
# Builds the patched CEF for Browservice in Docker inside WSL, with the CEF build image
# tools/linux_cef_build_docker_image and tools/build_patched_cef.py (see BUILD.md).
#
# Usually invoked via tools/wsl/build_cef.ps1 from Windows, but can also be run from a WSL shell:
#   bash /mnt/c/Projekte/browservice/tools/wsl/build_cef.sh [options]
#
# Options:
#   --arch x86_64|aarch64|armhf  Target architecture (default: x86_64)
#   --check-only                 Check out CEF and Chromium, apply the Browservice patches and
#                                compile only the patched source files, then stop
#   --resume                     Continue in the existing build directory (after --check-only, an
#                                interrupted build or a patch change) instead of starting over
#   --clean                      Delete the build directory and output of the architecture first
#
# The build directory is $BROWSERVICE_WSL_DIR/cef-<arch>/build (100-200 GB); the log of all runs
# is $BROWSERVICE_WSL_DIR/cef-<arch>/build.log. A finished build is copied to
# <working copy>/out/patched_cef_<arch>.tar.bz2, to be used with build.ps1 -Cef.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
source "$SCRIPT_DIR/config.sh"

ARCH=x86_64
CHECK_ONLY=0
RESUME=0
CLEAN=0

log() { echo -e "\033[1;34m=== $*\033[0m" >&2; }
fail() { echo -e "\033[1;31mERROR: $*\033[0m" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --arch) ARCH="${2:-}"; shift 2 ;;
        --check-only) CHECK_ONLY=1; shift ;;
        --resume) RESUME=1; shift ;;
        --clean) CLEAN=1; shift ;;
        -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "unknown argument '$1' (see --help)" ;;
    esac
done

case "$ARCH" in x86_64|aarch64|armhf) ;; *) fail "--arch must be x86_64, aarch64 or armhf" ;; esac
[ "$CLEAN" = 0 ] || [ "$RESUME" = 0 ] || fail "--clean and --resume cannot be combined"
case "$BROWSERVICE_WSL_DIR" in
    /mnt/*) fail "BROWSERVICE_WSL_DIR ($BROWSERVICE_WSL_DIR) must be on the WSL filesystem, not under /mnt" ;;
esac
command -v docker >/dev/null || fail "Docker is not installed in WSL (build.ps1 -InstallDeps -WithDocker)"
docker info >/dev/null 2>&1 || fail "cannot reach the Docker daemon (is your user in the docker group? open a new WSL session)"

# --- 1. CEF build image --------------------------------------------------------------------------

CHROMIUM_VERSION="$(sed -n 's/^chromium_version=\([0-9.]*\)\r\{0,1\}$/\1/p' "$SRC_DIR/tools/linux_cef_build_docker_image/install/install.sh")"
[ -n "$CHROMIUM_VERSION" ] || fail "could not read chromium_version from tools/linux_cef_build_docker_image/install/install.sh"
IMAGE="browservice-cefbuild:$CHROMIUM_VERSION"

# Build from a copy with LF line endings (a Windows checkout may have CRLF).
IMAGE_CONTEXT="$BROWSERVICE_WSL_DIR/cefbuild-image"
mkdir -p "$IMAGE_CONTEXT"
rsync -rt --delete "$SRC_DIR/tools/linux_cef_build_docker_image/" "$IMAGE_CONTEXT/"
find "$IMAGE_CONTEXT" -type f -exec sed -i 's/\r$//' {} +
log "Building the CEF build image $IMAGE (Debian with the Chromium $CHROMIUM_VERSION build dependencies)"
docker build -t "$IMAGE" "$IMAGE_CONTEXT"

# --- 2. Work directory ---------------------------------------------------------------------------

# Mounted as the home directory of the container user appuser, which needs to write to it.
WORK="$BROWSERVICE_WSL_DIR/cef-$ARCH"
TARBALL="patched_cef_$ARCH.tar.bz2"
mkdir -p "$WORK"
chmod 777 "$WORK"

if [ "$CLEAN" = 1 ]; then
    log "Deleting $WORK/build and $WORK/$TARBALL"
    docker run --rm --user root -v "$WORK:/work" "$IMAGE" rm -rf /work/build "/work/$TARBALL"
fi
if [ "$RESUME" = 0 ] && [ -e "$WORK/build" ]; then
    fail "$WORK/build already exists: continue it with --resume, or start over with --clean"
fi
if [ "$CHECK_ONLY" = 0 ] && [ -e "$WORK/$TARBALL" ]; then
    fail "$WORK/$TARBALL already exists from an earlier build: move it away or use --clean"
fi

# The pin and the patches come from this working copy.
sed 's/\r$//' "$SRC_DIR/tools/build_patched_cef.py" > "$WORK/build_patched_cef.py"
chmod 644 "$WORK/build_patched_cef.py"

AVAIL_GB="$(df --output=avail -BG "$WORK" | tail -n 1 | tr -dc '0-9')"
if [ "$RESUME" = 0 ] && [ "$AVAIL_GB" -lt 200 ]; then
    echo "WARNING: only ${AVAIL_GB} GB free for $WORK; a CEF build needs 100-200 GB" >&2
fi

# --- 3. Build ------------------------------------------------------------------------------------

FLAGS=()
[ "$RESUME" = 1 ] && FLAGS+=(--resume)
[ "$CHECK_ONLY" = 1 ] && FLAGS+=(--check-only)
PIN="$(sed -n 's/^DEFAULT_\(BRANCH\|COMMIT\) = "\([0-9a-f]*\)"$/\2/p' "$WORK/build_patched_cef.py" | paste -sd- -)"
log "Building patched CEF $PIN for $ARCH ${FLAGS[*]:-} (log: $WORK/build.log)"
{
    echo
    echo "===== $(date -Is) build_patched_cef.py ${FLAGS[*]:-} $ARCH, CEF $PIN"
} >> "$WORK/build.log"
# Host networking: on Docker's bridge network, whose MTU (1500) is larger than that of the WSL
# network interface (1420), many of the git fetches of the Chromium checkout stall.
docker run --rm --network host --name "browservice-cefbuild-$ARCH" -v "$WORK:/home/appuser" "$IMAGE" \
    python3 -u /home/appuser/build_patched_cef.py "${FLAGS[@]}" \
    /home/appuser/build "/home/appuser/$TARBALL" "$ARCH" 2>&1 | tee -a "$WORK/build.log"

if [ "$CHECK_ONLY" = 1 ]; then
    log "Check successful. Continue with the full build: build_cef.ps1 -Resume (build_cef.sh --resume)"
    exit 0
fi

mkdir -p "$SRC_DIR/out"
log "Copying $TARBALL to $SRC_DIR/out/"
cp "$WORK/$TARBALL" "$SRC_DIR/out/$TARBALL.part"
mv "$SRC_DIR/out/$TARBALL.part" "$SRC_DIR/out/$TARBALL"
log "Patched CEF built: $SRC_DIR/out/$TARBALL (build Browservice with build.ps1 -Cef out\\$TARBALL)"
