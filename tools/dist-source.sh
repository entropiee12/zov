#!/bin/sh
# Build the corresponding source archive from the checked-out revision.
set -eu

destination=$1
tinycc=vendor/tinycc
revision=$(git rev-parse HEAD)
tinycc_revision=$(git rev-parse "$revision:$tinycc")
if [ "$(git -C "$tinycc" rev-parse HEAD)" != "$tinycc_revision" ]; then
    printf '%s\n' 'Check out the pinned TinyCC submodule before packaging source.' >&2
    exit 1
fi

mkdir -p "$destination"
temporary=$(sh tools/mkdtemp.sh "$destination" .zov-source)
trap 'rm -rf "$temporary"' EXIT
trap 'exit 1' HUP INT TERM

git archive --format=tar --prefix=zov-source/ "$revision" > "$temporary/project.tar"
git -C "$tinycc" archive --format=tar --prefix="zov-source/$tinycc/" "$tinycc_revision" > "$temporary/tinycc.tar"
tar -xf "$temporary/project.tar" -C "$temporary"
tar -xf "$temporary/tinycc.tar" -C "$temporary"
tar -cf "$temporary/zov-source.tar" -C "$temporary" zov-source
gzip -n "$temporary/zov-source.tar"
mv -f "$temporary/zov-source.tar.gz" "$destination/zov-source.tar.gz"
