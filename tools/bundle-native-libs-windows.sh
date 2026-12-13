#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

usage()
{
    printf '%s\n' "usage: $0 <executable> <destination-bin>" >&2
    exit 2
}

[ "$#" -eq 2 ] || usage
executable=$1
destination=$2
prefix=${MINGW_PREFIX:-}
objdump=${OBJDUMP:-x86_64-w64-mingw32-objdump}
[ -n "$prefix" ] || { printf '%s\n' 'MINGW_PREFIX is required.' >&2; exit 2; }
[ -f "$executable" ] || { printf '%s\n' "Executable not found: $executable" >&2; exit 1; }
[ -d "$prefix/bin" ] || { printf '%s\n' "MinGW bin directory not found: $prefix/bin" >&2; exit 1; }
command -v "$objdump" >/dev/null 2>&1 || {
    printf '%s\n' "PE import inspector not found: $objdump" >&2
    exit 1
}
mkdir -p "$destination"
tmp=${TMPDIR:-/tmp}/zov-bundle-win-$$
if ! (umask 077 && mkdir "$tmp"); then
    printf '%s\n' "Cannot create temporary directory: $tmp" >&2
    exit 1
fi
trap 'rm -rf "$tmp"' 0
trap 'exit 1' HUP INT TERM

is_system_dll()
{
    name=$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')
    case $name in
        api-ms-win-*.dll|ext-ms-win-*.dll|kernel32.dll|kernelbase.dll|ntdll.dll|ucrtbase.dll|msvcrt.dll|api-ms-win-crt-*.dll|advapi32.dll|bcrypt.dll|bcryptprimitives.dll|cabinet.dll|cfgmgr32.dll|combase.dll|comctl32.dll|comdlg32.dll|crypt32.dll|dnsapi.dll|dwmapi.dll|gdi32.dll|gdi32full.dll|imagehlp.dll|iphlpapi.dll|kernel.appcore.dll|mpr.dll|mswsock.dll|netapi32.dll|normaliz.dll|ole32.dll|oleaut32.dll|powrprof.dll|psapi.dll|rpcrt4.dll|secur32.dll|setupapi.dll|shell32.dll|shlwapi.dll|user32.dll|userenv.dll|version.dll|winhttp.dll|wininet.dll|winmm.dll|wintrust.dll|ws2_32.dll|wldap32.dll|wow64.dll|wow64cpu.dll|wow64win.dll|windows.storage.dll)
            return 0
            ;;
    esac
    return 1
}

imports_for()
{
    binary=$1
    output=$2
    if ! "$objdump" -p "$binary" > "$tmp/objdump.out"; then
        printf '%s\n' "Cannot inspect PE imports: $binary" >&2
        return 1
    fi
    sed -n 's/^[[:space:]]*DLL Name:[[:space:]]*//p' "$tmp/objdump.out" > "$output"
}

printf '%s\n' "$executable" > "$tmp/queue"
: > "$tmp/visited"
index=1
while :; do
    binary=$(sed -n "${index}p" "$tmp/queue")
    [ -n "$binary" ] || break
    index=$((index + 1))
    imports_for "$binary" "$tmp/imports"
    while IFS= read -r dll; do
        [ -n "$dll" ] || continue
        case $dll in
            .|..|*/*|*\\*|*:*|*[!A-Za-z0-9_.+-]*)
                printf '%s\n' "Invalid PE DLL import name: '$dll'." >&2
                exit 1
                ;;
        esac
        normalized=$(printf '%s' "$dll" | tr '[:upper:]' '[:lower:]')
        grep -F -x "$normalized" "$tmp/visited" >/dev/null 2>&1 && continue
        printf '%s\n' "$normalized" >> "$tmp/visited"
        if is_system_dll "$dll"; then
            continue
        fi
        source=$prefix/bin/$dll
        if [ ! -f "$source" ]; then
            # Some toolchains preserve the original import's casing while
            # shipping a differently-cased filename. MinGW runs on a
            # case-insensitive Windows filesystem, but permit POSIX fixtures.
            source=
            for candidate in "$prefix"/bin/*; do
                [ -f "$candidate" ] || continue
                candidate_name=$(printf '%s' "${candidate##*/}" | tr '[:upper:]' '[:lower:]')
                if [ "$candidate_name" = "$normalized" ]; then
                    source=$candidate
                    break
                fi
            done
        fi
        if [ -z "$source" ] || [ ! -f "$source" ]; then
            printf '%s\n' "Unresolved non-system DLL import '$dll' from '$binary'." >&2
            exit 1
        fi
        destination_file=$destination/$dll
        cp -f "$source" "$destination_file"
        if [ -n "${ZOV_BUNDLE_MANIFEST:-}" ]; then
            printf '%s\t%s\n' "$dll" "$source" >> "$ZOV_BUNDLE_MANIFEST"
        fi
        printf '%s\n' "$destination_file" >> "$tmp/queue"
    done < "$tmp/imports"
done
