#!/usr/bin/env python3
"""Run the Zov checks needed before opening or updating a pull request.

Uses only the Python standard library. The Makefile may also build the
TinyCC submodule.
"""

import argparse
from contextlib import redirect_stdout
import hashlib
import os
import platform
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from tools.zov_version import (
    check_nightly_metadata,
    check_product_version_duplicates,
    read_version,
)

ROOT = Path(__file__).resolve().parent


def run(*args, env=None, cwd=ROOT):
    print("\n+", " ".join(map(str, args)), flush=True)
    return subprocess.run(args, cwd=cwd, env=env, stdout=sys.stdout, check=False).returncode == 0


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


def check_ces(name, filename, report, *arguments):
    command = [sys.executable, str(ROOT / "tools" / filename), *arguments]
    print("\n+", " ".join(command), flush=True)
    result = subprocess.run(command, cwd=ROOT, stdout=sys.stdout, check=False)
    if result.returncode == 0:
        return report(name, True)
    elif result.returncode == 1:
        return report(name, False, "Blocking violations; see checker output")
    else:
        return report(name, False, f"Checker execution failure (exit {result.returncode})")


def run_checks(options, report):
    make_args = ["make"] + (["USE_LIBTCC=0"] if options.use_system_cc else [])
    missing = [tool for tool in ("make", "cc", "bash", "git")
               if shutil.which(tool) is None]
    if not report("Required tools", not missing, ", ".join(missing) if missing else "make, cc, bash, git"):
        return

    if (ROOT / ".git").exists():
        report("Git whitespace", run("git", "diff", "--check"))
        try:
            version = read_version()
            report("Canonical version", True, version)
            report("Version uniqueness",
                   check_product_version_duplicates(version),
                   "Current product version occurs only in its canonical header")
            check_nightly_metadata()
            report("Nightly metadata", True, "Version-independent rolling release")
        except (OSError, ValueError) as error:
            print(f"FAIL: {error}", file=sys.stderr)
            report("Canonical version", False, "See log.")
            return
        base = ["--base", options.ces_base] if options.ces_base else []
        for name, checker, arguments in (
            ("CES", "ces_check.py", [*base, *(["--metadata", options.ces_metadata] if options.ces_metadata else [])]),
            ("Portability tiers", "portability_check.py", []),
            ("POSIX", "posix_check.py", []),
        ):
            try:
                if not check_ces(name, checker, report, *arguments):
                    return
            except OSError as error:
                print(f"FAIL: {error}", file=sys.stderr)
                report(name, False, "Checker execution failure")
                return
        for name, check in (("Hardcoded paths", check_local_paths),
                            ("Workspace hygiene", check_workspace_hygiene)):
            try:
                if not report(name, check()):
                    return
            except (OSError, subprocess.CalledProcessError) as error:
                print(f"FAIL: {error}", file=sys.stderr)
                report(name, False, "Scan failed. See log.")
                return
    else:
        for name in ("Git whitespace", "Hardcoded paths", "Workspace hygiene"):
            report(name, None, "Outside a Git checkout")

    if not report("Build", run(*make_args, "all")):
        return
    report("Test suite", run("bash", "tests/run.sh"))
    if options.sanitize:
        env = dict(os.environ, ZOV_SANITIZE="1")
        report("ASan / UBSan", run("bash", "tests/run.sh", env=env))
    else:
        report("ASan / UBSan", None, "Enable with --sanitize")

    with tempfile.TemporaryDirectory(prefix="zov-pr-ready-") as directory:
        temp = Path(directory)
        dist = temp / "dist"
        prefix = temp / "installed"
        if not report("Package", run(*make_args, "dist", f"DISTDIR={dist}")):
            return
        archives = list(dist.glob("zov-*.tar.gz"))
        if len(archives) != 1:
            report("Archive contents", False, f"Expected one archive, found {len(archives)}")
            return
        try:
            with tarfile.open(archives[0], "r:gz") as archive:
                members = {member.name.lstrip("./"): member for member in archive.getmembers()}
                required = ("bin/zov", "bin/zovc", "share/licenses/zov/LICENSE_GPLv3",
                            "share/licenses/zov/LICENSE_BSD-2",
                            "share/licenses/zov/LICENSE_CC-BY-4.0")
                missing = [name for name in required if name not in members]
                license_sources = {
                    "share/licenses/zov/LICENSE_GPLv3": ROOT / "LICENSES/GPL-3.0-only.txt",
                    "share/licenses/zov/LICENSE_BSD-2": ROOT / "LICENSES/BSD-2-Clause.txt",
                    "share/licenses/zov/LICENSE_CC-BY-4.0": ROOT / "LICENSES/CC-BY-4.0.txt",
                }
                invalid = []
                for name, source in license_sources.items():
                    member = members.get(name)
                    if (member is None or not member.isfile()
                            or archive.extractfile(member).read() != source.read_bytes()):
                        invalid.append(name)
                archive_ok = not missing and not invalid
                details = []
                if missing:
                    details.append("missing: " + ", ".join(missing))
                if invalid:
                    details.append("not canonical license text: " + ", ".join(invalid))
                report("Archive contents", archive_ok,
                       "; ".join(details) if details else "Binaries and full canonical license texts")
                alias = members.get("bin/zovc")
                report("Archive aliases",
                       bool(alias and alias.issym() and alias.linkname == "zov"
                            and {k for k, member in members.items()
                                 if k.startswith("bin/") and k.count("/") == 1
                                 and not member.isdir()} == {"bin/zov", "bin/zovc"}))
        except (OSError, tarfile.TarError) as error:
            print(f"FAIL: invalid archive: {error}", file=sys.stderr)
            report("Archive contents", False, "Could not read archive")
        archive = archives[0]
        checksum = hashlib.sha256(archive.read_bytes()).hexdigest()
        manifest = dist / "SHA256SUMS"
        try:
            manifest_lines = manifest.read_text(encoding="ascii").splitlines()
        except OSError:
            manifest_lines = []
        checksum_matches = [line for line in manifest_lines
                            if line.split() == [checksum, archive.name]
                            or line.split() == [checksum, "*" + archive.name]]
        report("Archive checksum manifest", len(checksum_matches) == 1,
               "Generated SHA256SUMS contains the archive's correct digest"
               if len(checksum_matches) == 1 else "SHA256SUMS must contain exactly one matching digest")
        if not report("Local installer", run("sh", "install.sh", "--from-dir",
                                             str(dist), "--prefix", str(prefix))):
            return
        alias = prefix / "bin" / "zovc"
        report("Installed aliases", alias.is_symlink() and os.readlink(alias) == "zov"
               and {p.name for p in alias.parent.iterdir()
                    if not (p.is_dir() and not p.is_symlink())} == {"zov", "zovc"})
        for command in VERSION_COMMANDS:
            try:
                result = subprocess.run([str(prefix / "bin" / command[0]), *command[1:]],
                                        cwd=temp, capture_output=True, text=True)
                passed = result.returncode == 0 and version in result.stdout
                if not passed:
                    print(result.stderr.strip() or result.stdout.strip(), file=sys.stderr)
            except OSError as error:
                print(f"FAIL: {error}", file=sys.stderr)
                passed = False
            report(" ".join(command), passed, "" if passed else "See log.")


VERSION_COMMANDS = (("zov", "--version"), ("zovc", "--version"),
                    ("zov", "pkg", "version"), ("zovc", "pkg", "version"))
CHECKS = (
    "Required tools", "Git whitespace", "Canonical version", "Version uniqueness",
    "Nightly metadata", "CES", "Portability tiers", "POSIX", "Hardcoded paths",
    "Workspace hygiene",
    "Build", "Test suite", "ASan / UBSan", "Package", "Archive contents",
    "Archive checksum manifest",
    "Archive aliases", "Local installer", "Installed aliases",
    *(" ".join(command) for command in VERSION_COMMANDS),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ces-base", help="compare committed changes against the merge base of this ref")
    parser.add_argument("--ces-metadata", help="review metadata from the PR description")
    parser.add_argument("--sanitize", action="store_true", help="also run tests under ASan/UBSan")
    parser.add_argument("--use-system-cc", action="store_true", help="build with USE_LIBTCC=0")
    parser.add_argument("--markdown", action="store_true",
                        help="print only the PR summary to stdout and send logs to stderr")
    options = parser.parse_args()
    results = {}

    def report(name, passed, details=""):
        results[name] = (passed, details)
        return passed

    try:
        with redirect_stdout(sys.stderr if options.markdown else sys.stdout):
            run_checks(options, report)
    except OSError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        report("Runner", False, "Could not complete checks. See log.")

    print("\n### PR readiness\n")
    print(f"Platform: {platform.system()} {platform.machine()}")
    print("\n| Check | Result | Details |")
    print("| --- | --- | --- |")
    for name in (*CHECKS, *(name for name in results if name not in CHECKS)):
        passed, details = results.get(name, (None, "Not reached"))
        status = {True: "Pass", False: "Fail", None: "Skipped"}[passed]
        if passed is None and details == "Findings reported in log":
            status = "Report only"
        print(f"| {name} | {status} | {details} |")
    return int(any(passed is False for passed, _ in results.values()))


if __name__ == "__main__":
    sys.exit(main())
