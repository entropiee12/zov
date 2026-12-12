#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

zov=$1
tmp=$(sh tools/mkdtemp.sh "${TMPDIR:-/tmp}" .zov-native-cli)
trap 'rm -rf "$tmp"' 0
trap 'exit 1' HUP INT TERM
git init -qb main "$tmp/source"
git -C "$tmp/source" config user.name 'ZOV package CLI test'
git -C "$tmp/source" config user.email 'zov-test@example.invalid'
printf '%s\n' '[package]' 'name = "child"' > "$tmp/source/zov.toml"
printf '%s\n' ignored.txt > "$tmp/source/.gitignore"
git -C "$tmp/source" add zov.toml .gitignore
git -C "$tmp/source" commit -qm first
first=$(git -C "$tmp/source" rev-parse HEAD)
mkdir "$tmp/project"
source=$tmp/source
if command -v cygpath >/dev/null 2>&1; then
    source=$(cygpath -am "$source")
fi
if [ -n "${OS-}" ] && [ -f "$zov.exe" ]; then
    zov=$zov.exe
fi
export ZOV_HOME=./cache-home
cd "$tmp/project"
printf '%s\n' '[package]' 'name = "parent"' '[dependencies]' \
    "child = { git = \"$source\", rev = \"main\" }" > zov.toml
if "$zov" pkg fetch --offine > option.log 2>&1; then
    exit 1
fi
grep -F 'usage: zov pkg fetch [--offline]' option.log
test ! -e zov.lock
test ! -e cache-home
if "$zov" pkg lock unexpected > option.log 2>&1; then
    exit 1
fi
test ! -e zov.lock
test ! -e cache-home
cp zov.toml valid.toml
write_git_source()
{
    printf '%s\n' '[package]' 'name = "parent"' '[dependencies]' \
        "child = { git = \"$1\", rev = \"main\" }" > zov.toml
}

for git_url in \
    'https://fixture:redacted-fixture-secret@example.invalid/child.git' \
    'ssh://git:redacted-fixture-secret@example.invalid/child.git' \
    'SSH://git:redacted-fixture-secret@example.invalid/child.git' \
    'https://example.invalid/child.git?token=redacted-fixture-secret' \
    'https://example.invalid/child.git#redacted-fixture-secret'; do
    write_git_source "$git_url"
    # Offline mode makes this policy check independent of network access.
    if "$zov" pkg fetch --offline > credentials.log 2>&1; then
        exit 1
    fi
    grep -F 'Git source URLs cannot contain credentials' credentials.log
    if grep -F 'redacted-fixture-secret' credentials.log; then
        exit 1
    fi
    test ! -e zov.lock
    test ! -e cache-home
done
write_git_source 'ssh://git@example.invalid/child.git'
if "$zov" pkg fetch --offline > username.log 2>&1; then
    exit 1
fi
grep -F 'offline Git fetch requires a pinned commit' username.log
test ! -e zov.lock
test ! -e cache-home
write_git_source 'SSH://git@example.invalid/child.git'
if "$zov" pkg fetch --offline > username.log 2>&1; then
    exit 1
fi
grep -F 'offline Git fetch requires a pinned commit' username.log
test ! -e zov.lock
test ! -e cache-home
mv valid.toml zov.toml
if "$zov" pkg fetch --offline > offline.log 2>&1; then
    exit 1
fi
test ! -f zov.lock
"$zov" pkg fetch
grep -F "commit = \"$first\"" zov.lock
cp zov.lock first.lock
printf '%s\n' next > "$tmp/source/new"
git -C "$tmp/source" add new
git -C "$tmp/source" commit -qm next
"$zov" pkg lock
cmp first.lock zov.lock
if "$zov" pkg fetch --offine > option.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
set -- cache-home/cache/native-git/*/"$first"
test "$#" -eq 1
checkout=$1
test -d "$checkout/.git"
for file in added.txt ignored.txt; do
    printf '%s\n' tampered > "$checkout/$file"
    if "$zov" pkg fetch --offline > dirty.log 2>&1; then
        exit 1
    fi
    cmp first.lock zov.lock
    rm "$checkout/$file"
done
printf '%s\n' '# tampered' >> "$checkout/zov.toml"
if "$zov" pkg lock --offline > dirty.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
git -C "$checkout" update-index --assume-unchanged zov.toml
if "$zov" pkg lock --offline > dirty.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
git -C "$checkout" update-index --no-assume-unchanged zov.toml
git -C "$checkout" checkout -- zov.toml
git -C "$checkout" update-index --skip-worktree zov.toml
if "$zov" pkg lock --offline > dirty.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
git -C "$checkout" update-index --no-skip-worktree zov.toml
mv "$tmp/source" "$tmp/hidden"
"$zov" pkg fetch --offline
cmp first.lock zov.lock
printf '%s\n' '[package]' 'name = "parent"' '[dependencies]' \
    "child = { git = \"$source\", rev = \"other\" }" > zov.toml
if "$zov" pkg lock --offline > offline.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
printf '%s\n' '[package]' 'name = "parent"' '[dependencies]' \
    "child = { git = \"$source\", rev = \"main\" }" > zov.toml
cp zov.toml valid.toml
write_git_source "$source-other"
if "$zov" pkg lock --offline > stale-source.log 2>&1; then
    exit 1
fi
grep -F 'offline Git fetch requires a pinned commit' stale-source.log
cmp first.lock zov.lock
mv valid.toml zov.toml
mv cache-home hidden-cache
if "$zov" pkg fetch --offline > offline.log 2>&1; then
    exit 1
fi
cmp first.lock zov.lock
printf '%s\n' 'lock_version = invalid' > zov.lock
cp zov.lock malformed.lock
if "$zov" pkg lock > invalid.log 2>&1; then
    exit 1
fi
cmp malformed.lock zov.lock
printf '%s\n' 'native package CLI tests passed'
