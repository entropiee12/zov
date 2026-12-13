#!/usr/bin/env python3
"""Format the compiler repository with the CI-pinned zovfmt."""

import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from pr_ready import ROOT, run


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
        # The legacy manager wrote a flat lock; the native manager writes
        # canonical [[package]] records and keeps checkout paths in its cache.
        lock = lock_path.read_text(encoding="utf-8")
        canonical = "[[package]]" in lock
        if canonical:
            blocks = re.findall(r"^\[\[package\]\]\s*\n(.*?)(?=^\[|\Z)",
                                lock, re.MULTILINE | re.DOTALL)
            entries = [dict(re.findall(
                r'^([A-Za-z_]+) = "([^"\r\n]+)"$', block, re.MULTILINE))
                for block in blocks]
            matches = [entry for entry in entries if entry.get("name") == "zovfmt"]
            if len(matches) != 1:
                return False, "Formatter package record is missing or ambiguous."
            fields = matches[0]
            if fields.get("source") != "git" or not fields.get("git"):
                return False, "Formatter lock entry is not a Git package."
        else:
            fields = {}
            for field in ("name", "path", "commit", "rev"):
                values = re.findall(rf'^{field} = "([^"\r\n]+)"$', lock,
                                    re.MULTILINE)
                if len(values) != 1:
                    return False, f"Unexpected {field} field in formatter lock."
                fields[field] = values[0]
        manifest = (ROOT / "tools/pr-ready/zov.toml").read_text(encoding="utf-8")
        dependency = re.search(r"(?ms)^zovfmt\s*=\s*\{([^}]*)\}", manifest)
        if not dependency:
            return False, "Formatter manifest pin is missing."
        expected_rev = re.search(r'\brev\s*=\s*"([^"\r\n]+)"', dependency.group(1))
        expected_git = re.search(r'\bgit\s*=\s*"([^"\r\n]+)"', dependency.group(1))
        if not expected_rev or not expected_git:
            return False, "Formatter manifest pin is incomplete."
        if (fields.get("rev") != expected_rev.group(1)
                or (canonical and fields.get("git") != expected_git.group(1))):
            return False, "Resolved formatter does not match its manifest pin."
        if (fields.get("name") != "zovfmt" or fields.get("commit") != fields.get("rev")
                or not re.fullmatch(r"[0-9a-f]{40}", fields.get("rev", ""))):
            return False, "Resolved formatter does not match its pinned revision."
        if canonical:
            cache = project / "cache" / "cache" / "git"
            candidates = list(cache.glob(f"*/{fields['commit']}"))
            if len(candidates) != 1:
                return False, "Formatter checkout is missing from the temporary cache."
            source = candidates[0].resolve()
        else:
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


def main():
    passed, message = format_stdlib()
    print(message)
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
