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
ZOV_TEST_MAKE=${ZOV_TEST_MAKE:-make}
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
ZOV_VERSION=$("$ZOV" --version | sed 's/^[^ ]* //')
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
native_pkg_restore_failed=0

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
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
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
        fail "$base (compiler crashed or was signaled; status $status)"
        show_file "$TMP/neg_$base.err"
        if [ "$(uname -s)" = Darwin ] && command -v lldb >/dev/null 2>&1; then
            printf '    LLDB backtrace for %s:\n' "$base"
            lldb --batch -o run -o 'thread backtrace all' \
                -o 'register read x0 x1 x2 x3 x4 x8 x9 x19 x20 x21 x22 x23 x24 x25 x26 x27 x28' \
                -o 'disassemble --pc --bytes --count 24' -- \
                "$ZOV" "$source" -o "$TMP/neg_out" 2>&1 |
                sed 's/^/    /' || :
        fi
        return
    fi
    if [ "$status" -ne 1 ]; then
        fail "$base (compiler exited $status; expected a diagnostic exit of 1)"
        show_file "$TMP/neg_$base.err"
        return
    fi

    first_error=$(awk '/error:/ { print; exit }' "$TMP/neg_$base.err")
    if [ "${OS:-}" = "Windows_NT" ]; then
        drive=$(printf '%s' "$first_error" | cut -c1)
        rest=$(printf '%s' "$first_error" | cut -c3-)
        first_error="/$(printf '%s' "$drive" | tr '[:upper:]' '[:lower:]')$rest"
    fi
    if [ -z "$first_error" ]; then
        fail "$base (compiler failed without a Zov error diagnostic)"
        show_file "$TMP/neg_$base.err"
        return
    fi

    case $first_error in
        "$source:$expect_line:$expect_col: error: "*) ;;
        *)
            fail "$base (diagnostic location/message mismatch)"
            printf '    expected: %s:%s:%s: error: ...\n' \
                "$source" "$expect_line" "$expect_col"
            printf '    got:      %s\n' "$first_error"
            return
            ;;
    esac

    if [ "$expect_code" = "-" ] || [ -z "$expect_code" ]; then
        fail "$base (expected.txt must assert a diagnostic code)"
        return
    fi
    case $expect_code in
        [EW][0-9][0-9][0-9][0-9]) ;;
        *)
            fail "$base (malformed diagnostic code '$expect_code')"
            return
            ;;
    esac
    case $first_error in
        *" error: [$expect_code] "*)
            ;;
        *)
            fail "$base (expected error code [$expect_code])"
            printf '    got:      %s\n' "$first_error"
            return
            ;;
    esac

    if ! printf '%s\n' "$first_error" | grep -Fq "$expect_msg"; then
        fail "$base (diagnostic message does not contain '$expect_msg')"
        printf '    got:      %s\n' "$first_error"
        return
    fi

    pass "$base"
}

run_frontend_api() {
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" \
        "$ROOT/tests/frontend_api.c" "$ROOT/src/frontend.c" \
        "$ROOT/src/lexer.c" "$ROOT/src/ast.c" "$ROOT/src/diag.c" \
        -lm -o "$TMP/frontend-api-test" \
        >"$TMP/frontend-api-build.out" 2>"$TMP/frontend-api-build.err"; then
        fail "frontend token/trivia API (build failed)"
        show_file "$TMP/frontend-api-build.err"
        return
    fi
    if run_limited "$TMP/frontend-api.out" "$TMP/frontend-api.err" \
        "$TMP/frontend-api-test"; then
        pass "frontend token/trivia API"
    else
        fail "frontend token/trivia API (test failed)"
        show_file "$TMP/frontend-api.err"
    fi
}

run_syntax_view() {
    syntax_valid_input="$TMP/syntax view input.zov"
    syntax_v1_report="$TMP/syntax view v1.txt"
    syntax_v2_report="$TMP/syntax view v2.txt"
    syntax_invalid_input="$TMP/syntax view invalid.zov"
    syntax_invalid_report="$TMP/syntax view invalid.txt"
    syntax_nul_input="$TMP/syntax view nul.zov"
    syntax_nul_report="$TMP/syntax view nul.txt"

    printf '/* \316\200 */\nexport fn main() void = {};\n' >"$syntax_valid_input"
    if "$ZOV" syntax --view-v1 --input "$syntax_valid_input" \
        --output "$syntax_v1_report" >"$TMP/syntax-v1.stdout" 2>"$TMP/syntax-v1.stderr" &&
        grep -Fxq 'ZOV-SYNTAX 1' "$syntax_v1_report" &&
        ! grep -q '^D ' "$syntax_v1_report" &&
        "$ZOV" syntax --view-v2 --input "$syntax_valid_input" \
            --output "$syntax_v2_report" >"$TMP/syntax-v2.stdout" 2>"$TMP/syntax-v2.stderr" &&
        grep -Fxq 'ZOV-SYNTAX 2' "$syntax_v2_report" &&
        grep -Fxq 'T 9 15' "$syntax_v2_report" &&
        grep -q '^D fn 1 9 ' "$syntax_v2_report" &&
        grep -Fxq 'OK' "$syntax_v2_report"; then
        pass "syntax view v1/v2 file transport, Unicode byte offsets, and declaration record"
    else
        fail "syntax view v1/v2 file transport, Unicode byte offsets, and declaration record"
        show_file "$TMP/syntax-v1.stderr"
        show_file "$TMP/syntax-v2.stderr"
    fi

    syntax_interpolation_input="$ROOT/tests/08_println_chain.zov"
    if "$ZOV" syntax --view-v1 --input "$syntax_interpolation_input" \
        --output "$TMP/syntax interpolation v1.txt" \
        >"$TMP/syntax-interpolation-v1.stdout" 2>"$TMP/syntax-interpolation-v1.stderr" &&
        grep -Fxq 'OK' "$TMP/syntax interpolation v1.txt" &&
        "$ZOV" syntax --view-v2 --input "$syntax_interpolation_input" \
            --output "$TMP/syntax interpolation v2.txt" \
            >"$TMP/syntax-interpolation-v2.stdout" 2>"$TMP/syntax-interpolation-v2.stderr" &&
        grep -Fxq 'OK' "$TMP/syntax interpolation v2.txt"; then
        pass "syntax view parses interpolated strings"
    else
        fail "syntax view parses interpolated strings"
        show_file "$TMP/syntax-interpolation-v1.stderr"
        show_file "$TMP/syntax-interpolation-v2.stderr"
    fi

    printf 'fn broken() void = { let value = ; };\n' >"$syntax_invalid_input"
    if "$ZOV" syntax --view-v2 --input "$syntax_invalid_input" \
        --output "$syntax_invalid_report" >"$TMP/syntax-invalid.stdout" 2>"$TMP/syntax-invalid.stderr" &&
        grep -q '^E ' "$syntax_invalid_report" &&
        ! grep -Fxq 'OK' "$syntax_invalid_report" &&
        "$ZOV" syntax --view-v1 --input "$syntax_valid_input" \
            --output "$syntax_v1_report" >"$TMP/syntax-after-error.stdout" 2>"$TMP/syntax-after-error.stderr"; then
        pass "syntax view reports malformed input without terminating the compiler"
    else
        fail "syntax view reports malformed input without terminating the compiler"
        show_file "$TMP/syntax-invalid.stderr"
        show_file "$syntax_invalid_report"
    fi

    printf 'fn main\000() void = {};\n' >"$syntax_nul_input"
    if "$ZOV" syntax --view-v2 --input "$syntax_nul_input" \
        --output "$syntax_nul_report" >"$TMP/syntax-nul.stdout" 2>"$TMP/syntax-nul.stderr" &&
        grep -q '^E .* E0101 ' "$syntax_nul_report" &&
        ! grep -Fxq 'OK' "$syntax_nul_report"; then
        pass "syntax view reports embedded NUL bytes"
    else
        fail "syntax view reports embedded NUL bytes"
        show_file "$TMP/syntax-nul.stderr"
        show_file "$syntax_nul_report"
    fi

    syntax_recovery_input="$TMP/syntax recovery.zov"
    syntax_recovery_report="$TMP/syntax recovery.txt"
    cat >"$syntax_recovery_input" <<'EOF'
fn broken_one() void = {
    let value = ;
};
export fn recovered() void = {};
fn broken_two() void = {
    let value = ;
};
fn recovered_after_second_error() void = {};
EOF
    if "$ZOV" syntax --view-v3 --input "$syntax_recovery_input" \
        --output "$syntax_recovery_report" \
        >"$TMP/syntax-recovery.stdout" 2>"$TMP/syntax-recovery.stderr" &&
        grep -Fxq 'ZOV-SYNTAX 3' "$syntax_recovery_report" &&
        [ ! -s "$TMP/syntax-recovery.stdout" ] &&
        [ ! -s "$TMP/syntax-recovery.stderr" ] &&
        [ "$(grep -c '^E ' "$syntax_recovery_report")" -eq 2 ] &&
        grep -Eq '^D fn 1 [0-9]+ [0-9]+ 7265636f7665726564$' \
            "$syntax_recovery_report" &&
        grep -Eq '^D fn 0 [0-9]+ [0-9]+ 7265636f76657265645f61667465725f7365636f6e645f6572726f72$' \
            "$syntax_recovery_report" &&
        grep -Fxq 'END 2' "$syntax_recovery_report"; then
        pass "syntax view v3 recovers across malformed top-level declarations"
    else
        fail "syntax view v3 recovers across malformed top-level declarations"
        show_file "$TMP/syntax-recovery.stderr"
        show_file "$syntax_recovery_report"
    fi

    syntax_unicode_invalid="$TMP/syntax unicode invalid.zov"
    syntax_unicode_report="$TMP/syntax unicode invalid.txt"
    printf '/* π */\nfn broken() void = { let value = ; };\n' >"$syntax_unicode_invalid"
    if "$ZOV" syntax --view-v3 --input "$syntax_unicode_invalid" \
        --output "$syntax_unicode_report" \
        >"$TMP/syntax-unicode.stdout" 2>"$TMP/syntax-unicode.stderr" &&
        [ ! -s "$TMP/syntax-unicode.stdout" ] &&
        [ ! -s "$TMP/syntax-unicode.stderr" ] &&
        grep -Fxq 'ZOV-SYNTAX 3' "$syntax_unicode_report" &&
        grep -Eq '^E 42 43 E0202 ' "$syntax_unicode_report" &&
        grep -Fxq 'END 1' "$syntax_unicode_report"; then
        pass "syntax v3 Unicode diagnostic byte range and protocol stream isolation"
    else
        fail "syntax v3 Unicode diagnostic byte range and protocol stream isolation"
        show_file "$TMP/syntax-unicode.stdout"
        show_file "$TMP/syntax-unicode.stderr"
        show_file "$syntax_unicode_report"
    fi

    syntax_api_input="$ROOT/tests/fixtures/public-api.zov"
    syntax_api_report="$TMP/syntax public api.txt"
    if "$ZOV" syntax --view-v4 --input "$syntax_api_input" \
        --output "$syntax_api_report" \
        >"$TMP/syntax-api.stdout" 2>"$TMP/syntax-api.stderr" &&
        [ ! -s "$TMP/syntax-api.stdout" ] &&
        [ ! -s "$TMP/syntax-api.stderr" ] &&
        grep -Fxq 'ZOV-SYNTAX 4' "$syntax_api_report" &&
        grep -Eq '^A type 1 [0-9]+ [0-9]+ [0-9]+ [0-9]+ 1 [0-9]+ [0-9]+ 55736572$' \
            "$syntax_api_report" &&
        grep -Eq '^A fn 1 [0-9]+ [0-9]+ [0-9]+ [0-9]+ 1 [0-9]+ [0-9]+ 6772656574$' \
            "$syntax_api_report" &&
        grep -Eq '^A fn 0 [0-9]+ [0-9]+ [0-9]+ [0-9]+ 0 0 0 68656c706572$' \
            "$syntax_api_report" &&
        [ "$(grep -c '^A ' "$syntax_api_report")" -eq 3 ] &&
        awk '
            $1 == "A" && $2 == "type" {
                type_ok = ($3 == 1 && $7 == $5 && $8 == 1 && $10 > $9)
            }
            $1 == "A" && $2 == "fn" && $3 == 1 {
                public_fn_ok = ($7 < $5 && $8 == 1 && $10 > $9)
            }
            $1 == "A" && $2 == "fn" && $3 == 0 {
                private_fn_ok = ($7 < $5 && $8 == 0 && $9 == 0 && $10 == 0)
            }
            END { exit !(type_ok && public_fn_ok && private_fn_ok) }
        ' "$syntax_api_report" &&
        grep -Fxq 'END 0' "$syntax_api_report"; then
        pass "syntax v4 source ranges, attached docs and protocol stream isolation"
    else
        fail "syntax v4 source ranges, attached docs and protocol stream isolation"
        show_file "$TMP/syntax-api.stderr"
        show_file "$syntax_api_report"
    fi
}

run_native_ir() {
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" "$ROOT/tests/native_ir.c" "$ROOT/src/native_ir.c" \
        -o "$TMP/native-ir-test" >"$TMP/native-ir-build.out" 2>"$TMP/native-ir-build.err"; then
        fail "native IR verifier (build failed)"
        show_file "$TMP/native-ir-build.err"
        return
    fi
    if run_limited "$TMP/native-ir.out" "$TMP/native-ir.err" "$TMP/native-ir-test"; then
        pass "native IR verifier"
    else
        fail "native IR verifier (test failed)"
        show_file "$TMP/native-ir.err"
    fi
}

run_native_opt() {
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" "$ROOT/tests/native_opt.c" \
        "$ROOT/src/native_ir.c" "$ROOT/src/native_opt.c" \
        -o "$TMP/native-opt-test" \
        >"$TMP/native-opt-build.out" 2>"$TMP/native-opt-build.err"; then
        fail "native optimizer (build failed)"
        show_file "$TMP/native-opt-build.err"
        return
    fi
    if run_limited "$TMP/native-opt.out" "$TMP/native-opt.err" \
        "$TMP/native-opt-test"; then
        pass "native optimizer"
    else
        fail "native optimizer (test failed)"
        show_file "$TMP/native-opt.err"
    fi
}

run_cleanup_provenance() {
    if ! cc -D_XOPEN_SOURCE=700 -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" "$ROOT/tests/cleanup_provenance.c" \
        "$ROOT/src/ast.c" "$ROOT/src/borrow.c" "$ROOT/src/cimport.c" \
        "$ROOT/src/diag.c" "$ROOT/src/lexer.c" "$ROOT/src/modules.c" \
        "$ROOT/src/parser.c" "$ROOT/pkg/manifest.c" "$ROOT/src/sema.c" \
        "$ROOT/src/platform.c" -lm \
        -o "$TMP/cleanup-provenance-test" >"$TMP/cleanup-provenance-build.out" 2>"$TMP/cleanup-provenance-build.err"; then
        fail "cleanup provenance (build failed)"
        show_file "$TMP/cleanup-provenance-build.err"
        return
    fi
    if run_limited "$TMP/cleanup-provenance.out" "$TMP/cleanup-provenance.err" "$TMP/cleanup-provenance-test"; then
        pass "cleanup provenance"
    else
        fail "cleanup provenance (test failed)"
        show_file "$TMP/cleanup-provenance.err"
    fi
}

run_optional_cleanup() {
    if ! run_limited "$TMP/optional_cleanup_generated.h" "$TMP/optional-cleanup.err" \
        "$ZOV" --emit-c "$ROOT/tests/64_optional_cleanup.zov"; then
        fail "optional cleanup (C emission failed)"
        show_file "$TMP/optional-cleanup.err"
        return
    fi
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -I"$TMP" \
        -I"$ROOT/lib/std" \
        "$ROOT/tests/optional_cleanup_counts.c" -o "$TMP/optional-cleanup-test" \
        >"$TMP/optional-cleanup-build.out" 2>"$TMP/optional-cleanup-build.err"; then
        fail "optional cleanup (build failed)"
        show_file "$TMP/optional-cleanup-build.err"
        return
    fi
    if run_limited "$TMP/optional-cleanup.out" "$TMP/optional-cleanup.err" \
        "$TMP/optional-cleanup-test"; then
        pass "optional cleanup allocation counts"
    else
        fail "optional cleanup allocation counts"
        show_file "$TMP/optional-cleanup.err"
    fi
}

run_check() {
    run_limited "$TMP/check.out" "$TMP/check.err" \
        "$ZOV" --check "$ROOT/tests/01_arith.zov"
    status=$?
    if [ "$status" -eq 0 ] && [ ! -s "$TMP/check.err" ]; then
        pass "--check valid"
    else
        fail "--check valid (status $status, or unexpected stderr)"
        show_file "$TMP/check.out"
        show_file "$TMP/check.err"
    fi

    printf 'export fn main() i32 = {\n    let q: i32 = "bad";\n    return 0;\n};\n' \
        >"$TMP/invalid.zov"
    run_limited "$TMP/check-invalid.out" "$TMP/check-invalid.err" \
        "$ZOV" --check "$TMP/invalid.zov"
    status=$?
    if [ "$status" -eq 0 ]; then
        fail "--check invalid (exited 0)"
        return
    fi
    if [ "$status" -eq 124 ]; then
        fail "--check invalid (timed out after ${TIMEOUT_SECS}s)"
        return
    fi
    if [ "$status" -ge 128 ]; then
        fail "--check invalid (compiler crashed or was signaled; status $status)"
        show_file "$TMP/check-invalid.err"
        return
    fi
    if [ "$status" -ne 1 ]; then
        fail "--check invalid (exited $status, want 1)"
        show_file "$TMP/check-invalid.err"
        return
    fi
    expected_diag="$TMP/invalid.zov:2:5: error: [E0601] cannot bind str to i32"
    if grep -Fq "$expected_diag" "$TMP/check-invalid.err"; then
        pass "--check invalid diagnostic location"
    else
        fail "--check invalid diagnostic location (missing '$expected_diag')"
        show_file "$TMP/check-invalid.err"
    fi
}

run_import_diagnostic() {
    mkdir -p "$TMP/importmod"
    printf 'export fn bad() i32 = {\n    return "nope";\n};\n' \
        >"$TMP/importmod/helper.zov"
    printf 'use helper;\n\nexport fn main() i32 = {\n    return helper::bad();\n};\n' \
        >"$TMP/importmod/main.zov"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/import.out" "$TMP/import.err" \
        sh -c 'cd "$1" && exec "$2" --check main.zov' \
        sh "$TMP/importmod" "$ZOV"
    status=$?
    if [ "$status" -ne 1 ]; then
        fail "imported-file diagnostic (status $status, want 1)"
        show_file "$TMP/import.err"
        return
    fi
    if grep -Fq "./helper.zov:2:5: error: [E0601]" "$TMP/import.err"; then
        pass "imported-file diagnostic location and code"
    else
        fail "imported-file diagnostic (missing helper.zov:2:5 [E0601])"
        show_file "$TMP/import.err"
    fi
}

run_diagnostic_registry() {
    run_limited "$TMP/diagcodes.out" "$TMP/diagcodes.err" \
        "$ZOV" diagnostics
    status=$?
    if [ "$status" -ne 0 ] || [ ! -s "$TMP/diagcodes.out" ]; then
        fail "diagnostics listing (status $status)"
        show_file "$TMP/diagcodes.err"
        return
    fi
    dup=$(awk '{print $1}' "$TMP/diagcodes.out" | sort | uniq -d)
    if [ -n "$dup" ]; then
        fail "diagnostics listing has duplicate codes: $dup"
        return
    fi
    if ! grep -q "^E0402  undefined symbol$" "$TMP/diagcodes.out" \
        || ! grep -q "^E0503  use of moved value$" "$TMP/diagcodes.out"; then
        fail "diagnostics listing is missing stable codes"
        return
    fi
    pass "diagnostic code registry"

    run_limited "$TMP/explain.out" "$TMP/explain.err" \
        "$ZOV" explain E0402
    status=$?
    if [ "$status" -eq 0 ] && grep -q "undefined symbol" "$TMP/explain.out"; then
        pass "explain diagnostic code"
    else
        fail "explain diagnostic code"
        show_file "$TMP/explain.out"
        show_file "$TMP/explain.err"
    fi
}

run_zovc_cc() {
    printf '#include <stdio.h>\nint main(void){printf("cc ok\\n");return 0;}\n' \
        >"$TMP/cc_standalone.c"
    run_limited "$TMP/cc1.compile.out" "$TMP/cc1.compile.err" \
        "$ZOV" cc "$TMP/cc_standalone.c" -o "$TMP/cc_standalone"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "zovc cc standalone (compile exited $status)"
        show_file "$TMP/cc1.compile.err"
    else
        # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
        run_limited "$TMP/cc1.out" "$TMP/cc1.err" \
            sh -c 'cd "$1" && exec "$2" < /dev/null' sh "$TMP" \
            "$TMP/cc_standalone"
        status=$?
        if [ "$status" -eq 0 ] && grep -q "cc ok" "$TMP/cc1.out"; then
            pass "zovc cc standalone"
        else
            fail "zovc cc standalone (exit $status or missing output)"
            show_file "$TMP/cc1.out"
            show_file "$TMP/cc1.err"
        fi
    fi

    printf 'int helper(void){return 42;}\n' >"$TMP/cc_helper.c"
    printf 'int helper(void);\nint main(void){return helper() - 42;}\n' \
        >"$TMP/cc_main.c"
    run_limited "$TMP/cc2a.compile.out" "$TMP/cc2a.compile.err" \
        "$ZOV" cc -c "$TMP/cc_helper.c" -o "$TMP/cc_helper.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "zovc cc object + link (helper compile exited $status)"
        show_file "$TMP/cc2a.compile.err"
        return
    fi
    run_limited "$TMP/cc2b.compile.out" "$TMP/cc2b.compile.err" \
        "$ZOV" cc "$TMP/cc_helper.o" "$TMP/cc_main.c" -o "$TMP/cc_app"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "zovc cc object + link (link exited $status)"
        show_file "$TMP/cc2b.compile.err"
        return
    fi
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/cc2.out" "$TMP/cc2.err" \
        sh -c 'cd "$1" && exec "$2" < /dev/null' sh "$TMP" "$TMP/cc_app"
    status=$?
    if [ "$status" -eq 0 ]; then
        pass "zovc cc object + link"
    else
        fail "zovc cc object + link (program exited $status)"
        show_file "$TMP/cc2.err"
    fi
}

run_freestanding() {
    require_cmd cc || return
    require_cmd nm || return
    source=$ROOT/tests/16_freestanding_smoke.zov
    require_file "$source" || return

    run_limited "$TMP/fs.c" "$TMP/fs.err" \
        "$ZOV" --freestanding --emit-c "$source"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "16_freestanding emit (zovc exited $status)"
        show_file "$TMP/fs.err"
        return
    fi
    hosted_refs=$(grep -cE 'stdio|stdlib|abort|main\(int' "$TMP/fs.c" || true)
    if [ "$hosted_refs" != "0" ] \
       || ! grep -q "zov_panic" "$TMP/fs.c" \
       || ! grep -q "zov_kmain" "$TMP/fs.c"; then
        fail "16_freestanding emit (hosted refs: $hosted_refs)"
        return
    fi
    pass "16_freestanding emit"

    run_limited "$TMP/fscc.out" "$TMP/fscc.err" \
        cc -ffreestanding -nostdlib $CC_ARCH_FLAGS -fno-pie -std=c99 \
        -pedantic-errors -Wall -Wextra -Werror -c "$TMP/fs.c" -o "$TMP/fs.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "16_freestanding object compile (cc exited $status)"
        show_file "$TMP/fscc.err"
        return
    fi
    run_limited "$TMP/nm.out" "$TMP/nm.err" nm -u "$TMP/fs.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "16_freestanding object symbols (nm exited $status)"
        show_file "$TMP/nm.err"
        return
    fi
    panic_refs=$(grep -c "zov_panic" "$TMP/nm.out" || true)
    other_refs=$(grep -cv "zov_panic" "$TMP/nm.out" || true)
    if [ "$panic_refs" = "1" ] && [ "$other_refs" = "0" ]; then
        pass "16_freestanding object"
    else
        fail "16_freestanding object symbols (zov_panic=$panic_refs, other=$other_refs)"
        show_file "$TMP/nm.out"
    fi

    # freestanding builds are allocation-free: String allocation must be
    # rejected at compile time with an actionable diagnostic
    printf 'export fn kmain() void = {\n    let s = String::from("x");\n    s.free();\n};\n' \
        >"$TMP/fs_alloc.zov"
    run_limited "$TMP/fs_alloc.c" "$TMP/fs_alloc.err" \
        "$ZOV" --freestanding --emit-c "$TMP/fs_alloc.zov"
    status=$?
    if [ "$status" -eq 0 ]; then
        fail "freestanding String allocation was accepted"
    elif [ "$status" -ge 128 ]; then
        fail "freestanding String allocation check crashed (status $status)"
    elif ! grep -q "allocation is unavailable in freestanding" \
        "$TMP/fs_alloc.err"; then
        fail "freestanding String allocation diagnostic missing"
        show_file "$TMP/fs_alloc.err"
    else
        pass "freestanding allocation diagnostic"
    fi

    # Pure modules and unused hosted imports must compile without a hosted libc.
    printf 'use std::math as m;\nexport fn kmain() i32 = {\n    let r: f64 = m::sqrt(9.0f64);\n    let f = m::fclamp(m::round(-1.5f64), -2.0f64, 2.0f64);\n    if (m::fabs(f) != m::ceil(1.5f64) || m::floor(f) != f) { return 1; };\n    return m::min(1, 2) + m::popcnt(7u32) + m::nextpow2(9u32) as i32 + r as i32;\n};\n' \
        >"$TMP/fs_math_pure.zov"
    printf 'use std::str as strlib;\nexport fn kmain() i32 = {\n    let t: str = strlib::trim(" hi ");\n    if (!strlib::startswith(t, "h")) { return 1; };\n    let r = strlib::findbyte(t, 105u8);\n    let n: usize = match (r) {\n        case let i: usize => i,\n        case strlib::NotFound => 9usize,\n    };\n    return n as i32;\n};\n' \
        >"$TMP/fs_str_pure.zov"
    # Aggregate literals and union payloads must avoid external memset even at -O0.
    printf 'export type Pair = struct { a: i32, b: i32, c: i32 };\nexport type Holder = struct { ptr: nullable *i32 };\nexport fn kmain() i32 = {\n    let h = Holder{ ptr = null };\n    let p = Pair{ b = 7 };\n    if (p.a != 0 || p.b != 7 || p.c != 0) { return 1; };\n    if (h.ptr != null) { return 2; };\n    let t: str = "abc";\n    let r = t[0..2];\n    if (r.len != 2usize) { return 3; };\n    return 0;\n};\n' \
        >"$TMP/fs_aggregate_pure.zov"
    printf 'use std::io;\nuse std::fs;\nuse std::env;\nuse std::proc;\nuse std::time;\nexport fn kmain() i32 = { return 0; };\n' >"$TMP/fs_unused_hosted.zov"
    for fs_case in fs_math_pure fs_str_pure fs_aggregate_pure fs_unused_hosted; do
        run_limited "$TMP/$fs_case.c" "$TMP/$fs_case.err" \
            "$ZOV" --freestanding --emit-c "$TMP/$fs_case.zov"
        fs_status=$?
        if [ "$fs_status" -ne 0 ] \
           || grep -qE '(math|stdlib|stdio|zov_compat|zov_alloc)\.h' "$TMP/$fs_case.c" \
           || ! grep -q "zov_kmain" "$TMP/$fs_case.c"; then
            fail "freestanding $fs_case emission (status $fs_status)"
            show_file "$TMP/$fs_case.err"
            return
        fi
        if ! run_limited "$TMP/$fs_case.cc.out" "$TMP/$fs_case.cc.err" \
            cc -ffreestanding -nostdlib $CC_ARCH_FLAGS -fno-pie -std=c99 \
            -pedantic-errors -Wall -Wextra -Werror -c "$TMP/$fs_case.c" \
            -o "$TMP/$fs_case.o"; then
            fail "freestanding $fs_case object compile"
            show_file "$TMP/$fs_case.cc.err"
            return
        fi
        # memcmp is the documented kernel-provided primitive; zov_panic is
        # the platform hook.  Anything else is an unexpected hosted symbol.
        fs_unexpected=$(nm -u "$TMP/$fs_case.o" \
            | grep -vE 'zov_panic$|memcmp$' || true)
        if [ -n "$fs_unexpected" ]; then
            fail "freestanding $fs_case has hosted symbol references"
            printf '%s\n' "$fs_unexpected" | sed 's/^/    /'
            return
        fi
    done
    pass "freestanding pure math, str and unused hosted imports"

    # hosted-only standard modules must be rejected at the user's call site
    fs_reject_ok=0
    printf 'use std::fs as fs;\nexport fn kmain() void = {\n    let r = fs::readstr("x");\n};\n' \
        >"$TMP/fs_fs.zov"
    printf 'use std::env as env;\nexport fn kmain() void = {\n    let n = env::argscount();\n};\n' \
        >"$TMP/fs_env.zov"
    printf 'use std::time as time;\nexport fn kmain() void = {\n    time::sleepms(1u32);\n};\n' \
        >"$TMP/fs_time.zov"
    printf 'use std::vec as vec;\nexport fn kmain() void = {\n    let v = vec::new[u8]();\n};\n' \
        >"$TMP/fs_vec.zov"
    printf 'use std::math as math;\nexport fn kmain() void = {\n    let r = math::pow(2.0f64, 3.0f64);\n};\n' \
        >"$TMP/fs_math.zov"
    printf 'use std::strsplit as strlib;\nexport fn kmain() void = {\n    let p = strlib::splitbyte("a,b", 44u8);\n    p.free();\n};\n' \
        >"$TMP/fs_str.zov"
    printf 'use std::proc as proc;\nexport fn kmain() void = {\n    let a: [1]str = [""];\n    let r = proc::run("/bin/true", a[0..0]);\n};\n' \
        >"$TMP/fs_proc.zov"
    for fs_case in fs_fs fs_env fs_time fs_vec fs_math fs_str fs_proc; do
        run_limited "$TMP/$fs_case.c" "$TMP/$fs_case.err" \
            "$ZOV" --freestanding --check "$TMP/$fs_case.zov"
        fs_status=$?
        if [ "$fs_status" -ne 1 ] \
           || ! grep -q "E0306" "$TMP/$fs_case.err" \
           || ! grep -q "$TMP/$fs_case.zov" "$TMP/$fs_case.err"; then
            fail "freestanding $fs_case diagnostic (status $fs_status)"
            show_file "$TMP/$fs_case.err"
            return
        fi
        fs_reject_ok=$((fs_reject_ok + 1))
    done
    pass "freestanding hosted-module diagnostics ($fs_reject_ok modules)"
}

run_freestanding_link() {
    require_cmd cc || return
    require_file "$ROOT/runtime/example/hosted_runtime.c" || return

    run_limited "$TMP/rt_smoke.c" "$TMP/rt_smoke.emit.err" \
        "$ZOV" --freestanding --emit-c \
        "$ROOT/tests/16_freestanding_smoke.zov"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding runtime link (emit exited $status)"
        show_file "$TMP/rt_smoke.emit.err"
        return
    fi
    run_limited "$TMP/rt_smoke.cc.out" "$TMP/rt_smoke.cc.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        -ffreestanding -c "$TMP/rt_smoke.c" -o "$TMP/rt_smoke.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding runtime link (object compile exited $status)"
        show_file "$TMP/rt_smoke.cc.err"
        return
    fi
    run_limited "$TMP/rt_smoke.link.out" "$TMP/rt_smoke.link.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        "$ROOT/runtime/example/hosted_runtime.c" "$TMP/rt_smoke.o" \
        -o "$TMP/rt_smoke"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding runtime link (link exited $status)"
        show_file "$TMP/rt_smoke.link.err"
        return
    fi
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/rt_smoke.out" "$TMP/rt_smoke.err" \
        sh -c 'exec "$1" < /dev/null' sh "$TMP/rt_smoke"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding runtime link (program exited $status)"
        show_file "$TMP/rt_smoke.err"
        return
    fi
    pass "freestanding runtime link"

    # Panic hook invocation: the platform hook receives the stable code
    # and the Zov source site.
    printf 'export fn kmain() void = {\n    assert(false);\n};\n' \
        >"$TMP/rt_panic.zov"
    run_limited "$TMP/rt_panic.c" "$TMP/rt_panic.emit.err" \
        "$ZOV" --freestanding --emit-c "$TMP/rt_panic.zov"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding panic hook (emit exited $status)"
        show_file "$TMP/rt_panic.emit.err"
        return
    fi
    run_limited "$TMP/rt_panic.cc.out" "$TMP/rt_panic.cc.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        -ffreestanding -c "$TMP/rt_panic.c" -o "$TMP/rt_panic.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding panic hook (object compile exited $status)"
        show_file "$TMP/rt_panic.cc.err"
        return
    fi
    run_limited "$TMP/rt_panic.link.out" "$TMP/rt_panic.link.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        "$ROOT/runtime/example/hosted_runtime.c" "$TMP/rt_panic.o" \
        -o "$TMP/rt_panic"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding panic hook (link exited $status)"
        show_file "$TMP/rt_panic.link.err"
        return
    fi
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/rt_panic.out" "$TMP/rt_panic.err" \
        sh -c 'exec "$1" < /dev/null' sh "$TMP/rt_panic"
    status=$?
    if [ "$status" -ne 101 ]; then
        fail "freestanding panic hook (program exited $status, want 101)"
        show_file "$TMP/rt_panic.err"
        return
    fi
    if ! grep -qF 'error[E1006]: assert failed' "$TMP/rt_panic.err" \
        || ! grep -qE '^  --> .*rt_panic\.zov:[0-9]+:[0-9]+$' \
            "$TMP/rt_panic.err"; then
        fail "freestanding panic hook (missing code or source location)"
        show_file "$TMP/rt_panic.err"
        return
    fi
    pass "freestanding panic hook"
}

# The minimal runtime defines no allocator symbols: linking generated
# code against it must still succeed, so those hooks stay optional.
run_freestanding_alloc_hook() {
    require_cmd cc || return
    source=$ROOT/tests/16_freestanding_alloc_hook.zov
    require_file "$source" || return
    cat >"$TMP/rt_hook.c" <<'EOF'
#include "zov_rt.h"
#include <stdio.h>
#include <stdlib.h>

static int frees;

void zov_panic(const char *code, const char *msg, const char *file,
               int line, int col)
{
    fprintf(stderr, "panic %s %s at %s:%d:%d\n", code, msg, file, line, col);
    exit(101);
}

void *zov_rt_realloc(void *ptr, size_t size)
{
    if (size == 0) { free(ptr); return NULL; }
    return realloc(ptr, size);
}

void zov_rt_free(void *ptr)
{
    if (ptr) frees++;
}

int main(void)
{
    zov_kmain();
    if (frees != 1) {
        fprintf(stderr, "zov_rt_free calls: %d\n", frees);
        return 3;
    }
    printf("hook ok\n");
    return 0;
}
EOF
    run_limited "$TMP/hook.c" "$TMP/hook.emit.err" \
        "$ZOV" --freestanding --emit-c "$source"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding alloc hook (emit exited $status)"
        show_file "$TMP/hook.emit.err"
        return
    fi
    if ! cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -ffreestanding \
        -I"$ROOT/lib/std" -I"$ROOT/runtime" "$TMP/hook.c" "$TMP/rt_hook.c" \
        -o "$TMP/hook.bin" >"$TMP/hook.cc.out" 2>"$TMP/hook.cc.err"; then
        fail "freestanding alloc hook (build failed)"
        show_file "$TMP/hook.cc.err"
        return
    fi
    run_program "freestanding_alloc_hook" "$TMP/hook.bin" /dev/null
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding alloc hook (run exited $status)"
        show_file "$TMP/freestanding_alloc_hook.err"
        return
    fi
    if ! grep -q "hook ok" "$TMP/freestanding_alloc_hook.out"; then
        fail "freestanding alloc hook (zov_rt_free was not called)"
        show_file "$TMP/freestanding_alloc_hook.out"
        return
    fi
    pass "freestanding allocator hook"
}

run_freestanding_minimal_runtime() {
    require_cmd cc || return
    require_file "$ROOT/runtime/example/minimal_hosted_runtime.c" || return

    run_limited "$TMP/rt_min.c" "$TMP/rt_min.emit.err" \
        "$ZOV" --freestanding --emit-c \
        "$ROOT/tests/16_freestanding_smoke.zov"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding minimal runtime (emit exited $status)"
        show_file "$TMP/rt_min.emit.err"
        return
    fi
    run_limited "$TMP/rt_min.cc.out" "$TMP/rt_min.cc.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        -ffreestanding -c "$TMP/rt_min.c" -o "$TMP/rt_min.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding minimal runtime (object compile exited $status)"
        show_file "$TMP/rt_min.cc.err"
        return
    fi
    run_limited "$TMP/rt_min.link.out" "$TMP/rt_min.link.err" \
        cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
        "$ROOT/runtime/example/minimal_hosted_runtime.c" "$TMP/rt_min.o" \
        -o "$TMP/rt_min"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding minimal runtime (link exited $status)"
        show_file "$TMP/rt_min.link.err"
        return
    fi
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/rt_min.out" "$TMP/rt_min.err" \
        sh -c 'exec "$1" < /dev/null' sh "$TMP/rt_min"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding minimal runtime (program exited $status)"
        show_file "$TMP/rt_min.err"
        return
    fi
    pass "freestanding minimal runtime link"
}

run_strict_c99() {
    require_cmd cc || return
    strict_fail=0
    strict_count=0

    for src in "$ROOT"/tests/[0-9][0-9]_*.zov; do
        [ -f "$src" ] || continue
        base=${src##*/}
        base=${base%.zov}
        case $base in
            11_*|16_*) continue ;;
        esac
        strict_count=$((strict_count + 1))
        cfile=$TMP/strict-$base.c
        if ! run_limited "$cfile" "$TMP/strict-$base.emit.err" \
            "$ZOV" --emit-c "$src"; then
            fail "strict C99 emit: $base"
            show_file "$TMP/strict-$base.emit.err"
            strict_fail=1
            continue
        fi
        if grep -q '__builtin_trap' "$cfile"; then
            fail "strict C99 codegen: $base emits __builtin_trap"
            strict_fail=1
        fi
        if ! run_limited "$TMP/strict-$base.cc.out" \
            "$TMP/strict-$base.cc.err" \
            cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
            -Wno-switch-bool \
            -c "$cfile" -o "$TMP/strict-$base.o"; then
            fail "strict C99 compile: $base"
            sed 's/^/    /' "$TMP/strict-$base.cc.err"
            strict_fail=1
        fi
    done

    # test-mode runner and freestanding output use different entry points
    if run_limited "$TMP/strict-test11.c" "$TMP/strict-test11.emit.err" \
        "$ZOV" --test --emit-c "$ROOT/tests/11_test_blocks.zov"; then
        strict_count=$((strict_count + 1))
        if ! run_limited "$TMP/strict-test11.cc.out" \
            "$TMP/strict-test11.cc.err" \
            cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
            -Wno-switch-bool \
            -c "$TMP/strict-test11.c" -o "$TMP/strict-test11.o"; then
            fail "strict C99 compile: 11_test_blocks (test runner)"
            sed 's/^/    /' "$TMP/strict-test11.cc.err"
            strict_fail=1
        fi
    else
        fail "strict C99 emit: 11_test_blocks (test runner)"
        show_file "$TMP/strict-test11.emit.err"
        strict_fail=1
    fi

    if run_limited "$TMP/strict-fs.c" "$TMP/strict-fs.emit.err" \
        "$ZOV" --freestanding --emit-c \
        "$ROOT/tests/16_freestanding_smoke.zov"; then
        strict_count=$((strict_count + 1))
        if ! run_limited "$TMP/strict-fs.cc.out" "$TMP/strict-fs.cc.err" \
            cc -std=c99 -pedantic-errors -Wall -Wextra -Werror -I"$ROOT/lib/std" \
            -Wno-switch-bool \
            -ffreestanding -c "$TMP/strict-fs.c" -o "$TMP/strict-fs.o"; then
            fail "strict C99 compile: 16_freestanding_smoke"
            sed 's/^/    /' "$TMP/strict-fs.cc.err"
            strict_fail=1
        fi
    else
        fail "strict C99 emit: 16_freestanding_smoke"
        show_file "$TMP/strict-fs.emit.err"
        strict_fail=1
    fi

    if [ "$strict_fail" -eq 0 ]; then
        pass "strict C99 codegen ($strict_count fixtures)"
    fi
}

run_freestanding_arch() (
    if [ "${OS:-}" = "Windows_NT" ]; then
        ZOV_CC=$(cygpath -w "$TMP/fakebin/cc.cmd")
        export ZOV_CC
    else
        export ZOV_CC="$TMP/fakebin/cc"
    fi
    source=$ROOT/tests/16_freestanding_smoke.zov
    require_file "$source" || return
    mkdir -p "$TMP/fakebin" || {
        fail "freestanding arch (cannot create fake cc directory)"
        return
    }
    if [ "${OS:-}" = "Windows_NT" ]; then
        cat >"$TMP/fakebin/cc.cmd" <<'CMD'
@echo off
echo %* >>"%ZOV_FAKECC_LOG%"
exit /b 0
CMD
    else
        cat >"$TMP/fakebin/cc" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >>"$ZOV_FAKECC_LOG"
out=
while [ "$#" -gt 0 ]; do
    case $1 in
        -o) out=$2; shift 2 ;;
        *) shift ;;
    esac
done
[ -n "$out" ] && : >"$out"
cat >/dev/null
exit 0
SH
        chmod +x "$TMP/fakebin/cc" || {
            fail "freestanding arch (cannot make fake cc executable)"
            return
        }
    fi

    fake_log=$TMP/fs-arch-aarch64.log
    if [ "${OS:-}" = "Windows_NT" ]; then
        fake_log=$(cygpath -w "$fake_log")
    fi
    : >"$TMP/fs-arch-aarch64.log"
    run_limited "$TMP/fs-arch-aarch64.out" "$TMP/fs-arch-aarch64.err" \
        env ZOV_FAKECC_LOG="$fake_log" \
        ZOV_TARGET_ARCH=aarch64 PATH="$TMP/fakebin:$PATH" \
        "$ZOV" --freestanding "$source" -o "$TMP/fs-aarch64.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding aarch64 flags (zovc exited $status)"
        show_file "$TMP/fs-arch-aarch64.err"
        return
    fi
    if grep -q -- '-mno-red-zone' "$TMP/fs-arch-aarch64.log"; then
        fail "freestanding aarch64 flags (x86 red-zone flag applied)"
        show_file "$TMP/fs-arch-aarch64.log"
        return
    fi

    fake_log=$TMP/fs-arch-x86.log
    if [ "${OS:-}" = "Windows_NT" ]; then
        fake_log=$(cygpath -w "$fake_log")
    fi
    : >"$TMP/fs-arch-x86.log"
    run_limited "$TMP/fs-arch-x86.out" "$TMP/fs-arch-x86.err" \
        env ZOV_FAKECC_LOG="$fake_log" \
        ZOV_TARGET_ARCH=x86_64 PATH="$TMP/fakebin:$PATH" \
        "$ZOV" --freestanding "$source" -o "$TMP/fs-x86.o"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "freestanding x86_64 flags (zovc exited $status)"
        show_file "$TMP/fs-arch-x86.err"
        return
    fi
    if ! grep -q -- '-mno-red-zone' "$TMP/fs-arch-x86.log"; then
        fail "freestanding x86_64 flags (red-zone flag missing)"
        show_file "$TMP/fs-arch-x86.log"
        return
    fi
    pass "freestanding arch flags"
)

run_freestanding_package() {
    fsproj=$TMP/fsproj
    rm -rf "$fsproj"
    mkdir -p "$fsproj/src" || {
        fail "freestanding manifest (cannot create project)"
        return
    }
    printf '[package]\nname = "zovos"\nversion = "0.1.0"\nentry = "src/kernel.zov"\nfreestanding = true\n' \
        >"$fsproj/zov.toml"
    printf 'export fn kmain() void = {\n    let mut x: i32 = 1;\n    x = x + 1;\n};\n' \
        >"$fsproj/src/kernel.zov"
    run_limited "$TMP/fsb.out" "$TMP/fsb.err" "$ZOV" build -C "$fsproj"
    status=$?
    if [ "$status" -eq 0 ] && [ -f "$fsproj/target/zovos.o" ]; then
        pass "freestanding manifest object build"
    else
        fail "freestanding manifest object build (exit $status or missing target)"
        show_file "$TMP/fsb.out"
        show_file "$TMP/fsb.err"
    fi
}

run_package() {
    require_dir "$ROOT/tests/pkg_workspace" || return
    require_file "$ROOT/tests/pkg_workspace/app/zov.toml" || return
    ws=$TMP/pkg_workspace
    rm -rf "$ws"
    if ! cp -R "$ROOT/tests/pkg_workspace" "$ws"; then
        fail "package workspace copy failed"
        return
    fi
    wsapp=$ws/app
    rm -rf "$wsapp/target" "$wsapp/zov.lock"

    run_limited "$TMP/ws.out" "$TMP/ws.err" "$ZOV" build -C "$wsapp"
    status=$?
    if [ "$status" -ne 0 ] || [ -e "$wsapp/zov.lock" ] \
       || [ ! -f "$wsapp/target/app" ]; then
        fail "compiler build leaves lock metadata untouched (exit $status)"
        show_file "$TMP/ws.out"
        show_file "$TMP/ws.err"
    else
        pass "compiler build leaves lock metadata untouched"
    fi

    run_limited "$TMP/wsrun-empty.out" "$TMP/wsrun-empty.err" \
        "$ZOV" run -C "$wsapp"
    status=$?
    if [ "$status" -eq 0 ] \
       && grep -q "triple(7)=21" "$TMP/wsrun-empty.out" \
       && grep -q "sqrt(4)=2" "$TMP/wsrun-empty.out" \
       && [ ! -e "$wsapp/zov.lock" ]; then
        pass "pkg run does not create a resolution lock"
    else
        fail "pkg run does not create a resolution lock (exit $status)"
        show_file "$TMP/wsrun-empty.out"
        show_file "$TMP/wsrun-empty.err"
    fi

    run_limited "$TMP/wstest-empty.out" "$TMP/wstest-empty.err" \
        "$ZOV" test -C "$wsapp"
    status=$?
    if [ "$status" -eq 0 ] \
       && grep -q "2 passed, 0 failed" "$TMP/wstest-empty.out" \
       && [ ! -e "$wsapp/zov.lock" ]; then
        pass "pkg test does not create a resolution lock"
    else
        fail "pkg test does not create a resolution lock (exit $status)"
        show_file "$TMP/wstest-empty.out"
        show_file "$TMP/wstest-empty.err"
    fi

    printf '# resolution lock sentinel\nsource = "git:example/repo@full-commit"\n' \
        >"$wsapp/zov.lock"
    cp "$wsapp/zov.lock" "$TMP/ws.lock.expected"

    run_limited "$TMP/ws-rebuild.out" "$TMP/ws-rebuild.err" \
        "$ZOV" build -C "$wsapp"
    status=$?
    if [ "$status" -eq 0 ] \
       && cmp -s "$wsapp/zov.lock" "$TMP/ws.lock.expected"; then
        pass "compiler build preserves existing resolution lock"
    else
        fail "compiler build preserves existing resolution lock (exit $status)"
        show_file "$TMP/ws-rebuild.out"
        show_file "$TMP/ws-rebuild.err"
    fi

    run_limited "$TMP/wsrun.out" "$TMP/wsrun.err" \
        "$ZOV" run -C "$wsapp"
    status=$?
    if [ "$status" -eq 0 ] \
       && grep -q "triple(7)=21" "$TMP/wsrun.out" \
       && grep -q "sqrt(4)=2" "$TMP/wsrun.out" \
       && cmp -s "$wsapp/zov.lock" "$TMP/ws.lock.expected"; then
        pass "pkg run output and preserves resolution lock"
    else
        fail "pkg run output and lock preservation (exit $status)"
        show_file "$TMP/wsrun.out"
        show_file "$TMP/wsrun.err"
    fi

    run_limited "$TMP/wstest.out" "$TMP/wstest.err" \
        "$ZOV" test -C "$wsapp"
    status=$?
    if [ "$status" -eq 0 ] \
       && grep -q "2 passed, 0 failed" "$TMP/wstest.out" \
       && cmp -s "$wsapp/zov.lock" "$TMP/ws.lock.expected"; then
        pass "pkg test harness and preserves resolution lock"
    else
        fail "pkg test harness and lock preservation (exit $status)"
        show_file "$TMP/wstest.out"
        show_file "$TMP/wstest.err"
    fi
}

run_pkg_help() {
    run_limited "$TMP/pkg-help.out" "$TMP/pkg-help.err" "$ZOV" pkg --help
    status=$?
    if [ "$status" -eq 0 ] \
       && grep -Fq 'fetch [--offline]' "$TMP/pkg-help.out" \
       && grep -Fq 'lock [--offline]' "$TMP/pkg-help.out"; then
        pass "zov pkg help documents offline fetch and lock flags"
    else
        fail "zov pkg help documents offline fetch and lock flags (exit $status)"
        show_file "$TMP/pkg-help.out"
        show_file "$TMP/pkg-help.err"
    fi
}

run_pkg_manifest_api() {
    printf '[package]\nname = "nul\000hidden"\n' >"$TMP/pkg-manifest-nul.zov.toml"
    printf '[package]\nname = "x\001y"\n' >"$TMP/pkg-manifest-control.zov.toml"
    printf '[package]\nname = "x\177y"\n' >"$TMP/pkg-manifest-del.zov.toml"
    printf '[package]\nname = "x\302\200y"\n' >"$TMP/pkg-manifest-c1.zov.toml"
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" "$ROOT/tests/pkg_manifest.c" \
        "$ROOT/pkg/manifest.c" "$ROOT/src/platform.c" \
        -o "$TMP/pkg-manifest-api-test" \
        >"$TMP/pkg-manifest-api-build.out" 2>"$TMP/pkg-manifest-api-build.err"; then
        fail "package manifest API fixture (build failed)"
        show_file "$TMP/pkg-manifest-api-build.err"
        return
    fi
    if run_limited "$TMP/pkg-manifest-api.out" "$TMP/pkg-manifest-api.err" \
        "$TMP/pkg-manifest-api-test" \
        "$ROOT/tests/fixtures/pkg_manifest/zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/invalid.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/invalid_inline_table.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/missing.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/conflicting_sources.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/duplicate_dependencies.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/unicode_escape.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/missing_comma.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/trailing_inline_content.zov.toml" \
        "$TMP/pkg-manifest-nul.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/unicode_nul.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/invalid_array.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/duplicate_revision.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/duplicate_package_field.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/duplicate_clib_field.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/duplicate_package_section.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/array_table.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/trailing_section_content.zov.toml" \
        "$TMP/pkg-manifest-control.zov.toml" \
        "$TMP/pkg-manifest-del.zov.toml" \
        "$TMP/pkg-manifest-c1.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_package_name.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_dependency_name.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_revision.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_section.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_edition.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_entry.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/overlong_freestanding.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/unsafe_package_name.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/unsafe_backslash_package_name.zov.toml" \
        "$ROOT/tests/fixtures/pkg_manifest/unsafe_dependency_name.zov.toml" \
        "$TMP/pkg-manifest-source-fields.toml"; then
        pass "package manifest API fixture"
    else
        fail "package manifest API fixture"
        show_file "$TMP/pkg-manifest-api.err"
    fi
}

run_pkg_lock_api() {
    mkdir "$TMP/pkg-lock-rename-target"
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" "$ROOT/tests/pkg_lock.c" "$ROOT/pkg/lock.c" \
        -o "$TMP/pkg-lock-api-test" \
        >"$TMP/pkg-lock-api-build.out" 2>"$TMP/pkg-lock-api-build.err"; then
        fail "package lock API fixture (build failed)"
        show_file "$TMP/pkg-lock-api-build.err"
        return
    fi
    if run_limited "$TMP/pkg-lock-api.out" "$TMP/pkg-lock-api.err" \
        "$TMP/pkg-lock-api-test" "$TMP/zov-lock-api.toml" \
        "$TMP/zov-lock-legacy.toml" "$TMP/zov-lock-old.toml" \
        "$TMP/zov-lock-invalid.toml" "$TMP/zov-lock-duplicate.toml" \
        "$TMP/pkg-lock-rename-target"; then
        pass "package lock API fixture"
    else
        fail "package lock API fixture"
        show_file "$TMP/pkg-lock-api.err"
    fi
}

run_pkg_resolver_api() {
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
        -I"$ROOT/include" -I"$ROOT/pkg" "$ROOT/tests/pkg_resolver.c" \
        "$ROOT/pkg/manifest.c" "$ROOT/pkg/lock.c" \
        "$ROOT/pkg/resolver.c" "$ROOT/src/platform.c" \
        -o "$TMP/pkg-resolver-api-test" \
        >"$TMP/pkg-resolver-api-build.out" \
        2>"$TMP/pkg-resolver-api-build.err"; then
        fail "package resolver API fixture (build failed)"
        show_file "$TMP/pkg-resolver-api-build.err"
        return
    fi
    if run_limited "$TMP/pkg-resolver-api.out" \
        "$TMP/pkg-resolver-api.err" "$TMP/pkg-resolver-api-test" \
        "$ROOT/tests/fixtures/pkg_resolver"; then
        pass "package resolver API fixture"
    else
        fail "package resolver API fixture"
        show_file "$TMP/pkg-resolver-api.err"
    fi
}

run_pkg_manifest_diagnostic() {
    bad_manifest_dir="$TMP/pkg-invalid-manifest"
    mkdir -p "$bad_manifest_dir"
    cp "$ROOT/tests/fixtures/pkg_manifest/invalid.zov.toml" \
        "$bad_manifest_dir/zov.toml"
    run_limited "$TMP/pkg-invalid-manifest.out" \
        "$TMP/pkg-invalid-manifest.err" "$ZOV" build -C "$bad_manifest_dir"
    status=$?
    if [ "$status" -ne 0 ] \
       && grep -Fq "$bad_manifest_dir/zov.toml:2: package.name must be a string" \
          "$TMP/pkg-invalid-manifest.err"; then
        pass "compiler reports line-numbered manifest errors"
    else
        fail "compiler reports line-numbered manifest errors (exit $status)"
        show_file "$TMP/pkg-invalid-manifest.out"
        show_file "$TMP/pkg-invalid-manifest.err"
    fi

    unsafe_name_dir="$TMP/pkg-unsafe-name"
    mkdir -p "$unsafe_name_dir/src"
    printf '%s\n' '[package]' 'name = "../../zov-path-traversal"' \
        'entry = "src/main.zov"' >"$unsafe_name_dir/zov.toml"
    printf '%s\n' 'export fn main() i32 = {' '    return 0;' '};' \
        >"$unsafe_name_dir/src/main.zov"
    if run_limited "$TMP/pkg-unsafe-name.out" "$TMP/pkg-unsafe-name.err" \
        "$ZOV" build -C "$unsafe_name_dir"; then
        status=0
    else
        status=$?
    fi
    unsafe_output_found=0
    for unsafe_output in "$TMP"/zov-path-traversal*; do
        if [ -e "$unsafe_output" ]; then
            unsafe_output_found=1
        fi
    done
    if [ "$status" -ne 0 ] && [ "$unsafe_output_found" -eq 0 ] \
       && grep -Fq 'package.name must be a safe path component' \
          "$TMP/pkg-unsafe-name.err"; then
        pass "compiler rejects package name path traversal"
    else
        fail "compiler rejects package name path traversal (exit $status)"
        show_file "$TMP/pkg-unsafe-name.out"
        show_file "$TMP/pkg-unsafe-name.err"
    fi
}

run_sanitizer() {
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=1
    export ASAN_OPTIONS
    : >"$TMP/asan_probe.log"
    asan_cc=
    asan_seen=' '

    # Compiling is not enough: some installations ship the ASan headers but
    # not the runtime library.  Probe both compile and run, and try the other
    # installed C compilers when the default one cannot produce an ASan binary.
    for asan_candidate in "${CC:-}" clang gcc cc; do
        [ -n "$asan_candidate" ] || continue
        if ! command -v "$asan_candidate" >/dev/null 2>&1; then
            continue
        fi
        asan_path=$(command -v "$asan_candidate")
        case $asan_seen in
            *" $asan_path "*) continue ;;
        esac
        asan_seen=$asan_seen$asan_path' '

        rm -f "$TMP/asan_probe"
        printf 'int main(void){return 0;}\n' >"$TMP/asan_probe.c"
        if ! run_limited "$TMP/asan_probe.cc.out" "$TMP/asan_probe.cc.err" \
            "$asan_candidate" -std=gnu11 -fsanitize=address \
            "$TMP/asan_probe.c" -o "$TMP/asan_probe"; then
            {
                printf '  %s: ASan compilation failed\n' "$asan_candidate"
                sed 's/^/    /' "$TMP/asan_probe.cc.err"
            } >>"$TMP/asan_probe.log"
            continue
        fi
        run_limited "$TMP/asan_probe.out" "$TMP/asan_probe.err" \
            "$TMP/asan_probe"
        status=$?
        if [ "$status" -ne 0 ]; then
            {
                printf '  %s: ASan binary exited %s\n' "$asan_candidate" "$status"
                sed 's/^/    /' "$TMP/asan_probe.err"
            } >>"$TMP/asan_probe.log"
            continue
        fi
        asan_cc=$asan_candidate
        break
    done

    if [ -z "$asan_cc" ]; then
        printf '    no installed C compiler could build and run an ASan binary:\n'
        show_file "$TMP/asan_probe.log"
        skip "asan smoke (no working -fsanitize=address toolchain)"
        return
    fi

    run_limited "$TMP/asan.c" "$TMP/asan.emit.err" \
        "$ZOV" --emit-c "$ROOT/tests/01_arith.zov"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "asan smoke (zovc --emit-c exited $status)"
        show_file "$TMP/asan.emit.err"
        return
    fi
    run_limited "$TMP/asan.cc.out" "$TMP/asan.cc.err" \
        "$asan_cc" -std=gnu11 -O1 -g -fsanitize=address \
        "$TMP/asan.c" -o "$TMP/asan_bin"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "asan smoke ($asan_cc C compile exited $status)"
        show_file "$TMP/asan.cc.err"
        return
    fi
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/asan.out" "$TMP/asan.err" \
        sh -c 'cd "$1" && exec "$2" < /dev/null' sh "$TMP" "$TMP/asan_bin"
    status=$?
    if [ "$status" -ne 42 ]; then
        fail "asan smoke (exit $status, want 42)"
        show_file "$TMP/asan.err"
        return
    fi
    if grep -q "ERROR: AddressSanitizer" "$TMP/asan.err"; then
        fail "asan smoke ($asan_cc reported an AddressSanitizer error)"
        show_file "$TMP/asan.err"
        return
    fi
    pass "asan smoke ($asan_cc)"
}

# Opt-in full sweep: ZOV_SANITIZE=1 runs every executable fixture under
# ASan+UBSan and fails on any sanitizer report.  The default suite keeps
# only the smoke test above so an ordinary run stays fast.
run_sanitizer_sweep() {
    if [ "${ZOV_SANITIZE:-0}" != "1" ]; then
        return 0
    fi
    sweep_cc=
    for sweep_candidate in clang gcc cc; do
        command -v "$sweep_candidate" >/dev/null 2>&1 || continue
        printf 'int main(void){return 0;}\n' >"$TMP/sweep_probe.c"
        if "$sweep_candidate" -std=c99 -fsanitize=address,undefined \
            "$TMP/sweep_probe.c" -o "$TMP/sweep_probe" >/dev/null 2>&1; then
            sweep_cc=$sweep_candidate
            break
        fi
    done
    if [ -z "$sweep_cc" ]; then
        fail "sanitizer sweep (no toolchain with -fsanitize=address,undefined)"
        return
    fi

    sweep_ok=0
    sweep_bad=0
    sweep_skip=0
    for sweep_src in "$ROOT"/tests/[0-9][0-9]_*.zov; do
        [ -f "$sweep_src" ] || continue
        sweep_base=${sweep_src##*/}
        sweep_base=${sweep_base%.zov}
        case $sweep_base in
            16_*) sweep_skip=$((sweep_skip + 1)); continue ;;
        esac
        sweep_c=$TMP/san-$sweep_base.c
        if [ "$sweep_base" = "11_test_blocks" ]; then
            if ! run_limited "$sweep_c" "$TMP/san-$sweep_base.emit.err" \
                "$ZOV" --test --emit-c "$sweep_src"; then
                fail "sanitizer sweep: $sweep_base (emit failed)"
                show_file "$TMP/san-$sweep_base.emit.err"
                sweep_bad=$((sweep_bad + 1))
                continue
            fi
        else
            if ! run_limited "$sweep_c" "$TMP/san-$sweep_base.emit.err" \
                "$ZOV" --emit-c "$sweep_src"; then
                fail "sanitizer sweep: $sweep_base (emit failed)"
                show_file "$TMP/san-$sweep_base.emit.err"
                sweep_bad=$((sweep_bad + 1))
                continue
            fi
        fi
        if ! "$sweep_cc" -std=c99 -O1 -g -fsanitize=address,undefined \
            -I"$ROOT/lib/std" -fno-omit-frame-pointer "$sweep_c" -lm \
            -o "$TMP/san-$sweep_base" >"$TMP/san-$sweep_base.cc.out" \
            2>"$TMP/san-$sweep_base.cc.err"; then
            fail "sanitizer sweep: $sweep_base (sanitized build failed)"
            show_file "$TMP/san-$sweep_base.cc.err"
            sweep_bad=$((sweep_bad + 1))
            continue
        fi
        sweep_dir=$TMP/san-run-$sweep_base
        rm -rf "$sweep_dir"
        mkdir -p "$sweep_dir"
        sweep_stdin=
        sweep_has_stdin=0
        case $sweep_base in
            17_std_io) sweep_stdin="first line"; sweep_has_stdin=1 ;;
            51_shell_workload)
                sweep_stdin="echo hello world\necho again\nexit"
                sweep_has_stdin=1 ;;
            53_zovsh_overwrite)
                # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
                sweep_stdin='echo hello world\nexport FOO=bar\necho $FOO\necho $NOPE\ncd /tmp\npwd\necho done\nexit'
                sweep_has_stdin=1 ;;
            56_zovsh_proc_fs)
                # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
                sweep_stdin='echo $GREETING\necho $NOPE\nruntrue\nexit'
                sweep_has_stdin=1 ;;
            21_long_stdin) sweep_stdin="$LONG_LINE"; sweep_has_stdin=1 ;;
        esac
        if [ "$sweep_has_stdin" -eq 1 ]; then
            printf '%b\n' "$sweep_stdin" >"$sweep_dir/stdin"
            sweep_input=$sweep_dir/stdin
        else
            sweep_input=/dev/null
        fi
        # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
        run_limited "$sweep_dir/stdout" "$sweep_dir/stderr" \
            sh -c 'cd "$1" && exec "$2" < "$3"' sh "$sweep_dir" \
            "$TMP/san-$sweep_base" "$sweep_input"
        sweep_status=$?
        if [ "$sweep_status" -ge 128 ]; then
            fail "sanitizer sweep: $sweep_base (terminated by signal)"
            show_file "$sweep_dir/stderr"
            sweep_bad=$((sweep_bad + 1))
            continue
        fi
        if grep -qE 'AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:' \
            "$sweep_dir/stderr"; then
            fail "sanitizer sweep: $sweep_base (sanitizer report)"
            show_file "$sweep_dir/stderr"
            sweep_bad=$((sweep_bad + 1))
            continue
        fi
        if [ "$sweep_has_stdin" -eq 1 ]; then
            if [ "$sweep_status" -ne 0 ]; then
                fail "sanitizer sweep: $sweep_base (exited $sweep_status)"
                show_file "$sweep_dir/stderr"
                sweep_bad=$((sweep_bad + 1))
                continue
            fi
            if [ "$(uname -s)" = "Darwin" ] && [ -f "$sweep_dir/stdout" ]; then
                sed 's|/private/tmp|/tmp|g' "$sweep_dir/stdout" > "$sweep_dir/stdout.tmp" && mv "$sweep_dir/stdout.tmp" "$sweep_dir/stdout"
            fi
            if [ -f "$ROOT/tests/$sweep_base.expected" ] \
                && ! cmp -s "$sweep_dir/stdout" \
                    "$ROOT/tests/$sweep_base.expected"; then
                fail "sanitizer sweep: $sweep_base (stdout mismatch)"
                diff "$ROOT/tests/$sweep_base.expected" \
                    "$sweep_dir/stdout" | sed 's/^/    /'
                sweep_bad=$((sweep_bad + 1))
                continue
            fi
        fi
        sweep_ok=$((sweep_ok + 1))
    done
    if [ "$sweep_bad" -ne 0 ]; then
        return
    fi
    pass "sanitizer sweep ($sweep_cc, $sweep_ok fixtures, $sweep_skip skipped)"
}

run_zovc_offline() {
    # 1. zovc init in an empty directory
    offdir=$TMP/offline_app
    rm -rf "$offdir"
    mkdir -p "$offdir"
    if run_limited "$TMP/init.out" "$TMP/init.err" "$ZOV" init -C "$offdir" \
        && [ -f "$offdir/zov.toml" ] && [ -f "$offdir/src/main.zov" ]; then
        if grep -q 'edition = "2026"' "$offdir/zov.toml" && grep -Fq "zovc = \"$ZOV_VERSION\"" "$offdir/zov.toml"; then
            pass "zovc init offline manifest"
        else
            fail "zovc init generated manifest missing expected metadata"
        fi
    else
        fail "zovc init failed"
        show_file "$TMP/init.err"
    fi

    # 2. zovc check, build, run in offdir
    if run_limited "$TMP/off_check.out" "$TMP/off_check.err" "$ZOV" check -C "$offdir"; then
        pass "zovc check offline project"
    else
        fail "zovc check offline project"
        show_file "$TMP/off_check.err"
    fi

    if run_limited "$TMP/off_build.out" "$TMP/off_build.err" "$ZOV" build -C "$offdir" \
        && [ -x "$offdir/target/offline_app" ]; then
        pass "zovc build offline project"
    else
        fail "zovc build offline project"
        show_file "$TMP/off_build.err"
    fi

    if run_limited "$TMP/off_run.out" "$TMP/off_run.err" "$ZOV" run -C "$offdir" \
        && grep -iq "hello from offline_app" "$TMP/off_run.out"; then
        pass "zovc run offline project"
    else
        fail "zovc run offline project"
        show_file "$TMP/off_run.err"
    fi

    # 3. Piped stdin pass-through with io::readline
    pipe_src=$TMP/pipe_stdin.zov
    cat >"$pipe_src" <<'EOF'
use std::io;
export fn main() i32 = {
    let r = io::readline();
    let line: String = match (r) {
        case let s: String => s,
        case Eof => String::new(),
        case IoError => String::new(),
    };
    io::println("received:" + line.view());
    line.free();
    return 0;
};
EOF
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/pipe.out" "$TMP/pipe.err" \
        sh -c 'printf "zov_stream_ok\n" | "$1" run "$2"' \
        sh "$ZOV" "$pipe_src"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && grep -q "received:zov_stream_ok" "$TMP/pipe.out"; then
        pass "zovc run with piped stdin"
    else
        fail "zovc run with piped stdin"
        show_file "$TMP/pipe.err"
    fi

    # 4. Edition validation: 2026 vs invalid edition
    if run_limited "$TMP/ed2026.out" "$TMP/ed2026.err" \
        "$ZOV" check --edition 2026 "$pipe_src"; then
        pass "zovc --edition 2026 accepted"
    else
        fail "zovc --edition 2026 rejected"
        show_file "$TMP/ed2026.err"
    fi

    if ! run_limited "$TMP/ed1999.out" "$TMP/ed1999.err" \
        "$ZOV" check --edition 1999 "$pipe_src" \
        && grep -q "E0903" "$TMP/ed1999.err"; then
        pass "zovc --edition 1999 rejected with E0903"
    else
        fail "zovc --edition 1999 did not report E0903"
        show_file "$TMP/ed1999.err"
    fi

    # 5. Local --pkg resolution for file and directory
    pkg_file=$TMP/mymath.zov
    cat >"$pkg_file" <<'EOF'
export fn add_nums(a: i32, b: i32) i32 = { return a + b; };
EOF
    pkg_dir=$TMP/pkg_dir_mod
    mkdir -p "$pkg_dir/src"
    cat >"$pkg_dir/src/lib.zov" <<'EOF'
export fn mul_nums(a: i32, b: i32) i32 = { return a * b; };
EOF
    main_pkg=$TMP/main_pkg_test.zov
    cat >"$main_pkg" <<'EOF'
use mymath;
use dirmod;
use std::io;
export fn main() i32 = {
    io::println("add=" + mymath::add_nums(10, 20));
    io::println("mul=" + dirmod::mul_nums(6, 7));
    return 0;
};
EOF
    if run_limited "$TMP/pkgrun.out" "$TMP/pkgrun.err" \
        "$ZOV" run --pkg mymath="$pkg_file" --pkg dirmod="$pkg_dir" "$main_pkg" \
        && grep -q "add=30" "$TMP/pkgrun.out" \
        && grep -q "mul=42" "$TMP/pkgrun.out"; then
        pass "zovc --pkg file and directory resolution"
    else
        fail "zovc --pkg resolution"
        show_file "$TMP/pkgrun.err"
    fi

    # 6. Negative offline manifest validations
    # 6a. Remote git dep without local mapping fails offline
    net_app=$TMP/net_app
    rm -rf "$net_app"
    mkdir -p "$net_app/src"
    cat >"$net_app/zov.toml" <<'EOF'
[package]
name = "net_app"
version = "0.1.0"
edition = "2026"

[dependencies]
remote_git = { git = "https://example.com/repo.git" }
EOF
    cat >"$net_app/src/main.zov" <<'EOF'
use remote_git;
fn main() void = {};
EOF
    if ! run_limited "$TMP/net.out" "$TMP/net.err" "$ZOV" build -C "$net_app" \
        && grep -q 'no matching lock pin' "$TMP/net.err" \
       && grep -q 'zov pkg fetch' "$TMP/net.err"; then
        pass "zovc offline rejection of unmapped network dependency"
    else
        fail "zovc did not reject unmapped network dependency"
        show_file "$TMP/net.err"
    fi

    # 6b. Future zovc version requirement fails
    future_app=$TMP/future_app
    version_major=${ZOV_VERSION%%.*}
    future_version=$((version_major + 1)).0.0
    rm -rf "$future_app"
    mkdir -p "$future_app/src"
    cat >"$future_app/zov.toml" <<EOF
[package]
name = "future_app"
version = "0.1.0"
zovc = "$future_version"
edition = "2026"
EOF
    cat >"$future_app/src/main.zov" <<'EOF'
fn main() void = {};
EOF
    if ! run_limited "$TMP/future.out" "$TMP/future.err" "$ZOV" build -C "$future_app" \
        && grep -Fq "package requires zovc >= $future_version" "$TMP/future.err"; then
        pass "zovc manifest compiler version check enforcement"
    else
        fail "zovc manifest compiler version check"
        show_file "$TMP/future.err"
    fi
}

run_staged_install() {
    staged_prefix=$TMP/staged_root
    rm -rf "$staged_prefix"
    if ! TIMEOUT_SECS=300 run_limited "$TMP/install.out" "$TMP/install.err" \
        "$ZOV_TEST_MAKE" install PREFIX="$staged_prefix"; then
        fail "staged make install execution"
        show_file "$TMP/install.err"
        return
    fi

    if [ ! -f "$staged_prefix/lib/std/internal/hoststr.zov" ]; then
        fail "staged make install missing hosted string helper"
        return
    fi
    if [ "${OS:-}" = "Windows_NT" ]; then
        if [ -x "$staged_prefix/bin/zov.exe" ] \
           && [ -x "$staged_prefix/bin/zovc.exe" ] \
           && [ -f "$staged_prefix/lib/std/io.zov" ] \
           && [ -f "$staged_prefix/include/runtime/zov_rt.h" ]; then
            pass "staged make install file layout"
        else
            fail "staged make install missing expected files"
            return
        fi
    elif [ -x "$staged_prefix/bin/zov" ] \
       && [ "$(readlink "$staged_prefix/bin/zovc")" = zov ] \
       && [ -x "$staged_prefix/bin/zovc" ] \
       && [ -f "$staged_prefix/lib/std/io.zov" ] \
       && [ -f "$staged_prefix/include/runtime/zov_rt.h" ]; then
        pass "staged make install file layout"
    else
        fail "staged make install missing expected files"
        return
    fi

    staged_zovc=$staged_prefix/bin/zovc
    staged_zov=$staged_prefix/bin/zov
    if [ "${OS:-}" = "Windows_NT" ]; then
        staged_zovc=$staged_zovc.exe
        staged_zov=$staged_zov.exe
    fi
    iso_dir=$TMP/iso_stage_dir
    rm -rf "$iso_dir"
    mkdir -p "$iso_dir"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    if run_limited "$TMP/staged_zovc.out" "$TMP/staged_zovc.err" \
        sh -c 'cd "$1" && exec "$2" --version' sh "$iso_dir" "$staged_zovc" \
        && grep -Fq "zovc $ZOV_VERSION" "$TMP/staged_zovc.out"; then
        pass "staged zovc binary execution"
    else
        fail "staged zovc binary execution"
        show_file "$TMP/staged_zovc.err"
    fi

    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    if run_limited "$TMP/staged_zov.out" "$TMP/staged_zov.err" \
        sh -c 'unset ZOVC; cd "$1" && exec "$2" pkg version' sh "$iso_dir" "$staged_zov" \
        && grep -Fq "zovc $ZOV_VERSION" "$TMP/staged_zov.out"; then
        pass "staged zov pkg execution"
    else
        fail "staged zov pkg execution"
        show_file "$TMP/staged_zov.err"
    fi

    # The staged install target rebuilds the repository's zovc alias. Restore
    # the fixture-enabled native test binary before package integration tests.
    if ! TIMEOUT_SECS=300 run_limited "$TMP/native_restore.out" "$TMP/native_restore.err" \
        env NATIVE_PKG_TEST=1 "$ZOV_TEST_MAKE" zovc; then
        fail "restore native package test binary after staged install"
        native_pkg_restore_failed=1
        show_file "$TMP/native_restore.out"
        show_file "$TMP/native_restore.err"
    fi
}

run_pkg_integration() {
    if [ "$native_pkg_restore_failed" = 1 ]; then
        skip "native package integration after binary restore failure"
        return
    fi

    skhome=$TMP/zov_home
    rm -rf "$skhome"
    mkdir -p "$skhome"
    ZOV_HOME=$skhome
    export ZOV_HOME

    # Path-only fetch and lock use the C resolver and canonical writer.
    zov_path_app=$TMP/zov_path_app
    rm -rf "$zov_path_app"
    cp -R "$ROOT/tests/fixtures/pkg_resolver/nested/root" "$zov_path_app"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    if run_limited "$TMP/sk_path_fetch.out" "$TMP/sk_path_fetch.err" \
        sh -c 'cd "$1" && exec "$2" pkg fetch' sh "$zov_path_app" "$ZOV" \
        && [ -f "$zov_path_app/zov.lock" ] \
       && grep -Fq 'lock_version = 1' "$zov_path_app/zov.lock" \
       && grep -Fq 'id = "root/alpha/common/leaf"' "$zov_path_app/zov.lock" \
       && grep -Fq 'parent_id = "root/alpha/common"' "$zov_path_app/zov.lock"; then
        pass "zov pkg fetch writes canonical transitive path lock"
    else
        fail "zov pkg fetch canonical path lock"
        show_file "$TMP/sk_path_fetch.err"
        return
    fi
    cp "$zov_path_app/zov.lock" "$TMP/zov-path-lock.expected"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    if run_limited "$TMP/sk_path_lock.out" "$TMP/sk_path_lock.err" \
        sh -c 'cd "$1" && exec "$2" pkg lock' sh "$zov_path_app" "$ZOV" \
        && cmp -s "$zov_path_app/zov.lock" "$TMP/zov-path-lock.expected"; then
        pass "zov pkg lock writes stable canonical path lock"
    else
        fail "zov pkg lock canonical path lock"
        show_file "$TMP/sk_path_lock.err"
    fi

    zov_path_bad=$TMP/zov_path_bad
    rm -rf "$zov_path_bad"
    mkdir -p "$zov_path_bad"
    cat >"$zov_path_bad/zov.toml" <<'EOF'
[package]
name = "broken_root"

[dependencies]
missing = { path = "../does-not-exist" }
EOF
    printf '%s\n' 'sentinel lock contents' >"$zov_path_bad/zov.lock"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    if ! run_limited "$TMP/sk_path_bad.out" "$TMP/sk_path_bad.err" \
        sh -c 'cd "$1" && exec "$2" pkg fetch' sh "$zov_path_bad" "$ZOV" \
        && grep -Fq 'sentinel lock contents' "$zov_path_bad/zov.lock"; then
        pass "zov pkg fetch failure preserves existing lock"
    else
        fail "zov pkg fetch failure overwrote existing lock"
        show_file "$TMP/sk_path_bad.err"
    fi

    zov_path_writer_bad=$TMP/zov_path_writer_bad
    rm -rf "$zov_path_writer_bad"
    cp -R "$ROOT/tests/fixtures/pkg_resolver/nested/root" \
        "$zov_path_writer_bad"
    mkdir "$zov_path_writer_bad/zov.lock"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_path_writer_bad.out" \
        "$TMP/sk_path_writer_bad.err" \
        sh -c 'cd "$1" && exec "$2" pkg lock' sh \
        "$zov_path_writer_bad" "$ZOV"
    path_writer_status=$?
    set -- "$zov_path_writer_bad"/zov.lock.tmp-*
    if [ "$path_writer_status" -ne 0 ] \
       && [ -d "$zov_path_writer_bad/zov.lock" ] \
       && [ ! -e "$1" ]; then
        pass "zov pkg lock reports atomic writer failure without temp residue"
    else
        fail "zov pkg lock atomic writer failure handling"
        show_file "$TMP/sk_path_writer_bad.err"
    fi

    # 1. Local Git repository fixture
    git_repo=$TMP/git_fixture
    rm -rf "$git_repo"
    mkdir -p "$git_repo/src"
    cat >"$git_repo/zov.toml" <<EOF
[package]
name = "gitdep"
version = "1.0.0"
edition = "2026"
zovc = "$ZOV_VERSION"
EOF
    cat >"$git_repo/src/lib.zov" <<'EOF'
export fn git_answer() i32 = {
    return 42;
};
EOF
    if ! (
        cd "$git_repo" && \
        git init -q && \
        git config user.name "Zov Tester" && \
        git config user.email "test@zov.lang" && \
        git add . && \
        git commit -q -m "Initial gitdep"
    ); then
        fail "git fixture initialization"
        return
    fi

    # 2. Test zov pkg add + fetch + run with Git dependency
    zov_git_app=$TMP/zov_git_app
    rm -rf "$zov_git_app"
    mkdir -p "$zov_git_app"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_init.out" "$TMP/sk_init.err" \
        sh -c 'cd "$1" && exec "$2" pkg init' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] || [ ! -f "$zov_git_app/zov.toml" ]; then
        fail "zov pkg init"
        show_file "$TMP/sk_init.err"
        return
    fi

    cat >"$zov_git_app/src/main.zov" <<'EOF'
use gitdep;
use std::io;
export fn main() i32 = {
    io::println("git_ans=" + gitdep::git_answer());
    return 0;
};
EOF

    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_add.out" "$TMP/sk_add.err" \
        sh -c 'cd "$1" && exec "$2" pkg add gitdep --git "file://'"$git_repo"'"' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ]; then
        fail "zov pkg add gitdep"
        show_file "$TMP/sk_add.out"
        show_file "$TMP/sk_add.err"
        return
    fi

    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_fetch.out" "$TMP/sk_fetch.err" \
        sh -c 'cd "$1" && exec "$2" pkg fetch' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && [ -f "$zov_git_app/zov.lock" ] \
       && grep -Fq 'name = "gitdep"' "$zov_git_app/zov.lock" \
       && grep -Fq 'source = "git"' "$zov_git_app/zov.lock"; then
        if grep -Fq 'lock_version = 1' "$zov_git_app/zov.lock"; then
            pass "zov pkg fetch git dependency & canonical lock generation"
        else
            fail "zov pkg fetch native git dependency lock format"
            show_file "$TMP/sk_fetch.err"
        fi
    else
        fail "zov pkg fetch git dependency"
        show_file "$TMP/sk_fetch.err"
    fi

    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_run.out" "$TMP/sk_run.err" \
        sh -c 'cd "$1" && exec "$2" pkg run' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && grep -q "git_ans=42" "$TMP/sk_run.out"; then
        pass "zov pkg run with git dependency"
    else
        fail "zov pkg run with git dependency"
        show_file "$TMP/sk_run.err"
    fi

    # 3. zov pkg tree
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tree.out" "$TMP/sk_tree.err" \
        sh -c 'cd "$1" && exec "$2" pkg tree' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && grep -q "gitdep" "$TMP/sk_tree.out"; then
        pass "zov pkg tree output"
    else
        fail "zov pkg tree output"
        show_file "$TMP/sk_tree.err"
    fi

    # 4. zov pkg build --offline uses cached dependency
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_off.out" "$TMP/sk_off.err" \
        sh -c 'cd "$1" && exec "$2" pkg build --offline' sh "$zov_git_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ]; then
        pass "zov pkg build --offline cached"
    else
        fail "zov pkg build --offline"
        show_file "$TMP/sk_off.err"
    fi

    # 5. URL tarball dependency fixture
    tar_pkg=$TMP/tar_fixture
    rm -rf "$tar_pkg"
    mkdir -p "$tar_pkg/src"
    cat >"$tar_pkg/zov.toml" <<EOF
[package]
name = "tardep"
version = "2.0.0"
edition = "2026"
zovc = "$ZOV_VERSION"
EOF
    cat >"$tar_pkg/src/lib.zov" <<'EOF'
export fn tar_val() i32 = {
    return 777;
};
EOF
    tar_file=$TMP/tardep-2.0.0.tar.gz
    tar_tmp=$TMP/tardep-2.0.0.tar
    (cd "$tar_pkg" && tar -cf - .) > "$tar_tmp"
    gzip -n "$tar_tmp"
    mv -f "$tar_tmp.gz" "$tar_file"
    if command -v sha256sum >/dev/null 2>&1; then
        tar_sha=$(sha256sum < "$tar_file")
        tar_sha=${tar_sha%% *}
    elif command -v sha256 >/dev/null 2>&1; then
        tar_sha=$(sha256 -q "$tar_file")
    else
        tar_sha=$(shasum -a 256 < "$tar_file")
        tar_sha=${tar_sha%% *}
    fi

    zov_tar_app=$TMP/zov_tar_app
    rm -rf "$zov_tar_app"
    mkdir -p "$zov_tar_app"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tar_init.out" "$TMP/sk_tar_init.err" \
        sh -c 'cd "$1" && exec "$2" pkg init' sh "$zov_tar_app" "$ZOV"
    cat >"$zov_tar_app/src/main.zov" <<'EOF'
use tardep;
use std::io;
export fn main() i32 = {
    io::println("tar_ans=" + tardep::tar_val());
    return 0;
};
EOF
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tar_add.out" "$TMP/sk_tar_add.err" \
        sh -c 'cd "$1" && exec "$2" pkg add tardep --url "file://'"$tar_file"'" --sha256 '"$tar_sha"'' sh "$zov_tar_app" "$ZOV"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tar_run.out" "$TMP/sk_tar_run.err" \
        sh -c 'cd "$1" && exec "$2" pkg run' sh "$zov_tar_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && grep -q "tar_ans=777" "$TMP/sk_tar_run.out"; then
        pass "zov pkg run with verified URL tarball dependency"
    else
        fail "zov pkg run with verified URL tarball dependency"
        show_file "$TMP/sk_tar_run.err"
    fi

    # 6. Checksum tamper test: mismatched SHA256 must be rejected
    zov_tamper_app=$TMP/zov_tamper_app
    rm -rf "$zov_tamper_app"
    mkdir -p "$zov_tamper_app"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tamp_init.out" "$TMP/sk_tamp_init.err" \
        sh -c 'cd "$1" && exec "$2" pkg init' sh "$zov_tamper_app" "$ZOV"
    bad_sha="0000000000000000000000000000000000000000000000000000000000000000"
    cat >>"$zov_tamper_app/zov.toml" <<EOF
tardep = { url = "file://$tar_file", sha256 = "$bad_sha" }
EOF
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/sk_tamp_fetch.out" "$TMP/sk_tamp_fetch.err" \
        sh -c 'cd "$1" && exec "$2" pkg fetch' sh "$zov_tamper_app" "$ZOV"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] \
       && { grep -q "checksum mismatch" "$TMP/sk_tamp_fetch.out" \
            || grep -q "download SHA-256 does not match" \
               "$TMP/sk_tamp_fetch.err"; }; then
        pass "zov pkg rejects tampered archive checksum"
    else
        fail "zov pkg did not reject tampered archive checksum"
        show_file "$TMP/sk_tamp_fetch.out"
        show_file "$TMP/sk_tamp_fetch.err"
    fi
}

run_pkg_install() {
    if [ "$native_pkg_restore_failed" = 1 ]; then
        skip "native package install after binary restore failure"
        return
    fi

    tool_source=$TMP/install_tool
    tool_prefix="$TMP/tool install prefix"
    mkdir -p "$tool_source/src"
    cat >"$tool_source/zov.toml" <<'EOF'
[package]
name = "install_tool"
version = "0.1.0"
entry = "src/main.zov"
edition = "2026"
EOF
    printf '%s\n' 'export fn main() i32 = { return 42; };' >"$tool_source/src/main.zov"
    tool_bin=$tool_prefix/bin/install_tool
    if [ "${OS:-}" = "Windows_NT" ]; then
        tool_bin=$tool_bin.exe
    fi
    run_limited "$TMP/tool_install.out" "$TMP/tool_install.err" \
        "$ZOV" pkg install "$tool_source" --prefix "$tool_prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] || [ ! -x "$tool_bin" ]; then
        fail "zov pkg install builds and installs an executable"
        show_file "$TMP/tool_install.out"
        show_file "$TMP/tool_install.err"
        return
    fi
    "$tool_bin"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 42 ]; then
        fail "installed Zov package returned wrong exit status"
        return
    fi
    printf '%s\n' 'invalid Zov source' >"$tool_source/src/main.zov"
    run_limited "$TMP/tool_bad.out" "$TMP/tool_bad.err" \
        "$ZOV" pkg install "$tool_source" --prefix "$tool_prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ]; then
        fail "zov pkg install accepted invalid source"
        return
    fi
    "$tool_bin"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 42 ]; then
        pass "zov pkg install preserves prior executable on build failure"
    else
        fail "zov pkg install clobbered prior executable"
    fi
}

run_tool_dispatch() {
    tool_dir=$TMP/tool-dispatch-bin
    tool_source=$TMP/tool-dispatch.c
    empty_path=$TMP/tool-dispatch-empty-path
    mkdir -p "$tool_dir" "$empty_path"
    cat >"$tool_source" <<'EOF'
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    int status = 0;
    for (int i = 1; i < argc; i++) {
        printf("arg:%s\n", argv[i]);
        if (strcmp(argv[i], "--exit=23") == 0)
            status = 23;
    }
    return status;
}
EOF
    if ! cc -std=c99 -Wall -Wextra -Werror -pedantic "$tool_source" \
        -o "$tool_dir/fixture" >"$TMP/tool-dispatch-build.out" \
        2>"$TMP/tool-dispatch-build.err"; then
        fail "zov tool dispatch fixture build"
        show_file "$TMP/tool-dispatch-build.err"
        return
    fi
    for command in fmt lint doc; do
        case $command in
            fmt) executable=zovfmt ;;
            lint) executable=zovlint ;;
            doc) executable=zovdoc ;;
        esac
        tool_path=$tool_dir/$executable
        if [ "${OS:-}" = "Windows_NT" ]; then
            tool_path=$tool_path.exe
        fi
        cp "$tool_dir/fixture" "$tool_path"

        PATH="$tool_dir:$PATH" "$ZOV" "$command" \
            "--output=$TMP/$command output/file.html" \
            >"$TMP/$command-dispatch.out" 2>"$TMP/$command-dispatch.err"
        shellcheck_status=$?
        if [ "$shellcheck_status" -eq 0 ] && grep -Fqx \
            "arg:--output=$TMP/$command output/file.html" \
            "$TMP/$command-dispatch.out"; then
            pass "zov $command preserves argument boundaries"
        else
            fail "zov $command preserves argument boundaries"
            show_file "$TMP/$command-dispatch.out"
            show_file "$TMP/$command-dispatch.err"
        fi

        PATH="$tool_dir:$PATH" "$ZOV" "$command" --exit=23 \
            >"$TMP/$command-dispatch-status.out" \
            2>"$TMP/$command-dispatch-status.err"
        shellcheck_status=$?
        if [ "$shellcheck_status" -eq 23 ]; then
            pass "zov $command forwards tool exit status"
        else
            fail "zov $command forwards tool exit status"
            show_file "$TMP/$command-dispatch-status.err"
        fi

        PATH="$empty_path" "$ZOV" "$command" --help \
            >"$TMP/$command-dispatch-missing.out" \
            2>"$TMP/$command-dispatch-missing.err"
        shellcheck_status=$?
        if [ "$shellcheck_status" -eq 127 ] && grep -Fqx \
            "zov: cannot find $executable; install it and add its bin directory to PATH" \
            "$TMP/$command-dispatch-missing.err"; then
            pass "zov $command reports missing tool"
        else
            fail "zov $command reports missing tool"
            show_file "$TMP/$command-dispatch-missing.err"
        fi
    done
}

run_packaging_and_installer() {
    # 1. Run make dist
    TIMEOUT_SECS=300 run_limited "$TMP/dist.out" "$TMP/dist.err" \
        "$ZOV_TEST_MAKE" dist
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ]; then
        fail "make dist execution"
        show_file "$TMP/dist.err"
        return
    fi
    pass "make dist generates release archives"

    # Windows uses install.ps1, which is exercised by the dedicated release
    # installer check in CI. install.sh intentionally supports Unix hosts only.
    if [ "${OS:-}" = "Windows_NT" ]; then
        pass "install.sh checks are covered by the Windows PowerShell installer CI step"
        return
    fi

    if TIMEOUT_SECS=120 run_limited "$TMP/install-replace.out" "$TMP/install-replace.err" \
        sh "$ROOT/tests/test-install-replace.sh"; then
        pass "install.sh replaces files during upgrades"
    else
        fail "install.sh replaces files during upgrades"
        show_file "$TMP/install-replace.err"
    fi

    case "$(uname -s)" in
        Linux) release_os=linux ;;
        Darwin) release_os=macos ;;
        FreeBSD) release_os=freebsd ;;
        *) release_os=unsupported ;;
    esac
    case "$(uname -m)" in
        x86_64|amd64) release_arch=x86_64 ;;
        aarch64|arm64) release_arch=aarch64 ;;
        *) release_arch=unsupported ;;
    esac
    release_archive="zov-${release_os}-${release_arch}.tar.gz"
    if [ "$release_os" = unsupported ] || [ "$release_arch" = unsupported ] \
       || [ ! -f "dist/$release_archive" ]; then
        fail "install.sh checksum fixture"
        echo "error: make dist did not produce the host archive: $release_archive" >&2
        return
    fi
    checksum_dist=$TMP/install-checksum-dist
    mkdir -p "$checksum_dist"
    cp "dist/$release_archive" "$checksum_dist/$release_archive"
    if [ ! -f dist/SHA256SUMS ]; then
        fail "install.sh checksum fixture"
        echo "error: make dist did not produce SHA256SUMS" >&2
        return
    fi
    cp dist/SHA256SUMS "$checksum_dist/SHA256SUMS"
    checksum_hash=$(awk -v name="$release_archive" \
        '$2 == name || $2 == "*" name { count++; value=tolower($1) }
         END { if (count != 1 || length(value) != 64 || value !~ /^[0-9a-f]+$/) exit 1; print value }' \
        "$checksum_dist/SHA256SUMS") || {
        fail "install.sh checksum fixture"
        echo "error: SHA256SUMS must contain exactly one valid entry for $release_archive" >&2
        return
    }
    if command -v sha256sum >/dev/null 2>&1; then
        release_digest=$(sha256sum "$checksum_dist/$release_archive" | awk '{ print tolower($1) }')
    elif command -v shasum >/dev/null 2>&1; then
        release_digest=$(shasum -a 256 "$checksum_dist/$release_archive" | awk '{ print tolower($1) }')
    elif command -v sha256 >/dev/null 2>&1; then
        release_digest=$(sha256 -q "$checksum_dist/$release_archive" | tr 'A-F' 'a-f')
    else
        fail "install.sh checksum fixture"
        echo "error: a SHA-256 utility is required to verify release archives" >&2
        return
    fi
    if [ "$release_digest" != "$checksum_hash" ]; then
        fail "install.sh checksum fixture"
        echo "error: SHA256SUMS does not match $release_archive" >&2
        return
    fi
    pass "install.sh checksum fixture"

    missing_manifest_dir=$TMP/install-missing-manifest
    mkdir -p "$missing_manifest_dir"
    cp "$checksum_dist/$release_archive" "$missing_manifest_dir/$release_archive"
    run_limited "$TMP/install-missing-manifest.out" "$TMP/install-missing-manifest.err" \
        ./install.sh --from-dir "$missing_manifest_dir" --prefix "$TMP/install-missing-prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] && grep -q 'checksum manifest not found' "$TMP/install-missing-manifest.err"; then
        pass "install.sh rejects missing checksum manifest"
    else
        fail "install.sh rejects missing checksum manifest"
        show_file "$TMP/install-missing-manifest.err"
    fi

    mismatched_manifest_dir=$TMP/install-mismatched-manifest
    mkdir -p "$mismatched_manifest_dir"
    cp "$checksum_dist/$release_archive" "$mismatched_manifest_dir/$release_archive"
    printf '%064d  %s\n' 0 "$release_archive" > "$mismatched_manifest_dir/SHA256SUMS"
    run_limited "$TMP/install-mismatched-manifest.out" "$TMP/install-mismatched-manifest.err" \
        ./install.sh --from-dir "$mismatched_manifest_dir" --prefix "$TMP/install-mismatched-prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] && grep -q 'SHA-256 verification failed' "$TMP/install-mismatched-manifest.err"; then
        pass "install.sh rejects checksum mismatch"
    else
        fail "install.sh rejects checksum mismatch"
        show_file "$TMP/install-mismatched-manifest.err"
    fi

    missing_entry_dir=$TMP/install-missing-entry
    mkdir -p "$missing_entry_dir"
    cp "$checksum_dist/$release_archive" "$missing_entry_dir/$release_archive"
    printf '%s  another-archive.tar.gz\n' "$checksum_hash" > "$missing_entry_dir/SHA256SUMS"
    run_limited "$TMP/install-missing-entry.out" "$TMP/install-missing-entry.err" \
        ./install.sh --from-dir "$missing_entry_dir" --prefix "$TMP/install-missing-entry-prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] && grep -q 'checksum entry for' "$TMP/install-missing-entry.err"; then
        pass "install.sh rejects missing archive checksum entry"
    else
        fail "install.sh rejects missing archive checksum entry"
        show_file "$TMP/install-missing-entry.err"
    fi

    duplicate_entries_dir=$TMP/install-duplicate-entries
    mkdir -p "$duplicate_entries_dir"
    cp "$checksum_dist/$release_archive" "$duplicate_entries_dir/$release_archive"
    printf '%s  %s\n%s  %s\n' \
        "$checksum_hash" "$release_archive" "$checksum_hash" "$release_archive" \
        > "$duplicate_entries_dir/SHA256SUMS"
    run_limited "$TMP/install-duplicate-entries.out" "$TMP/install-duplicate-entries.err" \
        ./install.sh --from-dir "$duplicate_entries_dir" --prefix "$TMP/install-duplicate-prefix"
    shellcheck_status=$?
    if [ "$shellcheck_status" -ne 0 ] && grep -q 'checksum entry for' "$TMP/install-duplicate-entries.err"; then
        pass "install.sh rejects duplicate archive checksum entries"
    else
        fail "install.sh rejects duplicate archive checksum entries"
        show_file "$TMP/install-duplicate-entries.err"
    fi

    # 2. Test the single archive and compatibility command names.
    both_prefix=$TMP/inst_both
    rm -rf "$both_prefix"
    run_limited "$TMP/inst_both.out" "$TMP/inst_both.err" \
        ./install.sh --from-dir "$checksum_dist" --prefix "$both_prefix"
    both_install_status=$?
    if [ "${OS:-}" = "Windows_NT" ]; then
        if [ "$both_install_status" -eq 0 ] \
           && [ -x "$both_prefix/bin/zov.exe" ] \
           && [ -x "$both_prefix/bin/zovc.exe" ] \
           && [ -f "$both_prefix/lib/std/io.zov" ]; then
            pass "install.sh unified archive layout"
        else
            fail "install.sh unified archive layout"
            show_file "$TMP/inst_both.err"
        fi
    elif [ "$both_install_status" -eq 0 ] \
       && [ -x "$both_prefix/bin/zov" ] \
       && [ "$(readlink "$both_prefix/bin/zovc")" = zov ] \
       && [ -x "$both_prefix/bin/zovc" ] \
       && [ -f "$both_prefix/lib/std/io.zov" ]; then
        pass "install.sh unified archive layout"
    else
        fail "install.sh unified archive layout"
        show_file "$TMP/inst_both.err"
    fi

    both_zovc=$both_prefix/bin/zovc
    if [ "${OS:-}" = "Windows_NT" ]; then
        both_zovc=$both_zovc.exe
    fi
    # Test that zovc and zov pkg work together from both_prefix
    iso_both=$TMP/iso_both_dir
    rm -rf "$iso_both"
    mkdir -p "$iso_both"
    # shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
    run_limited "$TMP/both_run.out" "$TMP/both_run.err" \
        sh -c 'cd "$1" && exec "$2" pkg version' sh "$iso_both" "$both_zovc"
    shellcheck_status=$?
    if [ "$shellcheck_status" -eq 0 ] && grep -Eq "zov(c)? 0\.10\.0" "$TMP/both_run.out"; then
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
run_exit  67_std_mem_contract tests/67_std_mem_contract.zov 0
run_exit  68_std_collections_contract tests/68_std_collections_contract.zov 0
run_exit  69_std_remaining_contract tests/69_std_remaining_contract.zov 0
run_exit  69_region tests/69_region.zov 0

# Inject failures through the runtime allocator hooks while executing the
# hosted Zov region code. Only the generated unit uses the hook declarations.
if run_limited "$TMP/region-failure.c" "$TMP/region-failure.emit.err" \
    "$ZOV" --emit-c "$ROOT/tests/region_failure.zov" \
    && cc -std=c99 -DZOV_FREESTANDING -Dmain=zov_generated_main \
        -I"$ROOT/lib/std" -c "$TMP/region-failure.c" -o "$TMP/region-failure.o" \
    && cc -std=c99 "$ROOT/tests/region_failure.c" "$TMP/region-failure.o" \
        -o "$TMP/region-failure" \
    && run_limited "$TMP/region-failure.out" "$TMP/region-failure.err" \
        "$TMP/region-failure"; then
    pass "region allocation failure, retry and matched release"
else
    fail "region allocation failure, retry and matched release"
    show_file "$TMP/region-failure.emit.err"
    show_file "$TMP/region-failure.err"
fi
if cc -std=c99 -pedantic-errors -Wall -Wextra -Werror \
    -I"$ROOT/lib/std" "$ROOT/tests/allocator_adapter.c" \
    -o "$TMP/allocator-adapter" >"$TMP/allocator-adapter.build.out" \
    2>"$TMP/allocator-adapter.build.err"; then
    if run_limited "$TMP/allocator-adapter.out" "$TMP/allocator-adapter.err" \
        "$TMP/allocator-adapter"; then
        pass "allocator adapter injectable failure semantics"
    else
        fail "allocator adapter injectable failure semantics (test failed)"
        show_file "$TMP/allocator-adapter.err"
    fi
else
    fail "allocator adapter injectable failure semantics (build failed)"
    show_file "$TMP/allocator-adapter.build.err"
fi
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
run_exit  66_return_field_reborrow tests/66_return_field_reborrow.zov 0
run_exit  65_cimport_noreturn tests/65_cimport_noreturn.zov 0
run_stdin 51_shell_workload tests/51_shell_workload.zov "echo hello world\necho again\nexit" tests/51_shell_workload.expected
# shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
run_stdin 53_zovsh_overwrite tests/53_zovsh_overwrite.zov 'echo hello world\nexport FOO=bar\necho $FOO\necho $NOPE\ncd /tmp\npwd\necho done\nexit' tests/53_zovsh_overwrite.expected
# shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
run_stdin 56_zovsh_proc_fs tests/56_zovsh_proc_fs.zov 'echo $GREETING\necho $NOPE\nruntrue\nexit' tests/56_zovsh_proc_fs.expected
run_exit  18_std_time tests/18_std_time.zov 0
run_exit  19_std_math tests/19_std_math_and_separators.zov 0
printf 'use std::math;\nexport fn main() i32 = { return math::abs(-2147483647 - 1); };\n' >"$TMP/math_abs_min.zov"
printf 'use std::math;\nexport fn main() i32 = { return math::randint(2, 1); };\n' >"$TMP/math_reversed.zov"
run_panic math_abs_min "$TMP/math_abs_min.zov" E1006 "assert failed:"
run_panic math_reversed "$TMP/math_reversed.zov" E1006 "assert failed:"
run_panic_release math_abs_min "$TMP/math_abs_min.zov" E1006 "assert failed:"
run_panic_release math_reversed "$TMP/math_reversed.zov" E1006 "assert failed:"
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
# shellcheck disable=SC2016 # expressions are intentionally deferred to a child shell or fixture.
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

run_pkg_manifest_api
run_pkg_lock_api
run_pkg_resolver_api
run_pkg_manifest_diagnostic
run_package
run_pkg_help

for neg in "$ROOT"/tests/neg/*.zov; do
    [ -e "$neg" ] || continue
    run_neg "$neg"
done

# ---------------------------------------------------------------------------
# Frontend, C driver, freestanding, sanitizers
# ---------------------------------------------------------------------------

run_frontend_api
run_syntax_view
if run_limited "$TMP/analysis-view.out" "$TMP/analysis-view.err" \
    sh "$ROOT/tests/analysis_view.sh" "$ZOVC" "$TMP"; then
    pass "checked analysis view v1"
else
    fail "checked analysis view v1"
    show_file "$TMP/analysis-view.out"
    show_file "$TMP/analysis-view.err"
fi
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
if TIMEOUT_SECS=180 run_limited "$TMP/hosted.out" "$TMP/hosted.err" \
    sh "$ROOT/tests/hosted_io.sh" "$ZOVC" "$TMP" "${sweep_cc:-}"; then
    pass "hosted I/O, filesystem failures, environment, process, time and math"
else
    fail "hosted I/O, filesystem failures, environment, process, time and math"
    show_file "$TMP/hosted.out"
    show_file "$TMP/hosted.err"
fi
run_zovc_offline
run_staged_install
run_pkg_integration
run_pkg_install
run_tool_dispatch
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

