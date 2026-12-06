#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

build_make=$1
use_tcc=$2
host_os=$3
host_arch=$4
target=$5
tcc_make=$6
goal=$7
shift 7

case $goal in
    clean) exec "$build_make" -f tools/compiler.mk "$@" clean ;;
esac

host_os=${host_os:-$(uname -s)}
host_arch=${host_arch:-$(uname -m)}
exeext=
case ${OS-}:$host_os in
    Windows_NT:*|*:MINGW*|*:MSYS*|*:CYGWIN*) os=windows; exeext=.exe ;;
    *:Darwin) os=macos ;;
    *) os=$(printf '%s\n' "$host_os" | tr '[:upper:]' '[:lower:]') ;;
esac
case $host_arch in
    amd64) host_arch=x86_64 ;;
    arm64) host_arch=aarch64 ;;
esac
target=${target:-$os-$host_arch}

if [ "$use_tcc" = auto ]; then
    case $os in
        windows|macos) use_tcc=0 ;;
        *) use_tcc=1 ;;
    esac
fi
tcc_dep=
tcc_cflags=
tcc_libs=
case $use_tcc in
    0) ;;
    1)
        tcc_dep=.tcc-built
        tcc_cflags='-DUSE_LIBTCC -Ivendor/tinycc'
        tcc_libs='vendor/tinycc/libtcc.a -lpthread'
        if [ "$os" = linux ]; then
            tcc_libs="$tcc_libs -ldl"
        fi
        if [ -z "$tcc_make" ]; then
            if command -v gmake >/dev/null 2>&1; then
                tcc_make=gmake
            else
                tcc_make=make
            fi
        fi
        ;;
    *) printf '%s\n' 'USE_LIBTCC must be auto, 0 or 1.' >&2; exit 2 ;;
esac

case $goal in
    build) goal=zov$exeext ;;
    alias) goal=zovc$exeext ;;
    zovc-bootstrap) goal=zovc-bootstrap$exeext ;;
esac

exec "$build_make" -f tools/compiler.mk \
    "EXEEXT=$exeext" "PLATFORM_TARGET=$target" "VENDOR_MAKE=$tcc_make" \
    "TCC_DEP=$tcc_dep" "TCC_CFLAGS=$tcc_cflags" "TCC_LIBS=$tcc_libs" \
    "HOST_PROFILE=$os-$host_arch-$use_tcc" "$@" "$goal"
