#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(sh "$root/tools/mkdtemp.sh" "${TMPDIR:-/tmp}" .zov-init-add)
trap 'rm -rf "$tmp"' 0
trap 'exit 1' HUP INT TERM
cc=${CC:-cc}
exeext=
test_arg=$tmp
if [ -n "${OS-}" ] && [ "$OS" = Windows_NT ]; then
    exeext=.exe
    if command -v cygpath >/dev/null 2>&1; then
        test_arg=$(cygpath -am "$tmp")
    fi
fi

"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" \
    "$root/tests/pkg_init_add.c" "$root/pkg/init_add.c" "$root/pkg/init.c" \
    -o "$tmp/pkg-init-add-test$exeext"

"$tmp/pkg-init-add-test$exeext" "$test_arg"
