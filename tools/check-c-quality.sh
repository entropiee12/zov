#!/bin/sh
# Run static analysis on the compiler C sources.
set -eu

cd "$(dirname "$0")/.."

cppcheck --quiet --std=c99 --enable=warning,performance,portability \
    --error-exitcode=1 --inline-suppr \
    --suppressions-list=.cppcheck-suppressions -Iinclude src/*.c pkg/*.c
