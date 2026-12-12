#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

zov=$1
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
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
set -- cache-home/cache/git/*/"$first"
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

# URL dependencies are verified before publication and can be rebuilt offline
# from the digest-addressed archive when their extracted cache is modified.
mkdir -p "$tmp/url-package"
printf '%s\n' '[package]' 'name = "archive-child"' > "$tmp/url-package/zov.toml"
printf '%s\n' 'verified archive payload' > "$tmp/url-package/payload.txt"
tar -czf "$tmp/archive-child.tar.gz" -C "$tmp/url-package" .
if command -v sha256sum >/dev/null 2>&1; then
    archive_sha=$(sha256sum "$tmp/archive-child.tar.gz" | awk '{ print tolower($1) }')
elif command -v sha256 >/dev/null 2>&1; then
    archive_sha=$(sha256 -q "$tmp/archive-child.tar.gz" | tr 'A-F' 'a-f')
else
    archive_sha=$(shasum -a 256 "$tmp/archive-child.tar.gz" | awk '{ print tolower($1) }')
fi
mkdir "$tmp/url-project"
url_project=$tmp/url-project
if command -v cygpath >/dev/null 2>&1; then
    url_project=$(cygpath -am "$url_project")
fi
cd "$url_project"
export ZOV_HOME=./url-cache-home
printf '%s\n' '[package]' 'name = "url-parent"' '[dependencies]' \
    "archive_child = { url = \"file://$tmp/archive-child.tar.gz\", sha256 = \"$archive_sha\" }" > zov.toml
"$zov" pkg fetch
grep -F "sha256 = \"$archive_sha\"" zov.lock
test -f "url-cache-home/cache/dl/$archive_sha"
test -f "url-cache-home/cache/tar/$archive_sha/payload.txt"
printf '%s\n' tampered > "url-cache-home/cache/tar/$archive_sha/payload.txt"
"$zov" pkg fetch --offline
grep -F 'verified archive payload' "url-cache-home/cache/tar/$archive_sha/payload.txt"
grep -F "sha256 = \"$archive_sha\"" zov.lock

# A digest-verified package with no manifest is rejected after extraction.
# Its read-only member must not leave a private Windows staging directory.
mkdir "$tmp/read-only-package"
printf '%s\n' 'read-only archive member' > "$tmp/read-only-package/payload.txt"
chmod 444 "$tmp/read-only-package/payload.txt"
tar -czf "$tmp/read-only-package.tar.gz" -C "$tmp/read-only-package" .
if command -v sha256sum >/dev/null 2>&1; then
    readonly_sha=$(sha256sum "$tmp/read-only-package.tar.gz" | awk '{ print tolower($1) }')
elif command -v sha256 >/dev/null 2>&1; then
    readonly_sha=$(sha256 -q "$tmp/read-only-package.tar.gz" | tr 'A-F' 'a-f')
else
    readonly_sha=$(shasum -a 256 "$tmp/read-only-package.tar.gz" | awk '{ print tolower($1) }')
fi
cp zov.lock valid-url.lock
printf '%s\n' '[package]' 'name = "url-parent"' '[dependencies]' \
    "readonly_child = { url = \"file://$tmp/read-only-package.tar.gz\", sha256 = \"$readonly_sha\" }" > zov.toml
if "$zov" pkg fetch > missing-manifest.log 2>&1; then
    exit 1
fi
grep -F 'does not contain a regular zov.toml package manifest' missing-manifest.log
cmp valid-url.lock zov.lock
test ! -e "url-cache-home/cache/tar/$readonly_sha"
for stage in url-cache-home/cache/tar/.stage-*; do
    if [ -e "$stage" ]; then
        exit 1
    fi
done

printf '%s\n' 'lock_version = invalid' > zov.lock
cp zov.lock malformed.lock
if "$zov" pkg lock > invalid.log 2>&1; then
    exit 1
fi
cmp malformed.lock zov.lock

# Exercise the native command dispatcher end-to-end on a local path workspace.
"$zov" pkg --help > help.log
grep -F 'initialize a new zov package' help.log
"$zov" pkg version > version.log
grep -F 'zov' version.log
cp -R "$root/tests/pkg_workspace" "$tmp/native-workspace"
native_app=$tmp/native-workspace/app
if command -v cygpath >/dev/null 2>&1; then
    native_app=$(cygpath -am "$native_app")
fi
cd "$native_app"
export ZOV_HOME=./native-zov-home
"$zov" pkg tree > tree.log
grep -F 'mathdep (path:' tree.log
"$zov" pkg check --offline
"$zov" pkg build --offline --release
test -f target/app || test -f target/app.exe
"$zov" pkg run --offline > run.log
grep -F 'triple(7)=21' run.log

"$zov" pkg toolchain install test-version
"$zov" pkg toolchain list > toolchains.log
grep -F 'test-version' toolchains.log
"$zov" pkg toolchain status > status.log
grep -F 'active toolchain:' status.log

mkdir -p "$tmp/install-package/src"
printf '%s\n' '[package]' 'name = "hello"' 'version = "0.1.0"' \
    'entry = "src/main.zov"' > "$tmp/install-package/zov.toml"
printf '%s\n' 'export fn main() i32 = { return 0; };' \
    > "$tmp/install-package/src/main.zov"
"$zov" pkg install "$tmp/install-package" --prefix "$tmp/native-install"
test -f "$tmp/native-install/bin/hello" \
    || test -f "$tmp/native-install/bin/hello.exe"

mkdir -p "$tmp/add-project"
add_project=$tmp/add-project
if command -v cygpath >/dev/null 2>&1; then
    add_project=$(cygpath -am "$add_project")
fi
cd "$add_project"
printf '%s\n' '[package]' 'name = "adder"' 'version = "0.1.0"' > zov.toml
"$zov" pkg add mathdep --path ../native-workspace/mathdep
grep -F 'mathdep' zov.lock

printf '%s\n' 'native package CLI tests passed'
