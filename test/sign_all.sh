#!/bin/sh
# SPDX-License-Identifier: MIT
# Signs every emulator build with tools/release.py. Runs inside the toolchain image.
set -e
cd /work/build
rm -rf releases
sign() {
    ../tools/release.py --build "$1" --key "keys/$2.pem" \
        --base-url https://10.0.2.2:8443 --out "releases/$3"
}
for name in base good fault-selftest fault-crash fault-hang fault-block fault-leak old sv1 late busy \
    busy-later nvs-full short-limit slow-retry other-product; do
    sign $name rsa $name
done
sign good rsa-wrong good-wrong-key
sign c61 ecdsa c61
