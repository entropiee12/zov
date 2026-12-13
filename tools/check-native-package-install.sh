#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

if [ "$#" -ne 1 ]; then
    printf '%s\n' "usage: $0 <installed-prefix>" >&2
    exit 2
fi
prefix=$(cd "$1" && pwd -P)
temporary=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" ".zov-native-check")
trap 'rm -rf "$temporary"' 0
trap 'exit 1' HUP INT TERM
mkdir "$temporary/home"
notices=$prefix/share/licenses/zov/native-pkg

case $(uname -s) in
    MINGW*|MSYS*|CYGWIN*)
        suffix=.exe
        system_path=/c/Windows/System32:/c/Windows:/usr/bin:/bin
        set -- "$prefix"/bin/*.[dD][lL][lL]
        ;;
    *)
        suffix=
        system_path=/usr/bin:/bin
        set -- "$prefix"/bin/.zov-native/*
        ;;
esac

check_library()
{
    library=$1
    case $(uname -s) in
        Darwin)
            otool -L "$library" | awk '
                NR > 1 && $1 !~ /^(@rpath\/|\/usr\/lib\/|\/System\/Library\/)/ { bad=1; print }
                END { exit bad }'
            codesign --verify "$library"
            ;;
        Linux|FreeBSD)
            case $library in
                "$prefix/bin/zov") expected='$ORIGIN/.zov-native' ;;
                *) expected='$ORIGIN' ;;
            esac
            [ "$(patchelf --print-rpath "$library")" = "$expected" ]
            ;;
    esac
}

count=0
for library do
    [ -L "$library" ] && continue
    [ -f "$library" ] || continue
    check_library "$library"
    for notice in "$notices/${library##*/}"/*; do
        [ -s "$notice" ] && [ -f "$notice" ] || {
            printf '%s\n' "Missing notices for $library" >&2
            exit 1
        }
    done
    count=$((count + 1))
done
[ "$count" -gt 0 ] || {
    printf '%s\n' "No bundled native dependencies under $prefix" >&2
    exit 1
}
check_library "$prefix/bin/zov$suffix"

run_clean()
{
    # Keep native Windows' OS directory variable when clearing the user's environment.
    env -i PATH="$prefix/bin:$system_path" HOME="$temporary/home" \
        LC_ALL=C SystemRoot="${SystemRoot:-${SYSTEMROOT:-C:\Windows}}" "$@"
}

cd "$temporary"
for executable in zov zovc; do
    run_clean "$prefix/bin/$executable$suffix" --version
    help=$(run_clean "$prefix/bin/$executable$suffix" pkg help)
    printf '%s\n' "$help" | grep -F -q 'alias for fetch'
done
printf '%s\n' "PASS: native package binaries and notices under $prefix"
