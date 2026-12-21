#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

zov=$1
tmp=$2/analysis-view
mkdir -p "$tmp"

# Real lexer and sema spans, including CRLF and a multibyte comment.
# The inner flag shadows a bool parameter and is mutable only in that scope.
printf '// π\r\n' > "$tmp/checked source.zov"
cat >> "$tmp/checked source.zov" <<'ZOV'
fn probe(flag: bool, p: nullable *i32, f: f64) void = {
    if (flag == true) {
        let mut flag: i32 = 3;
        if (flag == flag) {};
    };
    if (flag != false) {};
    let _value = p!;
    let _same = f == f;
};
ZOV
cat > "$tmp/expected" <<'VIEW'
ZOV-ANALYSIS 1 230
V 71 75 16 bool 0 1
V 130 134 95 integer 1 1
V 138 142 95 integer 1 1
V 163 167 16 bool 0 1
V 199 200 28 nullable-pointer 0 1
V 219 220 46 float 0 1
V 224 225 46 float 0 1
END 7
VIEW
"$zov" --check --test --analysis-v1 "$tmp/checked source.zov" > "$tmp/facts"
diff -u "$tmp/expected" "$tmp/facts"
"$zov" --check --test "$tmp/checked source.zov" > "$tmp/normal"
test ! -s "$tmp/normal"

# An imported module must never contribute ranges to its caller's view.
printf 'use std::math;\nfn main() i32 = { return math::min(1, 2); };\n' > "$tmp/import.zov"
"$zov" --check --analysis-v1 "$tmp/import.zov" > "$tmp/empty"
grep -qx 'END 0' "$tmp/empty"

reject() {
    if "$zov" "$@" > "$tmp/rejected" 2> "$tmp/error"; then
        echo 'expected analysis to fail' >&2
        exit 1
    fi
    test ! -s "$tmp/rejected"
    test -s "$tmp/error"
}

reject --check --analysis-v1 "$tmp/missing.zov"
reject --analysis-v1 "$tmp/import.zov"
reject --check --analysis-v1 --emit-c "$tmp/import.zov"
reject --check --analysis-v1 -o "$tmp/unwanted" "$tmp/import.zov"
test ! -e "$tmp/unwanted"
printf 'fn fail(x: i32) void = { if (x) {}; };\n' > "$tmp/type.zov"
reject --check --test --analysis-v1 "$tmp/type.zov"
grep -F 'E0604' "$tmp/error" >/dev/null
printf 'fn leak() &i32 = { let x = 3; return &x; };\n' > "$tmp/borrow.zov"
reject --check --test --analysis-v1 "$tmp/borrow.zov"
printf 'fn fail() void = {};\000fn other() void = {};\n' > "$tmp/nul.zov"
reject --check --test --analysis-v1 "$tmp/nul.zov"
