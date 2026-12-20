#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <zovc> <work-dir>" >&2
    exit 1
fi

zov=$1
tmp=$2/native-qualification
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cc=${CC:-cc}
mkdir -p "$tmp"

source="$root/tests/native_qualification.zov"
cat "$source" > "$tmp/reference-source.zov"
printf '\nfn main() i32 = { return 0; };\n' >> "$tmp/reference-source.zov"
"$zov" --backend=c99 --emit-c "$tmp/reference-source.zov" > "$tmp/reference.c"
"$zov" --backend=native --native-opt=0 --no-debug-info --emit-obj \
    "$source" -o "$tmp/native-o0.o"
"$zov" --backend=native --native-opt=1 --no-debug-info --emit-obj \
    "$source" -o "$tmp/native-o1.o"
"$cc" -Dmain=native_qualification_entry -std=c99 -Wall -Wextra -Werror \
    -pedantic -I"$root/lib/std" \
    -I"$root/runtime" -c "$tmp/reference.c" -o "$tmp/reference.o"
"$cc" -DZOV_C99_REFERENCE -std=c99 -Wall -Wextra -Werror -pedantic \
    "$root/tests/native_abi_probe.c" "$tmp/reference.o" \
    -o "$tmp/reference"
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic \
    "$root/tests/native_abi_probe.c" "$tmp/native-o0.o" -o "$tmp/native-o0"
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic \
    "$root/tests/native_abi_probe.c" "$tmp/native-o1.o" -o "$tmp/native-o1"

"$tmp/reference" > "$tmp/reference.out"
for level in 0 1; do
    "$tmp/native-o$level" > "$tmp/native-o$level.out"
    if ! cmp -s "$tmp/reference.out" "$tmp/native-o$level.out"; then
        echo "error: native O$level output differs from the C99 reference" >&2
        diff -u "$tmp/reference.out" "$tmp/native-o$level.out" >&2 || true
        exit 1
    fi
done

# ENT-53: a fixed, in-bounds slice read through a slice-parameter call chain
# can be replaced by its known initializer value. Keep the unoptimized baseline
# as a guard that qualification is specifically an optimization.
cat > "$tmp/placement.zov" <<'ZOV'
fn read(xs: []i32) i32 = { return xs[1]; };
fn forward(xs: []i32) i32 = { return read(xs); };
export fn probe(a: i32, b: i32) i32 = {
    let data: [3]i32 = [a, b, a];
    return forward(data[0..3]) + data[0];
};
fn main() i32 = { return probe(10, 32); };
ZOV
for mode in debug release; do
    flags=
    if [ "$mode" = release ]; then flags=--release; fi
    "$zov" --backend=c99 $flags "$tmp/placement.zov" -o "$tmp/place-c99-$mode"
    status=0
    "$tmp/place-c99-$mode" || status=$?
    if [ "$status" -ne 42 ]; then
        echo "error: C99 $mode placement fixture exited $status, expected 42" >&2
        exit 1
    fi
done
"$zov" --backend=c99 --release --emit-c "$tmp/placement.zov" > "$tmp/place.c"
if grep -F 'zv_data[' "$tmp/place.c" >/dev/null; then
    echo 'error: C99 release did not elide the qualified array' >&2
    exit 1
fi
"$zov" --backend=c99 --emit-c "$tmp/placement.zov" > "$tmp/place-debug.c"
if ! grep -F 'zv_data[' "$tmp/place-debug.c" >/dev/null; then
    echo 'error: C99 debug unexpectedly elided the baseline array' >&2
    exit 1
fi
for level in 0 1; do
    "$zov" --backend=native --native-opt="$level" "$tmp/placement.zov" \
        -o "$tmp/place-native-o$level"
    status=0
    "$tmp/place-native-o$level" || status=$?
    if [ "$status" -ne 42 ]; then
        echo "error: native O$level placement fixture exited $status, expected 42" >&2
        exit 1
    fi
done

# Escape, bounds, effects and proof budgets must all preserve baseline code.
cat > "$tmp/placement-fallback.zov" <<'ZOV'
fn dynamic(i: i32) i32 = {
    let dynamicdata = [1, 2];
    return dynamicdata[i];
};
fn outside() i32 = {
    let outsidebounds = [1, 2];
    return outsidebounds[2];
};
fn effect() i32 = { return 17; };
fn effects() i32 = {
    let effectdata = [effect(), 2];
    return effectdata[1];
};
fn recurse(xs: []i32) i32 = { return recurse(xs); };
fn recursive() i32 = {
    let recursivebuffer = [1, 2];
    return recurse(recursivebuffer[0..2]);
};
fn address() i32 = {
    let identity = [1, 2];
    let ptr = &identity[1];
    return *ptr;
};
fn large() i32 = {
    let oversized = [
        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17];
    return oversized[0];
};
fn main() i32 = { return dynamic(0); };
ZOV
"$zov" --release --emit-c "$tmp/placement-fallback.zov" > "$tmp/fallback.c"
for array in dynamicdata outsidebounds effectdata recursivebuffer identity oversized; do
    grep -F "int32_t zv_${array}[" "$tmp/fallback.c" >/dev/null || {
        echo "error: missing fallback storage for $array" >&2
        exit 1
    }
done

# A proven copy may use block-scoped restrict in release C99. Return
# reads retain their independent checks. Unknown accesses stay checked.
copy="$root/tests/alias_bounds.zov"
fallback="$root/tests/alias_fallback.zov"
"$zov" --emit-c "$copy" > "$tmp/copy-debug.c"
"$zov" --release --emit-c "$copy" > "$tmp/copy-release.c"
"$zov" --release --emit-c "$fallback" > "$tmp/copy-fallback.c"
if grep -F '*restrict zov_' "$tmp/copy-debug.c" "$tmp/copy-fallback.c" ||
    grep -F 'zov_bounds((size_t)(zv_i)' "$tmp/copy-release.c"; then
    echo 'error: incorrect alias or bounds proof' >&2
    exit 1
fi
test "$(grep -cF '*restrict zov_dst' "$tmp/copy-release.c")" -eq 2
test "$(grep -cF '*restrict zov_src' "$tmp/copy-release.c")" -eq 2
test "$(grep -cF 'zov_bounds((size_t)(zv_i)' "$tmp/copy-fallback.c")" -eq 5
sed 's/return same() + unknown(2) + foreign();/return overflow();/' "$fallback" > "$tmp/copy-panic.zov"
"$zov" --release --emit-c "$tmp/copy-panic.zov" > "$tmp/copy-panic.c"
"$cc" -std=c99 -O2 "$tmp/copy-panic.c" -o "$tmp/copy-panic"
status=0
"$tmp/copy-panic" 2>"$tmp/copy-panic.err" || status=$?
test "$status" -eq 101
grep -F 'E1001' "$tmp/copy-panic.err" >/dev/null
for mode in debug release fallback; do
    "$cc" -std=c99 -O2 "$tmp/copy-$mode.c" -o "$tmp/copy-$mode"
    status=0
    "$tmp/copy-$mode" || status=$?
    expected=42
    if [ "$mode" = fallback ]; then expected=6; fi
    test "$status" -eq "$expected"
done
for level in 0 1; do
    "$zov" --backend=native --native-opt="$level" "$copy" -o "$tmp/copy-native"
    status=0
    "$tmp/copy-native" || status=$?
    test "$status" -eq 42
done

app="$root/tests/native_qualification_app.zov"
"$zov" --backend=c99 "$app" -o "$tmp/app-reference"
"$zov" --backend=native --native-opt=0 --no-debug-info \
    "$app" -o "$tmp/app-native-o0"
"$zov" --backend=native --native-opt=1 --no-debug-info \
    "$app" -o "$tmp/app-native-o1"
"$tmp/app-reference"
"$tmp/app-native-o0"
"$tmp/app-native-o1"

std_app="$root/tests/native_qualification_std.zov"
"$zov" --backend=c99 "$std_app" -o "$tmp/std-reference"
"$zov" --backend=native --native-opt=0 --no-debug-info \
    "$std_app" -o "$tmp/std-native-o0"
"$zov" --backend=native --native-opt=1 --no-debug-info \
    "$std_app" -o "$tmp/std-native-o1"
for path in reference native-o0 native-o1; do
    status=0
    "$tmp/std-$path" > "$tmp/std-$path.out" 2> "$tmp/std-$path.err" || status=$?
    if [ "$status" -ne 0 ]; then
        echo "error: std-backed $path fixture exited $status, expected 0" >&2
        cat "$tmp/std-$path.err" >&2
        exit 1
    fi
done
cmp "$tmp/std-reference.out" "$tmp/std-native-o0.out"
cmp "$tmp/std-reference.out" "$tmp/std-native-o1.out"

arith="$root/tests/01_arith.zov"
"$zov" --backend=c99 "$arith" -o "$tmp/arith-reference"
"$zov" --backend=native --native-opt=0 --no-debug-info \
    "$arith" -o "$tmp/arith-native-o0"
"$zov" --backend=native --native-opt=1 --no-debug-info \
    "$arith" -o "$tmp/arith-native-o1"
for path in reference native-o0 native-o1; do
    status=0
    "$tmp/arith-$path" > "$tmp/arith-$path.out" 2> "$tmp/arith-$path.err" || status=$?
    if [ "$status" -ne 42 ]; then
        echo "error: $path arithmetic fixture exited $status, expected 42" >&2
        cat "$tmp/arith-$path.err" >&2
        exit 1
    fi
done
cmp "$tmp/arith-reference.out" "$tmp/arith-native-o0.out"
cmp "$tmp/arith-reference.out" "$tmp/arith-native-o1.out"

for name in compound-local division; do
    case "$name" in
        compound-local)
            cat > "$tmp/unsupported.zov" <<'ZOV'
export fn unsupported(value: i32) i32 = {
    let mut copy = value;
    copy += 1;
    return copy;
};
ZOV
            expected='native locals support simple assignment only'
            ;;
        division)
            cat > "$tmp/unsupported.zov" <<'ZOV'
export fn unsupported(value: i32) i32 = { return value / 2; };
ZOV
            expected='unsupported native expression'
            ;;
    esac
    printf '\nfn main() i32 = { return 0; };\n' >> "$tmp/unsupported.zov"
    "$zov" --backend=c99 --check "$tmp/unsupported.zov"
    rm -f "$tmp/unsupported.o"
    if "$zov" --backend=native --emit-obj "$tmp/unsupported.zov" \
        -o "$tmp/unsupported.o" 2> "$tmp/unsupported.err"; then
        echo "error: native backend accepted unsupported $name fixture" >&2
        exit 1
    fi
    grep -F "$expected" "$tmp/unsupported.err" >/dev/null
    test ! -e "$tmp/unsupported.o"
done

cat > "$tmp/unsupported-std.zov" <<'ZOV'
use std::math as math;
fn unsupported() i32 = { return math::abs(1); };
fn main() i32 = { return unsupported(); };
ZOV
"$zov" --backend=c99 --check "$tmp/unsupported-std.zov"
rm -f "$tmp/unsupported-std.o"
if "$zov" --backend=native --emit-obj "$tmp/unsupported-std.zov" \
    -o "$tmp/unsupported-std.o" 2> "$tmp/unsupported-std.err"; then
    echo "error: native backend accepted an unsupported std module function" >&2
    exit 1
fi
grep -F 'native Zov module call targets a function outside the supported subset' \
    "$tmp/unsupported-std.err" >/dev/null
test ! -e "$tmp/unsupported-std.o"

cat > "$tmp/unsupported-allocator.zov" <<'ZOV'
use std::mem as mem;
fn unsupported() *i32 = { return mem::alloc[i32](1usize); };
fn main() i32 = { return 0; };
ZOV
"$zov" --backend=c99 --check "$tmp/unsupported-allocator.zov"
rm -f "$tmp/unsupported-allocator.o"
if "$zov" --backend=native --emit-obj "$tmp/unsupported-allocator.zov" \
    -o "$tmp/unsupported-allocator.o" 2> "$tmp/unsupported-allocator.err"; then
    echo "error: native backend accepted an unsupported allocator fixture" >&2
    exit 1
fi
grep -F 'native backend:' "$tmp/unsupported-allocator.err" >/dev/null
test ! -e "$tmp/unsupported-allocator.o"

printf 'PASS: native/C99 differential, std::math, apps, mutable local joins, six-argument ABI, allocator rejection, and other unsupported fixtures\n'
