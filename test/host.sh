#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Host tests: update decisions, release tool, ECDSA signatures of the C61 build.
# Runs inside the toolchain image, after build.sh and sign_all.sh.
set -e
cd /work
ota=components/signed_ota
json=$IDF_PATH/components/json/cJSON
gcc -std=gnu17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover \
    -I$ota -I$json test/test_policy.c $ota/signed_ota_policy.c $json/cJSON.c -lm -o build/test_policy
build/test_policy

must_fail() { if "$@" >/dev/null 2>&1; then echo "FAIL, accepted: $*"; exit 1; fi; }
signed=build/releases/c61/demo-device-1.0.0.bin
espsecure.py verify_signature --version 2 --keyfile build/keys/ecdsa.pem $signed | tail -1
must_fail espsecure.py verify_signature --version 2 --keyfile build/keys/ecdsa-wrong.pem $signed
python3 - $signed build/tampered.bin <<'P'
import sys
data = bytearray(open(sys.argv[1], "rb").read())
data[len(data) // 2] ^= 1
open(sys.argv[2], "wb").write(data)
P
must_fail espsecure.py verify_signature --version 2 --keyfile build/keys/ecdsa.pem build/tampered.bin
must_fail tools/release.py --build build/c61 --key build/keys/ecdsa.pem --base-url http://x --out build/x
must_fail tools/release.py --build build/keys --key build/keys/ecdsa.pem --base-url https://x --out build/x
echo "C61 signature and release tool checks passed"
