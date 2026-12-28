#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds a .deb package in a container, on any distribution that has Podman: build.sh IMAGE FOLDER
# For example: build.sh ubuntu:26.04 /tmp/packages. The unit tests have to pass, or there is no package.
set -eu
image=${1:?Which image? For example ubuntu:26.04} out=${2:?Which folder for the package?}
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)
# To try the updates: another place for them, and a file with another public key.
set -- -e ARCHIVE_URL="${ARCHIVE_URL:-}"
if [ -n "${ARCHIVE_KEY:-}" ]; then
    set -- "$@" -v "$(realpath "$ARCHIVE_KEY"):/archive-key.asc:ro"
fi
# Without labels, SELinux would keep the container from the source.
podman run --rm -i --security-opt label=disable -v "$root:/source:ro" -v "$out:/out" -e JOBS="${JOBS:-$(nproc)}" "$@" "$image" sh -eu <<'INSIDE'
export DEBIAN_FRONTEND=noninteractive
apt-get update -q >/dev/null
apt-get install -yq --no-install-recommends build-essential dpkg-dev file cmake ninja-build pkgconf qt6-base-dev libmpv-dev \
    libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev libsecret-1-dev libpulse-dev libssl-dev >/dev/null
# The tests look for their files by the path they were built from, so that one stays.
eval "$(DEB_BUILD_MAINT_OPTIONS=hardening=+all\ reproducible=-fixfilepath dpkg-buildflags --export=sh)"
export CXXFLAGS="$CXXFLAGS $CPPFLAGS" # CMake doesn't look at the second one
cmake -S /source -B /build -G Ninja -DCMAKE_BUILD_TYPE=None -DREOSTATION_DEB=ON -DREOSTATION_CHANNEL=deb \
    ${ARCHIVE_URL:+-DREOSTATION_ARCHIVE_URL=$ARCHIVE_URL} $([ ! -e /archive-key.asc ] || echo -DREOSTATION_ARCHIVE_KEY=/archive-key.asc)
cmake --build /build -j "$JOBS"
ctest --test-dir /build --output-on-failure
cd /build
cpack
cp ./*.deb /out/
INSIDE
ls -l "$out"/reostation_*.deb
