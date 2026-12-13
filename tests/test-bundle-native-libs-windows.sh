#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=${TMPDIR:-/tmp}/zov-test-bundle-win-$$
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' 0
trap 'exit 1' HUP INT TERM

prefix=$tmp/mingw
mkdir -p "$prefix/bin" "$tmp/dest"
cat > "$tmp/objdump" <<'EOF'
#!/bin/sh
[ "$1" = "-p" ] || exit 2
cat "$2"
EOF
chmod +x "$tmp/objdump"

cat > "$tmp/app.exe" <<'EOF'
DLL Name: KERNEL32.dll
DLL Name: api-ms-win-core-synch-l1-2-0.dll
DLL Name: libgit2-1.9.dll
DLL Name: MSVCP140.dll
EOF
cat > "$prefix/bin/libgit2-1.9.dll" <<'EOF'
DLL Name: LIBCURL-4.DLL
DLL Name: bcrypt.dll
EOF
cat > "$prefix/bin/MSVCP140.dll" <<'EOF'
DLL Name: KERNEL32.dll
EOF
cat > "$prefix/bin/libcurl-4.dll" <<'EOF'
DLL Name: libcrypto-3-x64.dll
EOF
cat > "$prefix/bin/libcrypto-3-x64.dll" <<'EOF'
EOF

MINGW_PREFIX=$prefix OBJDUMP="$tmp/objdump" sh \
    "$root/tools/bundle-native-libs-windows.sh" "$tmp/app.exe" "$tmp/dest"
[ -f "$tmp/dest/libgit2-1.9.dll" ]
[ -f "$tmp/dest/MSVCP140.dll" ]
[ -f "$tmp/dest/LIBCURL-4.DLL" ]
[ -f "$tmp/dest/libcrypto-3-x64.dll" ]
[ ! -e "$tmp/dest/KERNEL32.dll" ]
[ ! -e "$tmp/dest/api-ms-win-core-synch-l1-2-0.dll" ]
[ ! -e "$tmp/dest/bcrypt.dll" ]

cat > "$tmp/bad.exe" <<'EOF'
DLL Name: missing-runtime.dll
EOF
if MINGW_PREFIX=$prefix OBJDUMP="$tmp/objdump" sh \
    "$root/tools/bundle-native-libs-windows.sh" "$tmp/bad.exe" "$tmp/dest" \
    >"$tmp/stdout" 2>"$tmp/stderr"; then
    printf '%s\n' 'expected unresolved import to fail' >&2
    exit 1
fi
grep -F "Unresolved non-system DLL import 'missing-runtime.dll'" "$tmp/stderr" >/dev/null

cat > "$tmp/traversal.exe" <<'EOF'
DLL Name: ../../outside.dll
EOF
if MINGW_PREFIX=$prefix OBJDUMP="$tmp/objdump" sh \
    "$root/tools/bundle-native-libs-windows.sh" "$tmp/traversal.exe" "$tmp/dest" \
    >"$tmp/stdout" 2>"$tmp/stderr"; then
    printf '%s\n' 'expected path-qualified import to fail' >&2
    exit 1
fi
grep -F "Invalid PE DLL import name: '../../outside.dll'." "$tmp/stderr" >/dev/null
[ ! -e "$tmp/outside.dll" ]

printf '%s\n' 'Windows native DLL bundler fixture passed.'
