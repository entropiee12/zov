#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
helper=$script_dir/tools/bundle-native-libs-posix.sh
temporary=$(mktemp -d "${TMPDIR:-/tmp}/zov-bundle-test.XXXXXXXX")
trap 'rm -rf "$temporary"' 0
trap 'exit 1' HUP INT TERM

fixture=$temporary/fixture
bin=$temporary/bin
destination=$temporary/package/lib/zov
mkdir -p "$fixture" "$bin"
: > "$fixture/zov"
: > "$fixture/libalpha.so.1.2"
: > "$fixture/libbeta.so.2.0"
: > "$fixture/libc.so.6"
: > "$fixture/libm.so.6"

cat > "$bin/uname" <<'EOF'
#!/bin/sh
printf '%s\n' Linux
EOF
cat > "$bin/ldd" <<'EOF'
#!/bin/sh
case ${FAIL_UNRESOLVED:-0}:$(basename "$1") in
    1:zov)
        printf '%s\n' 'libmissing.so.9 => not found'
        ;;
    *:zov)
        printf 'libalpha.so.1 => %s (0x1)\n' "$FIXTURE/libalpha.so.1.2"
        printf 'libc.so.6 => %s (0x2)\n' "$FIXTURE/libc.so.6"
        ;;
    *:libalpha.so.1.2)
        printf 'libbeta.so.2 => %s (0x3)\n' "$FIXTURE/libbeta.so.2.0"
        printf 'libm.so.6 => %s (0x4)\n' "$FIXTURE/libm.so.6"
        ;;
    *:libbeta.so.2.0)
        :
        ;;
    *)
        printf 'unexpected ldd target: %s\n' "$1" >&2
        exit 1
        ;;
esac
EOF
chmod +x "$bin/uname" "$bin/ldd"

PATH=$bin:$PATH FIXTURE=$fixture "$helper" "$fixture/zov" "$destination"
[ -f "$destination/libalpha.so.1.2" ]
[ -f "$destination/libbeta.so.2.0" ]
[ -L "$destination/libalpha.so.1" ]
[ "$(readlink "$destination/libalpha.so.1")" = libalpha.so.1.2 ]
[ -L "$destination/libbeta.so.2" ]
[ "$(readlink "$destination/libbeta.so.2")" = libbeta.so.2.0 ]
[ ! -e "$destination/libc.so.6" ]
[ ! -e "$destination/libm.so.6" ]

if PATH=$bin:$PATH FIXTURE=$fixture FAIL_UNRESOLVED=1 \
    "$helper" "$fixture/zov" "$temporary/unresolved/lib" 2>"$temporary/error"; then
    printf '%s\n' 'expected unresolved dependency to fail' >&2
    exit 1
fi
if ! grep -q 'Unresolved shared library' "$temporary/error"; then
    cat "$temporary/error" >&2
    printf '%s\n' 'unresolved dependency failure was not reported' >&2
    exit 1
fi

printf '%s\n' 'POSIX native library bundler fixtures passed'
