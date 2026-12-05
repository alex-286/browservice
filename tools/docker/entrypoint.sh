#!/bin/bash
# Starts Browservice in the container. Extra arguments (e.g. from "command:" in docker-compose.yml)
# are passed on to Browservice.
#
# - Listens on all interfaces of the container; publish the port with Docker to choose who can
#   reach it.
# - --no-sandbox: Chromium's sandbox needs either a setuid helper or user namespaces, neither of
#   which is available in a default Docker container. The container runs as an unprivileged user
#   instead; see tools/docker/README.md for the recommended hardening options.
# - --disable-component-update: Browservice does not need Chromium's component updates, and their
#   helper processes crashed on some hosts.
# Browservice starts its own Xvfb, so no X server is started here.

set -e

exec /opt/browservice/browservice \
    --vice-opt-http-listen-addr=0.0.0.0:8080 \
    --chromium-args=--no-sandbox,--disable-component-update \
    "$@"
