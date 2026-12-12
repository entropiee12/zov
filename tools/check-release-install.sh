#!/bin/sh
# Verify one packaged target through the public installer and a clean install.
set -eu

if [ "$#" -lt 3 ] || [ "$#" -gt 4 ]; then
    echo "usage: $0 <target> <dist-dir> <work-dir> [tinycc|system-cc]" >&2
    exit 1
fi

target=$1
dist=$2
work=$3

case "$target" in
    linux-x86_64|linux-aarch64|macos-x86_64|macos-aarch64|freebsd-x86_64|netbsd-x86_64|openbsd-x86_64) ;;
    *)
        echo "error: unsupported release target '$target'" >&2
        exit 1
        ;;
esac
case "$work" in
    /*) ;;
    *)
        echo "error: work directory must be an absolute path: '$work'" >&2
        exit 1
        ;;
esac
if [ "$work" = "/" ]; then
    echo "error: refusing to use the filesystem root as the work directory" >&2
    exit 1
fi

archive="zov-${target}.tar.gz"
if [ ! -f "$dist/$archive" ]; then
    echo "error: expected release archive is missing: $dist/$archive" >&2
    exit 1
fi

rm -rf "$work"
mkdir -p "$work/home" "$work/prefix" "$work/dist"
cp "$dist/$archive" "$work/dist/$archive"

if command -v sha256sum >/dev/null 2>&1; then
    (cd "$work/dist" && sha256sum "$archive" > SHA256SUMS)
elif command -v shasum >/dev/null 2>&1; then
    (cd "$work/dist" && shasum -a 256 "$archive" > SHA256SUMS)
elif command -v sha256 >/dev/null 2>&1; then
    digest=$(sha256 -q "$work/dist/$archive")
    printf '%s  %s\n' "$digest" "$archive" > "$work/dist/SHA256SUMS"
else
    echo "error: a SHA-256 utility is required to verify release archives" >&2
    exit 1
fi

mkdir -p "$work/missing-manifest" "$work/mismatched-manifest" "$work/duplicate-entries"
cp "$work/dist/$archive" "$work/missing-manifest/$archive"
cp "$work/dist/$archive" "$work/mismatched-manifest/$archive"
cp "$work/dist/$archive" "$work/duplicate-entries/$archive"
mkdir -p "$work/missing-entry"
cp "$work/dist/$archive" "$work/missing-entry/$archive"
printf '%s  %s\n' "$(awk 'NR == 1 { print $1 }' "$work/dist/SHA256SUMS")" another-archive.tar.gz > "$work/missing-entry/SHA256SUMS"
awk -v name="$archive" 'NR == 1 { print $1 "  " name; print $1 "  " name }' "$work/dist/SHA256SUMS" > "$work/duplicate-entries/SHA256SUMS"
printf '%064d  %s\n' 0 "$archive" > "$work/mismatched-manifest/SHA256SUMS"
if ./install.sh --from-dir "$work/missing-manifest" --prefix "$work/missing-prefix" >"$work/missing-manifest.log" 2>&1; then
    echo "error: installer accepted an archive without SHA256SUMS" >&2
    exit 1
fi
if ! grep -q 'checksum manifest not found' "$work/missing-manifest.log"; then
    cat "$work/missing-manifest.log" >&2
    echo "error: installer rejected a missing manifest for an unexpected reason" >&2
    exit 1
fi
if ./install.sh --from-dir "$work/mismatched-manifest" --prefix "$work/mismatched-prefix" >"$work/mismatched-manifest.log" 2>&1; then
    echo "error: installer accepted an archive with a mismatched checksum" >&2
    exit 1
fi
if ! grep -q 'SHA-256 verification failed' "$work/mismatched-manifest.log"; then
    cat "$work/mismatched-manifest.log" >&2
    echo "error: installer rejected a mismatched checksum for an unexpected reason" >&2
    exit 1
fi
if ./install.sh --from-dir "$work/missing-entry" --prefix "$work/missing-entry-prefix" >"$work/missing-entry.log" 2>&1; then
    echo "error: installer accepted a manifest without the archive checksum entry" >&2
    exit 1
fi
if ! grep -q 'checksum entry for' "$work/missing-entry.log"; then
    cat "$work/missing-entry.log" >&2
    echo "error: installer rejected a missing checksum entry for an unexpected reason" >&2
    exit 1
fi
if ./install.sh --from-dir "$work/duplicate-entries" --prefix "$work/duplicate-prefix" >"$work/duplicate-entries.log" 2>&1; then
    echo "error: installer accepted duplicate checksum entries" >&2
    exit 1
fi
if ! grep -q 'checksum entry for' "$work/duplicate-entries.log"; then
    cat "$work/duplicate-entries.log" >&2
    echo "error: installer rejected duplicate checksum entries for an unexpected reason" >&2
    exit 1
fi

./install.sh --from-dir "$work/dist" --prefix "$work/prefix"

prefix=$work/prefix
test -x "$prefix/bin/zov"
test -L "$prefix/bin/zovc"
test "$(readlink "$prefix/bin/zovc")" = "zov"
test -f "$prefix/lib/std/io.zov"
test -f "$prefix/include/runtime/zov_rt.h"
test -f "$prefix/share/licenses/zov/LICENSE_GPLv3"
test -f "$prefix/share/licenses/zov/LICENSE_BSD-2"
test -f "$prefix/share/licenses/zov/LICENSE_CC-BY-4.0"
cmp -s LICENSES/GPL-3.0-only.txt "$prefix/share/licenses/zov/LICENSE_GPLv3"
cmp -s LICENSES/BSD-2-Clause.txt "$prefix/share/licenses/zov/LICENSE_BSD-2"
cmp -s LICENSES/CC-BY-4.0.txt "$prefix/share/licenses/zov/LICENSE_CC-BY-4.0"
backend=${4:-}
if [ -z "$backend" ]; then
    case "$target" in
        linux-*) backend=tinycc ;;
        *) backend=system-cc ;;
    esac
fi
case "$backend" in
    tinycc)
        test -f "$prefix/lib/zov/tinycc/libtcc1.a"
        test -f "$prefix/lib/zov/tinycc/include/stddef.h"
        test -f "$prefix/share/licenses/zov/tinycc/COPYING"
        ;;
    system-cc)
        test ! -e "$prefix/lib/zov/tinycc"
        ;;
    *)
        echo "error: unsupported release backend '$backend'" >&2
        exit 1
        ;;
esac

# Exercise the installed commands without inheriting a developer's Zov setup.
run_clean() {
    env -i PATH="$prefix/bin:/usr/bin:/bin" HOME="$work/home" LC_ALL=C "$@"
}

run_clean zovc --version
run_clean zov --version
run_clean zov pkg version
run_clean zovc pkg version

cat > "$work/hello.zov" <<'EOF'
use std::io;

export fn main() i32 = {
    io::println("Hello, World!");
    return 0;
};
EOF

hello=hello
(
    cd "$work"
    run_clean zovc hello.zov -o "$hello"
    output=$(run_clean "./$hello")
    if [ "$output" != "Hello, World!" ]; then
        echo "error: unexpected hello-world output: '$output'" >&2
        exit 1
    fi
)

printf 'PASS: %s archive, installer, clean commands, and hello world\n' "$target"
