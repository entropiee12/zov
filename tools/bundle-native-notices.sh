#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

manifest=$1
destination=$2
tab=$(printf '\t')
mkdir -p "$destination"

copy_notices()
(
    source_dir=$1
    output_dir=$2
    copied=0
    for notice in "$source_dir"/LICENSE* "$source_dir"/LICENCE* \
            "$source_dir"/COPYING* "$source_dir"/COPYRIGHT* \
            "$source_dir"/NOTICE* "$source_dir"/copyright; do
        [ -s "$notice" ] && [ -f "$notice" ] || continue
        cp -L "$notice" "$output_dir/${notice##*/}"
        chmod 644 "$output_dir/${notice##*/}"
        copied=1
    done
    [ "$copied" = 1 ]
)

copy_debian_common_licenses()
(
    copyright=$1/copyright
    output_dir=$2
    # Debian copyright files can refer to a canonical text instead of
    # including a copy. Retain the referred file alongside the notices.
    sed -n 's@.*[/]usr/share/common-licenses/\([A-Za-z0-9.+_-][A-Za-z0-9.+_-]*\).*@\1@p' "$copyright" |
        sort -u | while IFS= read -r license; do
            common=/usr/share/common-licenses/$license
            [ -f "$common" ] || continue
            cp -L "$common" "$output_dir/$license"
            chmod 644 "$output_dir/$license"
        done
)

while IFS="$tab" read -r name source; do
    output_dir=$destination/$name
    mkdir -p "$output_dir"
    if [ -n "${ZOV_NATIVE_NOTICE_DIR:-}" ] &&
            copy_notices "$ZOV_NATIVE_NOTICE_DIR/$name" "$output_dir"; then
        continue
    fi

    # A Homebrew keg keeps its upstream notices next to the install receipt.
    keg=$(dirname "$(dirname "$source")")
    if [ -f "$keg/INSTALL_RECEIPT.json" ] && copy_notices "$keg" "$output_dir"; then
        continue
    fi

    # Debian records upstream copyright and license notices in package docs.
    if command -v dpkg-query >/dev/null 2>&1; then
        ownership=$(dpkg-query -S "$source" 2>/dev/null || :)
        if [ -z "$ownership" ]; then
            case $source in
                /usr/lib/*) ownership=$(dpkg-query -S "${source#/usr}" 2>/dev/null || :) ;;
            esac
        fi
        package=${ownership%%: /*}
        package_doc=/usr/share/doc/${package%%:*}
        if [ -n "$package" ] && copy_notices "$package_doc" "$output_dir"; then
            copy_debian_common_licenses "$package_doc" "$output_dir"
            continue
        fi
    fi

    if command -v pacman >/dev/null 2>&1; then
        package=$(pacman -Qqo "$source" 2>/dev/null || :)
        if [ -n "$package" ] &&
                copy_notices "${MINGW_PREFIX:-}/share/licenses/$package" "$output_dir"; then
            continue
        fi
        # MSYS2 commonly uses the upstream name for the license directory.
        upstream=$package
        if [ -n "${MINGW_PACKAGE_PREFIX:-}" ]; then
            upstream=${package#"$MINGW_PACKAGE_PREFIX"-}
        fi
        if [ -n "$upstream" ] &&
                copy_notices "${MINGW_PREFIX:-}/share/licenses/$upstream" "$output_dir"; then
            continue
        fi
    fi

    if command -v rpm >/dev/null 2>&1; then
        package=$(rpm -qf --qf '%{NAME}' "$source" 2>/dev/null) || package=
        if [ -n "$package" ] && copy_notices "/usr/share/licenses/$package" "$output_dir"; then
            continue
        fi
    fi

    if [ "$(uname -s)" = FreeBSD ] && command -v pkg >/dev/null 2>&1; then
        package=$(pkg which -q "$source" 2>/dev/null || :)
        if [ -n "$package" ] &&
                copy_notices "/usr/local/share/licenses/$package" "$output_dir"; then
            continue
        fi
    fi

    printf '%s\n' "License notices for $name ($source) are required in ZOV_NATIVE_NOTICE_DIR/$name." >&2
    exit 1
done < "$manifest"
