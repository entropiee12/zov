#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

zovc=$1
tmp=$2/hosted-io
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
case "$zovc" in
    /*) ;;
    *) zovc=$(CDPATH='' cd -- "$(dirname -- "$zovc")" && pwd)/$(basename -- "$zovc") ;;
esac
cc=${CC:-cc}
sanitizer_cc=${3:-}
mkdir -p "$tmp"
tmp=$(CDPATH='' cd -- "$tmp" && pwd)
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic "$root/tests/hosted_child.c" -o "$tmp/child app.exe"
{
    printf '\ncrlf\r\n'
    awk 'BEGIN { for (i = 0; i < 4097; i++) printf "x" }'
} > "$tmp/input"

# As entry modules, these functions have no module prefix. Their C names
# must remain distinct from the private host adapter names.
for module in fs env; do
    "$zovc" --test "$root/lib/std/$module.zov" -o "$tmp/test-$module.exe"
done

for mode in debug release; do
    flags=
    if [ "$mode" = release ]; then flags=--release; fi
    mkdir -p "$tmp/$mode"
    (
        cd "$tmp/$mode"
        "$zovc" $flags "$root/tests/hosted_io.zov" -o hosted-io
        ./hosted-io < ../input
        "$zovc" $flags --emit-c "$root/tests/hosted_io.zov" > hosted_generated.h
        "$cc" -std=c99 -Wall -Wextra -Werror -pedantic -I. -I"$root/lib/std" \
            "$root/tests/hosted_file_failures.c" -o hosted-failures
        ./hosted-failures
        "$zovc" $flags "$root/tests/hosted_platform.zov" -o hosted-platform
        ./hosted-platform "../child app.exe"

        # Compare generated math with the host library. Simulate both CRT
        # random-source widths even when this host implements only one.
        "$zovc" $flags --emit-c "$root/tests/19_std_math_and_separators.zov" > math_generated.h
        for rand_max in 32767 2147483647; do
            "$cc" -std=c99 -Wall -Wextra -Werror -pedantic -I. -DTEST_RAND_MAX=$rand_max \
                "$root/tests/math_contract.c" -lm -o math-contract
            ./math-contract
        done

        # Reuse the compiler selected by the optional sanitizer sweep.
        if [ -n "$sanitizer_cc" ]; then
            set -- -std=c99 -O1 -g -fsanitize=address,undefined \
                -fno-omit-frame-pointer -fno-sanitize-recover=all -I. -I"$root/lib/std"
            "$sanitizer_cc" "$@" -x c hosted_generated.h -o san-io
            ./san-io < ../input
            "$sanitizer_cc" "$@" "$root/tests/hosted_file_failures.c" -o san-failures
            ./san-failures
            "$zovc" $flags --emit-c "$root/tests/hosted_platform.zov" > platform.c
            "$sanitizer_cc" "$@" platform.c -o san-platform
            ./san-platform "../child app.exe"
            "$sanitizer_cc" "$@" -DTEST_RAND_MAX=32767 "$root/tests/math_contract.c" -lm -o san-math
            ./san-math
        fi
    )
done
