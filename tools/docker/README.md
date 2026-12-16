# Browservice Docker image

[Dockerfile](Dockerfile) builds Browservice from source against a patched CEF tarball and packages
it with its runtime dependencies in an Ubuntu 24.04 image:

- Browservice runs as the unprivileged user `browservice` (uid 1000) and listens on port 8080 in
  the container.
- Chromium runs with `--no-sandbox`, because its sandbox needs a setuid helper or user namespaces,
  and a default Docker container provides neither. Use the hardening options below to limit what
  the container can do.
- Chromium's component updater is disabled (`--disable-component-update`): Browservice does not
  need it, and its helper processes crashed on some hosts.
- Fonts: Liberation, DejaVu and Noto (including CJK and color emoji). Verdana, which the
  Browservice toolbar is designed for, is not included for licensing reasons.

## Prebuilt image

Each release is published as `ghcr.io/alex-286/browservice` for `linux/amd64` and `linux/arm64`;
Docker picks the right one. It also runs on macOS with Docker Desktop or OrbStack, including Apple
Silicon Macs.

```bash
docker run -d --name browservice --shm-size=2g -p 127.0.0.1:8080:8080 \
    ghcr.io/alex-286/browservice:latest
```

Then open `http://127.0.0.1:8080/`. Before you publish the port to your network, read
[Security](#security). For a setup that keeps the bookmarks and limits what the container can do,
use the `docker-compose.yml` under [Running](#running).

Tags:

| Tag | Meaning |
|---|---|
| `latest` | The latest release. |
| `0.9.13.0` | A given release, always with the current Ubuntu updates of its last rebuild. |
| `0.9.13.0-20270107` | One build of a release, never changed afterwards; use it to pin an exact image. A second build on the same day gets `.2`, `.3` and so on. |

The images are built by the GitHub workflow
[.github/workflows/docker.yml](../../.github/workflows/docker.yml): when a release is published,
and once a month again for the latest release, so that its Ubuntu packages get their security
updates. Each image is built from the source code of its release and the patched CEF tarball the
release uses (from an earlier release if it kept that release's CEF, as named in
`tools/wsl/config.sh`), with the current Docker files (this directory), so that packaging and
hardening fixes also reach the images of earlier releases. It must pass a smoke test (it opens a
browser window) before it is published. To update a running container:

```bash
docker compose pull && docker compose up -d
```

## Building

From Windows with the WSL setup (see [tools/wsl/README.md](../wsl/README.md); needs Docker in WSL,
`build.ps1 -InstallDeps -WithDocker`):

```powershell
# Build the image in WSL Docker with the default (prebuilt) patched CEF
.\tools\wsl\build.ps1 -DockerImage browservice:cef158-ubuntu24.04

# Also save it to out\browservice_cef158-ubuntu24.04.tar.gz for "docker load" on another machine
.\tools\wsl\build.ps1 -DockerImage browservice:cef158-ubuntu24.04 -SaveImage

# With a self-built patched CEF
.\tools\wsl\build.ps1 -DockerImage browservice:cef158-ubuntu24.04 -Cef C:\path\to\patched_cef_x86_64.tar.bz2
```

Manually, from the root of a working copy with LF line endings:

```bash
docker build -f tools/docker/Dockerfile \
    --build-context cef=/dir/with/tarball --build-arg CEF_TARBALL=patched_cef_x86_64.tar.bz2 \
    -t browservice:TAG .
```

## Running

Example `docker-compose.yml` with the recommended hardening:

```yaml
services:
  browservice:
    # The prebuilt image; for a self-built one use its tag, e.g. browservice:cef158-ubuntu24.04
    image: ghcr.io/alex-286/browservice:latest
    container_name: browservice
    restart: unless-stopped
    shm_size: '2gb'
    mem_limit: 6g
    # Limits processes and threads (6 browser windows use about 160)
    pids_limit: 2048
    ports:
      # Only this machine can connect. For a retro PC or other clients on your network, replace
      # it with "8080:8080" (same image, no rebuild), and read "Security" first.
      - "127.0.0.1:8080:8080"
      # - "8080:8080"
    # Keeps the bookmarks when the container is recreated, for example for a new image
    volumes:
      - browservice-data:/home/browservice/.browservice
    # The image itself is read-only; Browservice writes only to the volume and the tmpfs mounts
    read_only: true
    tmpfs:
      # Also holds the downloads: its size is the largest file that can be downloaded
      - /tmp:size=1g,noexec,nosuid,nodev
      # Chromium cache/profile in RAM; Browservice runs in incognito mode by default anyway
      - /home/browservice/.browservice/cef:size=512m,uid=1000,gid=1000,mode=0700,noexec,nosuid,nodev
    security_opt:
      - no-new-privileges:true
    cap_drop:
      - ALL
    logging:
      driver: json-file
      options:
        max-size: "1m"
        max-file: "2"

volumes:
  browservice-data:
```

Browservice stores its bookmarks in `/home/browservice/.browservice`. Without a volume there, they
are lost whenever the container is recreated, for example by `docker compose up` after switching to
a new image. Docker fills a new named volume from the image, so it gets the right owner without a
`chown`. Bookmarks are written to a temporary file in the same directory and then renamed, so mount
the whole directory, not only the `bookmarks` file.

The tmpfs needs `uid=1000,gid=1000`: Docker creates it owned by root otherwise, and Chromium then
fails to start with `Failed to create .../SingletonLock: Permission denied`.

Extra Browservice options can be added with `command:`, for example
`command: ["--window-limit=8"]`. The entrypoint already sets `--vice-opt-http-listen-addr` and
`--chromium-args`, and Browservice refuses to start if an option is given twice. To change those
two, override the entrypoint instead (`entrypoint: ["/opt/browservice/browservice", ...]`).

`read_only: true` needs the tmpfs on `/tmp`: Browservice starts its own X server (Xvfb), which
keeps its files there. Downloads are stored there too: Chromium starts writing a file as soon as a
page offers it, before you press the Download button, and keeps it there until it has been sent to
your browser. So the size of the `/tmp` tmpfs is the largest file you can download (a larger
download fails with "Download failed" on the button). The tmpfs uses memory only for the files in
it, and that memory counts against `mem_limit`, so raise both together.

With a read-only image, the log shows two harmless messages:
`Fontconfig error: No writable cache directories` (the fonts are read from the cache built into the
image) and `Failed to create /home/browservice/.local/share/pki/nssdb directory` (a store for
certificates that users add themselves; HTTPS pages load normally).

To move the image to a machine without a registry:

```bash
docker load < browservice_cef158-ubuntu24.04.tar.gz
```

## Security

The [security notes in the main README](../../README.md#security) apply. In addition, when
Browservice runs in a container:

- **No login.** Anyone who can reach the published port controls the browser: they can open any
  page, type into it and see the bookmarks. The example publishes the port only on `127.0.0.1`.
  Publish it to your network (`"8080:8080"`) only if you trust every device on that network, and
  preferably allow only your client's address in the host's firewall. Never forward the port in
  your router (also check UPnP), and never expose it to the Internet.
- **No encryption.** Client and server talk plain HTTP, because historical browsers cannot use
  current TLS. Everything shown and typed can be read on the network. Do not log into important
  accounts, such as online banking or your main email account, through Browservice.
- **The browser can reach your network.** Pages are loaded by the Docker host, so anyone using
  Browservice can also open web interfaces in your local network (router, NAS, printers), including
  ones the client itself cannot reach.
- **Chromium runs without its sandbox** (`--no-sandbox`, see above). A malicious page that exploits
  a Chromium bug may run code as the user `browservice` inside the container. The options of the
  example limit what such code can do: no root, no Linux capabilities, no privilege escalation, a
  read-only image whose programs cannot raise their privileges (the image has no setuid programs),
  no executable files in the tmpfs mounts, and limits for memory and processes. Keep these options,
  and do not run the container with `privileged: true`, added capabilities,
  `seccomp=unconfined`, `apparmor=unconfined` or `network_mode: host`. Mount nothing into the
  container besides the bookmark volume, especially no shared folders of your NAS and never the
  Docker socket.
- **Keep it up to date.** The image is rebuilt every month with the current Ubuntu updates, and for
  each release with a new Chromium. Update with `docker compose pull && docker compose up -d`.
