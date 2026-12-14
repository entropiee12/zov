#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copy the non-system ELF dependency closure of a local Zov binary.
set -eu

usage()
{
    printf '%s\n' "usage: $0 <executable> <destination-lib-dir>" >&2
    exit 2
}

[ "$#" -eq 2 ] || usage
executable=$1
destination=$2
[ -f "$executable" ] || { printf '%s\n' "Missing executable: $executable" >&2; exit 1; }

platform=$(uname -s)
case $platform in
    Linux|FreeBSD) ;;
    *) printf '%s\n' "Unsupported POSIX library-bundle host: $platform" >&2; exit 2 ;;
esac

mkdir -p "$destination"
destination=$(cd "$destination" && pwd -P)
temporary=$(mktemp -d "${TMPDIR:-/tmp}/zov-bundle-libs.XXXXXXXX") || exit 1
trap 'rm -rf "$temporary"' 0
trap 'exit 1' HUP INT TERM

queue=$temporary/queue
seen=$temporary/seen
: > "$queue"
: > "$seen"

is_system_library()
{
    needed=$1
    path=$2
    if [ "$platform" = FreeBSD ]; then
        case $path in
            /lib/*|/usr/lib/*) return 0 ;;
        esac
        case $needed in
            libc.so.*|libm.so.*|libthr.so.*|libpthread.so.*|libdl.so.*|\
            librt.so.*|libutil.so.*|libexecinfo.so.*|libgcc_s.so.*|\
            libcxxrt.so.*|libunwind.so.*|libkvm.so.*|libmd.so.*|\
            libz.so.*|ld-elf.so.*|linux-vdso.so.*) return 0 ;;
        esac
    else
        case $needed in
            libc.so.*|libm.so.*|libpthread.so.*|libdl.so.*|librt.so.*|\
            libresolv.so.*|libutil.so.*|libanl.so.*|libgcc_s.so.*|\
            libcrypt.so.*|libnss_*.so.*|libc.musl-*.so.*|\
            ld-linux*.so.*|ld-musl*.so.*|linux-vdso.so.*) return 0 ;;
        esac
    fi
    return 1
}

read_dependencies()
{
    target=$1
    output=$temporary/ldd.out
    if ! LC_ALL=C ldd "$target" > "$output" 2>&1; then
        cat "$output" >&2
        printf '%s\n' "Could not inspect shared libraries for $target" >&2
        return 1
    fi

    while IFS= read -r line || [ -n "$line" ]; do
        case $line in
            *' => '*)
                needed=${line%% => *}
                remainder=${line#* => }
                case $remainder in
                    *' ('*) path=${remainder% (*} ;;
                    *) path=$remainder ;;
                esac
                needed=$(printf '%s' "$needed" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
                path=$(printf '%s' "$path" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
                case $needed in
                    ''|*/*|.|..)
                        printf '%s\n' "Invalid shared-library name reported by ldd: $needed" >&2
                        return 1
                        ;;
                esac
                if [ "$path" = "not found" ] || [ ! -f "$path" ]; then
                    printf '%s\n' "Unresolved shared library '$needed' required by $target" >&2
                    return 1
                fi
                if is_system_library "$needed" "$path"; then
                    continue
                fi

                resolved=$(realpath "$path") || {
                    printf '%s\n' "Cannot resolve shared library path: $path" >&2
                    return 1
                }
                canonical_name=${resolved##*/}
                staged=$destination/$canonical_name
                if [ -e "$staged" ]; then
                    if [ ! -f "$staged" ] || ! cmp -s "$resolved" "$staged"; then
                        printf '%s\n' "Conflicting shared library name: $canonical_name" >&2
                        return 1
                    fi
                else
                    cp -p "$resolved" "$staged"
                    if [ -n "${ZOV_BUNDLE_MANIFEST:-}" ]; then
                        printf '%s\t%s\n' "$canonical_name" "$resolved" >> "$ZOV_BUNDLE_MANIFEST"
                    fi
                fi

                if [ "$needed" != "$canonical_name" ]; then
                    alias=$destination/$needed
                    if [ -L "$alias" ]; then
                        [ "$(readlink "$alias")" = "$canonical_name" ] || {
                            printf '%s\n' "Conflicting SONAME alias: $needed" >&2
                            return 1
                        }
                    elif [ -e "$alias" ]; then
                        if [ ! -f "$alias" ] || ! cmp -s "$resolved" "$alias"; then
                            printf '%s\n' "Conflicting SONAME alias: $needed" >&2
                            return 1
                        fi
                    else
                        ln -s "$canonical_name" "$alias"
                    fi
                fi

                if ! grep -Fqx "$resolved" "$seen"; then
                    printf '%s\n' "$resolved" >> "$seen"
                    printf '%s\n' "$resolved" >> "$queue"
                fi
                ;;
            *'=> not found'*)
                printf '%s\n' "Unresolved shared-library dependency reported by ldd: $line" >&2
                return 1
                ;;
        esac
    done < "$output"
}

printf '%s\n' "$executable" >> "$queue"
index=1
while :; do
    target=$(sed -n "${index}p" "$queue")
    [ -n "$target" ] || break
    read_dependencies "$target"
    index=$((index + 1))
done

count=$(wc -l < "$seen" | tr -d ' ')
printf '%s\n' "Bundled $count non-system shared libraries in $destination"
