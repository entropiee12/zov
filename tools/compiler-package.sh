#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

copy_file()
(
    mode=$1
    source=$2
    destination=$3
    if [ -d "$destination" ]; then
        printf '%s\n' "Cannot install a file over directory $destination" >&2
        exit 1
    fi
    temporary_dir=$(sh tools/mkdtemp.sh "$(dirname "$destination")" ".zov-copy")
    temporary=$temporary_dir/file
    trap 'rm -rf "$temporary_dir"' 0
    trap 'exit 1' HUP INT TERM
    cp "$source" "$temporary"
    chmod "$mode" "$temporary"
    mv -f "$temporary" "$destination"
)

install_tree()
{
    bin=$1
    std=$2
    runtime=$3
    tcc_runtime=$4
    tcc_dep=$5
    native_licenses=$6

    executable=zov$exeext
    if [ "$native" = 1 ]; then
        executable=$bundle/bin/$executable
        mkdir -p "$bin" "$native_licenses"
        cp -R "$bundle/notices/." "$native_licenses/"
        if [ -n "$exeext" ]; then
            for library in "$bundle"/bin/*.[dD][lL][lL]; do
                [ -f "$library" ] || continue
                copy_file 755 "$library" "$bin/${library##*/}"
            done
        else
            mkdir -p "$bin/.zov-native"
            for library in "$bundle"/bin/.zov-native/*; do
                [ -f "$library" ] || continue
                destination=$bin/.zov-native/${library##*/}
                if [ -L "$library" ]; then
                    if [ -d "$destination" ]; then
                        printf '%s\n' "Cannot install a library alias over directory $destination" >&2
                        exit 1
                    fi
                    ln -sf "$(readlink "$library")" "$destination"
                else
                    copy_file 755 "$library" "$destination"
                fi
            done
        fi
    fi

    mkdir -p "$bin" "$std" "$runtime"
    copy_file 755 "$executable" "$bin/zov$exeext"
    if [ -n "$exeext" ]; then
        copy_file 755 "$executable" "$bin/zovc$exeext"
    else
        ln -sf zov "$bin/zovc"
    fi
    # Upgrade compatibility for the legacy alias. readlink is a host utility.
    if [ -L "$bin/sklad" ] && [ "$(readlink "$bin/sklad")" = zov ]; then
        rm "$bin/sklad"
    fi
    cp -R lib/std/. "$std/"
    cp -R runtime/. "$runtime/"

    if [ -n "$tcc_dep" ]; then
        mkdir -p "$tcc_runtime/include"
        copy_file 644 vendor/tinycc/libtcc1.a "$tcc_runtime/libtcc1.a"
        for header in vendor/tinycc/include/*.h vendor/tinycc/tcclib.h; do
            copy_file 644 "$header" "$tcc_runtime/include/${header##*/}"
        done
    fi
}

action=$1
exeext=$2
native=$3
os=$4
shift 4
bundle=
staging=
checksum_tmp=
archive_tmp=
cleanup()
{
    [ -z "$bundle" ] || rm -rf "$bundle"
    [ -z "$staging" ] || rm -rf "$staging"
    [ -z "$checksum_tmp" ] || rm -f "$checksum_tmp"
    [ -z "$archive_tmp" ] || rm -f "$archive_tmp" "$archive_tmp.gz"
}
trap cleanup 0
trap 'exit 1' HUP INT TERM
case $native in
    0) ;;
    1)
        bundle=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" ".zov-native-bundle")
        sh tools/compiler-package-native.sh "$os" "./zov$exeext" "$bundle"
        ;;
    *) printf '%s\n' "USE_NATIVE_PKG must be 0 or 1." >&2; exit 2 ;;
esac
case $action in
    install)
        install_tree "$@"
        printf '%s\n' "Zov installed to $1"
        ;;
    dist)
        dist=$1
        target=$2
        tcc_dep=$3
        mkdir -p "$dist"
        staging=$(sh tools/mkdtemp.sh "$dist" ".zov-stage")
        chmod 755 "$staging"
        checksum_tmp=$staging/SHA256SUMS.tmp
        install_tree "$staging/bin" "$staging/lib/std" \
            "$staging/include/runtime" "$staging/lib/zov/tinycc" "$tcc_dep" \
            "$staging/share/licenses/zov/native-pkg"
        licenses=$staging/share/licenses/zov
        mkdir -p "$licenses/LICENSES"
        # Read canonical files directly: Git may check out symlinks as plain
        # target-path text on hosts where core.symlinks is disabled.
        copy_file 644 LICENSES/GPL-3.0-only.txt "$licenses/LICENSE_GPLv3"
        copy_file 644 LICENSES/BSD-2-Clause.txt "$licenses/LICENSE_BSD-2"
        copy_file 644 LICENSES/CC-BY-4.0.txt "$licenses/LICENSE_CC-BY-4.0"
        copy_file 644 LICENSING.md "$licenses/LICENSING.md"
        copy_file 644 docs/licensing.md "$licenses/licensing-details.md"
        for license in LICENSES/*.txt LICENSES/README.md; do
            copy_file 644 "$license" "$licenses/LICENSES/${license##*/}"
        done
        if [ -n "$tcc_dep" ]; then
            mkdir -p "$licenses/tinycc"
            for license in COPYING RELICENSING; do
                copy_file 644 "vendor/tinycc/$license" "$licenses/tinycc/$license"
            done
        fi
        archive_tmp=$staging.tar
        (
            cd "$staging"
            tar -cf - .
        ) > "$archive_tmp"
        gzip -n "$archive_tmp"
        archive=$dist/zov-$target.tar.gz
        rm -f "$dist/SHA256SUMS"
        mv -f "$archive_tmp.gz" "$archive"

        if command -v sha256sum >/dev/null 2>&1; then
            (cd "$dist" && sha256sum "zov-$target.tar.gz") > "$checksum_tmp"
        elif command -v shasum >/dev/null 2>&1; then
            (cd "$dist" && shasum -a 256 "zov-$target.tar.gz") > "$checksum_tmp"
        elif command -v sha256 >/dev/null 2>&1; then
            digest=$(sha256 -q "$archive")
            printf '%s  %s\n' "$digest" "zov-$target.tar.gz" > "$checksum_tmp"
        else
            printf '%s\n' "A SHA-256 utility (sha256sum, shasum, or sha256) is required to package releases." >&2
            exit 1
        fi
        mv -f "$checksum_tmp" "$dist/SHA256SUMS"
        printf '%s\n' "Created $dist/zov-$target.tar.gz"
        ;;
    *) exit 2 ;;
esac
