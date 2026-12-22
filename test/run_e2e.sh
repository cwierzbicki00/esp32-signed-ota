#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Runs the emulator scenarios, up to 12 at a time, each in its own container.
# With arguments, runs only those scenarios.
cd "$(dirname "$0")/.."
[ $# -gt 0 ] || set -- $(python3 test/e2e.py --list)
[ $# -gt 0 ] || exit 1
# Inside the container: on Linux these files belong to its root user.
test/idf.sh sh -c 'for name; do rm -f "build/e2e/$name/result.txt"; done' sh "$@" > /dev/null || exit 1
printf '%s\n' "$@" | xargs -P 12 -I{} sh -c \
    'test/idf.sh python3 test/e2e.py {} 2>&1 | grep -E "^{}: |Error"'
failed=
for name in "$@"; do
    grep -qs PASS "build/e2e/$name/result.txt" || { echo "$name: no pass recorded"; failed=1; }
done
[ -z "$failed" ]
