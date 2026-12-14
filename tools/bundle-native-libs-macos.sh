#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Collect non-Apple dylibs and rewrite a staged Mach-O executable.
set -eu

if [ "$#" -ne 2 ]; then
    printf '%s\n' "usage: $0 <staged-executable> <destination-lib-dir>" >&2
    exit 2
fi
executable=$1
destination=$2
[ -f "$executable" ] || { printf '%s\n' "Executable not found: $executable" >&2; exit 1; }
for tool in otool install_name_tool lipo python3; do
    command -v "$tool" >/dev/null 2>&1 || {
        printf '%s\n' "Required macOS tool not found: $tool" >&2
        exit 1
    }
done

realpath_of()
{
    python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$1"
}

is_apple_path()
{
    case $1 in
        /usr/lib/*|/System/Library/*) return 0 ;;
        *) return 1 ;;
    esac
}

list_rpaths()
(
    commands=$(otool -arch "$architecture" -l "$1")
    printf '%s\n' "$commands" | awk '
        $1 == "cmd" && $2 == "LC_RPATH" { want_path=1; next }
        want_path && $1 == "path" {
            sub(/^[[:space:]]*path[[:space:]]*/, "")
            sub(/[[:space:]]*\(offset [0-9]+\)$/, "")
            print
            want_path=0
        }
        want_path && $1 == "cmd" { want_path=0 }
    '
)

expand_rpath()
{
    case $1 in
        @loader_path) dirname "$2" ;;
        @loader_path/*) printf '%s/%s\n' "$(dirname "$2")" "${1#@loader_path/}" ;;
        @executable_path) printf '%s\n' "$source_dir" ;;
        @executable_path/*) printf '%s/%s\n' "$source_dir" "${1#@executable_path/}" ;;
        *) printf '%s\n' "$1" ;;
    esac
}

resolve_rpath()
(
    suffix=$1
    owner=$2
    shift 2
    for runpaths do
        while IFS= read -r path; do
            [ -n "$path" ] || continue
            candidate=$(expand_rpath "$path" "$owner")/$suffix
            if [ -f "$candidate" ]; then
                realpath_of "$candidate"
                exit
            fi
        done < "$runpaths"
        owner=$source_executable
    done
    exit 1
)

resolve_dependency()
(
    name=$1
    owner=$2
    case $name in
        /*) candidate=$name ;;
        @loader_path/*|@executable_path/*) candidate=$(expand_rpath "$name" "$owner") ;;
        @rpath/*) resolve_rpath "${name#@rpath/}" "$owner" "$temporary/source-rpaths" "$temporary/executable-rpaths"; exit ;;
        *) resolve_rpath "$name" "$owner" "$temporary/source-rpaths" "$temporary/executable-rpaths"; exit ;;
    esac
    [ -f "$candidate" ] && realpath_of "$candidate"
)

rewrite_rpaths()
(
    binary=$1
    wanted=$2
    found=0
    list_rpaths "$binary" > "$temporary/staged-rpaths"
    while IFS= read -r rpath; do
        [ -n "$rpath" ] || continue
        if [ "$rpath" = "$wanted" ]; then
            found=1
        elif ! is_apple_path "$rpath"; then
            install_name_tool -delete_rpath "$rpath" "$binary"
        fi
    done < "$temporary/staged-rpaths"
    [ "$found" = 1 ] || install_name_tool -add_rpath "$wanted" "$binary"
)

source_executable=$(realpath_of "${ZOV_BUNDLE_SOURCE:-$executable}")
source_dir=$(dirname "$source_executable")
architecture=$(lipo -archs "$source_executable")
case $architecture in
    ''|*' '*)
        printf '%s\n' "Expected one executable architecture, got '$architecture'." >&2
        exit 1
        ;;
esac
mkdir -p "$destination"
temporary=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" ".zov-dylib-bundle")
trap 'rm -rf "$temporary"' 0
trap 'exit 1' HUP INT TERM
tab=$(printf '\t')
queue=$temporary/libraries
: > "$queue"
list_rpaths "$source_executable" > "$temporary/executable-rpaths"

collect_dependencies()
(
    owner=$1
    staged=$2
    image_id=
    if [ "$owner" != "$source_executable" ]; then
        identities=$(otool -arch "$architecture" -D "$owner")
        image_id=$(printf '%s\n' "$identities" | sed -n '2p')
    fi
    commands=$(otool -arch "$architecture" -L "$owner")
    printf '%s\n' "$commands" |
        sed '1d; s/^[[:space:]]*//; s/ (compatibility version.*$//' > "$temporary/dependencies"
    list_rpaths "$owner" > "$temporary/source-rpaths"
    while IFS= read -r dependency; do
        [ -n "$dependency" ] && [ "$dependency" != "$image_id" ] || continue
        is_apple_path "$dependency" && continue
        if ! resolved=$(resolve_dependency "$dependency" "$owner"); then
            printf '%s\n' "Cannot resolve non-system dependency '$dependency' from '$owner'." >&2
            exit 1
        fi
        is_apple_path "$resolved" && continue

        name=${resolved##*/}
        destination_file=$destination/$name
        existing=$(awk -F "$tab" -v name="$name" '$1 == name { print $2; exit }' "$queue")
        if [ -n "$existing" ]; then
            if [ "$existing" != "$resolved" ]; then
                printf '%s\n' "Dylib basename collision: '$existing' and '$resolved'." >&2
                exit 1
            fi
        else
            if [ -e "$destination_file" ]; then
                printf '%s\n' "Refusing to overwrite bundled library: $destination_file" >&2
                exit 1
            fi
            lipo "$resolved" -verify_arch "$architecture"
            cp -L "$resolved" "$destination_file"
            chmod u+w "$destination_file"
            printf '%s\t%s\n' "$name" "$resolved" >> "$queue"
        fi
        replacement=@rpath/$name
        [ "$dependency" = "$replacement" ] ||
            install_name_tool -change "$dependency" "$replacement" "$staged"
    done < "$temporary/dependencies"
)

collect_dependencies "$source_executable" "$executable"
index=1
while :; do
    entry=$(sed -n "${index}p" "$queue")
    [ -n "$entry" ] || break
    name=${entry%%"$tab"*}
    original=${entry#*"$tab"}
    staged=$destination/$name
    collect_dependencies "$original" "$staged"
    install_name_tool -id "@rpath/$name" "$staged"
    rewrite_rpaths "$staged" @loader_path
    index=$((index + 1))
done
rewrite_rpaths "$executable" "${ZOV_BUNDLE_EXEC_RPATH:-@loader_path/../lib/zov}"
if [ -n "${ZOV_BUNDLE_MANIFEST:-}" ]; then
    cat "$queue" >> "$ZOV_BUNDLE_MANIFEST"
fi
printf '%s\n' "Bundled $((index - 1)) dylib(s) into $destination"
