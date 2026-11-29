#!/usr/bin/env python3
"""Run the Zov checks needed before opening or updating a pull request.

Uses only the Python standard library. Builds and tests locally without fetching
packages; the normal Makefile may build the checked-out TinyCC submodule.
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


def run(*args, env=None):
    print("\n+", " ".join(map(str, args)), flush=True)
    return subprocess.run(args, cwd=ROOT, env=env, check=False).returncode == 0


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
