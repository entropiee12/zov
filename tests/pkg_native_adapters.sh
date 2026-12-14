#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=${TMPDIR:-/tmp}/zov-pkg-native-$$
mkdir "$tmp"
https_pid=
cleanup() {
    if [ -n "$https_pid" ]; then
        kill "$https_pid" 2>/dev/null || true
        wait "$https_pid" 2>/dev/null || true
    fi
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

git init -q -b main "$tmp/source"
git -C "$tmp/source" config user.name 'ZOV package adapter test'
git -C "$tmp/source" config user.email 'zov-test@example.invalid'
printf '%s\n' '[package]' 'name = "fixture"' > "$tmp/source/zov.toml"
git -C "$tmp/source" add zov.toml
git -C "$tmp/source" commit -qm 'Initial package'
git -C "$tmp/source" switch -qc feature
printf '%s\n' '# feature revision' > "$tmp/source/feature.txt"
git -C "$tmp/source" add feature.txt
git -C "$tmp/source" commit -qm 'Feature package revision'

cc=${CC:-cc}
git_cflags=$(pkg-config --cflags libgit2)
git_libs=$(pkg-config --libs libgit2)
curl_cflags=$(pkg-config --cflags libcurl)
curl_libs=$(pkg-config --libs libcurl)

# Keep manifest CRLF handling covered on Windows, where the full shell suite is
# not currently enabled because of unrelated command-line forwarding failures.
printf '[package]\r\nname = "crlf-fixture"\r\nversion = "1.2.3"\r\n' \
    > "$tmp/crlf-zov.toml"
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/include" -I"$root/pkg" "$root/tests/pkg_manifest_crlf.c" \
    "$root/pkg/manifest.c" "$root/src/platform.c" \
    -o "$tmp/pkg-manifest-crlf-test"
"$tmp/pkg-manifest-crlf-test" "$tmp/crlf-zov.toml"

# Verify that both system libraries have an HTTPS/TLS backend enabled.
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 $git_cflags $curl_cflags \
    "$root/tests/pkg_native_features.c" $git_libs $curl_libs \
    -o "$tmp/pkg-native-features"
"$tmp/pkg-native-features"

# pkg-config emits compiler flags; word splitting is intentional here.
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 $git_cflags \
    -I"$root/include" -I"$root/pkg" "$root/tests/pkg_git.c" \
    "$root/pkg/git.c" "$root/src/platform.c" $git_libs \
    -o "$tmp/pkg-git-test"
"$tmp/pkg-git-test" "$tmp/source" "$tmp/cache"

# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 -DZOV_PKG_TEST $curl_cflags \
    -I"$root/include" -I"$root/pkg" "$root/tests/pkg_download.c" \
    "$root/pkg/download.c" "$root/pkg/integrity.c" "$root/src/platform.c" $curl_libs \
    -o "$tmp/pkg-download-test"
"$tmp/pkg-download-test"

python3 "$root/tests/pkg_download_https_server.py" \
    "$root/tests/fixtures/pkg-download-test-cert.pem" \
    "$root/tests/fixtures/pkg-download-test-key.pem" "$tmp/download-ports" \
    >"$tmp/https-server.log" 2>&1 &
https_pid=$!
attempt=0
while [ ! -s "$tmp/download-ports" ]; do
    attempt=$((attempt + 1))
    if ! kill -0 "$https_pid" 2>/dev/null; then
        echo "HTTPS download fixture exited before startup:" >&2
        cat "$tmp/https-server.log" >&2
        exit 1
    fi
    if [ "$attempt" -ge 600 ]; then
        echo "HTTPS download fixture did not start" >&2
        cat "$tmp/https-server.log" >&2
        exit 1
    fi
    sleep 0.05
done
read -r https_port http_port < "$tmp/download-ports"
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 -DZOV_PKG_TEST $curl_cflags \
    -I"$root/include" -I"$root/pkg" "$root/tests/pkg_download_https.c" \
    "$root/pkg/download.c" "$root/pkg/integrity.c" "$root/src/platform.c" $curl_libs \
    -o "$tmp/pkg-download-https-test"
"$tmp/pkg-download-https-test" "$https_port" "$http_port" "$tmp/download-cache" \
    "$root/tests/fixtures/pkg-download-test-cert.pem"

printf '%s\n' 'policy fixture' > "$tmp/policy-source"
# Production builds reject local-file URLs even though the deterministic test
# fixture build enables them.
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -pedantic -O2 $curl_cflags \
    -I"$root/include" -I"$root/pkg" "$root/tests/pkg_download_policy.c" \
    "$root/pkg/download.c" "$root/pkg/integrity.c" "$root/src/platform.c" $curl_libs \
    -o "$tmp/pkg-download-policy-test"
"$tmp/pkg-download-policy-test" "file://$tmp/policy-source" "$tmp/policy-cache"
