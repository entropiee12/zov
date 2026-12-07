"""Regression fixtures for portability-tier classification and boundaries."""

import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from types import SimpleNamespace

from portability_check import REQUIRED_SCOPES, check


class PortabilityCases(unittest.TestCase):
    def setUp(self):
        location = tempfile.TemporaryDirectory()
        self.addCleanup(location.cleanup)
        self.root = Path(location.name)
        self.git("init", "-q")
        self.git("-c", "user.email=test@example.com", "-c", "user.name=Fixture",
                 "commit", "--allow-empty", "-qm", "baseline")
        (self.root / "tools").mkdir()

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.root, check=True, capture_output=True)

    def file(self, name, content):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def config(self, components, **changes):
        config = {
            "version": 1,
            "first_party_scopes": sorted(REQUIRED_SCOPES),
            "components": components,
            "tier1_forbidden_headers": ["unistd.h", "windows.h"],
            "tier1_forbidden_apis": ["readlink", "CreateProcessA"],
            "tier3_boundaries": ["src/native.c"],
            "experimental_markers": ["experimental/*", "experiments/*"],
        }
        config.update(changes)
        self.file("tools/portability.json", json.dumps(config))

    def findings(self):
        rules = {"version": 1, "vendor": [], "exceptions": []}
        return list(check(SimpleNamespace(root=self.root), rules))

    def test_four_tier_baseline(self):
        self.config([
            {"tier": 1, "paths": ["src/core.c"], "boundary": "portable C99 core"},
            {"tier": 2, "paths": ["src/host.c"], "boundary": "POSIX host adapter"},
            {"tier": 3, "paths": ["src/native.c"], "boundary": "native adapter"},
            {"tier": 4, "paths": ["experimental/gpu.c"], "boundary": "opt-in experiment",
             "opt_in": "ZOV_GPU=1", "validation": "GPU backend test matrix"},
        ])
        self.file("src/core.c", "int core(void) { return 0; }\n")
        self.file("src/host.c", "#define _POSIX_C_SOURCE 200809L\n#include <unistd.h>\n")
        self.file("src/native.c", "#include <windows.h>\nvoid run(void) { CreateProcessA(0,0,0,0,0,0,0,0,0,0); }\n")
        self.file("experimental/gpu.c", "void launch(void) {}\n")
        self.assertEqual(self.findings(), [])

    def test_unclassified_and_multi_classified_are_blocking(self):
        self.config([
            {"tier": 1, "paths": ["src/core.c"], "boundary": "portable"},
            {"tier": 2, "paths": ["src/core.c"], "boundary": "host"},
        ])
        self.file("src/core.c", "int x;\n")
        self.file("src/new.c", "int y;\n")
        findings = self.findings()
        self.assertTrue(any(item.path == "src/core.c" and "multiple" in item.message for item in findings))
        self.assertTrue(any(item.path == "src/new.c" and "no portability tier" in item.message for item in findings))

    def test_tier_one_rejects_os_dependency_but_tier_three_allows_native_api(self):
        self.config([
            {"tier": 1, "paths": ["src/core.c"], "boundary": "portable"},
            {"tier": 3, "paths": ["src/native.c"], "boundary": "native"},
        ])
        self.file("src/core.c", "#include <unistd.h>\nint f(void) { return (int)readlink(0, 0, 0); }\n")
        self.file("src/native.c", "#include <windows.h>\nvoid f(void) { CreateProcessA(0,0,0,0,0,0,0,0,0,0); }\n")
        findings = self.findings()
        self.assertEqual([(item.path, item.rule) for item in findings],
                         [("src/core.c", "CES-016"), ("src/core.c", "CES-016")])

    def test_experiment_must_remain_in_experimental_area(self):
        self.config([
            {"tier": 4, "paths": ["src/experiment.c"], "boundary": "opt-in experiment"},
        ])
        self.file("src/experiment.c", "void f(void) {}\n")
        self.assertTrue(any(item.rule == "CES-017" for item in self.findings()))


if __name__ == "__main__":
    unittest.main()
