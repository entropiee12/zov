#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(sh "$root/tools/mkdtemp.sh" "${TMPDIR:-/tmp}" .zov-native-command-tests)
trap 'rm -rf "$tmp"' 0
trap 'exit 1' HUP INT TERM
cc=${CC:-cc}
exeext=
if [ -n "${OS-}" ] && [ "$OS" = Windows_NT ]; then exeext=.exe; fi

"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" \
    "$root/tests/pkg_project_cli.c" "$root/pkg/project_cli.c" \
    -o "$tmp/pkg-project-cli-test$exeext"
"$tmp/pkg-project-cli-test$exeext"

"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" \
    "$root/tests/pkg_build_run_cli.c" "$root/pkg/build_run_cli.c" \
    -o "$tmp/pkg-build-run-cli-test$exeext"
"$tmp/pkg-build-run-cli-test$exeext"

sh "$root/tests/pkg_admin.sh"
sh "$root/tests/pkg_init_add.sh"
