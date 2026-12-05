#!/bin/bash
# Builds Browservice for Linux inside WSL from a working copy on the Windows filesystem.
#
# 1. Mirrors the working copy (e.g. /mnt/c/Projekte/browservice) to the WSL filesystem using rsync
#    (build outputs and the extracted CEF stay in the mirror, so rebuilds are incremental).
# 2. Extracts the patched CEF tarball and builds its DLL wrapper (only when the tarball changes).
# 3. Runs make in the mirror.
# 4. Copies the build output (release/bin or debug/bin) back to <working copy>/out/.
#
# Usually invoked via tools/wsl/build.ps1 from Windows, but can also be run from a WSL shell:
#   bash /mnt/c/Projekte/browservice/tools/wsl/build.sh [options]
#
# Options:
#   --config release|debug   Build configuration (default: release)
#   --cef PATH               Patched CEF tarball to use (default: download the prebuilt one
#                            configured in config.sh)
#   --jobs N                 Parallel make jobs (default: number of CPUs)
#   --clean                  Remove Browservice build outputs before building (keeps CEF)
#   --no-copy-back           Do not copy the build output back to the Windows working copy
#   --package                Also create out/browservice-linux-x86_64-<config>.tar.gz
#                            (preserves Unix permissions, unlike the copied directory)
#   --docker-image TAG       Instead of building natively, build the Docker image
#                            tools/docker/Dockerfile (Ubuntu 24.04) as TAG; needs Docker in WSL
#   --save-image             With --docker-image: also save the image to out/<TAG>.tar.gz
#                            (for "docker load" on another machine)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
source "$SCRIPT_DIR/config.sh"

CONFIG=release
CEF_TARBALL=""
JOBS="$(nproc)"
CLEAN=0
COPY_BACK=1
PACKAGE=0
DOCKER_IMAGE=""
SAVE_IMAGE=0

log() { echo -e "\033[1;34m=== $*\033[0m" >&2; }
fail() { echo -e "\033[1;31mERROR: $*\033[0m" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --config) CONFIG="${2:-}"; shift 2 ;;
        --cef) CEF_TARBALL="${2:-}"; shift 2 ;;
        --jobs) JOBS="${2:-}"; shift 2 ;;
        --clean) CLEAN=1; shift ;;
        --no-copy-back) COPY_BACK=0; shift ;;
        --package) PACKAGE=1; shift ;;
        --docker-image) DOCKER_IMAGE="${2:-}"; shift 2 ;;
        --save-image) SAVE_IMAGE=1; shift ;;
        -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "unknown argument '$1' (see --help)" ;;
    esac
done

[ "$CONFIG" = release ] || [ "$CONFIG" = debug ] || fail "--config must be 'release' or 'debug'"
[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || fail "--jobs must be a positive integer"

# --- Sanity checks -------------------------------------------------------------------------------

[ "$(uname -s)" = Linux ] || fail "this script must run on Linux/WSL"
[ "$(uname -m)" = x86_64 ] || fail "only x86_64 is supported by this script"
case "$BROWSERVICE_WSL_DIR" in
    /mnt/*) fail "BROWSERVICE_WSL_DIR ($BROWSERVICE_WSL_DIR) must be on the WSL filesystem, not under /mnt" ;;
esac

[ "$SAVE_IMAGE" = 0 ] || [ -n "$DOCKER_IMAGE" ] || fail "--save-image needs --docker-image"
if [ -n "$DOCKER_IMAGE" ]; then
    command -v docker >/dev/null || fail "Docker is not installed in WSL (build.ps1 -InstallDeps -WithDocker)"
    docker info >/dev/null 2>&1 || fail "cannot reach the Docker daemon (is your user in the docker group? open a new WSL session)"
fi

MISSING=()
for tool in rsync wget tar bzip2 cmake make g++ pkg-config python3; do
    command -v "$tool" >/dev/null || MISSING+=("$tool")
done
for pc in pangoft2 x11 xcb; do
    pkg-config --exists "$pc" 2>/dev/null || MISSING+=("pkg-config:$pc")
done
[ -e /usr/include/Poco/Foundation.h ] || MISSING+=("libpoco-dev")
[ -e /usr/include/jpeglib.h ] || MISSING+=("libjpeg-dev")
if [ ${#MISSING[@]} -gt 0 ]; then
    fail "missing build dependencies: ${MISSING[*]}\n" \
         "      Install them with: wsl -u root -- bash $SCRIPT_DIR/install_deps.sh\n" \
         "      (or build.ps1 -InstallDeps)"
fi

MIRROR="$BROWSERVICE_WSL_DIR/src"
DOWNLOADS="$BROWSERVICE_WSL_DIR/downloads"
OUT_DIR="$SRC_DIR/out"
mkdir -p "$MIRROR" "$DOWNLOADS"

# --- 1. Mirror the working copy ------------------------------------------------------------------

log "Syncing $SRC_DIR -> $MIRROR"
# Build outputs and CEF are excluded, which also protects them from --delete in the mirror.
rsync -rt --delete \
    --exclude=/.git/ --exclude=/.vscode/ --exclude=/out/ \
    --exclude=/cef/ --exclude=/release/ --exclude=/debug/ \
    --exclude=/viceplugins/retrojsvice/release/ --exclude=/viceplugins/retrojsvice/debug/ \
    --exclude=/viceplugins/retrojsvice/gen/ \
    --exclude='*.tar.bz2' \
    "$SRC_DIR/" "$MIRROR/"

# Windows checkouts with core.autocrlf=true have CRLF line endings, which break bash scripts,
# Makefiles and shebangs. Convert them in the mirror, keeping the modification times so that make
# does not rebuild everything on each sync.
CRLF_COUNT=0
MTIME_REF="$(mktemp)"
while IFS= read -r -d '' f; do
    touch -r "$f" "$MTIME_REF"
    sed -i 's/\r$//' "$f"
    touch -r "$MTIME_REF" "$f"
    CRLF_COUNT=$((CRLF_COUNT + 1))
done < <(grep -rlIZ $'\r' "$MIRROR" \
    --exclude-dir=cef --exclude-dir=release --exclude-dir=debug --exclude-dir=gen || true)
rm -f "$MTIME_REF"
if [ "$CRLF_COUNT" -gt 0 ]; then
    log "Converted CRLF -> LF in $CRLF_COUNT files of the mirror (see tools/wsl/README.md to fix this at the source)"
fi

chmod +x "$MIRROR"/setup_cef.sh "$MIRROR"/viceplugins/retrojsvice/gen_html_cpp.py

# --- 2. Patched CEF ------------------------------------------------------------------------------

PIN_BRANCH="$(sed -n 's/^DEFAULT_BRANCH = "\([0-9]*\)"$/\1/p' "$MIRROR/tools/build_patched_cef.py")"
PIN_COMMIT="$(sed -n 's/^DEFAULT_COMMIT = "\([0-9a-f]*\)"$/\1/p' "$MIRROR/tools/build_patched_cef.py")"
[ -n "$PIN_BRANCH" ] && [ -n "$PIN_COMMIT" ] || fail "could not parse the CEF pin from tools/build_patched_cef.py"
log "Code expects CEF branch $PIN_BRANCH, commit $PIN_COMMIT"

if [ -z "$CEF_TARBALL" ]; then
    if [ "$PREBUILT_CEF_PIN" != "$PIN_BRANCH-$PIN_COMMIT" ]; then
        fail "the prebuilt CEF in config.sh is for $PREBUILT_CEF_PIN, but the code pins $PIN_BRANCH-$PIN_COMMIT.\n" \
             "      Build a patched CEF for the new pin (tools/build_patched_cef.py) and pass it with --cef."
    fi
    CEF_TARBALL="$DOWNLOADS/prebuilt-$PREBUILT_CEF_PIN-$(basename "$PREBUILT_CEF_URL")"
    if ! [ -f "$CEF_TARBALL" ]; then
        log "Downloading prebuilt patched CEF from $PREBUILT_CEF_URL"
        wget -q --show-progress -O "$CEF_TARBALL.part" "$PREBUILT_CEF_URL"
        mv "$CEF_TARBALL.part" "$CEF_TARBALL"
    fi
fi
[ -f "$CEF_TARBALL" ] || fail "CEF tarball '$CEF_TARBALL' does not exist"
CEF_TARBALL="$(realpath "$CEF_TARBALL")"

if [ -n "$DOCKER_IMAGE" ]; then
    log "Building Docker image $DOCKER_IMAGE with CEF $(basename "$CEF_TARBALL")"
    docker build -f "$MIRROR/tools/docker/Dockerfile"         --build-context cef="$(dirname "$CEF_TARBALL")"         --build-arg CEF_TARBALL="$(basename "$CEF_TARBALL")"         -t "$DOCKER_IMAGE" "$MIRROR"
    if [ "$SAVE_IMAGE" = 1 ]; then
        mkdir -p "$OUT_DIR"
        IMAGE_FILE="$OUT_DIR/$(echo "$DOCKER_IMAGE" | tr ':/' '__').tar.gz"
        log "Saving image to $IMAGE_FILE"
        docker save "$DOCKER_IMAGE" | gzip -1 > "$IMAGE_FILE.part"
        mv "$IMAGE_FILE.part" "$IMAGE_FILE"
    fi
    log "Docker image built: $DOCKER_IMAGE"
    exit 0
fi

CEF_STAMP_FILE="$MIRROR/cef/.browservice_wsl_stamp"
CEF_STAMP="$(stat -c '%s %Y' "$CEF_TARBALL") $(basename "$CEF_TARBALL")"
if ! [ -f "$CEF_STAMP_FILE" ] || [ "$(cat "$CEF_STAMP_FILE")" != "$CEF_STAMP" ]; then
    CEF_TOPDIR="$( (tar tjf "$CEF_TARBALL" || true) | head -n 1)"
    log "Setting up CEF from $CEF_TARBALL ($CEF_TOPDIR)"
    case "$CEF_TOPDIR" in
        *"+g$PIN_COMMIT+"*) ;;
        *) echo "WARNING: tarball does not look like CEF commit $PIN_COMMIT pinned in the code" >&2 ;;
    esac
    # Different CEF: remove the old one and everything built against it.
    rm -rf "$MIRROR/cef" "$MIRROR/release" "$MIRROR/debug"
    (cd "$MIRROR" && ./setup_cef.sh "$CEF_TARBALL")
    echo "$CEF_STAMP" > "$CEF_STAMP_FILE"
else
    log "CEF already set up from $(basename "$CEF_TARBALL")"
fi

# --- 3. Build ------------------------------------------------------------------------------------

if [ "$CLEAN" = 1 ]; then
    log "Cleaning previous build outputs"
    make -C "$MIRROR" clean
fi

log "Building $CONFIG with $JOBS jobs (g++ $(g++ -dumpfullversion))"
make -C "$MIRROR" -j"$JOBS" "$CONFIG"

# --- 4. Copy back --------------------------------------------------------------------------------

BIN_DIR="$MIRROR/$CONFIG/bin"
if [ "$COPY_BACK" = 1 ]; then
    DEST="$OUT_DIR/linux-x86_64-$CONFIG"
    log "Copying $BIN_DIR -> $DEST"
    mkdir -p "$DEST"
    rsync -rt --delete "$BIN_DIR/" "$DEST/"
fi
if [ "$PACKAGE" = 1 ]; then
    PKG="$OUT_DIR/browservice-linux-x86_64-$CONFIG.tar.gz"
    log "Packaging $PKG"
    mkdir -p "$OUT_DIR"
    tar czf "$PKG.part" -C "$MIRROR/$CONFIG" --transform "s|^bin|browservice-linux-x86_64-$CONFIG|" bin
    mv "$PKG.part" "$PKG"
fi

log "Build successful: $BIN_DIR"
