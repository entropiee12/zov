set -eu
root=$1
tmp=$2
cc -std=c99 -Wall -Wextra -Werror -pedantic -I"$root/include" \
    "$root/tests/native_x86.c" "$root/src/native_x86.c" "$root/src/native_ir.c" \
    "$root/src/native_lower.c" "$root/src/ast.c" "$root/src/diag.c" \
    -o "$tmp/emit-x86"
"$tmp/emit-x86" > "$tmp/native-x86.bytes"
case $(uname -m) in x86_64|amd64) ;; *) exit 0 ;; esac
case $(uname -s) in Darwin|Linux) ;; *) exit 0 ;; esac
if [ "$(uname -s)" = Darwin ]; then
    "$tmp/emit-x86" windows |
        sed -e 's/windows_sum_six/_windows_sum_six/g' \
            -e 's/windows_call_six/_windows_call_six/g' \
            > "$tmp/native-x86-windows.s"
else
    "$tmp/emit-x86" windows > "$tmp/native-x86-windows.s"
fi
cat > "$tmp/native-x86-windows-check.c" <<'END'
#include <assert.h>
extern int windows_call_six(void);
int main(void) { assert(windows_call_six() == 42); }
END
cc "$tmp/native-x86-windows-check.c" "$tmp/native-x86-windows.s" \
    -o "$tmp/check-x86-windows-abi"
"$tmp/check-x86-windows-abi"
symbol=generated
if [ "$(uname -s)" = Darwin ]; then symbol=_generated; fi
{ echo '.text'; echo ".globl $symbol"; echo "$symbol:"; cat "$tmp/native-x86.bytes"; } > "$tmp/native-x86.s"
{ echo ".globl ${symbol}_branch"; echo "${symbol}_branch:"; "$tmp/emit-x86" branch; } >> "$tmp/native-x86.s"
"$tmp/emit-x86" calls "$symbol" >> "$tmp/native-x86.s"
cat > "$tmp/native-x86-check.c" <<'END'
#include <assert.h>
extern int generated(int,int,int,int,int,int);
extern int generated_branch(int,int,int,int,int,int);
extern int generated_call(int,int,int,int,int,int);
int main(void) {
    for (int a = -5; a <= 5; ++a)
        for (int b = -5; b <= 5; ++b) {
            assert(generated(a,1,2,3,4,b) == b - 3 - a);
            assert(generated_call(a,1,2,3,4,b) == b - a + 7 - a);
            assert(generated_branch(a,1,2,3,4,b) == (a < 0 || a == b ? a : 2));
        }
}
END
cc "$tmp/native-x86-check.c" "$tmp/native-x86.s" -o "$tmp/check-x86"
"$tmp/check-x86"
