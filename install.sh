#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Zov Installer for Linux, macOS (x86_64 / aarch64), and FreeBSD (x86_64)
set -eu

REPO="entropiee12/zov"
VERSION="${ZOV_VERSION:-latest}"
PREFIX="${PREFIX:-/usr/local}"
FROM_DIR=""

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            shift
            PREFIX="$1"
            ;;
        --version)
            shift
            VERSION="$1"
            ;;
        --from-dir)
            shift
            FROM_DIR="$1"
            ;;
        -h|--help)
            echo "usage: install.sh [options]"
            echo ""
            echo "options:"
            echo "  --prefix <dir>           installation prefix (default: /usr/local)"
            echo "  --version <tag>          release version to install (default: latest)"
            echo "  --from-dir <dir>         install from local directory containing tarballs"
            echo "  -h, --help               display this help message"
            exit 0
            ;;
        *)
            echo "error: unknown option '$1'" >&2
            exit 1
            ;;
    esac
    shift
done

OS_RAW="$(uname -s)"
ARCH_RAW="$(uname -m)"

case "$OS_RAW" in
    Linux)  OS="linux" ;;
    Darwin) OS="macos" ;;
    FreeBSD) OS="freebsd" ;;
    *)
        echo "error: unsupported operating system '$OS_RAW'" >&2
        exit 1
        ;;
esac

case "$ARCH_RAW" in
    x86_64|amd64)   ARCH="x86_64" ;;
    aarch64|arm64)  ARCH="aarch64" ;;
    *)
        echo "error: unsupported architecture '$ARCH_RAW'" >&2
        exit 1
        ;;
esac

TARGET="${OS}-${ARCH}"

if [ -n "$FROM_DIR" ]; then
    case "$FROM_DIR" in
        /*) ;;
        *)  FROM_DIR="$(cd "$FROM_DIR" && pwd)" ;;
    esac
elif [ "$VERSION" = "latest" ]; then
    BASE_URL="https://github.com/${REPO}/releases/latest/download"
else
    BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
fi

make_temp_dir()
(
    parent=$1
    prefix=$2
    privilege=${3:-}
    umask 077
    attempt=0
    while [ "$attempt" -lt 100 ]; do
        candidate=$parent/$prefix.$$.$attempt
        if $privilege mkdir -m 700 "$candidate" 2>/dev/null; then
            printf '%s\n' "$candidate"
            exit 0
        fi
        attempt=$((attempt + 1))
    done
    printf '%s\n' "could not create a unique temporary directory in $parent" >&2
    exit 1
)

TMP_PARENT=${TMPDIR:-/tmp}
TMPDIR="$(make_temp_dir "$TMP_PARENT" zov-install)"
trap 'rm -rf "$TMPDIR"' EXIT INT TERM

can_write() {
    target="$1"
    while [ ! -d "$target" ] && [ "$target" != "/" ] && [ "$target" != "." ]; do
        target="$(dirname "$target")"
    done
    [ -w "$target" ]
}

need_sudo=""
if ! can_write "$PREFIX"; then
    if command -v sudo >/dev/null 2>&1; then
        need_sudo="sudo"
    fi
fi

install_directory()
(
    source=$1
    destination=$2
    $need_sudo mkdir -p "$destination"
    # Stage on the destination filesystem so mv replaces each file atomically.
    # macOS can retain the old executable's code-signing state on an inode
    # overwritten in place during an upgrade.
    stage=$(make_temp_dir "$destination" .zov-install "$need_sudo")
    trap '$need_sudo rm -rf "$stage"' 0
    trap 'exit 1' HUP INT TERM
    for entry in "$source"/.[!.]* "$source"/..?* "$source"/*; do
        [ -e "$entry" ] || [ -L "$entry" ] || continue
        name=${entry##*/}
        target=$destination/$name
        if [ -d "$entry" ] && [ ! -L "$entry" ]; then
            if [ -L "$target" ]; then
                echo "error: cannot install directory through symlink $target." >&2
                exit 1
            fi
            install_directory "$entry" "$target"
        else
            if [ -d "$target" ]; then
                echo "error: cannot replace directory $target with a file." >&2
                exit 1
            fi
            $need_sudo cp -R -P "$entry" "$stage/$name"
            $need_sudo mv -f "$stage/$name" "$target"
        fi
    done
)

install_archive() {
    pkg="$1"
    archive="${pkg}-${TARGET}.tar.gz"
    manifest="${TMPDIR}/${pkg}-SHA256SUMS"

    if [ -n "$FROM_DIR" ]; then
        src_path="${FROM_DIR}/${archive}"
        if [ ! -f "$src_path" ]; then
            echo "error: archive not found: ${src_path}" >&2
            exit 1
        fi
        manifest_src="${FROM_DIR}/SHA256SUMS"
        if [ ! -f "$manifest_src" ]; then
            echo "error: checksum manifest not found: ${manifest_src}" >&2
            exit 1
        fi
        echo "==> installing ${pkg} from ${src_path}..."
        cp "$src_path" "${TMPDIR}/${archive}"
        cp "$manifest_src" "$manifest"
    else
        url="${BASE_URL}/${archive}"
        echo "==> downloading ${archive} for ${TARGET}..."
        if ! command -v curl >/dev/null 2>&1; then
            echo "error: curl is required to download ${archive}." >&2
            echo "       install curl first (e.g. 'pkg install curl' on FreeBSD)." >&2
            exit 1
        fi
        if ! curl -fsSL "${BASE_URL}/SHA256SUMS" -o "$manifest"; then
            echo "error: could not download checksum manifest from ${BASE_URL}/SHA256SUMS." >&2
            exit 1
        fi
        curl -fsSL "$url" -o "${TMPDIR}/${archive}"
    fi

    expected=$(awk -v name="$archive" \
        '$2 == name || $2 == "*" name { count++; value=$1 }
         END { if (count != 1 || length(value) != 64 || tolower(value) !~ /^[0-9a-f]+$/) exit 1; print tolower(value) }' \
        "$manifest") || {
        echo "error: checksum entry for ${archive} is missing or invalid in ${manifest}." >&2
        exit 1
    }
    if command -v sha256sum >/dev/null 2>&1; then
        actual=$(sha256sum "${TMPDIR}/${archive}" | awk '{print tolower($1)}')
    elif command -v shasum >/dev/null 2>&1; then
        actual=$(shasum -a 256 "${TMPDIR}/${archive}" | awk '{print tolower($1)}')
    elif command -v sha256 >/dev/null 2>&1; then
        actual=$(sha256 -q "${TMPDIR}/${archive}" | tr 'A-F' 'a-f')
    else
        echo "error: a SHA-256 utility (sha256sum, shasum, or sha256) is required to verify ${archive}." >&2
        exit 1
    fi
    if [ "$actual" != "$expected" ]; then
        echo "error: SHA-256 verification failed for ${archive}." >&2
        exit 1
    fi

    mkdir -p "${TMPDIR}/${pkg}"
    gzip -dc "${TMPDIR}/${archive}" > "${TMPDIR}/${pkg}.tar"
    (cd "${TMPDIR}/${pkg}" && tar -xf "../${pkg}.tar")
    $need_sudo mkdir -p "${PREFIX}/bin"
    install_directory "${TMPDIR}/${pkg}" "$PREFIX"
    echo "==> installed ${pkg} to ${PREFIX}"
}

install_archive "zov"

echo "==> done! ensure ${PREFIX}/bin is in your PATH."

