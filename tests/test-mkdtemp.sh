#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
cd "$root"
parent=${TMPDIR:-/tmp}
one=$(sh tools/mkdtemp.sh "$parent" zov-test)
two=
trap 'rm -rf "$one" "$two"' 0
trap 'exit 1' HUP INT TERM
two=$(sh tools/mkdtemp.sh "$parent" zov-test)

[ "$one" != "$two" ]
[ -d "$one" ]
[ -d "$two" ]
printf '%s\n' 'temporary directory helper passed'
