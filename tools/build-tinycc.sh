#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

vendor_make=$1
directory=$2
if [ ! -f "$directory/configure" ]; then
    printf '%s\n' 'Initializing TinyCC submodule...'
    git submodule update --init --recursive "$directory"
fi

cd "$directory"
./configure --prefix=/usr >/dev/null
sed 's/^CFLAGS=.*/CFLAGS=-w -O2/' config.mak > config.mak.tmp
mv config.mak.tmp config.mak

# GNU make rules and flags belong to the upstream build alone.
unset MAKEFLAGS MFLAGS MAKEOVERRIDES
"$vendor_make" libtcc.a libtcc1.a >/dev/null
