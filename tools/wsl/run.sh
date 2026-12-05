#!/bin/bash
# Runs the WSL build of Browservice (as built by build.sh). Usually invoked via run.ps1.
# Must be started as root; it drops to the given user before starting Browservice:
#   wsl -u root -- bash tools/wsl/run.sh USER release|debug [browservice options...]
#
# WSLg mounts /tmp/.X11-unix read-only, which prevents Browservice's own Xvfb from creating its
# socket. This script therefore runs Browservice in a private mount namespace with a writable tmpfs
# on /tmp/.X11-unix; WSLg and the rest of the system are unaffected. It also sets the SUID
# permissions that Chromium's sandbox helper (chrome-sandbox) needs.

set -euo pipefail

[ "$(id -u)" = 0 ] || { echo "ERROR: must run as root (wsl -u root -- bash $0 ...)" >&2; exit 1; }
[ $# -ge 2 ] || { echo "Usage: $0 USER release|debug [browservice options...]" >&2; exit 1; }

# Re-execute in a private mount namespace so the tmpfs mount below stays local to this process tree.
if [ "$(readlink /proc/self/ns/mnt)" = "$(readlink /proc/1/ns/mnt)" ]; then
    exec unshare --mount --propagation private bash "$0" "$@"
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RUN_USER="$1"
CONFIG="$2"
shift 2

[ "$CONFIG" = release ] || [ "$CONFIG" = debug ] || { echo "ERROR: config must be release or debug" >&2; exit 1; }
RUN_HOME="$(getent passwd "$RUN_USER" | cut -d: -f6)"
[ -n "$RUN_HOME" ] || { echo "ERROR: unknown user '$RUN_USER'" >&2; exit 1; }

HOME="$RUN_HOME" source "$SCRIPT_DIR/config.sh"
BIN_DIR="$BROWSERVICE_WSL_DIR/src/$CONFIG/bin"
[ -x "$BIN_DIR/browservice" ] || { echo "ERROR: $BIN_DIR/browservice not found; build first" >&2; exit 1; }

chown root:root "$BIN_DIR/chrome-sandbox"
chmod 4755 "$BIN_DIR/chrome-sandbox"

mount -t tmpfs -o mode=1777 tmpfs /tmp/.X11-unix

cd "$BIN_DIR"
# Start from a clean environment: the root session's DISPLAY/WAYLAND_DISPLAY (WSLg), D-Bus and
# XDG_RUNTIME_DIR settings would otherwise leak into Browservice and its Chromium.
exec setpriv --reuid="$RUN_USER" --regid="$RUN_USER" --init-groups \
    env -i HOME="$RUN_HOME" USER="$RUN_USER" LOGNAME="$RUN_USER" SHELL=/bin/bash \
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin LANG="${LANG:-C.UTF-8}" \
    TERM="${TERM:-dumb}" ./browservice "$@"
