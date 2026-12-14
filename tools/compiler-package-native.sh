#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

os=$1
source=$2
stage=$3
executable=$stage/bin/${source##*/}
mkdir -p "$stage/bin"
manifest=$stage/libraries
: > "$manifest"
export ZOV_BUNDLE_MANIFEST=$manifest

cp "$source" "$executable"
chmod 755 "$executable"
library_dir=$stage/bin/.zov-native

case $os in
    macos)
        # Resolve @loader_path relative to the untouched build executable.
        ZOV_BUNDLE_SOURCE=$source ZOV_BUNDLE_EXEC_RPATH=@loader_path/.zov-native \
            sh tools/bundle-native-libs-macos.sh "$executable" "$library_dir"
        # install_name_tool invalidates any input signature. An ad hoc
        # signature lets the local binaries load on Apple Silicon.
        for binary in "$library_dir"/* "$executable"; do
            [ -f "$binary" ] || continue
            codesign --force --sign - "$binary"
        done
        ;;
    linux|freebsd)
        command -v patchelf >/dev/null 2>&1 || {
            printf '%s\n' "Native $os packaging requires patchelf." >&2
            exit 1
        }
        sh tools/bundle-native-libs-posix.sh "$source" "$library_dir"
        # An executable's DT_RUNPATH applies only to its direct dependencies.
        # Give every copied library its own path to its adjacent dependencies.
        for binary in "$library_dir"/* "$executable"; do
            [ -L "$binary" ] && continue
            [ -f "$binary" ] || continue
            needed=$(patchelf --print-needed "$binary")
            case $needed in
                */*)
                    printf '%s\n' "Path-qualified ELF dependencies cannot be relocated: $binary" >&2
                    exit 1
                    ;;
            esac
            case $binary in
                "$executable") loader_path='$ORIGIN/.zov-native' ;;
                *) loader_path='$ORIGIN' ;;
            esac
            chmod u+w "$binary"
            patchelf --set-rpath "$loader_path" "$binary"
        done
        ;;
    windows)
        OBJDUMP=${OBJDUMP:-objdump} sh tools/bundle-native-libs-windows.sh "$executable" "$stage/bin"
        ;;
    *)
        printf '%s\n' "Native package distribution is unsupported on $os." >&2
        exit 1
        ;;
esac

sh tools/bundle-native-notices.sh "$manifest" "$stage/notices"
