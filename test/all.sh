#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds everything and runs every test. Needs Docker and Python 3 on the host.
cd "$(dirname "$0")/.."
set -e
mkdir -p build
# Deleted inside the container: on Linux these files belong to its root user.
test/idf.sh sh -c 'rm -f build/*/*.bin' > /dev/null
test/idf.sh test/make_keys.sh > build/keys.log 2>&1 || { cat build/keys.log; exit 1; }

# Four build groups in parallel, each with a quarter of Docker's processors.
share=$(($(docker info --format '{{.NCPU}}') / 4))
build() {
    group=$1
    [ "$share" -eq 0 ] || export CPUS="$((group * share))-$((group * share + share - 1))"
    test/idf.sh sh -ec "$2" > "build/group$group.log" 2>&1 \
        || { cat "build/group$group.log"; echo "BUILD FAILED"; return 1; }
    grep ': ok,' "build/group$group.log"
}
b="test/build.sh"
build 0 "$b c61 esp32c61 1.0.0
         $b base esp32c3 1.0.0
         $b good esp32c3 1.1.0
         $b short-limit esp32c3 1.0.0 demo-device CONFIG_SIGNED_OTA_DOWNLOAD_TIMEOUT_S=60
         $b slow-retry esp32c3 1.0.0 demo-device CONFIG_SIGNED_OTA_RETRY_S=900
         $b fault-block esp32c3 1.2.0 demo-device CONFIG_DEMO_FAULT_BLOCK=y" & p1=$!
build 1 "$b c61-hardened esp32c61 1.0.0
         $b fault-selftest esp32c3 1.2.0 demo-device CONFIG_DEMO_FAULT_SELFTEST=y
         $b fault-crash esp32c3 1.2.0 demo-device CONFIG_DEMO_FAULT_CRASH=y
         $b nvs-full esp32c3 1.0.0 demo-device CONFIG_DEMO_FAULT_NVS_FULL=y" & p2=$!
build 2 "$b fault-hang esp32c3 1.2.0 demo-device CONFIG_DEMO_FAULT_HANG=y
         $b other-product esp32c3 1.1.0 other-product
         $b old esp32c3 0.9.0
         $b busy-later esp32c3 1.0.0 demo-device CONFIG_DEMO_BUSY_START_S=25 \
             CONFIG_DEMO_BUSY_S=45" & p3=$!
build 3 "$b sv1 esp32c3 1.1.0 demo-device CONFIG_BOOTLOADER_APP_SECURE_VERSION=1
         $b late esp32c3 1.3.0
         $b fault-leak esp32c3 1.2.0 demo-device CONFIG_DEMO_FAULT_LEAK=y
         $b busy esp32c3 1.0.0 demo-device CONFIG_DEMO_BUSY_S=30" & p4=$!
failed=
for p in $p1 $p2 $p3 $p4; do wait "$p" || failed=1; done
[ -z "$failed" ]

test/idf.sh test/sign_all.sh > build/sign.log 2>&1 || { cat build/sign.log; exit 1; }
test/idf.sh test/host.sh > build/host.log 2>&1 & host=$!
test/run_e2e.sh & e2e=$!
wait $host || { cat build/host.log; echo "HOST TESTS FAILED"; exit 1; }
grep -E 'checks|rollout' build/host.log
wait $e2e || { echo "EMULATOR TESTS FAILED"; exit 1; }
echo "ALL TESTS PASSED"
