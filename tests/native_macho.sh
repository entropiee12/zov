#!/bin/sh
# Exercise the native Mach-O writer and linker on macOS.
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <zovc> <work-dir>" >&2
    exit 1
fi
zov=$1
tmp=$2

cat > "$tmp/macho-main.zov" <<'ZOV'
use <stdlib.h> as c;
fn magnitude(value: i32) i32 = { return c::abs(value); };
fn main() i32 = { return magnitude(0 - 13); };
ZOV
"$zov" --backend=native --emit-obj "$tmp/macho-main.zov" \
    -o "$tmp/macho-main.o"
otool -rv "$tmp/macho-main.o" >&2
nm -m "$tmp/macho-main.o" >&2
"$zov" --backend=native --debug-info --emit-obj "$tmp/macho-main.zov" \
    -o "$tmp/macho-debug.o"
dwarfdump --debug-line "$tmp/macho-debug.o" > "$tmp/macho-debug-lines.txt"
grep -F 'macho-main.zov' "$tmp/macho-debug-lines.txt"
"$zov" --backend=native "$tmp/macho-main.zov" -o "$tmp/macho-native"
"$zov" --backend=native --native-opt=1 --no-debug-info \
    "$tmp/macho-main.zov" -o "$tmp/macho-optimized"
status=0
"$tmp/macho-native" || status=$?
if [ "$status" -ne 13 ]; then
    echo "native Mach-O executable exited $status, expected 13" >&2
    otool -tvV "$tmp/macho-native" >&2 || true
    nm -m "$tmp/macho-native" >&2 || true
    exit 1
fi
optimized_status=0
"$tmp/macho-optimized" || optimized_status=$?
test "$optimized_status" -eq 13

cat > "$tmp/macho-library.zov" <<'ZOV'
use <stdlib.h> as c;
export fn magnitude(value: i32) i32 = { return c::abs(value); };
ZOV
"$zov" --backend=native --emit-obj "$tmp/macho-library.zov" \
    -o "$tmp/macho library.o"
file "$tmp/macho library.o" | grep -F 'Mach-O 64-bit'
otool -hv "$tmp/macho library.o" > "$tmp/macho-header.txt"
otool -rv "$tmp/macho library.o" > "$tmp/macho-relocations.txt"
nm -g "$tmp/macho library.o" > "$tmp/macho-symbols.txt"
grep -E 'OBJECT' "$tmp/macho-header.txt"
grep -E '_magnitude$' "$tmp/macho-symbols.txt"
case "$(uname -m)" in
    x86_64) grep -E 'X86_64_RELOC_BRANCH|BRANCH' "$tmp/macho-relocations.txt" ;;
    arm64|aarch64) grep -E 'ARM64_RELOC_BRANCH26|BR26' "$tmp/macho-relocations.txt" ;;
    *) echo "error: unsupported macOS test architecture '$(uname -m)'" >&2; exit 1 ;;
esac

cat > "$tmp/macho-library-check.c" <<'C'
extern int magnitude(int);
int main(void)
{
    return magnitude(-13) != 13;
}
C
cc "$tmp/macho-library-check.c" "$tmp/macho library.o" \
    -o "$tmp/macho-library-check"
"$tmp/macho-library-check"

printf 'PASS: macOS Mach-O object, ABI calls, and system linker\n'
