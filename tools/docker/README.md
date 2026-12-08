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

Then open `http://127.0.0.1:8080/` (or the server's address, if you publish the port to your
network; see the warning under [Running](#running)). For a setup that keeps the bookmarks and
limits what the container can do, use the `docker-compose.yml` under [Running](#running).

Tags:

| Tag | Meaning |
|---|---|
| `latest` | The latest release. |
| `0.9.13.0` | A given release, always with the current Ubuntu updates of its last rebuild. |
| `0.9.13.0-20270107` | One build of a release, never changed afterwards; use it to pin an exact image. A second build on the same day gets `.2`, `.3` and so on. |

The images are built by the GitHub workflow
[.github/workflows/docker.yml](../../.github/workflows/docker.yml): when a release is published,
and once a month again for the latest release, so that its Ubuntu packages get their security
updates. Each image is built from the patched CEF tarball of its release and must pass a smoke test
(it opens a browser window) before it is published. To update a running container:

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
    mem_limit: 5g
    ports:
      - "8080:8080"
    # Keeps the bookmarks when the container is recreated, for example for a new image
    volumes:
      - browservice-data:/home/browservice/.browservice
    # Chromium cache/profile in RAM; Browservice runs in incognito mode by default anyway
    tmpfs:
      - /home/browservice/.browservice/cef:size=512m,uid=1000,gid=1000,mode=0700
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

Browservice has no authentication: anyone who can reach the published port can use the browser.
Publish it only to networks you trust.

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

To move the image to a machine without a registry:

```bash
docker load < browservice_cef158-ubuntu24.04.tar.gz
```
