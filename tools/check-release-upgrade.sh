#!/bin/sh
# Verify upgrading a stable release archive to a newly built archive.
set -eu

if [ "$#" -ne 5 ]; then
    echo "usage: $0 <target> <previous-dist-dir> <current-dist-dir> <work-dir> <expected-version>" >&2
    exit 1
fi

target=$1
previous_dist=$2
current_dist=$3
work=$4
expected_version=$5
baseline_tag=v0.10.0
baseline_version=${baseline_tag#v}

case "$target" in
    linux-x86_64|macos-aarch64) ;;
    *)
        echo "error: no stable upgrade baseline is configured for '$target'" >&2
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
if [ "$work" = "/" ] || [ -e "$work" ] || [ -L "$work" ]; then
    echo "error: work directory must be a new, non-root path: '$work'" >&2
    exit 1
fi

archive="zov-${target}.tar.gz"
old_archive="$previous_dist/$archive"
new_archive="$current_dist/$archive"
if [ ! -f "$old_archive" ] || [ ! -f "$previous_dist/SHA256SUMS" ]; then
    echo "error: previous archive or SHA256SUMS is missing for $target" >&2
    exit 1
fi
if [ ! -f "$new_archive" ]; then
    echo "error: current release archive is missing: $new_archive" >&2
    exit 1
fi

# The release manifest includes several assets; verify exactly this archive.
checksum_line=$(awk -v name="$archive" '$2 == name { count++; line = $0 }
    END { if (count != 1) exit 1; print line }' "$previous_dist/SHA256SUMS") || {
    echo "error: expected exactly one checksum entry for $archive" >&2
    exit 1
}
if command -v sha256sum >/dev/null 2>&1; then
    printf '%s\n' "$checksum_line" | (cd "$previous_dist" && sha256sum -c -)
elif command -v shasum >/dev/null 2>&1; then
    printf '%s\n' "$checksum_line" | (cd "$previous_dist" && shasum -a 256 -c -)
else
    echo "error: sha256sum or shasum is required to verify the previous archive" >&2
    exit 1
fi

mkdir -p "$work/home/.zov" "$work/prefix"
current_staging="$work/current-dist"
mkdir -p "$current_staging"
cp "$new_archive" "$current_staging/$archive"
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$current_staging" && sha256sum "$archive" > SHA256SUMS)
else
    (cd "$current_staging" && shasum -a 256 "$archive" > SHA256SUMS)
fi
checksum_line=$(awk -v name="$archive" '$2 == name { count++; line = $0 }
    END { if (count != 1) exit 1; print line }' "$current_staging/SHA256SUMS") || {
    echo "error: could not create a current archive checksum for $archive" >&2
    exit 1
}
if command -v sha256sum >/dev/null 2>&1; then
    printf '%s\n' "$checksum_line" | (cd "$current_staging" && sha256sum -c -)
else
    printf '%s\n' "$checksum_line" | (cd "$current_staging" && shasum -a 256 -c -)
fi
sentinel="$work/home/.zov/ent17-upgrade-sentinel"
printf '%s\n' 'preserve this user data' > "$sentinel"

./install.sh --from-dir "$previous_dist" --prefix "$work/prefix"
prefix=$work/prefix
run_clean() {
    env -i PATH="$prefix/bin:/usr/bin:/bin" HOME="$work/home" \
        ZOV_HOME="$work/home/.zov" LC_ALL=C "$@"
}

old_version=$(run_clean zovc --version)
if [ "$old_version" != "zovc $baseline_version" ]; then
    echo "error: expected baseline zovc $baseline_version, got '$old_version'" >&2
    exit 1
fi
test "$(cat "$sentinel")" = 'preserve this user data'

./install.sh --from-dir "$current_staging" --prefix "$prefix"
new_version=$(run_clean zovc --version)
if [ "$new_version" != "zovc $expected_version" ]; then
    echo "error: expected upgraded compiler zovc $expected_version, got '$new_version'" >&2
    exit 1
fi
test "$(run_clean zov --version)" = "zov $expected_version"
test "$(cat "$sentinel")" = 'preserve this user data'

cat > "$work/hello.zov" <<'EOF'
use std::io;

export fn main() i32 = {
    io::println("Hello, World!");
    return 0;
};
EOF

(
    cd "$work"
    run_clean zovc hello.zov -o hello
    output=$(run_clean ./hello)
    if [ "$output" != 'Hello, World!' ]; then
        echo "error: unexpected Hello World output after upgrade: '$output'" >&2
        exit 1
    fi
)
test "$(cat "$sentinel")" = 'preserve this user data'

printf 'PASS: %s upgrade from %s to %s; user-home data preserved\n' \
    "$target" "$baseline_tag" "$expected_version"
