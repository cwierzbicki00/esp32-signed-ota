#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Runs a command inside Espressif's pinned toolchain image, from the package root.
# CPUS limits it to certain processors (for example CPUS=0-3) for parallel runs.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/build/ccache"
exec docker run --rm ${CPUS:+--cpuset-cpus "$CPUS"} -v "$root:/work" -w /work \
    -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/work/build/ccache -e TEST_CA=/work/build/keys/ca.pem \
    espressif/idf:v5.5.7 "$@"
