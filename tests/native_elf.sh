# SPDX-License-Identifier: GPL-3.0-only
set -eu
zov=$1
tmp=$2

cat > "$tmp/native-program.zov" <<'ZOV'
fn left() i32 = { return 9; };
fn choose(x: i32) i32 = {
    if (x < 3) { return left(); } else { return right(); };
};
fn right() i32 = { return 13; };
fn main() i32 = {
    if (choose(2) == 9) { return choose(3); } else { return 97; };
};
ZOV
"$zov" "$tmp/native-program.zov" -o "$tmp/native-reference"
"$zov" --backend=native "$tmp/native-program.zov" -o "$tmp/native-executable"
"$zov" --backend=native --native-opt=1 --no-debug-info \
    "$tmp/native-program.zov" -o "$tmp/native-optimized"
c99=0
native=0
optimized=0
"$tmp/native-reference" || c99=$?
"$tmp/native-executable" || native=$?
"$tmp/native-optimized" || optimized=$?
test "$c99" -eq 13
test "$native" -eq "$c99"
test "$optimized" -eq "$c99"

"$zov" --backend=native --debug-info --emit-obj \
    "$tmp/native-program.zov" -o "$tmp/native-debug.o"
LC_ALL=C readelf -SWs --debug-dump=decodedline "$tmp/native-debug.o" \
    > "$tmp/native-debug.txt"
grep -E '\.debug_line' "$tmp/native-debug.txt"
grep -F 'native-program.zov' "$tmp/native-debug.txt"

cat > "$tmp/native-library.zov" <<'ZOV'
fn left() i32 = { return 9; };
export fn choose(x: i32) i32 = {
    if (x < 3) { return left(); } else { return 13; };
};
ZOV
"$zov" --backend=native --emit-obj "$tmp/native-library.zov" -o "$tmp/native library.o"
LC_ALL=C readelf -hSWs "$tmp/native library.o" > "$tmp/native-object.txt"
grep -E 'Class:.*ELF64' "$tmp/native-object.txt"
grep -E 'Type:.*REL' "$tmp/native-object.txt"
grep -E '\.note\.GNU-stack' "$tmp/native-object.txt"
grep -E 'FUNC +LOCAL .* left$' "$tmp/native-object.txt"
grep -E 'FUNC +GLOBAL .* choose$' "$tmp/native-object.txt"
case "$(uname -m)" in
    x86_64)
        grep -E 'Machine:.*Advanced Micro Devices X86-64' "$tmp/native-object.txt"
        relocation='R_X86_64_PLT32 .* abs - 4'
        ;;
    aarch64)
        grep -E 'Machine:.*AArch64' "$tmp/native-object.txt"
        relocation='R_AARCH64_CALL26 .* abs'
        ;;
    *)
        echo "error: unsupported native ELF test architecture '$(uname -m)'" >&2
        exit 1
        ;;
esac
cat > "$tmp/native-library-check.c" <<'C'
extern int choose(int);
int main(void)
{
    return choose(2) != 9 || choose(3) != 13;
}
C
cc "$tmp/native-library-check.c" "$tmp/native library.o" -o "$tmp/native-library-check"
"$tmp/native-library-check"

cat > "$tmp/native-calls.zov" <<'ZOV'
use <stdlib.h> as c;
fn main() i32 = { return c::abs(0 - 13); };
ZOV
"$zov" "$tmp/native-calls.zov" -o "$tmp/native-calls-reference"
"$zov" --backend=native "$tmp/native-calls.zov" -o "$tmp/native-calls"
c99=0
native=0
"$tmp/native-calls-reference" || c99=$?
"$tmp/native-calls" || native=$?
test "$c99" -eq 13
test "$native" -eq "$c99"

cat > "$tmp/native-ffi-library.zov" <<'ZOV'
use <stdlib.h> as c;
export fn magnitude(value: i32) i32 = { return c::abs(value); };
ZOV
"$zov" --backend=native --emit-obj "$tmp/native-ffi-library.zov" -o "$tmp/native ffi library.o"
LC_ALL=C readelf -rWs "$tmp/native ffi library.o" > "$tmp/native-ffi-object.txt"
grep -E '\.rela\.text' "$tmp/native-ffi-object.txt"
grep -E "$relocation" "$tmp/native-ffi-object.txt"
grep -E 'FUNC +GLOBAL +DEFAULT +UND +abs$' "$tmp/native-ffi-object.txt"
"$zov" --backend=native --debug-info --emit-obj \
    "$tmp/native-ffi-library.zov" -o "$tmp/native ffi debug.o"
LC_ALL=C readelf -rWs "$tmp/native ffi debug.o" > "$tmp/native-ffi-debug.txt"
grep -E "$relocation" "$tmp/native-ffi-debug.txt"
cat > "$tmp/native-ffi-library-check.c" <<'C'
extern int magnitude(int);
int main(void)
{
    return magnitude(-13) != 13;
}
C
cc "$tmp/native-ffi-library-check.c" "$tmp/native ffi debug.o" -o "$tmp/native-ffi-library-check"
"$tmp/native-ffi-library-check"

cat > "$tmp/native-unsupported.zov" <<'ZOV'
fn main() i32 = { let mut value = 4; value = value + 1; return value; };
ZOV
if "$zov" --backend=native "$tmp/native-unsupported.zov" -o "$tmp/native-unsupported" 2>"$tmp/native-error"; then
    exit 1
fi
grep -E 'native-unsupported\.zov:[0-9]+:[0-9]+: zovc: native backend:' "$tmp/native-error"
test ! -e "$tmp/native-unsupported"
