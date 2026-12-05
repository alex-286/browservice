# Debian 12: Debian 11 (bullseye) reached its end of life in August 2026, and its security updates
# can no longer be downloaded. The CEF build uses Chromium's own sysroot, so the distribution here
# does not affect which systems the built CEF runs on.
FROM debian:bookworm

# Dockerfile from
# https://magpcss.org/ceforum/viewtopic.php?f=7&t=17776&p=46448#p54107
# linked from official automated build setup documentation in
# https://bitbucket.org/chromiumembedded/cef/wiki/AutomatedBuildSetup.md

# Required otherwise the following RUN instruction would fail at the first chmod
# with 'missing operand'. See https://serverfault.com/a/960335/320690
USER root
SHELL ["/bin/bash", "-c"]

# Copy the install directory into the image.
COPY install/ /app/install

# Install Chromium dependencies.
RUN chmod +x /app/install/*.sh && \
    /app/install/install.sh

# Continue to the default entrypoint as a non-root user.
# This isn't strictly required since the `build-in-docker` script will run with
# the `--user` command-line argument, but it adds safety by default.
# (No fixed uid/gid: on Debian 12, gid 999 is taken by an installed package. The build directory is
# writable for all, see tools/wsl/build_cef.sh.)
RUN groupadd -r appuser && \
    useradd -r -g appuser appuser
USER appuser
