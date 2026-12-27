#!/bin/sh
set -eu

build_make=$1
host_profile=$2
cc=$3
cflags=$4
cppflags=$5
header=include/analysis.h
saved_dir=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" ".zov-module-header")
saved=$saved_dir/header
cp -p "$header" "$saved"
restore_header()
{
    touch -r "$saved" "$header"
    rm -f "$saved"
    rmdir "$saved_dir"
}
trap restore_header 0
trap 'exit 1' HUP INT TERM

# Seed both outputs before touching the analysis header. A clean checkout has
# no lexer object, so without this setup make would compile it independently
# of the analysis-header change and make the ownership assertion meaningless.
"$build_make" -f tools/compiler.mk \
    "HOST_PROFILE=$host_profile" "CC=$cc" "CFLAGS=$cflags" \
    "CPPFLAGS=$cppflags" src/analysis.o >/dev/null
"$build_make" -f tools/compiler.mk \
    "HOST_PROFILE=$host_profile" "CC=$cc" "CFLAGS=$cflags" \
    "CPPFLAGS=$cppflags" src/lexer.o >/dev/null

# Some make implementations compare timestamps at whole-second precision.
sleep 1
touch "$header"
analysis_plan=$(
    "$build_make" -f tools/compiler.mk \
        "HOST_PROFILE=$host_profile" "CC=$cc" "CFLAGS=$cflags" \
        "CPPFLAGS=$cppflags" src/analysis.o
)
case $analysis_plan in
    *"-c -o src/analysis.o"*) ;;
    *) printf '%s\n' 'analysis header did not schedule its owning module object' >&2; exit 1 ;;
esac

frontend_plan=$(
    "$build_make" -f tools/compiler.mk \
        "HOST_PROFILE=$host_profile" "CC=$cc" "CFLAGS=$cflags" \
        "CPPFLAGS=$cppflags" src/lexer.o
)
case $frontend_plan in
    *"-c -o src/lexer.o"*)
        printf '%s\n' 'analysis header scheduled an unrelated frontend object' >&2
        exit 1
        ;;
esac

printf '%s\n' 'module header rebuild boundaries passed'
