set -eu
root=$1
tmp=$2
cc -std=c99 -Wall -Wextra -Werror -pedantic -I"$root/include" \
    "$root/tests/native_x86.c" "$root/src/native_x86.c" "$root/src/native_ir.c" \
    -o "$tmp/emit-x86"
"$tmp/emit-x86" > "$tmp/native-x86.bytes"
case $(uname -m) in x86_64|amd64) ;; *) exit 0 ;; esac
symbol=generated
if [ "$(uname -s)" = Darwin ]; then symbol=_generated; fi
{ echo '.text'; echo ".globl $symbol"; echo "$symbol:"; cat "$tmp/native-x86.bytes"; } > "$tmp/native-x86.s"
cat > "$tmp/native-x86-check.c" <<'END'
#include <assert.h>
extern int generated(int,int,int,int,int,int);
int main(void) {
    for (int a = -5; a <= 5; ++a)
        for (int b = -5; b <= 5; ++b)
            assert(generated(a,1,2,3,4,b) == b - 3 - a);
}
END
cc "$tmp/native-x86-check.c" "$tmp/native-x86.s" -o "$tmp/check-x86"
"$tmp/check-x86"
