Warning: truncated output (original token count: 20310)
Total output lines: 2282

#!/bin/sh
# Zov test runner: compile, execute, and verify diagnostics.
#
# The runner is deliberately explicit instead of using `set -e`: tests are
# expected to fail compilation, and each command's status must be classified
# as success, a Zov diagnostic, a timeout, or a crash.  All generated files
# live under $TMP, outside the repository.
set -u
LC_ALL=C
export LC_ALL
unset CDPATH

cd "$(dirname "$0")/.." || {
    echo "FAIL: cannot enter repository root" >&2
    exit 1
}

ROOT=$(pwd)
case "${OS:-}" in
    Windows_NT)
        ZOV=$ROOT/zovc.exe
        PATH="$PATH:/c/Program Files/Git/cmd:/c/Program Files/Git/usr/bin"
        ;;
    *) ZOV=$ROOT/zovc ;;
esac
ZOV_STD_PATH=${ZOV_STD_PATH:-$ROOT/lib/std}
export ZOV_STD_PATH
ZOVC=$ZOV
export ZOVC
PATH="$ROOT:$PATH"
export PATH

# The red-zone switch is x86-64-only; other host architectures reject it.
CC_ARCH_FLAGS=
case "$(uname -m)" in
    x86_64|amd64) CC_ARCH_FLAGS="-mno-red-zone" ;;
esac

TMP=${ZOV_TEST_TMP:-${TMPDIR:-/tmp}/zov-tests.$$}
case $TMP in
    /|'') echo "FAIL: refusing unsafe test temp directory '$TMP'" >&2; exit 1 ;;
    /*) ;;
    *)
        echo "FAIL: ZOV_TEST_TMP must be an absolute path outside the repository: '$TMP'" >&2
        exit 1
        ;;
esac
if [ "$TMP" = "$ROOT" ]; then
    echo "FAIL: refusing to use the repository root as the test temp directory" >&2
    exit 1
fi
case $ROOT/ in
    "$TMP"/*)
        echo "FAIL: refusing test temp directory '$TMP' because it contains the repository" >&2
        exit 1
        ;;
esac

if ! rm -rf "$TMP" || ! mkdir -p "$TMP"; then
    echo "FAIL: cannot create test temp directory '$TMP'" >&2
    exit 1
fi

TIMEOUT_SECS=${ZOV_TEST_TIMEOUT:-30}
case $TIMEOUT_SECS in
    ''|*[!0-9]*)
        echo "FAIL: ZOV_TEST_TIMEOUT must be a positive integer" >&2
        exit 1
        ;;
esac
if [ "$TIMEOUT_SECS" -le 0 ]; then
    echo "FAIL: ZOV_TEST_TIMEOUT must be greater than zero" >&2
    exit 1
fi

fails=0
passed=0
skipped=0

fail() {
    fails=$((fails + 1))
    printf 'FAIL: %s\n' "$*"
}

pass() {
    passed=$((passed + 1))
    printf 'PASS: %s\n' "$*"
}

skip() {
    skipped=$((skipped + 1))
    printf 'SKIP: %s\n' "$*"
}

show_file() {
    if [ -f "$1" ]; then
        sed 's/^/    /' "$1"
    fi
}

require_cmd() {
    if ! command -v "$1" >/dev/null 2>&1; then
        fail "required command not found: $1"
        return 1
    fi
    return 0
}

require_file() {
    if [ ! -f "$1" ]; then
        fail "missing fixture or expected file: $1"
        return 1
    fi
    return 0
}

require_dir() {
    if [ ! -d "$1" ]; then
        fail "missing directory: $1"
        return 1
    fi
    return 0
}

require_exec() {
    if [ ! -x "$1" ]; then
        fail "missing executable: $1"
        return 1
    fi
    return 0
}

# Run a command with separate stdout/stderr logs and a bounded lifetime.
# `timeout` is used when available; the background watchdog is a POSIX-only
# fallback for systems (notably stock macOS) where it is not installed.
run_limited() {
    _stdout=$1
    _stderr=$2
    shift 2

    case "$(uname -s)" in
        *MSYS*|*MINGW*|*CYGWIN*) ;;
        *)
            if command -v timeout >/dev/null 2>&1 \
                && timeout --help 2>&1 | grep -q 'DURATION'; then
                timeout "$TIMEOUT_SECS" "$@" >"$_stdout" 2>"$_stderr"
                return $?
            fi
            ;;
    esac

    "$@" >"$_stdout" 2>"$_stderr" &
    _pid=$!
    (
        sleep "$TIMEOUT_SECS"
        kill -TERM "$_pid" 2>/dev/null
        sleep 1
        kill -KILL "$_pid" 2>/dev/null
    ) &
    _watchdog=$!
    wait "$_pid"
    _status=$?
    kill "$_watchdog" 2>/dev/null || true
    wait "$_watchdog" 2>/dev/null || true
    return "$_status"
}

compile_zov() { # name source output
    name=$1
    source=$2
    output=$3
    require_file "$source" || return 1
    run_limited "$TMP/$name.compile.out" "$TMP/$name.compile.err" \
        "$ZOV" "$source" -o "$output"
    status=$?
    if [ "$status" -eq 124 ]; then
        fail "$name (compiler timed out after ${TIMEOUT_SECS}s)"
        show_file "$TMP/$name.compile.err"
        return 1
    fi
    if [ "$status" -ge 128 ]; then
        fail "$name (compiler terminated by signal; status $status)"
        show_file "$TMP/$name.compile.err"
        return 1
    fi
    if [ "$status" -ne 0 ]; then
        fail "$name (compiler exited $status)"
        show_file "$TMP/$name.compile.err"
        return 1
    fi
    if [ ! -x "$output" ]; then
        fail "$name (compiler produced no executable: $output)"
        show_file "$TMP/$name.compile.err"
        return 1
    fi
    return 0
}

run_program() { # name executable stdin
    name=$1
    executable=$2
    input=$3
    printf 'RUN: %s\n' "$name" >&2
    run_limited "$TMP/$name.stdout" "$TMP/$name.err" \
        sh -c 'cd "$1" && exec "$2" < "$3"' \
        sh "$TMP" "$executable" "$input"
    status=$?
    output=$(cat "$TMP/$name.stdout"; printf x)
    printf '%s' "${output%x}" >"$TMP/$name.out"
    return "$status"
}

check_program_status() { # name status expected_status
    _name=$1
    _status=$2
    _want=$3
    if [ "$_status" -eq 124 ]; then
        fail "$_name (program timed out after ${TIMEOUT_SECS}s)"
        show_file "$TMP/$_name.err"
        return 1
    fi
    if [ "$_status" -ge 128 ]; then
        fail "$_name (program terminated by signal; status $_status)"
        show_file "$TMP/$_name.err"
        return 1
    fi
    if [ "$_status" -ne "$_want" ]; then
        fail "$_name (program exited $_status, want $_want)"
        show_file "$TMP/$_name.err"
        return 1
    fi
    return 0
}

run_exit() { # name source expected_status
    name=$1
    source=$2
    want=$3
    output=$TMP/$name
    if [ "${OS:-}" = "Windows_NT" ]; then
        output=$output.exe
    fi
    compile_zov "$name" "$source" "$output" || return
    run_program "$name" "$output" /dev/null
    status=$?
    check_program_status "$name" "$status" "$want" || return
    pass "$name"
}

run_stdout() { # name source expected_stdout
    name=$1
    source=$2
    expected=$3
    require_file "$expected" || return
    output=$TMP/$name
    if [ "${OS:-}" = "Windows_NT" ]; then
        output=$output.exe
    fi
    compile_zov "$name" "$source" "$output" || return
    run_program "$name" "$output" /dev/null
    status=$?
    check_program_status "$name" "$status" 0 || return
    if [ "$(uname -s)" = "Darwin" ]; then
        output=$(printf '%s' "$output" | sed 's|/private/tmp|/tmp|g')
    fi
    if ! printf '%s' "${output%x}" | cmp -s - "$expected"; then
        fail "$name (stdout mismatch)"
        printf '%s' "${output%x}" | diff "$expected" - | sed 's/^/    /'
        show_file "$TMP/$name.err"
        return
    fi
    pass "$name"
}

run_stdin() { # name source input_line expected_stdout
    name=$1
    source=$2
    input=$3
    expected=$4
    require_file "$expected" || return
    if ! printf '%b\n' "$input" >"$TMP/$name.stdin"; then
        fail "$name (cannot create stdin fixture)"
        return
    fi
    output=$TMP/$name
    if [ "${OS:-}" = "Windows_NT" ]; then
        output=$output.exe
    fi
    compile_zov "$name" "$source" "$output" || return
    run_program "$name" "$output" "$TMP/$name.stdin"
    status=$?
    check_program_status "$name" "$status" 0 || return
    if [ "$(uname -s)" = "Darwin" ]; then
        output=$(printf '%s' "$output" | sed 's|/private/tmp|/tmp|g')
    fi
    if ! printf '%s' "${output%x}" | cmp -s - "$expected"; then
        fail "$name (stdout mismatch)"
        printf '%s' "${output%x}" | diff "$expected" - | sed 's/^/    /'
        show_file "$TMP/$name.err"
        return
    fi
    pass "$name"
}

check_panic_report() { # name code message log [file:line:col]
    name=$1
    code=$2
    message=$3
    log=$4
    site=$5
    if [ "$(head -1 "$log" 2>/dev/null)" != "Zov runtime error" ]; then
        fail "$name (missing runtime error header)"
        show_file "$log"
        return 1
    fi
    if ! grep -qF "error[$code]: $message" "$log"; then
        fail "$name (missing runtime diagnostic [$code]: $message)"
        show_file "$log"
        return 1
    fi
    if ! grep -qE '^  --> .*\.zov:[0-9]+:[0-9]+$' "$log"; then
        fail "$name (runtime panic lost its source location)"
        show_file "$log"
        return 1
    fi
    if [ -n "$site" ] && ! grep -qF "  --> $site" "$log"; then
        fail "$name (runtime panic reported the wrong source location, want $site)"
        show_file "$log"
        return 1
    fi
    if grep -q '?:0:0' "$log"; then
        fail "$name (runtime panic used a fake source location)"
        show_file "$log"
        return 1
    fi
    return 0
}

run_panic() { # name source expected_code expected_stderr_text [line:col]
    name=$1
    source=$2
    code=$3
    expected=$4
    site=${5:-}
    output=$TMP/$name
    if [ "${OS:-}" = "Windows_NT" ]; then
        output=$output.exe
    fi
    compile_zov "$name" "$source" "$output" || return
    run_program "$name" "$output" /dev/null
    status=$?
    if [ "$status" -eq 124 ]; then
        fail "$name (program timed out after ${TIMEOUT_SECS}s)"
        show_file "$TMP/$name.err"
        return
    fi
    if [ "$status" -ge 128 ]; then
        fail "$name (program terminated by signal; status $status)"
        show_file "$TMP/$name.err"
        return
    fi
    if [ "$status" -ne 101 ]; then
        fail "$name (program exited $status, want panic status 101)"
        show_file "$TMP/$name.err"
        return
    fi
    check_panic_report "$name" "$code" "$expected" "$TMP/$name.err" \
        "${site:+$source:$site}" || return
    pass "$name"
}

run_panic_release() { # name source expected_code expected_stderr_text [line:col]
    label=$1
    source=$2
    code=$3
    expected=$4
    site=${5:-}
    output=$TMP/$label-release
    if [ "${OS:-}" = "Windows_NT" ]; then
        output=$output.exe
    fi
    run_limited "$TMP/$label-release.compile.out" \
        "$TMP/$label-release.compile.err" \
        "$ZOV" --release "$source" -o "$output"
    status=$?
    if [ "$status" -ne 0 ] || [ ! -x "$output" ]; then
        fail "$label (release compile exited $status)"
        show_file "$TMP/$label-release.compile.err"
        return
    fi
    run_program "$label-release" "$output" /dev/null
    status=$?
    if [ "$status" -ne 101 ]; then
        fail "$label (release run exited $status, want 101)"
        show_file "$TMP/$label-release.err"
        return
    fi
    check_panic_report "${label}-release" "$code" "$expected" \
        "$TMP/$label-release.err" "${site:+$source:$site}" || return
    pass "$label release"
}

run_neg() { # absolute source path
    source=$1
    base=${source##*/}
    require_file "$source" || return

    entry=$(awk -F'|' -v f="$base" '$1 == f { print; exit }' "$NEG_EXPECTED")
    if [ -z "$entry" ]; then
        fail "$base (no entry in tests/neg/expected.txt)"
        return
    fi

    IFS='|' read -r _mfile expect_line expect_col expect_code expect_msg <<EOF
$entry
EOF

    case $expect_line in
        ''|*[!0-9]*)
            fail "$base (malformed expected.txt entry: invalid line '$expect_line')"
            return
            ;;
    esac
    case $expect_col in
        ''|*[!0-9]*)
            fail "$base (malformed expected.txt entry: invalid column '$expect_col')"
            return
            ;;
    esac
    if [ -z "$expect_msg" ]; then
        fail "$base (malformed expected.txt entry: empty message)"
        return
    fi

    rm -f "$TMP/neg_out"
    run_limited "$TMP/neg_$base.out" "$TMP/neg_$base.err" \
        "$ZOV" "$source" -o "$TMP/neg_out"
    status=$?

    if [ "$status" -eq 0 ]; then
        fail "$base (compiled but must be rejected)"
        show_file "$TMP/neg_$base.err"
        return
    fi
    if [ "$status" -eq 124 ]; then
        fail "$base (compiler timed out after ${TIMEOUT_SECS}s)"
        show_file "$TMP/neg_$base.err"
        return
    fi
    if [ "$status" -ge 128 ]; then
    …14310 tokens truncated… = "Windows_NT" ]; then
        both_zovc=$both_zovc.exe
    fi
    # Test that zovc and zov pkg work together from both_prefix
    iso_both=$TMP/iso_both_dir
    rm -rf "$iso_both"
    mkdir -p "$iso_both"
    run_limited "$TMP/both_run.out" "$TMP/both_run.err" \
        sh -c 'cd "$1" && exec "$2" pkg version' sh "$iso_both" "$both_zovc"
    if [ $? -eq 0 ] && grep -Eq "zov(c)? 0\.10\.0" "$TMP/both_run.out"; then
        pass "install.sh unified binary execution"
    else
        fail "install.sh unified binary execution"
        show_file "$TMP/both_run.err"
    fi
}

# ---------------------------------------------------------------------------
# Preconditions
# ---------------------------------------------------------------------------

require_exec "$ZOV" || {
    echo "FAIL: build zovc first (make zovc)" >&2
    exit 1
}
require_cmd cc || {
    echo "FAIL: a system C compiler is required for cimport/ASan tests" >&2
    exit 1
}
NEG_EXPECTED=$ROOT/tests/neg/expected.txt
if ! require_file "$NEG_EXPECTED"; then
    echo "FAIL: negative-test diagnostic manifest is missing" >&2
    exit 1
fi

# A stale, duplicated, or malformed manifest entry must not be able to make a
# negative test silently pass or point at a fixture that no longer exists.
if ! awk -F'|' '
    /^[[:space:]]*(#|$)/ { next }
    NF != 5 { printf "    line %d: expected 5 fields, got %d\n", NR, NF; bad = 1 }
    seen[$1]++ { printf "    line %d: duplicate entry for %s\n", NR, $1; bad = 1 }
    END { exit bad }
' "$NEG_EXPECTED"; then
    fail "negative-test diagnostic manifest is malformed"
    exit 1
fi
while IFS= read -r _entry || [ -n "$_entry" ]; do
    case $_entry in
        ''|'#'*) continue ;;
    esac
    _manifest_file=${_entry%%|*}
    if [ ! -f "$ROOT/tests/neg/$_manifest_file" ]; then
        fail "negative-test manifest names missing fixture: $_manifest_file"
    fi
done <"$NEG_EXPECTED"
if [ "$fails" -ne 0 ]; then
    echo "FAIL: fix the negative-test diagnostic manifest before running tests" >&2
    exit 1
fi

# ---------------------------------------------------------------------------
# Positive execution tests
# ---------------------------------------------------------------------------

run_exit  01_arith tests/01_arith.zov 42
run_stdout 02_defer  tests/02_defer.zov  tests/02_defer.expected
run_stdout 03_ffi    tests/03_ffi.zov    tests/03_ffi.expected
run_stdout 04_union_try tests/04_union_try.zov tests/04_union_try.expected
run_stdout 05_c_nullable_file tests/05_c_nullable_file.zov tests/05_c_nullable_file.expected
run_exit  06_borrow tests/06_borrow_and_moves.zov 0
run_exit  07_generics tests/07_generics.zov 0
run_stdout 08_println tests/08_println_chain.zov tests/08_println_chain.expected
run_exit  09_std_vec tests/09_std_vec_and_methods.zov 0
run_exit  10_std_fs tests/10_std_fs.zov 0
run_stdout 12_enums tests/12_enums_and_slices.zov tests/12_enums_and_slices.expected
run_stdout 13_std_arena tests/13_std_arena_and_str.zov tests/13_std_arena_and_str.expected
run_stdout 14_bitwise_map tests/14_bitwise_and_map.zov tests/14_bitwise_and_map.expected
run_stdout 15_capstone tests/15_capstone_interpreter.zov tests/15_capstone_interpreter.expected
run_stdin 17_std_io tests/17_std_io.zov "first line" tests/17_std_io.expected
run_stdout 52_owned_overwrite tests/52_owned_overwrite.zov tests/52_owned_overwrite.expected
run_stdout 54_branch_ownership tests/54_branch_ownership.zov tests/54_branch_ownership.expected
run_stdout 55_map_string_keys tests/55_map_string_keys.zov tests/55_map_string_keys.expected
run_stdout 57_array_index_ownership tests/57_array_index_ownership.zov tests/57_array_index_ownership.expected
run_stdout 58_map_str_lookup tests/58_map_str_lookup.zov tests/58_map_str_lookup.expected
run_stdout 59_intrinsic_names tests/59_intrinsic_names.zov tests/59_intrinsic_names.expected
run_exit  60_private_module_types tests/60_private_module_types.zov 0
run_exit  65_cimport_noreturn tests/65_cimport_noreturn.zov 0
run_stdin 51_shell_workload tests/51_shell_workload.zov "echo hello world\necho again\nexit" tests/51_shell_workload.expected
run_stdin 53_zovsh_overwrite tests/53_zovsh_overwrite.zov 'echo hello world\nexport FOO=bar\necho $FOO\necho $NOPE\ncd /tmp\npwd\necho done\nexit' tests/53_zovsh_overwrite.expected
run_stdin 56_zovsh_proc_fs tests/56_zovsh_proc_fs.zov 'echo $GREETING\necho $NOPE\nruntrue\nexit' tests/56_zovsh_proc_fs.expected
run_exit  18_std_time tests/18_std_time.zov 0
run_exit  19_std_math tests/19_std_math_and_separators.zov 0
run_stdout 20_string_ownership tests/20_string_ownership.zov tests/20_string_ownership.expected
run_stdout 22_strict_c99 tests/22_strict_c99_constructs.zov tests/22_strict_c99_constructs.expected
run_stdout 23_eval_order tests/23_eval_order.zov tests/23_eval_order.expected
run_stdout 24_borrow_scopes tests/24_borrow_scopes.zov tests/24_borrow_scopes.expected
run_stdout 25_owned_values tests/25_owned_values.zov tests/25_owned_values.expected
run_stdout 26_nullable_wildcard tests/26_nullable_wildcard.zov tests/26_nullable_wildcard.expected
run_stdout 27_return_defer_order tests/27_return_defer_order.zov tests/27_return_defer_order.expected
run_stdout 61_scope_cleanup tests/61_scope_cleanup.zov tests/61_scope_cleanup.expected
run_stdout 62_cleanup_exits tests/62_cleanup_exits.zov tests/62_cleanup_exits.expected
run_stdout 63_conditional_cleanup tests/63_conditional_cleanup.zov tests/63_conditional_cleanup.expected
if run_limited "$TMP/cleanup-exits.c" "$TMP/cleanup-exits.err" \
    "$ZOV" --emit-c "$ROOT/tests/62_cleanup_exits.zov" &&
    awk '
        /puts\("inner defer"\)/ { state = 1; next }
        state == 1 && /zov_drop_[0-9]+\(zov_owner_/ { state = 2; next }
        state == 2 && /puts\("outer defer"\)/ { state = 3; next }
        state == 3 && /zov_drop_[0-9]+\(zov_owner_/ { matched++; state = 0 }
        END { exit !(matched == 2) }
    ' "$TMP/cleanup-exits.c"; then
    pass "nested cleanup order on propagation and return"
else
    fail "nested cleanup order on propagation and return"
    show_file "$TMP/cleanup-exits.err"
fi
run_stdout 28_return_paths tests/28_return_paths.zov tests/28_return_paths.expected
run_stdout 29_generic_loops tests/29_generic_loops.zov tests/29_generic_loops.expected
run_stdout 30_slice_index_once tests/30_slice_index_once.zov tests/30_slice_index_once.expected
run_stdout 31_int_ranges tests/31_int_ranges.zov tests/31_int_ranges.expected
run_stdout 32_nullable_null tests/32_nullable_null.zov tests/32_nullable_null.expected
run_stdout 33_borrow_view_rebind tests/33_borrow_view_rebind.zov tests/33_borrow_view_rebind.expected
run_stdout 34_owned_nested tests/34_owned_nested.zov tests/34_owned_nested.expected
run_stdout 35_union_payload tests/35_union_payload.zov tests/35_union_payload.expected
run_stdout 36_union_fields tests/36_union_fields.zov tests/36_union_fields.expected
run_stdout 37_type_order tests/37_type_order.zov tests/37_type_order.expected
run_stdout 46_resource_destruction tests/46_resource_destruction.zov tests/46_resource_destruction.expected
run_stdout 49_borrow_paths tests/49_borrow_paths.zov tests/49_borrow_paths.expected
run_panic 38_div_by_zero tests/38_div_by_zero.zov E1003 "integer division by zero" 8:18
run_panic 39_bounds_panic tests/39_bounds_panic.zov E1001 "index 5 is outside 0..2" 8:19
run_panic 44_slice_range_panic tests/44_slice_range_panic.zov E1002 "slice range 1..9 is outside 0..4" 6:20
run_panic 40_assert_panic tests/40_assert_panic.zov E1006 "assert failed:" 4:5
run_panic 41_unwrap_null_panic tests/41_unwrap_null_panic.zov E1004 "unwrap of null" 4:19
run_panic 45_generic_bounds_panic tests/45_generic_bounds_panic.zov E1001 "index 5 is outside 0..2" 3:13
run_panic 47_alloc_overflow tests/47_alloc_overflow.zov E1006 "assert failed:"
run_panic 48_vec_capacity_overflow tests/48_vec_capacity_overflow.zov E1006 "assert failed:"
run_panic 50_arena_capacity tests/50_arena_capacity.zov E1006 "assert failed:"
run_panic_release 38_div_by_zero tests/38_div_by_zero.zov E1003 "integer division by zero" 8:18
run_panic_release 39_bounds_panic tests/39_bounds_panic.zov E1001 "index 5 is outside 0..2" 8:19
run_panic_release 44_slice_range_panic tests/44_slice_range_panic.zov E1002 "slice range 1..9 is outside 0..4" 6:20
LONG_LINE=$(printf '%0300d' 0 | tr '0' 'x')
run_stdin 21_long_stdin tests/21_long_stdin.zov "$LONG_LINE" tests/21_long_stdin.expected

# Test-block runner.  Run from TMP so its temporary binary stays outside the
# repository.
output=$(run_limited /dev/stdout "$TMP/11.err" \
    sh -c 'cd "$1" && "$2" test "$3"; status=$?; printf x; exit "$status"' \
    sh "$TMP" "$ZOV" "$ROOT/tests/11_test_blocks.zov")
status=$?
printf '%s' "${output%x}" >"$TMP/11.out"
if [ "$status" -ne 0 ]; then
    fail "11_test_blocks (zovc test exited $status)"
    show_file "$TMP/11.err"
elif printf '%s' "${output%x}" | cmp -s - "$ROOT/tests/11_test_blocks.expected"; then
    pass "11_test_blocks"
else
    fail "11_test_blocks (output mismatch)"
    printf '%s' "${output%x}" | diff "$ROOT/tests/11_test_blocks.expected" - | sed 's/^/    /'
    show_file "$TMP/11.err"
fi

# ---------------------------------------------------------------------------
# Package flow and negative diagnostics
# ---------------------------------------------------------------------------

run_package

for neg in "$ROOT"/tests/neg/*.zov; do
    [ -e "$neg" ] || continue
    run_neg "$neg"
done

# ---------------------------------------------------------------------------
# Frontend, C driver, freestanding, sanitizers
# ---------------------------------------------------------------------------

run_frontend_api
run_native_ir
run_native_opt
if sh "$ROOT/tests/native_x86.sh" "$ROOT" "$TMP"; then
    pass "native x86 scalar emission"
else
    fail "native x86 scalar emission"
fi
if cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 -I"$ROOT/include" \
    "$ROOT/tests/native_aarch64.c" "$ROOT/src/native_ir.c" \
    "$ROOT/src/native_aarch64.c" -o "$TMP/native-aarch64-test" \
    >"$TMP/native-aarch64-build.out" 2>"$TMP/native-aarch64-build.err" &&
    "$TMP/native-aarch64-test"; then
    pass "native AArch64 instruction emission"
else
    fail "native AArch64 instruction emission"
    show_file "$TMP/native-aarch64-build.err"
fi
if { [ "$(uname -s)" = Linux ] &&
     { [ "$(uname -m)" = x86_64 ] || [ "$(uname -m)" = aarch64 ]; }; } ||
   [ "$(uname -s)" = Darwin ]; then
    if sh "$ROOT/tests/native_qualification.sh" "$ZOVC" "$TMP"; then
        pass "native/C99 qualification and ABI"
    else
        fail "native/C99 qualification and ABI"
    fi
fi
if [ "$(uname -s)" = Linux ] && { [ "$(uname -m)" = x86_64 ] || [ "$(uname -m)" = aarch64 ]; }; then
    if sh "$ROOT/tests/native_elf.sh" "$ZOVC" "$TMP"; then
        pass "native ELF object and linker"
    else
        fail "native ELF object and linker"
    fi
fi
if [ "$(uname -s)" = Darwin ]; then
    if sh "$ROOT/tests/native_macho.sh" "$ZOVC" "$TMP"; then
        pass "native Mach-O object and linker"
    else
        fail "native Mach-O object and linker"
    fi
fi
run_cleanup_provenance
run_optional_cleanup
run_check
run_import_diagnostic
run_diagnostic_registry
run_zovc_cc
run_freestanding
run_freestanding_link
run_freestanding_alloc_hook
run_freestanding_minimal_runtime
run_strict_c99
run_freestanding_arch
run_freestanding_package
run_sanitizer
run_sanitizer_sweep
run_zovc_offline
run_staged_install
run_pkg_integration
run_pkg_install
run_packaging_and_installer

# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------

if [ "$fails" -ne 0 ]; then
    printf '%s test(s) failed (%s passed, %s skipped); artifacts: %s\n' \
        "$fails" "$passed" "$skipped" "$TMP"
    exit 1
fi

if [ "$skipped" -ne 0 ]; then
    printf 'all executed tests passed (%s skipped); artifacts: %s\n' \
        "$skipped" "$TMP"
else
    printf 'all tests passed; artifacts: %s\n' "$TMP"
fi
exit 0

