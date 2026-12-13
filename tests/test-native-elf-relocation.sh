#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

case $(uname -s) in
    Linux) os=linux ;;
    FreeBSD) os=freebsd ;;
    *) printf '%s\n' 'ELF relocation test requires Linux or FreeBSD.'; exit 77 ;;
esac
work=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" ".zov-elf-relocation")
trap 'rm -rf "$work"' 0
trap 'exit 1' HUP INT TERM
mkdir -p "$work/origin" "$work/package" "$work/notices/libzov_fixture_alpha.so.1" \
    "$work/notices/libzov_fixture_beta.so.1"

printf '%s\n' 'int beta(void) { return 42; }' > "$work/beta.c"
printf '%s\n' 'int beta(void); int alpha(void) { return beta(); }' > "$work/alpha.c"
printf '%s\n' 'int alpha(void); int main(void) { return alpha() != 42; }' > "$work/main.c"
cc=${CC:-cc}
"$cc" -shared -fPIC -Wl,-soname,libzov_fixture_beta.so.1 \
    -o "$work/origin/libzov_fixture_beta.so.1" "$work/beta.c"
"$cc" -shared -fPIC -Wl,-soname,libzov_fixture_alpha.so.1 "-Wl,-rpath,$work/origin" \
    -o "$work/origin/libzov_fixture_alpha.so.1" "$work/alpha.c" "$work/origin/libzov_fixture_beta.so.1"
"$cc" "-Wl,-rpath,$work/origin" -o "$work/origin/zov" "$work/main.c" \
    "$work/origin/libzov_fixture_alpha.so.1"
if ZOV_NATIVE_NOTICE_DIR=$work/missing-notices sh tools/compiler-package-native.sh "$os" \
    "$work/origin/zov" "$work/missing-bundle" > "$work/missing.log" 2>&1; then
    printf '%s\n' 'Packaging accepted a dependency without license notices.' >&2
    exit 1
fi
if ! grep -q 'License notices for libzov_fixture_' "$work/missing.log"; then
    cat "$work/missing.log" >&2
    exit 1
fi
for library in alpha beta; do
    cp LICENSES/GPL-3.0-only.txt "$work/notices/libzov_fixture_$library.so.1/LICENSE"
done

ZOV_NATIVE_NOTICE_DIR=$work/notices sh tools/compiler-package-native.sh "$os" \
    "$work/origin/zov" "$work/package"
test -f "$work/package/notices/libzov_fixture_alpha.so.1/LICENSE"
test -f "$work/package/notices/libzov_fixture_beta.so.1/LICENSE"
mv "$work/package" "$work/relocated"
mv "$work/origin" "$work/unavailable"
env -i PATH=/usr/bin:/bin "$work/relocated/bin/zov"
printf '%s\n' 'PASS: relocated ELF executable loaded direct and transitive libraries.'
