#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=${TMPDIR:-/tmp}/zov-pkg-admin-$$
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" \
    "$root/tests/pkg_admin.c" "$root/pkg/admin.c" \
    "$root/pkg/manifest.c" "$root/src/platform.c" \
    -o "$tmp/pkg-admin-test"

"$tmp/pkg-admin-test" "$tmp"
