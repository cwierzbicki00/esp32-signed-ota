#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# build.sh NAME TARGET VERSION [PRODUCT] [CONFIG_LINE...]
# Builds one firmware variant into build/NAME. Runs inside the toolchain image.
# ESP32-C61 builds also use example/sdkconfig.local if it exists.
set -e
name=$1; target=$2; version=$3; product=${4:-demo-device}
shift 3; [ $# -gt 0 ] && shift
out=/work/build/$name
mkdir -p "$out"
defaults=/work/example/sdkconfig.defaults
if [ "$name" = c61-hardened ]; then defaults="$defaults;/work/example/sdkconfig.hardened.esp32c61"; fi
if [ "$target" = esp32c61 ] && [ -f /work/example/sdkconfig.local ]; then
    defaults="$defaults;/work/example/sdkconfig.local"
fi
printf '%s\n' "$@" > "$out/variant.defaults"
# ESP-IDF keeps old values from an existing sdkconfig, so always start without one.
rm -f "$out/sdkconfig" "$out"/*.bin
idf.py -C /work/example -B "$out" -D IDF_TARGET="$target" -D SDKCONFIG="$out/sdkconfig" \
    -D SDKCONFIG_DEFAULTS="$defaults;$out/variant.defaults" \
    -D PROJECT_VER="$version" -D PRODUCT="$product" build > "$out/build.log" 2>&1 \
    || { tail -40 "$out/build.log"; exit 1; }
echo "$name: ok, $(grep -c 'warning:' "$out/build.log" || true) warnings, $(stat -c %s "$out/$product.bin") bytes"
