# Configuration for the WSL build scripts (sourced by build.sh).

# Prebuilt patched CEF tarball used when no --cef tarball is given. It must match the CEF
# branch/commit pinned in tools/build_patched_cef.py (DEFAULT_BRANCH/DEFAULT_COMMIT), which is
# recorded in PREBUILT_CEF_PIN. After upgrading CEF, build your own patched CEF and pass it with
# --cef (or point these variables at your own release).
PREBUILT_CEF_PIN="8127-8900448"
PREBUILT_CEF_URL="https://github.com/alex-286/browservice/releases/download/v0.9.13.0/patched_cef_x86_64.tar.bz2"

# Linux-side working directory. It must be on the WSL (ext4) filesystem, not under /mnt/c:
# building on the Windows filesystem through WSL is extremely slow.
: "${BROWSERVICE_WSL_DIR:=$HOME/browservice-wsl}"
