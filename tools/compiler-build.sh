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

native_pkg=${USE_NATIVE_PKG:-1}
native_pkg_test=${NATIVE_PKG_TEST:-0}
embedded_pkg_obj=build/pkg.o
native_objs=
native_flags=
native_libs=
case $goal:$native_pkg in
    build:1|alias:1)
        embedded_pkg_obj=
        if ! command -v pkg-config >/dev/null 2>&1; then
            printf '%s\n' 'native package manager builds require pkg-config (or pkgconf).' >&2
            exit 1
        fi
        if ! pkg-config --exists libgit2 libcurl; then
            printf '%s\n' 'native package manager builds require libgit2 and libcurl development packages.' >&2
            exit 1
        fi
        native_flags=$(pkg-config --cflags libgit2 libcurl)
        if [ "$native_pkg_test" = 1 ]; then
            native_flags="$native_flags -DZOV_PKG_TEST"
        elif [ "$native_pkg_test" != 0 ]; then
            printf '%s\n' 'NATIVE_PKG_TEST must be 0 or 1.' >&2; exit 2
        fi
        native_libs=$(pkg-config --libs libgit2 libcurl)
        if [ "$os" = macos ]; then
            native_libs="-Wl,-headerpad_max_install_names $native_libs"
        fi
        native_objs='pkg/cli.o pkg/git.o pkg/download.o pkg/integrity.o pkg/archive.o pkg/gzip.o pkg/tar_parse.o pkg/admin.o pkg/toolchain.o pkg/init_add.o pkg/project_cli.o pkg/build_run_cli.o'
        ;;
    *:0|*:1) ;;
    *) printf '%s\n' 'USE_NATIVE_PKG must be 0 or 1.' >&2; exit 2 ;;
esac

case $goal in
    build) goal=zov$exeext ;;
    alias) goal=zovc$exeext ;;
    zovc-bootstrap) goal=zovc-bootstrap$exeext ;;
esac

exec "$build_make" -f tools/compiler.mk \
    "PACKAGE_NATIVE=$native_pkg" "PACKAGE_OS=$os" "EXEEXT=$exeext" "PLATFORM_TARGET=$target" "VENDOR_MAKE=$tcc_make" \
    "TCC_DEP=$tcc_dep" "TCC_CFLAGS=$tcc_cflags" "TCC_LIBS=$tcc_libs" \
    "EMBEDDED_PKG_OBJ=$embedded_pkg_obj" \
    "NATIVE_PKG_OBJS=$native_objs" "NATIVE_PKG_CFLAGS=$native_flags" \
    "NATIVE_PKG_LIBS=$native_libs" "NATIVE_PKG_DEFINE=${native_objs:+-DZOV_NATIVE_PKG}" \
    "HOST_PROFILE=$os-$host_arch-$use_tcc-${native_objs:+native-pkg-bundle1}-${native_pkg_test}" "$@" "$goal"
