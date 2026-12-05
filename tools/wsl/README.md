# Building Browservice for Linux on Windows using WSL

These scripts build the Linux version of Browservice in WSL2 from a working copy on the Windows
filesystem. Building directly under `/mnt/c` is very slow, so the scripts sync the source tree to
the WSL filesystem with rsync, build there, and copy the result back:

```
C:\Projekte\browservice  --rsync-->  ~/browservice-wsl/src (WSL ext4)  --make-->  release/bin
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
