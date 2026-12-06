#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Create a private temporary directory using only POSIX sh and mkdir.
set -eu

if [ "$#" -ne 2 ]; then
    printf '%s\n' "usage: $0 <existing-parent> <prefix>" >&2
    exit 2
fi

parent=$1
prefix=$2
case $prefix in
    ''|*[!A-Za-z0-9._-]*)
        printf '%s\n' 'temporary directory prefix must be a simple name' >&2
        exit 2
        ;;
esac
if [ ! -d "$parent" ]; then
    printf '%s\n' "temporary directory parent does not exist: $parent" >&2
    exit 1
fi
parent=$(cd "$parent" && pwd)
umask 077
attempt=0
while [ "$attempt" -lt 100 ]; do
    candidate=$parent/$prefix.$$.$attempt
    if mkdir "$candidate" 2>/dev/null; then
        printf '%s\n' "$candidate"
        exit 0
    fi
    attempt=$((attempt + 1))
done

printf '%s\n' "could not create a unique temporary directory in $parent" >&2
exit 1
