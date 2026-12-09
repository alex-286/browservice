# syntax=docker/dockerfile:1
#
# Builds Browservice from source against a patched CEF tarball and packages it with its runtime
# dependencies into a small Ubuntu 24.04 image that runs Browservice as an unprivileged user.
#
# Usually built with tools/wsl/build.ps1 -DockerImage TAG (see tools/docker/README.md). Manually,
# from the root of a working copy with LF line endings:
#   docker build -f tools/docker/Dockerfile \
#       --build-context cef=DIR_WITH_TARBALL --build-arg CEF_TARBALL=patched_cef_x86_64.tar.bz2 \
#       -t browservice:TAG .

ARG UBUNTU_VERSION=24.04

# Libraries that libcef.so needs (package names of Ubuntu 24.04). Needed in both stages: linking
# Browservice against libcef.so also resolves libcef.so's own dependencies.
ARG CEF_RUNTIME_PACKAGES="libnss3 libatk-bridge2.0-0t64 libasound2t64 libgbm1 libxi6 libcups2t64 \
    libxcursor1 libxrandr2 libxcomposite1 libxss1 libxkbcommon0 libgtk-3-0t64 libxdamage1 libxtst6 \
    libdbus-1-3"

# --- Build stage ---------------------------------------------------------------------------------

FROM ubuntu:${UBUNTU_VERSION} AS build

ARG CEF_TARBALL
ARG CEF_RUNTIME_PACKAGES
ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates bzip2 cmake make g++ pkg-config python3 \
        libxcb1-dev libx11-dev libpoco-dev libssl-dev libjpeg-dev zlib1g-dev libpango1.0-dev \
        ${CEF_RUNTIME_PACKAGES} \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

# Extract CEF and build its wrapper library first, so that source changes do not redo this step.
COPY setup_cef.sh ./
RUN --mount=type=bind,from=cef,source=.,target=/cef-in \
    test -n "${CEF_TARBALL}" && bash setup_cef.sh "/cef-in/${CEF_TARBALL}"

COPY . .
RUN chmod +x viceplugins/retrojsvice/gen_html_cpp.py \
    && make -j"$(nproc)" release

# The CEF distribution ships libcef.so with debug symbols (about 1.5 GB); strip them for the image.
RUN find release/bin -maxdepth 1 -type f \( -name '*.so' -o -name '*.so.*' -o -name browservice \) \
        -exec strip --strip-debug {} +

# Find the Ubuntu packages providing the shared libraries that Browservice and its plugin link
# against (CEF's own dependencies are listed explicitly in the runtime stage).
RUN cd release/bin \
    && ldd browservice retrojsvice.so \
        | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | sort -u \
        | while read -r lib; do \
            dpkg -S "$lib" 2>/dev/null || dpkg -S "$(realpath "$lib")" 2>/dev/null || true; \
          done \
        | cut -d: -f1 | tr ',' '\n' | tr -d ' ' | grep -v -- '-dev$' | sort -u > /runtime-packages.txt \
    && echo "Runtime packages:" && cat /runtime-packages.txt \
    && grep -q '^libpoco' /runtime-packages.txt

# --- Runtime stage -------------------------------------------------------------------------------

FROM ubuntu:${UBUNTU_VERSION}

# Declared again so that the label below sees it (a global ARG is only visible in FROM lines).
ARG UBUNTU_VERSION
ARG CEF_TARBALL
ARG CEF_RUNTIME_PACKAGES
ENV DEBIAN_FRONTEND=noninteractive

LABEL org.opencontainers.image.title="Browservice" \
      org.opencontainers.image.source="https://github.com/alex-286/browservice" \
      org.opencontainers.image.base.name="ubuntu:${UBUNTU_VERSION}" \
      browservice.cef-tarball="${CEF_TARBALL}"

COPY --from=build /runtime-packages.txt /tmp/runtime-packages.txt

# Xvfb, the libraries CEF/Chromium needs and fonts for web pages.
RUN apt-get update && apt-get install -y --no-install-recommends \
        xvfb xauth ca-certificates \
        ${CEF_RUNTIME_PACKAGES} \
        fonts-liberation fonts-dejavu-core fonts-noto-core fonts-noto-cjk fonts-noto-color-emoji \
        $(cat /tmp/runtime-packages.txt) \
    && rm -rf /var/lib/apt/lists/* /tmp/runtime-packages.txt

COPY --from=build /src/release/bin /opt/browservice

# Fail the build if any shared library is missing.
RUN if ldd /opt/browservice/browservice /opt/browservice/retrojsvice.so /opt/browservice/libcef.so \
        | grep 'not found'; then exit 1; fi

# Run as an unprivileged user (uid 1000; Ubuntu's default "ubuntu" user is removed to free the uid).
# The CEF directory is created so that a tmpfs mounted there sits below a directory of this user.
RUN userdel --remove ubuntu 2>/dev/null || true; \
    useradd --create-home --uid 1000 --shell /bin/bash browservice \
    && mkdir -p /home/browservice/.browservice/cef \
    && chown -R browservice:browservice /home/browservice/.browservice

# Remove the setuid/setgid bits of the programs in the base image (su, passwd, mount, ...), so that
# no program in the image can raise its privileges, even when the container runs without
# no-new-privileges.
RUN find / -xdev -perm /6000 -type f -exec chmod a-s {} + \
    && if find / -xdev -perm /6000 -type f | grep .; then exit 1; fi

COPY --chmod=755 tools/docker/entrypoint.sh /entrypoint.sh

USER browservice
WORKDIR /home/browservice
EXPOSE 8080
ENTRYPOINT ["/entrypoint.sh"]
