#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Throwaway keys for the emulator tests. Runs inside the toolchain image.
set -e
mkdir -p /work/build/keys && cd /work/build/keys
[ -f ca.pem ] && exit 0
for name in ca other-ca; do
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 3650 \
        -subj "/CN=OTA test $name" -keyout $name.key.pem -out $name.pem 2>/dev/null
    openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -subj "/CN=10.0.2.2" \
        -keyout $name-server.key.pem -out server.csr 2>/dev/null
    printf 'subjectAltName=IP:10.0.2.2\n' > san.ext
    openssl x509 -req -in server.csr -CA $name.pem -CAkey $name.key.pem -CAcreateserial \
        -days 3650 -extfile san.ext -out $name-server.pem 2>/dev/null
done
espsecure.py generate_signing_key --version 2 --scheme rsa3072 rsa.pem
espsecure.py generate_signing_key --version 2 --scheme rsa3072 rsa-wrong.pem
espsecure.py generate_signing_key --version 2 --scheme ecdsa256 ecdsa.pem
espsecure.py generate_signing_key --version 2 --scheme ecdsa256 ecdsa-wrong.pem
