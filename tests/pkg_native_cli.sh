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
mkdir "$tmp/source-fields"
(
    cd "$tmp/source-fields"
    printf '%s\n' '[package]' 'name = "source-fields"' > zov.toml
    "$zov" pkg fetch --offline
    printf '%s\n' '[package]' 'name = "source-fields"' '[dependencies]' \
        'child = { path = "../child", rev = "", sha256 = "" }' > zov.toml
    cp zov.lock expected.lock
    if "$zov" pkg fetch --offline > fetch.out 2> fetch.err; then
        echo "conflicting dependency fields unexpectedly accepted" >&2
        exit 1
    fi
    grep -F 'conflicts with its source' fetch.err
    cmp zov.lock expected.lock
)
(
    cd "$tmp/project"
    unset ZOV_HOME
    HOME=./user-home "$zov" pkg toolchain list
    test -d ./user-home/.zov/toolchains
    if command -v cygpath >/dev/null 2>&1; then
        unset HOME
        TEMP=./temp-home "$zov" pkg toolchain list
        test -d ./temp-home/.zov/toolchains
    fi
)
export ZOV_HOME=./cache-home
cd "$tmp/project"
cat > expected-help.log <<'EOF'
usage: zov pkg <command> [options]

commands:
  init [dir]       initialize a new zov package via zovc init
  install PATH     build and install an executable package
  fetch [--offline] fetch remote dependencies and write zov.lock
  add <name> ...   add a dependency (--git, --url, --path)
  check            run type/borrow checking via zovc check
  build            build the project via zovc build
  run              build and run via zovc run
  tree             display resolved dependency graph
  lock [--offline] alias for fetch
  toolchain        manage zovc toolchains (status, list, install)
  version          print version information
  help             display this help message
EOF
tr -d '\r' < expected-help.log > expected-help-normalized.log
"$zov" pkg > empty-raw.log
tr -d '\r' < empty-raw.log > empty.log
diff -u expected-help-normalized.log empty.log
"$zov" pkg --help > help-raw.log
tr -d '\r' < help-raw.log > help.log
diff -u expected-help-normalized.log help.log
mkdir "$tmp/cli-init"
(
    cd "$tmp/cli-init"
    unset ZOVC
    "$zov" pkg init demo > init.log
    grep -F "initialized zov package 'demo'" init.log
    grep -F 'name = "demo"' demo/zov.toml
    grep -F 'edition = "2026"' demo/zov.toml
    grep -F 'hello from demo' demo/src/main.zov
    "$zov" init -C "direct/demo project"
    "$zov" pkg init "native/demo project"
    grep -F 'name = "demo-project"' "direct/demo project/zov.toml"
    for file in zov.toml src/main.zov .gitignore; do
        cmp "direct/demo project/$file" "native/demo project/$file"
    done
    mkdir -p broken/zov.toml
    if "$zov" init -C broken; then exit 1; fi
    if "$zov" pkg init broken; then exit 1; fi
    ZOVC=./missing-compiler "$zov" pkg init fallback
    grep -F 'name = "fallback"' fallback/zov.toml
    cat > init-override.c <<'EOF'
#include <string.h>
int main(int argc, char **argv)
{
    if (argc != 3 || strcmp(argv[1], "init"))return 2;
    if (!strcmp(argv[2], "."))return 0;
    return !strcmp(argv[2], "custom dir") ? 37 : 3;
}
EOF
    "${CC:-cc}" init-override.c -o init-override.exe
    ZOVC=./init-override.exe "$zov" pkg init
    test ! -e zov.toml
    rc=0
    ZOVC=./init-override.exe "$zov" pkg init "custom dir" || rc=$?
    test "$rc" -eq 37
    test ! -e "custom dir"
)
if "$zov" pkg unsupported-command > unsupported.log 2>&1; then
    exit 1
fi
grep -F "zov pkg: unknown command 'unsupported-command'" unsupported.log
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
printf '%s\n' '[[package]]' 'name = "child"' 'source = "git"' \
    "git = \"$source\"" 'rev = "main"' > zov.lock
cp zov.lock legacy.lock
if "$zov" pkg fetch --offline > legacy.log 2>&1; then
    exit 1
fi
grep -F 'zov.lock uses a legacy format whose pins cannot be reused safely' legacy.log
cmp legacy.lock zov.lock
printf '%s\n' '[lock]' 'name = "child"' \
    "source = \"git:$source@$first\"" > zov.lock
cp zov.lock legacy.lock
if "$zov" pkg fetch --offline > legacy.log 2>&1; then
    exit 1
fi
grep -F 'zov.lock uses a legacy format whose pins cannot be reused safely' legacy.log
cmp legacy.lock zov.lock
cp zov.toml git.toml
printf '%s\n' '[package]' 'name = "parent"' '[dependencies]' \
    'child = { path = "../source" }' > zov.toml
printf '%s\n' '[[package]]' 'name = "child"' 'source = "path"' \
    'path = "../source"' > zov.lock
cp zov.lock legacy.lock
if "$zov" pkg fetch --offline > legacy.log 2>&1; then
    exit 1
fi
grep -F 'zov.lock uses a legacy format whose pins cannot be reused safely' legacy.log
cmp legacy.lock zov.lock
mv git.toml zov.toml
rm zov.lock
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
mkdir -p "$tmp/url-package/src"
printf '%s\n' '[package]' 'name = "archive-child"' > "$tmp/url-package/zov.toml"
printf '%s\n' 'export fn value() i32 = { return 21; };' \
    > "$tmp/url-package/src/lib.zov"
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
file_url()
{
    path=$1
    if command -v cygpath >/dev/null 2>&1; then
        path=$(cygpath -am "$path")
        prefix=file:///
    else
        prefix=file://
    fi
    path=$(printf '%s' "$path" | sed 's/%/%25/g; s/ /%20/g; s/#/%23/g; s/?/%3F/g')
    printf '%s%s\n' "$prefix" "$path"
}
archive_url=$(file_url "$tmp/archive-child.tar.gz")
cd "$url_project"
export ZOV_HOME=./url-cache-home
printf '%s\n' '[package]' 'name = "url-parent"' '[dependencies]' \
    "archive_child = { url = \"$archive_url\", sha256 = \"$archive_sha\" }" > zov.toml
"$zov" pkg fetch
grep -F "sha256 = \"$archive_sha\"" zov.lock
test -f "url-cache-home/cache/dl/$archive_sha"
test -f "url-cache-home/cache/tar/$archive_sha/payload.txt"
printf '%s\n' tampered > "url-cache-home/cache/tar/$archive_sha/payload.txt"
"$zov" pkg fetch --offline
grep -F 'verified archive payload' "url-cache-home/cache/tar/$archive_sha/payload.txt"
grep -F "sha256 = \"$archive_sha\"" zov.lock
mkdir -p src
printf '%s\n' 'use archive_child;' \
    'export fn main() i32 = { return archive_child::value() - 21; };' > src/main.zov
cp zov.lock "$tmp/url-compiler.lock"
printf '%s\n' 'export fn value() i32 = { return 999; };' \
    > "url-cache-home/cache/tar/$archive_sha/src/lib.zov"
(
    export ZOV_HOME="$url_project/url-cache-home"
    cd "$tmp"
    "$zov" check -C "$url_project"
    "$zov" build -C "$url_project"
    "$zov" run -C "$url_project"
)
grep -F 'return 21' "url-cache-home/cache/tar/$archive_sha/src/lib.zov"
cmp zov.lock "$tmp/url-compiler.lock"

# Archives with a single enclosing directory use the same read-only lookup.
tar -czf "$tmp/nested-child.tar.gz" -C "$tmp" url-package
if command -v sha256sum >/dev/null 2>&1; then
    nested_sha=$(sha256sum "$tmp/nested-child.tar.gz" | awk '{ print tolower($1) }')
elif command -v sha256 >/dev/null 2>&1; then
    nested_sha=$(sha256 -q "$tmp/nested-child.tar.gz" | tr 'A-F' 'a-f')
else
    nested_sha=$(shasum -a 256 "$tmp/nested-child.tar.gz" | awk '{ print tolower($1) }')
fi
nested_url=$(file_url "$tmp/nested-child.tar.gz")
printf '%s\n' '[package]' 'name = "url-parent"' '[dependencies]' \
    "archive_child = { url = \"$nested_url\", sha256 = \"$nested_sha\" }" > zov.toml
"$zov" pkg fetch
cp zov.lock "$tmp/nested-url-compiler.lock"
(
    export ZOV_HOME="$url_project/url-cache-home"
    cd "$tmp"
    "$zov" check -C "$url_project"
)
cmp zov.lock "$tmp/nested-url-compiler.lock"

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
readonly_url=$(file_url "$tmp/read-only-package.tar.gz")
printf '%s\n' '[package]' 'name = "url-parent"' '[dependencies]' \
    "readonly_child = { url = \"$readonly_url\", sha256 = \"$readonly_sha\" }" > zov.toml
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
(unset ZOVC; "$zov" pkg version) > self.log
ZOVC='' "$zov" pkg version > empty.log
ZOVC=./missing-compiler "$zov" pkg version > missing.log
cmp self.log empty.log
cmp self.log missing.log
ZOVC=zov-missing-compiler-115 "$zov" pkg version > missing-name.log
ZOVC=./ "$zov" pkg version > directory.log
cmp self.log missing-name.log
cmp self.log directory.log
if ! command -v cygpath >/dev/null 2>&1; then
    printf '%s\n' '#!/bin/sh' 'echo custom-compiler' > custom-zovc
    chmod +x custom-zovc
    ZOVC=./custom-zovc "$zov" pkg version > explicit.log
    PATH="$PWD:$PATH" ZOVC=custom-zovc "$zov" pkg version > path.log
    grep -Fx custom-compiler explicit.log
    cmp explicit.log path.log
    PATH=":$PATH" ZOVC=custom-zovc "$zov" pkg version > cwd.log
    cmp explicit.log cwd.log
else
    mkdir custom-bin
    printf '%s\n' '#include <stdio.h>' 'int main(void) { puts("custom-compiler"); return 0; }' \
        > custom-compiler.c
    "${CC:-cc}" custom-compiler.c -o custom-bin/custom-zovc.exe
    ZOVC=./custom-bin/custom-zovc "$zov" pkg version > explicit.log
    PATH="$PWD/custom-bin:$PATH" ZOVC=custom-zovc "$zov" pkg version > path.log
    grep -F custom-compiler explicit.log
    cmp explicit.log path.log
    mv custom-bin/custom-zovc.exe custom-bin/custom-zovc.com
    PATH="$PWD/custom-bin:$PATH" ZOVC=custom-zovc "$zov" pkg version > com.log
    cmp explicit.log com.log
fi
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

# Installation resolves the fetched graph offline and passes every package
# mapping to the selected compiler, including transitive dependencies.
install_repo=$tmp/install-dependency
install_project=$tmp/install-graph
mkdir -p "$install_repo/src" "$install_repo/leaf/src" "$install_project/src"
cat > "$install_repo/zov.toml" <<'EOF'
[package]
name = "install-dependency"
version = "1.0.0"
[dependencies]
leaf = { path = "leaf" }
EOF
printf '%s\n' '[package]' 'name = "leaf"' \
    > "$install_repo/leaf/zov.toml"
printf '%s\n' 'export fn value() i32 = { return 21; };' \
    > "$install_repo/leaf/src/lib.zov"
printf '%s\n' 'use leaf;' \
    'export fn value() i32 = { return leaf::value(); };' \
    > "$install_repo/src/lib.zov"
git -C "$install_repo" init -qb main
git -C "$install_repo" config user.name 'ZOV package CLI test'
git -C "$install_repo" config user.email 'zov-test@example.invalid'
git -C "$install_repo" add .
git -C "$install_repo" commit -qm initial
install_rev=$(git -C "$install_repo" rev-parse HEAD)
install_url=$(file_url "$install_repo")
cat > "$install_project/zov.toml" <<EOF
[package]
name = "install-graph"
edition = "2026"
[dependencies]
dep = { git = "$install_url", rev = "$install_rev" }
EOF
cat > "$install_project/src/main.zov" <<'EOF'
use dep;
use std::io;
export fn main() i32 = { io::println("value={dep::value()}"); return 0; };
EOF
(
    cd "$install_project"
    export ZOV_HOME="$tmp/install-graph-home"
    "$zov" pkg fetch
    cp zov.lock "$tmp/install-graph.lock"
)
mv "$install_repo" "$tmp/install-dependency-unavailable"

# Compiler project commands read the lock next to -C, resolve nested cached
# dependencies, and allow a flat --pkg override at any depth.
inner_repo=$tmp/compiler-inner
outer_repo=$tmp/compiler-outer
compiler_project=$tmp/compiler-project
mkdir -p "$inner_repo/src" "$outer_repo/src" "$compiler_project/src"
printf '%s\n' '[package]' 'name = "inner"' > "$inner_repo/zov.toml"
printf '%s\n' 'export fn value() i32 = { return 21; };' \
    > "$inner_repo/src/lib.zov"
for repo in "$inner_repo" "$outer_repo"; do
    git init -qb main "$repo"
    git -C "$repo" config user.name 'ZOV package CLI test'
    git -C "$repo" config user.email 'zov-test@example.invalid'
done
git -C "$inner_repo" add .
git -C "$inner_repo" commit -qm initial
inner_url=$(file_url "$inner_repo")
printf '%s\n' '[package]' 'name = "outer"' '[dependencies]' \
    "inner = { git = \"$inner_url\" }" > "$outer_repo/zov.toml"
printf '%s\n' 'use inner;' \
    'export fn value() i32 = { return inner::value(); };' > "$outer_repo/src/lib.zov"
git -C "$outer_repo" add .
git -C "$outer_repo" commit -qm initial
outer_url=$(file_url "$outer_repo")
printf '%s\n' '[package]' 'name = "compiler-project"' 'edition = "2026"' \
    '[dependencies]' "outer = { git = \"$outer_url\" }" > "$compiler_project/zov.toml"
printf '%s\n' 'use outer;' \
    'export fn main() i32 = { return outer::value() - 42; };' \
    > "$compiler_project/src/main.zov"
compiler_project_native=$compiler_project
compiler_home_native=$tmp/compiler-home
override_native=$tmp/compiler-override.zov
if command -v cygpath >/dev/null 2>&1; then
    compiler_project_native=$(cygpath -am "$compiler_project")
    compiler_home_native=$(cygpath -am "$tmp/compiler-home")
    override_native=$(cygpath -am "$tmp/compiler-override.zov")
fi
printf '%s\n' 'export fn value() i32 = { return 42; };' > "$tmp/compiler-override.zov"
(
    export ZOV_HOME="$compiler_home_native"
    cd "$compiler_project"
    "$zov" pkg fetch
    cp zov.lock "$tmp/compiler.lock"
    cd "$tmp"
    GIT_SSL_CAINFO="$tmp/no-such-ca" "$zov" check -C "$compiler_project_native"
    # Move the cached inner checkout out of the cache without altering outer.
    inner_commit=$(git -C "$inner_repo" rev-parse HEAD)
    set -- "$tmp/compiler-home"/cache/git/*/"$inner_commit"
    test "$#" -eq 1 && test -d "$1"
    mv "$1" "$tmp/inner-cached"
    if "$zov" check -C "$compiler_project_native" > "$tmp/missing-cache.log" 2>&1; then
        echo 'missing transitive cache unexpectedly accepted' >&2
        exit 1
    fi
    "$zov" check -C "$compiler_project_native" --pkg "inner=$override_native"
    "$zov" run -C "$compiler_project_native" --pkg "inner=$override_native"
    cmp "$compiler_project/zov.lock" "$tmp/compiler.lock"
    # Fully overridden and local-only projects ignore unrelated lock contents.
    printf '%s\n' 'not a lockfile' > "$compiler_project/zov.lock"
    cp "$compiler_project/zov.lock" "$tmp/malformed.lock"
    "$zov" check -C "$compiler_project_native" --pkg "outer=$override_native"
    cmp "$compiler_project/zov.lock" "$tmp/malformed.lock"
    printf '%s\n' '[package]' 'name = "compiler-project"' '[dependencies]' \
        'outer = { path = "../compiler-override.zov" }' > "$compiler_project/zov.toml"
    "$zov" check -C "$compiler_project_native"
    cmp "$compiler_project/zov.lock" "$tmp/malformed.lock"
    rm "$compiler_project/zov.lock"
    "$zov" check -C "$compiler_project_native"
    test ! -e "$compiler_project/zov.lock"
    # A new remote dependency below a local package also requires a pin.
    printf '%s\n' '[package]' 'name = "compiler-project"' '[dependencies]' \
        'outer = { path = "../compiler-outer" }' > "$compiler_project/zov.toml"
    if "$zov" check -C "$compiler_project_native" > "$tmp/no-pin.log" 2>&1; then
        echo 'unpinned transitive remote unexpectedly accepted' >&2
        exit 1
    fi
    grep -F 'zov pkg fetch' "$tmp/no-pin.log"
    "$zov" check -C "$compiler_project_native" --pkg "inner=$override_native"
    test ! -e "$compiler_project/zov.lock"
)

mkdir "$tmp/install-compiler-override"
cat > "$tmp/install-compiler-override/compiler.c" <<'EOF'
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
int main(int argc, char **argv)
{
    const char *compiler = getenv("ZOV_TEST_COMPILER");
    if (!compiler || argc < 5 || strcmp(argv[1], "build"))return 90;
    int edition = 0, release = 0, dep = 0, leaf = 0;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--edition") && i + 1 < argc
            && !strcmp(argv[i + 1], "2026"))edition = 1;
        if (!strcmp(argv[i], "--release"))release = 1;
        if (!strncmp(argv[i], "dep=", 4))dep = 1;
        if (!strncmp(argv[i], "leaf=", 5))leaf = 1;
    }
    if (!edition || !release || !dep || !leaf)return 91;
    if (getenv("ZOV_TEST_COMPILER_FAIL"))return 37;
    argv[0] = (char *)compiler;
#ifdef _WIN32
    return _spawnv(_P_WAIT, compiler, (const char * const *)argv);
#else
    execv(compiler, argv);
    return 92;
#endif
}
EOF
(
    cd "$tmp/install-compiler-override"
    "${CC:-cc}" compiler.c -o compiler.exe
    test_compiler=$zov
    install_source=$install_project
    install_prefix=$tmp/install-graph-prefix
    install_home=$tmp/install-graph-home
    if command -v cygpath >/dev/null 2>&1; then
        test_compiler=$(cygpath -am "$zov")
        install_source=$(cygpath -am "$install_project")
        install_prefix=$(cygpath -am "$install_prefix")
        install_home=$(cygpath -am "$install_home")
    fi
    export ZOV_TEST_COMPILER="$test_compiler" ZOV_HOME="$install_home"
    ZOVC=./compiler.exe "$zov" pkg install "$install_source" --prefix "$install_prefix"
    installed=$install_prefix/bin/install-graph
    if [ -f "$installed.exe" ]; then installed=$installed.exe; fi
    "$installed" > "$tmp/install-graph.out"
    grep -F 'value=21' "$tmp/install-graph.out"
    cmp "$tmp/install-graph.lock" "$install_project/zov.lock"
    rc=0
    ZOV_TEST_COMPILER_FAIL=1 ZOVC=./compiler.exe \
        "$zov" pkg install "$install_source" --prefix "$install_prefix" || rc=$?
    test "$rc" -eq 37
    cmp "$tmp/install-graph.lock" "$install_project/zov.lock"
    ZOV_HOME="$install_home-missing" ZOVC=./compiler.exe \
        "$zov" pkg install "$install_source" --prefix "$install_prefix" \
        > "$tmp/install-missing.log" 2>&1 && exit 1
    cmp "$tmp/install-graph.lock" "$install_project/zov.lock"
)

# Manager options end at --. Preserve each subsequent argument literally.
mkdir -p "$tmp/run-arguments/src"
cat > "$tmp/run-arguments/zov.toml" <<'EOF'
[package]
name = "run-arguments"
EOF
cat > "$tmp/run-arguments/src/main.zov" <<'EOF'
use std::env as env;
use std::io;

export fn main() i32 = {
    let mut i = 1usize;
    while (i < env::argscount()) {
        let arg = env::argat(i);
        io::println("arg=[{arg}]");
        i += 1usize;
    };
    return 0;
};
EOF
(
    cd "$tmp/run-arguments"
    "$zov" pkg run --offline --release -- 'two words' '' --release --offline \
        '$(touch injected);' '--' 'a"b' 'trailing\' > run.log
    tr -d '\r' < run.log | grep '^arg=' > args.log
    printf '%s\n' 'arg=[two words]' 'arg=[]' 'arg=[--release]' 'arg=[--offline]' \
        'arg=[$(touch injected);]' 'arg=[--]' 'arg=[a"b]' 'arg=[trailing\]' > expected-args.log
    diff -u expected-args.log args.log
    test ! -e injected
    "$zov" run src/main.zov -- 'two words' '' --release --offline \
        '$(touch injected);' '--' 'a"b' 'trailing\' > direct.log
    tr -d '\r' < direct.log | grep '^arg=' > direct-args.log
    diff -u expected-args.log direct-args.log
    test ! -e injected
)

# The resolver keeps both same-named transitive packages in the lock graph,
# but the compiler accepts only a flat alias-to-directory mapping. Reject
# this graph rather than silently binding both imports to the last directory.
cp -R "$root/tests/fixtures/pkg_resolver/nested/root" \
    "$tmp/alias-conflict"
alias_conflict=$tmp/alias-conflict
if command -v cygpath >/dev/null 2>&1; then
    alias_conflict=$(cygpath -am "$alias_conflict")
fi
(
    cd "$alias_conflict"
    export ZOV_HOME=./alias-conflict-home
    # A previously valid lock must survive rejection of the new compiler mapping.
    mkdir "$tmp/lock-seed"
    printf '%s\n' '[package]' 'name = "seed"' > "$tmp/lock-seed/zov.toml"
    (cd "$tmp/lock-seed" && "$zov" pkg lock --offline)
    cp "$tmp/lock-seed/zov.lock" zov.lock
    cp zov.lock previous.lock
    for command in check build run; do
        if "$zov" pkg "$command" --offline > alias-conflict.log 2>&1; then
            exit 1
        fi
        grep -F "dependency alias 'same' resolves to distinct packages" \
            alias-conflict.log
        grep -F 'root/alpha/same' alias-conflict.log
        grep -F 'root/same' alias-conflict.log
        cmp previous.lock zov.lock
    done
    rm zov.lock
    if "$zov" pkg check --offline > alias-conflict.log 2>&1; then
        exit 1
    fi
    test ! -e zov.lock
)

# The package CLI must honor a non-default manifest entry. Keep the default
# path present but invalid so a build that ignores `entry` fails immediately.
mkdir -p "$tmp/manifest-entry/src"
cat > "$tmp/manifest-entry/zov.toml" <<'EOF'
[package]
name = "manifest-entry"
entry = "src/selected.zov"
EOF
printf '%s\n' 'this is deliberately not valid Zov' \
    > "$tmp/manifest-entry/src/main.zov"
printf '%s\n' 'export fn main() i32 = { return 0; };' \
    > "$tmp/manifest-entry/src/selected.zov"
manifest_entry=$tmp/manifest-entry
if command -v cygpath >/dev/null 2>&1; then
    manifest_entry=$(cygpath -am "$manifest_entry")
fi
cd "$manifest_entry"
export ZOV_HOME=./manifest-entry-home
"$zov" pkg build --offline
test -f target/manifest-entry || test -f target/manifest-entry.exe

# A freestanding manifest build emits the kernel object named by the package.
mkdir -p "$tmp/manifest-freestanding"
cat > "$tmp/manifest-freestanding/zov.toml" <<'EOF'
[package]
name = "manifest-kernel"
entry = "kernel.zov"
freestanding = true
EOF
printf '%s\n' 'export fn kmain() void = {};' \
    > "$tmp/manifest-freestanding/kernel.zov"
manifest_freestanding=$tmp/manifest-freestanding
if command -v cygpath >/dev/null 2>&1; then
    manifest_freestanding=$(cygpath -am "$manifest_freestanding")
fi
cd "$manifest_freestanding"
export ZOV_HOME=./manifest-freestanding-home
"$zov" pkg build --offline
test -f target/manifest-kernel.o
cd "$native_app"
export ZOV_HOME=./native-zov-home

case $(uname -s) in
    Darwin) toolchain_os=macos ;;
    FreeBSD) toolchain_os=freebsd ;;
    Linux*) toolchain_os=linux ;;
    MINGW*|MSYS*|CYGWIN*) toolchain_os=windows ;;
    *) printf '%s\n' "unsupported native test host: $(uname -s)" >&2; exit 1 ;;
esac
case $(uname -m) in
    x86_64|amd64) toolchain_arch=x86_64 ;;
    aarch64|arm64) toolchain_arch=aarch64 ;;
    *) printf '%s\n' "unsupported native test architecture: $(uname -m)" >&2; exit 1 ;;
esac
toolchain_target=$toolchain_os-$toolchain_arch
toolchain_payload=$tmp/toolchain-payload
toolchain_release=$tmp/toolchain-releases/releases/download/test-version
mkdir -p "$toolchain_payload/bin" "$toolchain_payload/lib/std" \
    "$toolchain_payload/include/runtime" "$toolchain_release"
if [ "$toolchain_os" = windows ]; then
    : > "$toolchain_payload/bin/zov.exe"
    cp "$toolchain_payload/bin/zov.exe" "$toolchain_payload/bin/zovc.exe"
else
    : > "$toolchain_payload/bin/zov"
    chmod 755 "$toolchain_payload/bin/zov"
    ln -s zov "$toolchain_payload/bin/zovc"
fi
cp "$root/runtime/zov_rt.h" "$toolchain_payload/include/runtime/zov_rt.h"
toolchain_asset=zov-$toolchain_target.tar.gz
tar -czf "$toolchain_release/$toolchain_asset" -C "$toolchain_payload" .
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$toolchain_release" && sha256sum "$toolchain_asset") > "$toolchain_release/SHA256SUMS"
elif command -v sha256 >/dev/null 2>&1; then
    toolchain_sha=$(sha256 -q "$toolchain_release/$toolchain_asset" | tr 'A-F' 'a-f')
    printf '%s  %s\n' "$toolchain_sha" "$toolchain_asset" > "$toolchain_release/SHA256SUMS"
else
    (cd "$toolchain_release" && shasum -a 256 "$toolchain_asset") > "$toolchain_release/SHA256SUMS"
fi
toolchain_base=$tmp/toolchain-releases/releases
if command -v cygpath >/dev/null 2>&1; then
    toolchain_base=$(cygpath -am "$toolchain_base")
    toolchain_base=file:///$toolchain_base
else
    toolchain_base=file://$toolchain_base
fi
export ZOV_TEST_RELEASE_BASE_URL=$toolchain_base
"$zov" pkg toolchain install test-version
test -f "native-zov-home/toolchains/test-version/bin/zov" \
    || test -f "native-zov-home/toolchains/test-version/bin/zov.exe"
printf '%s\n' preserve > native-zov-home/toolchains/test-version/sentinel
if "$zov" pkg toolchain install test-version > existing-toolchain.log 2>&1; then
    exit 1
fi
grep -F 'already exists' existing-toolchain.log
grep -F preserve native-zov-home/toolchains/test-version/sentinel

latest_release=$tmp/toolchain-releases/releases/latest/download
mkdir -p "$latest_release"
cp "$toolchain_release/$toolchain_asset" "$latest_release/$toolchain_asset"
cp "$toolchain_release/SHA256SUMS" "$latest_release/SHA256SUMS"
"$zov" pkg toolchain install latest
test -f native-zov-home/toolchains/latest/bin/zov \
    || test -f native-zov-home/toolchains/latest/bin/zov.exe

url_tag_release=$tmp/toolchain-releases/releases/download/url-test
mkdir -p "$url_tag_release"
cp "$toolchain_release/$toolchain_asset" "$url_tag_release/$toolchain_asset"
cp "$toolchain_release/SHA256SUMS" "$url_tag_release/SHA256SUMS"
toolchain_release_url=https://github.com/entropiee12/zov/releases/download/url-test/$toolchain_asset
"$zov" pkg toolchain install "$toolchain_release_url"
test -f native-zov-home/toolchains/url-test/bin/zov \
    || test -f native-zov-home/toolchains/url-test/bin/zov.exe

# A checksum mismatch must fail before creating a toolchain directory.
bad_checksum_release=$tmp/toolchain-releases/releases/download/bad-checksum
mkdir -p "$bad_checksum_release"
cp "$toolchain_release/$toolchain_asset" "$bad_checksum_release/$toolchain_asset"
printf '%s  %s\n' \
    '0000000000000000000000000000000000000000000000000000000000000000' \
    "$toolchain_asset" > "$bad_checksum_release/SHA256SUMS"
if "$zov" pkg toolchain install bad-checksum > bad-checksum.log 2>&1; then
    exit 1
fi
grep -F 'SHA-256 does not match' bad-checksum.log
test ! -e native-zov-home/toolchains/bad-checksum

# A digest-valid but incomplete archive is rejected and its staging tree removed.
bad_layout_payload=$tmp/toolchain-bad-layout
bad_layout_release=$tmp/toolchain-releases/releases/download/bad-layout
mkdir -p "$bad_layout_payload/bin" "$bad_layout_release"
if [ "$toolchain_os" = windows ]; then
    : > "$bad_layout_payload/bin/zov.exe"
else
    : > "$bad_layout_payload/bin/zov"
    chmod 755 "$bad_layout_payload/bin/zov"
fi
tar -czf "$bad_layout_release/$toolchain_asset" -C "$bad_layout_payload" .
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$bad_layout_release" && sha256sum "$toolchain_asset") \
        > "$bad_layout_release/SHA256SUMS"
elif command -v sha256 >/dev/null 2>&1; then
    bad_layout_sha=$(sha256 -q "$bad_layout_release/$toolchain_asset" | tr 'A-F' 'a-f')
    printf '%s  %s\n' "$bad_layout_sha" "$toolchain_asset" \
        > "$bad_layout_release/SHA256SUMS"
else
    (cd "$bad_layout_release" && shasum -a 256 "$toolchain_asset") \
        > "$bad_layout_release/SHA256SUMS"
fi
if "$zov" pkg toolchain install bad-layout > bad-layout.log 2>&1; then
    exit 1
fi
grep -F 'does not contain a valid Zov toolchain layout' bad-layout.log
test ! -e native-zov-home/toolchains/bad-layout
for stage in native-zov-home/toolchains/.toolchain-install-*; do
    if [ -e "$stage" ]; then
        exit 1
    fi
done

"$zov" pkg toolchain list > toolchains.log
grep -F 'test-version' toolchains.log
grep -F 'latest' toolchains.log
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
source_git_url=$(file_url "$tmp/hidden")
"$zov" pkg add gitdep --git "$source_git_url" --rev "$first"
grep -F "gitdep = { git = \"$source_git_url\", rev = \"$first\" }" zov.toml
grep -F "commit = \"$first\"" zov.lock
# Confirm pkg add checked out and recorded the exact requested commit, even
# though the local repository's default branch advanced after the pin.
git -C "$tmp/hidden" checkout -q main
printf '%s\n' later > "$tmp/hidden/later"
git -C "$tmp/hidden" add later
git -C "$tmp/hidden" commit -qm later
next=$(git -C "$tmp/hidden" rev-parse HEAD)
test "$next" != "$first"
set -- native-zov-home/cache/git/*/"$first"
test "$#" -eq 1
test "$(git -C "$1" rev-parse HEAD)" = "$first"
"$zov" pkg fetch
grep -F "commit = \"$first\"" zov.lock
if grep -F "commit = \"$next\"" zov.lock; then
    exit 1
fi
"$zov" pkg add urldep --url "$archive_url" --sha256 "$archive_sha"
grep -F "urldep = { url = \"$archive_url\", sha256 = \"$archive_sha\" }" zov.toml
grep -F "sha256 = \"$archive_sha\"" zov.lock
test -f "native-zov-home/cache/dl/$archive_sha"
test -f "native-zov-home/cache/tar/$archive_sha/payload.txt"

# Exercise libcurl against a pinned public HTTPS archive with the platform's
# default trust store. The immutable codeload commit and SHA keep this live
# TLS check repeatable across the supported release runners.
mkdir "$tmp/https-project"
https_project=$tmp/https-project
if command -v cygpath >/dev/null 2>&1; then
    https_project=$(cygpath -am "$https_project")
fi
cd "$https_project"
export ZOV_HOME=./https-cache-home
https_archive_url=https://codeload.github.com/entropiee12/zovfmt/tar.gz/d73670e3b36ad8e89f1bbd06ab936b40f7bd942e
https_archive_sha=8734816eabd29a87544ae81d41497310a4e6ce64639ccb933703f7dfefd6110b
printf '%s\n' '[package]' 'name = "live-https-parent"' > zov.toml
"$zov" pkg add zovfmt --url "$https_archive_url" --sha256 "$https_archive_sha"
grep -F "zovfmt = { url = \"$https_archive_url\", sha256 = \"$https_archive_sha\" }" zov.toml
grep -F "sha256 = \"$https_archive_sha\"" zov.lock
test -f "https-cache-home/cache/dl/$https_archive_sha"
test -f "https-cache-home/cache/tar/$https_archive_sha/zovfmt-d73670e3b36ad8e89f1bbd06ab936b40f7bd942e/zov.toml"

# Verify a downstream Zov application can be fetched at an immutable Git
# revision, built, and installed by the current native package manager.
mkdir "$tmp/zovlint-project"
zovlint_project=$tmp/zovlint-project
if command -v cygpath >/dev/null 2>&1; then
    zovlint_project=$(cygpath -am "$zovlint_project")
fi
cd "$zovlint_project"
export ZOV_HOME=./zovlint-cache-home
zovlint_git=https://github.com/entropiee12/zovlint.git
zovlint_rev=1b4650d164432525c527132217ec29864d5c3e65
printf '%s\n' '[package]' 'name = "zovlint-smoke"' > zov.toml
"$zov" pkg add zovlint --git "$zovlint_git" --rev "$zovlint_rev"
grep -F "commit = \"$zovlint_rev\"" zov.lock
zovlint_source=$(find zovlint-cache-home/cache/git -type f -name zov.toml -print \
    | sed 's@/zov.toml$@@')
test -n "$zovlint_source"
"$zov" pkg install "$zovlint_source" --prefix "$tmp/zovlint-prefix"
zovlint_bin=$tmp/zovlint-prefix/bin/zovlint
if [ -n "${OS-}" ]; then
    zovlint_bin=$zovlint_bin.exe
fi
"$zovlint_bin" --help > zovlint-help.log
grep -F 'Usage: zovlint' zovlint-help.log
printf '%s\n' 'export fn main() i32 = {' '    return 0;' '};' > zovlint-valid.zov
"$zovlint_bin" --compiler "$zov" zovlint-valid.zov > zovlint-valid.log
test ! -s zovlint-valid.log
printf '%s\n' 'ZL002 = error' > zovlint-config
printf '%s \n' 'export fn main() i32 = {}' > zovlint-trailing-space.zov
if "$zovlint_bin" --compiler "$zov" --config zovlint-config \
    zovlint-trailing-space.zov > zovlint-finding.log; then
    exit 1
else
    zovlint_status=$?
fi
test "$zovlint_status" -eq 1
grep -F 'ZL002' zovlint-finding.log

printf '%s\n' 'native package CLI tests passed'
