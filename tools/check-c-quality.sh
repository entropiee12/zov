#!/bin/sh
# Format compiler C sources and run static analysis on them.
set -eu

cd "$(dirname "$0")/.."

uncrustify -c uncrustify.cfg --no-backup src/*.c include/*.h
uncrustify -c uncrustify.cfg --check src/*.c include/*.h
cppcheck --std=c99 --enable=warning,performance,portability \
    --error-exitcode=1 --inline-suppr \
    --suppressions-list=.cppcheck-suppressions -Iinclude src/*.c
