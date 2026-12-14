#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=${TMPDIR:-/tmp}/zov-pkg-archive-$$
mkdir "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

cc=${CC:-cc}
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" \
    "$root/tests/pkg_archive.c" "$root/pkg/archive.c" "$root/pkg/gzip.c" \
    "$root/pkg/tar_parse.c" \
    "$root/src/platform.c" -o "$tmp/pkg-archive-test"
"$tmp/pkg-archive-test" "$tmp"
tar -czf "$tmp/host-generated.tar.gz" -C "$tmp/host-source" zov.toml src
"$tmp/pkg-archive-test" --verify-host-gzip "$tmp" "$tmp/host-generated.tar.gz"
