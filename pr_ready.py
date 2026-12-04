#!/usr/bin/env python3
"""Run the Zov checks needed before opening or updating a pull request.

Uses only the Python standard library. Fetches the pinned formatter with Zov's
package manager. The Makefile may also build the TinyCC submodule.
"""

import argparse
from contextlib import redirect_stdout
import os
import platform
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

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


def check_c_quality():
    ok = run("sh", "tools/check-c-quality.sh")
    if ok:
        return True, "Uncrustify and Cppcheck passed."
    return False, "Review the Uncrustify and Cppcheck diagnostics."


def format_stdlib():
    suffix = ".exe" if os.name == "nt" else ""
    compiler = ROOT / f"zov{suffix}"
    with tempfile.TemporaryDirectory(prefix="zov-pr-format-") as directory:
        project = Path(directory)
        shutil.copyfile(ROOT / "tools/pr-ready/zov.toml", project / "zov.toml")
        env = dict(os.environ, ZOV_HOME=(project / "cache").as_posix(),
                   ZOVC=compiler.as_posix())
        if not run(compiler, "pkg", "fetch", env=env, cwd=project):
            return False, "Could not fetch the pinned formatter."
        lock_path = project / "zov.lock"
        if not lock_path.is_file():
            return False, "Package manager did not write zov.lock."
        # The package manager writes plain quoted fields in its generated lock.
        lock = lock_path.read_text(encoding="utf-8")
        fields = {}
        for field in ("name", "path", "commit", "rev"):
            values = re.findall(rf'^{field} = "([^"\r\n]+)"$', lock, re.MULTILINE)
            if len(values) != 1:
                return False, f"Unexpected {field} field in formatter lock."
            fields[field] = values[0]
        if (fields["name"] != "zovfmt" or fields["commit"] != fields["rev"]
                or not re.fullmatch(r"[0-9a-f]{40}", fields["rev"])):
            return False, "Resolved formatter does not match its pinned revision."
        source = Path(fields["path"]).resolve()
        if not source.is_relative_to(project.resolve()) or not (source / "zov.toml").is_file():
            return False, "Formatter package is missing from the temporary cache."
        prefix = project / "installed"
        if not run(compiler, "pkg", "install", source.as_posix(), "--prefix",
                   prefix.as_posix(), env=env):
            return False, "Could not install the pinned formatter."
        formatter = prefix / "bin" / f"zovfmt{suffix}"
        if not formatter.is_file():
            return False, "Package install did not produce zovfmt."
        if not run(formatter, "lib/std", "tools/pkg/main.zov"):
            return False, "Formatting failed. Review the diagnostics and any changes to lib/std and tools/pkg/main.zov."
        if not run(formatter, "--check", "lib/std", "tools/pkg/main.zov"):
            return False, "Formatted output did not pass a second check."
        return True, f"lib/std and tools/pkg/main.zov are formatted ({fields['commit'][:7]})."


def run_checks(options, report):
    make_args = ["make"] + (["USE_LIBTCC=0"] if options.use_system_cc else [])
    missing = [tool for tool in ("make", "cc", "bash", "git", "uncrustify", "cppcheck")
               if shutil.which(tool) is None]
    if not report("Required tools", not missing, ", ".join(missing) if missing else "make, cc, bash, git, uncrustify, cppcheck"):
        return

    if (ROOT / ".git").exists():
        report("Git whitespace", run("git", "diff", "--check"))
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
    if not report("C quality", *check_c_quality()):
        return
    if not report("Zov formatting", *format_stdlib()):
        return
    # The initial build bootstraps the package manager. Rebuild against any
    # newly formatted sources before testing and packaging.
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
                            "share/licenses/zov/LICENSE_BSD-2")
                missing = [name for name in required if name not in members]
                report("Archive contents", not missing,
                       "Missing: " + ", ".join(missing) if missing else "Binaries and licenses")
                alias = members.get("bin/zovc")
                report("Archive aliases",
                       bool(alias and alias.issym() and alias.linkname == "zov"
                            and {k for k in members if k.startswith("bin/")} == {"bin/zov", "bin/zovc"}))
        except (OSError, tarfile.TarError) as error:
            print(f"FAIL: invalid archive: {error}", file=sys.stderr)
            report("Archive contents", False, "Could not read archive")
        if not report("Local installer", run("sh", "install.sh", "--from-dir",
                                             str(dist), "--prefix", str(prefix))):
            return
        alias = prefix / "bin" / "zovc"
        report("Installed aliases", alias.is_symlink() and os.readlink(alias) == "zov"
               and {p.name for p in alias.parent.iterdir()} == {"zov", "zovc"})
        for command in VERSION_COMMANDS:
            try:
                result = subprocess.run([str(prefix / "bin" / command[0]), *command[1:]],
                                        cwd=temp, capture_output=True, text=True)
                passed = result.returncode == 0 and "0.10.0" in result.stdout
                if not passed:
                    print(result.stderr.strip() or result.stdout.strip(), file=sys.stderr)
            except OSError as error:
                print(f"FAIL: {error}", file=sys.stderr)
                passed = False
            report(" ".join(command), passed, "" if passed else "See log.")


VERSION_COMMANDS = (("zov", "--version"), ("zovc", "--version"),
                    ("zov", "pkg", "version"), ("zovc", "pkg", "version"))
CHECKS = (
    "Required tools", "Git whitespace", "Hardcoded paths", "Workspace hygiene",
    "Build", "C quality", "Zov formatting", "Test suite", "ASan / UBSan", "Package", "Archive contents",
    "Archive aliases", "Local installer", "Installed aliases",
    *(" ".join(command) for command in VERSION_COMMANDS),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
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
        print(f"| {name} | {status} | {details} |")
    return int(any(passed is False for passed, _ in results.values()))


if __name__ == "__main__":
    sys.exit(main())
