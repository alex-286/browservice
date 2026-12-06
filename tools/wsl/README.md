# Building Browservice for Linux on Windows using WSL

These scripts build the Linux version of Browservice in WSL2 from a working copy on the Windows
filesystem. Building directly under `/mnt/c` is very slow, so the scripts sync the source tree to
the WSL filesystem with rsync, build there, and copy the result back:

```
working copy (Windows)  --rsync-->  ~/browservice-wsl/src (WSL ext4)  --make-->  release/bin
         out\linux-x86_64-release  <--rsync--------------------------------------'
```

The build directory in WSL is kept between runs, so later builds are incremental. CEF is extracted
again (and its wrapper rebuilt) only when the CEF tarball changes.

## Requirements

- WSL2 with Ubuntu 24.04 or newer (tested with Ubuntu 26.04)
- The build dependencies, which `install_deps.sh` installs (see below)
- For building the patched CEF: more memory for WSL than the default half of the host's RAM. On a
  host with 32 GB, put this in `%UserProfile%\.wslconfig`, then run `wsl --shutdown`:

  ```ini
  [wsl2]
  memory=28GB
  swap=32GB
  ```

## Usage (from PowerShell in the working copy)

```powershell
# First time: install the build dependencies in WSL (runs apt as root), then build
.\tools\wsl\build.ps1 -InstallDeps

# Also install the MS core fonts (Verdana is needed at runtime for the Browservice UI); this accepts
# the Microsoft core fonts EULA on your behalf
.\tools\wsl\build.ps1 -InstallDeps -AcceptMsFontsEula

# Also install Docker in WSL (needed for building the patched CEF and Docker images); adds your WSL
# user to the docker group. Requires systemd in WSL ([boot] systemd=true in /etc/wsl.conf)
.\tools\wsl\build.ps1 -InstallDeps -WithDocker

# Incremental release build -> out\linux-x86_64-release\
.\tools\wsl\build.ps1

# Debug build, plus a tarball out\browservice-linux-x86_64-debug.tar.gz that keeps Unix permissions
.\tools\wsl\build.ps1 -Config debug -Package

# Use a patched CEF tarball you built yourself
.\tools\wsl\build.ps1 -Cef C:\path\to\patched_cef_x86_64.tar.bz2
```

From a WSL shell you can call the script directly: `bash tools/wsl/build.sh --help`.

The working directory in WSL defaults to `~/browservice-wsl` and can be changed with the
`BROWSERVICE_WSL_DIR` environment variable (in WSL). It must not be under `/mnt`.

### Running the build inside WSL

```powershell
.\tools\wsl\run.ps1                       # release build, listens on 127.0.0.1:8080 in WSL
.\tools\wsl\run.ps1 -Config debug --vice-opt-http-listen-addr=127.0.0.1:8081
```

Extra arguments are passed on to `browservice`. `run.sh` takes care of two WSL-specific problems:

- WSLg mounts `/tmp/.X11-unix` read-only, which makes Browservice's own Xvfb fail with
  `Starting Xvfb failed`. The script runs Browservice in a private mount namespace with a writable
  tmpfs there. WSLg and the rest of the system are not affected.
- It sets the SUID permissions that `chrome-sandbox` needs.

WSL2 forwards Windows `localhost` to sockets that listen on `127.0.0.1` in WSL. That doesn't work if
something on Windows already listens on the same port, for example a `netsh interface portproxy`
rule (check with `netsh interface portproxy show all`). In that case, use another port. Or, if
you want the portproxy to forward LAN clients to Browservice, make it listen on all interfaces
(`--vice-opt-http-listen-addr=0.0.0.0:8080`). Note that this exposes it on your network.

Chromium logs D-Bus errors (`Failed to connect to the bus`) because WSL has no session bus. These
errors are harmless.

The copy in `out\` loses Unix permissions such as the executable bits and the SUID bit on
`chrome-sandbox`. To deploy to another Linux machine, use the `-Package` tarball.

### Line endings

With `core.autocrlf=true`, git checks out shell scripts and Makefiles with CRLF line endings, which
break bash and make. `build.sh` converts CRLF to LF in the WSL copy only, so builds work either
way. To fix the working copy itself, the repository includes a `.gitattributes` that forces LF. To
re-checkout the files with LF (commit or stash your changes first; this discards uncommitted changes
to tracked files):

```
git rm --cached -r -q . && git reset --hard HEAD
```

## Prebuilt CEF

By default, `build.sh` downloads the prebuilt patched CEF from the upstream release configured in
`config.sh` (`PREBUILT_CEF_URL`). It does this only if that CEF matches the branch and commit pinned
in `tools/build_patched_cef.py`. After you change the CEF pin, the default download is refused, and
you must build the patched CEF yourself (see `BUILD.md`) and pass it with `-Cef`.

## Building the patched CEF

`build_cef.ps1` (`build_cef.sh` in WSL) builds the patched CEF in Docker in WSL. It uses the CEF
build image from `tools/linux_cef_build_docker_image` and runs `tools/build_patched_cef.py`. It needs
Docker in WSL (`build.ps1 -InstallDeps -WithDocker`), 100-200 GB of disk space and the memory
settings from the requirements above.

```powershell
# Check out CEF and Chromium (tens of GB, 1-2 hours), apply the Browservice patches and compile
# only the patched files. Catches patches that no longer fit within minutes of the checkout.
.\tools\wsl\build_cef.ps1 -CheckOnly

# Then the full build (4-8 hours) in the same build directory -> out\patched_cef_x86_64.tar.bz2
.\tools\wsl\build_cef.ps1 -Resume

# Build Browservice with it
.\tools\wsl\build.ps1 -Cef out\patched_cef_x86_64.tar.bz2

# Start over from scratch; other architectures are cross-compiled
.\tools\wsl\build_cef.ps1 -Clean
.\tools\wsl\build_cef.ps1 -Arch aarch64 -CheckOnly
```

The build directory is `~/browservice-wsl/cef-<arch>/build`, and the output of all runs is appended
to `~/browservice-wsl/cef-<arch>/build.log`. `-Resume` also continues an interrupted build, or one
that failed after a patch change: the patches are applied again to the original files (saved next
to them as `*.browservice-orig`). An interrupted checkout cannot be resumed (CEF's `automate-git.py`
syncs the Chromium dependencies only in a new checkout); start over with `-Clean`. The files in the build directory belong to the container user,
so delete it with `-Clean` instead of `rm`.

## Building AppImages

`build_appimage.ps1` runs `tools/build_appimage.sh` in WSL, which builds the release AppImage in an
Ubuntu 22.04 QEMU machine, as described in `BUILD.md`. It builds a committed branch, commit or tag
(default: the current commit), not uncommitted changes, and writes
`out\browservice-<ref>-<arch>.AppImage`.

```powershell
# First time: install QEMU and cloud-image-utils in WSL (as root) and add your WSL user to the
# kvm group, then build the x86_64 AppImage
.\tools\wsl\build_appimage.ps1 -InstallDeps -Cef out\patched_cef_x86_64.tar.bz2

# Build a release tag with a given number of CPUs for the QEMU machine (default: 16)
.\tools\wsl\build_appimage.ps1 -Cef out\patched_cef_x86_64.tar.bz2 -Ref v0.9.13.0 -Cpus 8

# ARM AppImages need the patched CEF of that architecture
.\tools\wsl\build_appimage.ps1 -Arch aarch64 -Cef out\patched_cef_aarch64.tar.bz2
```

x86_64 builds use KVM if `/dev/kvm` is accessible in WSL (WSL2 on Windows 11 provides it), which
makes them about as fast as a native build. ARM builds run in an emulated CPU and take many hours.

To test an AppImage, `tools/qemu_smoke_test.sh` runs the smoke test `tools/smoke_test.py` in a QEMU
machine with a clean Linux distribution (configurations in `tools/qemu_smoke_test_data`): it checks
`--version`, starts Browservice, navigates it to test pages and checks the rendered images through
the HTTP interface, shuts it down with Ctrl+C, and tests `--install-verdana`. It needs the same tools
(`build_appimage.ps1 -InstallDeps`) and uses KVM for x86_64 in the same way. From a WSL shell:

```bash
bash tools/qemu_smoke_test.sh ubuntu_24_04_x86_64 out/browservice-v0.9.13.0-x86_64.AppImage
```

Running the smoke test directly in WSL fails: WSLg owns `/tmp/.X11-unix`, so the Xvfb started by
Browservice cannot create its socket.
