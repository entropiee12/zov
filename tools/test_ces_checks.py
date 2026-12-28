"""Regression fixtures for the report-only CES checks."""

import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from posix_check import c_findings, make_findings, shell_findings

TOOLS = Path(__file__).resolve().parent


class PosixCases(unittest.TestCase):
    def test_macro_order_and_comments(self):
        good = '''
/* #include <early.h>
#define _GNU_SOURCE */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "project.h"
const char *text = "__asm__(...)";
#if defined(_WIN32)
#include <windows.h>
#endif
'''
        self.assertEqual(list(c_findings("src/driver.c", good, True)), [])
        for declaration in ("", "#define _POSIX_C_SOURCE 199309L\n",
                            "#ifdef _WIN32\n#define _POSIX_C_SOURCE 200809L\n#endif\n"):
            with self.subTest(declaration=declaration):
                issues = list(c_findings("src/driver.c", declaration + '#include "project.h"\n', True))
                self.assertTrue(any(item.rule == "CES-014" for item in issues))
        late = '#include "project.h"\n#define _POSIX_C_SOURCE 200809L\n'
        self.assertEqual([item.line for item in c_findings("src/driver.c", late, True)], [1, 2])

    def test_platform_headers_and_public_macro(self):
        source = "#define _POSIX_C_SOURCE 200809L\n#include <windows.h>\n"
        findings = list(c_findings("include/example.h", source, False))
        self.assertEqual([(item.line, item.severity) for item in findings], [(1, "error"), (2, "warning")])

    def test_make_recipes_and_grammar(self):
        good = (".POSIX:\ninclude tools/modules/frontend.mk\n"
                "# text $(wildcard *)\nall:\n\t@printf '%s\\n' 'ifeq'\n")
        self.assertEqual(list(make_findings("Makefile", good)), [])
        bad = "CC ?= cc\nsrc/%.o: src/%.c\n\tgrep -P x file\n"
        self.assertEqual([item.rule for item in make_findings("Makefile", bad)],
                         ["CES-012", "CES-012", "CES-013"])

    def test_shell_quotes_comments_and_heredoc(self):
        source = "cat <<'END'\n[[ fake ]]\nEND\nprintf '%s\\n' 'sed -i and [[' # local foo\n"
        self.assertEqual(list(shell_findings("test.sh", enumerate(source.splitlines(), 1))), [])
        findings = shell_findings("test.sh", [(4, "[[ true ]]"), (8, "sed -i tmp"),
                                                (9, "if command -v sha256sum >/dev/null 2>&1; then"),
                                                (10, "sha256sum < archive.tar.gz"),
                                                (11, "if command -v tar >/dev/null 2>&1; then tar -czf out.tar.gz in; fi")])
        self.assertEqual([(item.line, item.severity) for item in findings],
                         [(4, "error"), (8, "review"), (10, "review"), (11, "review")])


class CheckoutCases(unittest.TestCase):
    def setUp(self):
        location = tempfile.TemporaryDirectory()
        self.addCleanup(location.cleanup)
        self.root = Path(location.name)
        self.git("init", "-q")
        self.git("-c", "user.email=test@example.com", "-c", "user.name=Fixture",
                 "commit", "--allow-empty", "-qm", "baseline")

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.root, check=True, capture_output=True)

    def file(self, name, content):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def cli(self, tool, *args):
        return subprocess.run([sys.executable, str(TOOLS / tool), "--root", str(self.root),
                               "--json", *args], capture_output=True, text=True, check=False)

    def test_ces_json_and_vendor(self):
        self.file("vendor/example.rs", "fn main() {}")
        self.file("tools/new.rs", "fn main() {}")
        self.file("bench/workloads/rust/fixture.rs", "fn main() {}")
        self.file("src/main.c", 'int main(void) {return 0;}')
        self.file("src/platform.c",
                  "/* SPDX-License-Identifier: BSD-2-Clause */" + chr(10) + "int host(void) { return 0; }")
        result = self.cli("ces_check.py", "--base", "HEAD",
                          "--metadata", "CES-Review: amendment https://example.com/review")
        self.assertEqual(result.returncode, 1, result.stderr)
        diagnostics = {(item["path"], item["rule"]) for item in json.loads(result.stdout)}
        self.assertEqual(diagnostics, {("vendor/example.rs", "CES-007"), ("tools/new.rs", "CES-002"),
                                       ("src/main.c", "CES-001"), ("src/main.c", "CES-006"),
                                       ("CES.md", "CES-008")})
        self.assertEqual(self.cli("ces_check.py", "--base", "unknown-ref").returncode, 2)

    def test_policy_change_requires_amendment_record(self):
        from ces_check import check
        from types import SimpleNamespace

        self.file("tools/portability.json", '{"version":1}')
        config = json.loads((TOOLS / "ces-rules.json").read_text(encoding="utf-8"))
        missing = list(check(SimpleNamespace(root=self.root, base=None, metadata=""), config))
        self.assertTrue(any(item.rule == "CES-016" and item.severity == "error" for item in missing))
        approved_record = "CES-Review: amendment https://example.com/decision"
        present = list(check(SimpleNamespace(root=self.root, base=None, metadata=approved_record), config))
        self.assertFalse(any(item.rule == "CES-016" and item.severity == "error" for item in present))

    def test_posix_excludes_vendor_and_honors_exact_waiver(self):
        import ces_common
        from posix_check import check

        self.file("vendor/build.sh", "[[ true ]]")
        self.file("tools/old.sh", "[[ true ]]" + chr(10) + "[[ false ]]")
        self.file("tools/new.sh", "[[ true ]]")
        self.file("tools/ces-rules.json", json.dumps({
            "version": 2, "vendor": ["vendor/*"], "make_files": [], "posix_units": [],
            "non_posix_shell": [], "exceptions": [{
                "path": "tools/old.sh", "line": 1, "rule": "CES-013", "rationale": "fixture",
                "approval": "fixture decision", "review_condition": "after migration",
            }],
        }))
        self.file("tools/portability.json", json.dumps({
            "version": 1, "components": [{"tier": 2, "paths": ["tools/*.sh"]}],
        }))
        from unittest.mock import patch
        output = io.StringIO()
        with patch.object(ces_common, "ROOT", self.root), patch.object(
            sys, "argv", ["posix_check.py", "--root", str(self.root), "--json"]
        ), contextlib.redirect_stdout(output):
            self.assertEqual(ces_common.run("Fixture", check), 1)
        self.assertEqual([(item["path"], item["line"]) for item in json.loads(output.getvalue())],
                         [("tools/new.sh", 1), ("tools/old.sh", 2)])


if __name__ == "__main__":
    unittest.main()
