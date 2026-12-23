#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
sh modules/trimode/tests/run_host_tests.sh
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -Wall -Wextra -Werror -Itests/stubs -Imodules/air-protocol/include \
    tests/input.c modules/air-protocol/src/input.c -o "$tmp/input"
"$tmp/input"
echo "EAP4 input recovery passed"
