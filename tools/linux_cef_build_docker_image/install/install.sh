#!/bin/bash -x

# Stop at the first failing command, so that a failed installation does not produce a broken image.
set -e -o pipefail

chromium_version=158.0.8127.108

# Avoid getting stuck in e.g. keyboard layout setting dialog.
export DEBIAN_FRONTEND=noninteractive

# Script from
# https://magpcss.org/ceforum/viewtopic.php?f=7&t=17776&p=46448#p54107
# linked from official automated build setup documentation in
# https://bitbucket.org/chromiumembedded/cef/wiki/AutomatedBuildSetup.md
# Adapted by always installing the sudo package instead of a placeholder shell script hack.

# Packages required to download and run the Chromium bootstrap.
apt-get update
apt-get install -y \
    curl \
    file \
    lsb-release \
    python3 \
    sudo

# Download the Chromium bootstrap at the requested version.
curl "https://chromium.googlesource.com/chromium/src/+/refs/tags/${chromium_version}/build/install-build-deps.py?format=TEXT" | base64 -d > install-build-deps.py

# Install with 32-bit and ARM dependencies included.
# NOTE: Installing locales used to fail, so a failure is only reported; the checks at the end make
# sure that the tools the build needs are installed.
python3 ./install-build-deps.py --lib32 --arm --no-chromeos-fonts --no-nacl --no-prompt \
    || echo "WARNING: install-build-deps.py failed; continuing" >&2

# Install pgrep which is used by depot_tools/.cipd_bin/goma_ctl.py.
apt-get install -y procps

# Install python dependencies required by Chromium. (dataclasses is part of Python since 3.7, and
# Debian 12 does not allow pip to install into the system Python, so importlib_metadata comes from
# the Debian package.)
apt-get install -y python3-importlib-metadata

# Install Doxygen which is used to generate CEF API documentation.
apt-get install -y doxygen

# Cleanup to reduce image size.
apt-get purge -y --auto-remove

# Check that the tools needed by the CEF build are installed.
for tool in curl git python3 lsb_release sudo pgrep pkg-config gperf doxygen; do
    command -v "$tool" >/dev/null || { echo "ERROR: $tool is missing" >&2; exit 1; }
done
