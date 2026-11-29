#!/usr/bin/env python3
"""Run the Zov checks needed before opening or updating a pull request.

Uses only the Python standard library. Builds and tests locally without fetching
packages; the normal Makefile may build the checked-out TinyCC submodule.

Also checks workspace hygiene: committed or present files that look like tool
residue (zero-byte strays, editor swaps, backup/merge leftovers, OS droppings)
fail the run before any build starts.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parent

# File names that should never be committed or left in a checkout.
RESIDUE_SUFFIXES = ("-", "~", ".bak", ".orig", ".rej", ".tmp", ".swp", ".part")
RESIDUE_NAMES = {".DS_Store", "Thumbs.db", "desktop.ini"}
RESIDUE_ALLOWED = {".gitkeep"}


def run(*args, env=None):
    print("\n+", " ".join(map(str, args)), flush=True)
    return subprocess.run(args, cwd=ROOT, env=env, check=False).returncode == 0


def is_residue(name, size):
    """Classify one path as tool residue that must not ship in a PR."""
    base = name.rsplit("/", 1)[-1]
    if name in RESIDUE_ALLOWED or base in RESIDUE_ALLOWED:
        return False
    if base in RESIDUE_NAMES or name in RESIDUE_NAMES:
        return True
    for suffix in RESIDUE_SUFFIXES:
        if base.endswith(suffix):
            # `u.fn.body-` style strays: zero-byte or truncated tool output
            return True
    if size == 0:
        # a committed empty file is almost always an accident; allow the
        # conventional placeholder only
        return True
    return False


def check_workspace_hygiene(failures):
    """Fail on residue files and note other untracked non-ignored clutter."""
    if not (ROOT / ".git").exists():
        return
    listed = subprocess.run(
        ["git", "ls-files", "-z"], cwd=ROOT, check=False, capture_output=True
    )
    if listed.returncode != 0:
        return
    tracked = [p for p in listed.stdout.split(b"\0") if p]
    status = subprocess.run(
        ["git", "status", "--porcelain", "-z", "--untracked-files=all"],
        cwd=ROOT, check=False, capture_output=True,
    )
    untracked = []
    if status.returncode == 0:
        for entry in status.stdout.split(b"\0"):
            if len(entry) > 3 and entry[:2] == b"??":
                untracked.append(entry[3:].decode("utf-8", "replace"))

    checked = set()
    for raw in tracked:
        name = raw.decode("utf-8", "replace")
        if name in checked:
            continue
        checked.add(name)
        path = ROOT / name
        size = path.stat().st_size if path.is_file() else -1
        if is_residue(name, size):
            failures.append(
                f"stray file '{name}' is committed; remove it with 'git rm'"
            )
    for name in untracked:
        if name in checked:
            continue
        checked.add(name)
        path = ROOT / name
        size = path.stat().st_size if path.is_file() else -1
        if is_residue(name, size):
            failures.append(
                f"stray file '{name}' in the worktree; delete it (or add to "
                ".gitignore only if a tool legitimately recreates it)"
            )
        else:
            print(
                f"note: untracked non-ignored file present: {name} "
                "(add to .gitignore or remove before packaging)",
                file=sys.stderr,
            )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitize", action="store_true", help="also run tests under ASan/UBSan (supported toolchains only)")
    parser.add_argument("--use-system-cc", action="store_true", help="build without the TinyCC submodule (USE_LIBTCC=0)")
    options = parser.parse_args()
    failures = []
    make_args = ["make"] + (["USE_LIBTCC=0"] if options.use_system_cc else [])

    for tool in ("make", "cc", "bash"):
        if shutil.which(tool) is None:
            failures.append(f"missing required command: {tool}")
    if failures:
        for failure in failures:
            print("FAIL:", failure, file=sys.stderr)
        return 1

    check_workspace_hygiene(failures)
    if failures:
        for failure in failures:
            print("FAIL:", failure, file=sys.stderr)
        return 1

    if (ROOT / ".git").exists() and not run("git", "diff", "--check"):
        failures.append("git diff --check")
    if not run(*make_args, "all"):
        failures.append("build")
        print("FAIL: build; cannot run binary checks", file=sys.stderr)
        return 1

    if not run("bash", "tests/run.sh"):
        failures.append("test suite")
    if options.sanitize:
        env = dict(os.environ, ZOV_SANITIZE="1")
        if not run("bash", "tests/run.sh", env=env):
            failures.append("sanitizer suite")

    with tempfile.TemporaryDirectory(prefix="zov-pr-ready-") as directory:
        temp = Path(directory)
        dist = temp / "dist"
        prefix = temp / "installed"
        if not run(*make_args, "dist", f"DISTDIR={dist}"):
            failures.append("package")
        else:
            archives = list(dist.glob("zov-*.tar.gz"))
            if len(archives) != 1:
                failures.append(f"expected exactly one Zov archive, found {len(archives)}")
            else:
                try:
                    with tarfile.open(archives[0], "r:gz") as archive:
                        members = {m.name.lstrip("./"): m for m in archive.getmembers()}
                        for name in ("bin/zov", "bin/zovc", "share/licenses/zov/LICENSE",
                                     "share/licenses/zov/BSD-2-Clause.txt"):
                            if name not in members:
                                failures.append(f"archive missing {name}")
                        alias = members.get("bin/zovc")
                        if alias and not (alias.issym() and alias.linkname == "zov"):
                            failures.append("bin/zovc is not a symlink to zov")
                        if "bin/sklad" in members:
                            failures.append("archive contains retired bin/sklad alias")
                except (OSError, tarfile.TarError) as error:
                    failures.append(f"invalid archive: {error}")
                if run("sh", "install.sh", "--from-dir", str(dist), "--prefix", str(prefix)):
                    path = prefix / "bin" / "zovc"
                    if not path.is_symlink() or os.readlink(path) != "zov":
                        failures.append("installed zovc is not a symlink to zov")
                    retired = prefix / "bin" / "sklad"
                    if retired.exists() or retired.is_symlink():
                        failures.append("installer produced the retired sklad alias")
                    for command in (("zov", "--version"), ("zovc", "--version"), ("zov", "pkg", "version"), ("zovc", "pkg", "version")):
                        result = subprocess.run([str(prefix / "bin" / command[0]), *command[1:]], cwd=temp, capture_output=True, text=True)
                        if result.returncode != 0 or "0.9.0" not in result.stdout:
                            failures.append(f"installed {' '.join(command)}: {result.stderr.strip() or result.stdout.strip()}")
                else:
                    failures.append("local archive installer")

    if failures:
        print("\nPR checks failed:", file=sys.stderr)
        for failure in failures:
            print(" -", failure, file=sys.stderr)
        return 1
    print("\nPR checks passed: build, tests, archive, symlinks, installer, and CLI.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
