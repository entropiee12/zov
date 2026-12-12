#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=${TMPDIR:-/tmp}/zov-pkg-admin-$$
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc=${CC:-cc}
pkg_config=${PKG_CONFIG:-pkg-config}
curl_cflags=$($pkg_config --cflags libcurl)
curl_libs=$($pkg_config --libs libcurl)
exeext=
test_arg=$tmp
if [ -n "${OS-}" ] && [ "$OS" = Windows_NT ]; then
    exeext=.exe
    if command -v cygpath >/dev/null 2>&1; then
        test_arg=$(cygpath -am "$tmp")
    fi
fi

"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -DZOV_PKG_TEST -I"$root/include" -I"$root/pkg" $curl_cflags \
    "$root/tests/pkg_admin.c" "$root/pkg/admin.c" \
    "$root/pkg/toolchain.c" \
    "$root/pkg/manifest.c" "$root/pkg/archive.c" \
    "$root/pkg/gzip.c" "$root/pkg/tar_parse.c" \
    "$root/pkg/download.c" "$root/pkg/integrity.c" \
    "$root/src/platform.c" $curl_libs \
    -o "$tmp/pkg-admin-test$exeext"

"$tmp/pkg-admin-test$exeext" "$test_arg" >"$tmp/output"
grep -qx '0.9.1' "$tmp/output"
if grep -qx 'not-a-toolchain' "$tmp/output"; then
    echo "toolchain list included a regular file" >&2
    exit 1
fi
if grep -qx 'linked-toolchain' "$tmp/output"; then
    echo "toolchain list included a symlinked directory" >&2
    exit 1
fi
if ! grep -Eq '^(symlink list exclusion and prefix traversal covered|SKIP: symlink regression unavailable)' "$tmp/output"; then
    echo "symlink regression coverage was not reported" >&2
    exit 1
fi
grep -q 'package admin commands passed' "$tmp/output"
