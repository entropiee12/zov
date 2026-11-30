#!/usr/bin/env python3
"""Run the Zov checks needed before opening or updating a pull request.

Uses only the Python standard library. Builds and tests locally without fetching
packages; the normal Makefile may build the checked-out TinyCC submodule.
"""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parent


def run(*args, env=None):
    print("\n+", " ".join(map(str, args)), flush=True)
    return subprocess.run(args, cwd=ROOT, env=env, check=False).returncode == 0


# Assemble the home prefixes so this source does not match its own rule.
HOME_PATH = re.compile(
    r"(?<![A-Za-z0-9_./\\])(?:"
    + "/" + r"(?:home|Users)/[^/\s'\"`<>]+"
    + "|" + "/" + r"root/"
    + r"|[A-Za-z]:[/\\]+(?:Users|Documents and Settings)[/\\]+[^/\\\s'\"`<>]+"
    + r")",
    re.IGNORECASE,
)


# File names that should never be committed or left in a checkout: tool
# residue (zero-byte strays, editor swaps, backup/merge leftovers, OS droppings).
RESIDUE_SUFFIXES = ("-", "~", ".bak", ".orig", ".rej", ".tmp", ".swp", ".part")
RESIDUE_NAMES = {".DS_Store", "Thumbs.db", "desktop.ini"}
RESIDUE_ALLOWED = {".gitkeep"}


def is_residue(name, size):
    """Classify one path as tool residue that must not ship in a PR."""
    base = name.rsplit("/", 1)[-1]
    if name in RESIDUE_ALLOWED or base in RESIDUE_ALLOWED:
        return False
    if base in RESIDUE_NAMES or name in RESIDUE_NAMES:
        return True
    for suffix in RESIDUE_SUFFIXES:
        if base.endswith(suffix):
            return True
    return size == 0  # a committed empty file is almost always an accident


def check_workspace_hygiene():
    """Fail on residue files and note other untracked non-ignored clutter."""
    listed = subprocess.run(
        ["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True,
    ).stdout
    status = subprocess.run(
        ["git", "status", "--porcelain", "-z", "--untracked-files=all"],
        cwd=ROOT, capture_output=True, check=True,
    ).stdout
    tracked = [p for p in listed.split(b"\0") if p]
    untracked = [e[3:] for e in status.split(b"\0") if len(e) > 3 and e[:2] == b"??"]

    checked = set()
    found = False
    for raw in tracked + untracked:
        name = os.fsdecode(raw)
        if name in checked:
            continue
        checked.add(name)
        path = ROOT / name
        size = path.stat().st_size if path.is_file() else -1
        if is_residue(name, size):
            where = "committed" if name in [os.fsdecode(t) for t in tracked] else "in the worktree"
            print(f"FAIL: stray file '{name}' is {where}; remove it", file=sys.stderr)
            found = True
    return not found


# File names that should never be committed or left in a checkout: tool
# residue (zero-byte strays, editor swaps, backup/merge leftovers, OS droppings).
RESIDUE_SUFFIXES = ("-", "~", ".bak", ".orig", ".rej", ".tmp", ".swp", ".part")
RESIDUE_NAMES = {".DS_Store", "Thumbs.db", "desktop.ini"}
RESIDUE_ALLOWED = {".gitkeep"}


def is_residue(name, size):
    """Classify one path as tool residue that must not ship in a PR."""
    base = name.rsplit("/", 1)[-1]
    if name in RESIDUE_ALLOWED or base in RESIDUE_ALLOWED:
        return False
    if base in RESIDUE_NAMES or name in RESIDUE_NAMES:
        return True
    for suffix in RESIDUE_SUFFIXES:
        if base.endswith(suffix):
            return True
    return size == 0  # a committed empty file is almost always an accident


def check_workspace_hygiene():
    """Fail on residue files and note other untracked non-ignored clutter."""
    listed = subprocess.run(
        ["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True,
    ).stdout
    status = subprocess.run(
        ["git", "status", "--porcelain", "-z", "--untracked-files=all"],
        cwd=ROOT, capture_output=True, check=True,
    ).stdout
    tracked = [p for p in listed.split(b"\0") if p]
    untracked = [e[3:] for e in status.split(b"\0") if len(e) > 3 and e[:2] == b"??"]
    tracked_names = {os.fsdecode(t) for t in tracked}

    checked = set()
    found = False
    for raw in tracked + untracked:
        name = os.fsdecode(raw)
        if name in checked:
            continue
        checked.add(name)
        path = ROOT / name
        size = path.stat().st_size if path.is_file() else -1
        if is_residue(name, size):
            where = "committed" if name in tracked_names else "in the worktree"
            print(f"FAIL: stray file '{name}' is {where}; remove it", file=sys.stderr)
            found = True
    return not found


def check_local_paths():
    files = subprocess.run(
        ["git", "ls-files", "-z", "--cached", "--exclude-standard"],
        cwd=ROOT, capture_output=True, check=True,
    ).stdout
    found = False
    for name in sorted(set(files.split(b"\0")) - {b""}):
        relative = os.fsdecode(name)
        path = ROOT / relative
        if path.is_symlink():
            lines = [os.readlink(path)]
        elif path.is_file():
            data = path.read_bytes()
            if b"\0" in data:
                continue
            lines = data.decode("utf-8", errors="replace").splitlines()
        else:
            continue
        for number, line in enumerate(lines, 1):
            if HOME_PATH.search(line):
                print(f"{relative}:{number}: hardcoded home directory path", file=sys.stderr)
                found = True
    return not found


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

    if (ROOT / ".git").exists() and not run("git", "diff", "--check"):
        failures.append("git diff --check")
    if (ROOT / ".git").exists():
        try:
            if not check_local_paths():
                return 1
        except (OSError, subprocess.CalledProcessError) as error:
            print(f"FAIL: could not scan tracked files: {error}", file=sys.stderr)
            return 1
    else:
        print("Skipping tracked file path checks outside a Git checkout.")
    if (ROOT / ".git").exists():
        try:
            if not check_workspace_hygiene():
                return 1
        except (OSError, subprocess.CalledProcessError) as error:
            print(f"FAIL: could not scan the worktree: {error}", file=sys.stderr)
            return 1
    if (ROOT / ".git").exists():
        try:
            if not check_workspace_hygiene():
                return 1
        except (OSError, subprocess.CalledProcessError) as error:
            print(f"FAIL: could not scan the worktree: {error}", file=sys.stderr)
            return 1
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
                        for name in ("bin/zov", "bin/zovc", "share/licenses/zov/LICENSE_GPLv3",
                                     "share/licenses/zov/LICENSE_BSD-2"):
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
