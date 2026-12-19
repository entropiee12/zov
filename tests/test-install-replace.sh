#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
cd "$root"
work=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" zov-install-replace-test)
trap 'rm -rf "$work"' 0
trap 'exit 1' HUP INT TERM

case $(uname -s) in
    Linux) os=linux ;;
    Darwin) os=macos ;;
    FreeBSD) os=freebsd ;;
    *) echo "unsupported installer test host" >&2; exit 1 ;;
esac
case $(uname -m) in
    x86_64|amd64) arch=x86_64 ;;
    aarch64|arm64) arch=aarch64 ;;
    *) echo "unsupported installer test architecture" >&2; exit 1 ;;
esac

archive=zov-$os-$arch.tar.gz
tree=$work/tree
dist=$work/dist
prefix="$work/prefix with spaces"
mkdir -p "$tree/bin/.zov-native" "$tree/lib/std" "$dist"
ln -s zov "$tree/bin/zovc"
ln -s libtest.1.dylib "$tree/bin/.zov-native/libtest.dylib"

make_archive()
{
    version=$1
    printf '#!/bin/sh\nprintf "%%s\\n" "%s"\n' "$version" > "$tree/bin/zov"
    chmod 755 "$tree/bin/zov"
    printf '%s\n' "$version" > "$tree/bin/.zov-native/libtest.1.dylib"
    printf '%s\n' "$version" > "$tree/lib/std/example.zov"
    tar -cf "$work/archive.tar" -C "$tree" .
    gzip -c "$work/archive.tar" > "$dist/$archive"
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$dist" && sha256sum "$archive" > SHA256SUMS)
    elif command -v shasum >/dev/null 2>&1; then
        (cd "$dist" && shasum -a 256 "$archive" > SHA256SUMS)
    else
        (cd "$dist" && printf '%s  %s\n' "$(sha256 -q "$archive")" "$archive" > SHA256SUMS)
    fi
}

make_archive old
./install.sh --from-dir "$dist" --prefix "$prefix"
test "$("$prefix/bin/zovc")" = old
ln "$prefix/bin/zov" "$work/old-zov"
ln "$prefix/bin/.zov-native/libtest.1.dylib" "$work/old-library"
printf '%s\n' 'keep user data' > "$prefix/lib/std/user.zov"
printf '%s\n' 'keep external data' > "$work/user-file"
ln -s "$work/user-file" "$prefix/bin/user-link"

make_archive new
./install.sh --from-dir "$dist" --prefix "$prefix"
test "$("$prefix/bin/zov")" = new
test "$("$prefix/bin/zovc")" = new
test "$(readlink "$prefix/bin/zovc")" = zov
test "$(readlink "$prefix/bin/.zov-native/libtest.dylib")" = libtest.1.dylib
test "$("$work/old-zov")" = old
test "$(cat "$work/old-library")" = old
test "$(cat "$prefix/bin/.zov-native/libtest.1.dylib")" = new
test "$(cat "$prefix/lib/std/user.zov")" = 'keep user data'
test "$(readlink "$prefix/bin/user-link")" = "$work/user-file"
test ! -e "$prefix/archive.tar"

# Replacing a destination symlink must leave its target untouched.
rm "$prefix/bin/zov" "$prefix/bin/zovc"
ln -s "$work/user-file" "$prefix/bin/zov"
ln -s "$work/user-file" "$prefix/bin/zovc"
./install.sh --from-dir "$dist" --prefix "$prefix"
test ! -L "$prefix/bin/zov"
test "$(readlink "$prefix/bin/zovc")" = zov
test "$(cat "$work/user-file")" = 'keep external data'
test "$("$prefix/bin/zovc")" = new

# A nested destination directory symlink must not redirect the install.
mv "$prefix/lib/std" "$work/saved-std"
mkdir "$work/external-std"
printf '%s\n' 'keep external directory data' > "$work/external-std/example.zov"
ln -s "$work/external-std" "$prefix/lib/std"
if ./install.sh --from-dir "$dist" --prefix "$prefix" >"$work/symlink.log" 2>&1; then
    echo "installer followed a nested directory symlink" >&2
    exit 1
fi
test "$(readlink "$prefix/lib/std")" = "$work/external-std"
test "$(cat "$work/external-std/example.zov")" = 'keep external directory data'
rm "$prefix/lib/std"
mv "$work/saved-std" "$prefix/lib/std"

# An explicitly selected prefix may itself be a symlink.
ln -s "$prefix" "$work/prefix-alias"
./install.sh --from-dir "$dist" --prefix "$work/prefix-alias"
test "$(readlink "$work/prefix-alias")" = "$prefix"
test "$("$prefix/bin/zovc")" = new

# A directory at a file's destination must never receive the file.
rm "$prefix/bin/zov"
mkdir "$prefix/bin/zov"
printf '%s\n' 'keep directory data' > "$prefix/bin/zov/user-file"
if ./install.sh --from-dir "$dist" --prefix "$prefix" >"$work/collision.log" 2>&1; then
    echo "installer accepted a directory in place of the executable" >&2
    exit 1
fi
test "$(cat "$prefix/bin/zov/user-file")" = 'keep directory data'
test ! -e "$prefix/bin/zov/zov"

# Exercise the sudo branch without requesting administrator privileges.
sudo_prefix="$work/sudo prefix"
mkdir "$sudo_prefix" "$work/fake-bin"
chmod 555 "$sudo_prefix"
if [ ! -w "$sudo_prefix" ]; then
    cat > "$work/fake-bin/sudo" <<'EOF'
#!/bin/sh
printf '%s\n' "$1" >> "$ZOV_TEST_SUDO_LOG"
chmod u+w "$ZOV_TEST_SUDO_PREFIX"
exec "$@"
EOF
    chmod 755 "$work/fake-bin/sudo"
    ZOV_TEST_SUDO_LOG="$work/sudo.log" ZOV_TEST_SUDO_PREFIX="$sudo_prefix" \
        PATH="$work/fake-bin:$PATH" ./install.sh --from-dir "$dist" --prefix "$sudo_prefix"
    test -s "$work/sudo.log"
    test "$("$sudo_prefix/bin/zovc")" = new
fi
chmod u+w "$sudo_prefix"

printf '%s\n' 'installer replacement passed'
