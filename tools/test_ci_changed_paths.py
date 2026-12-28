#!/usr/bin/env python3
"""Focused tests for the fail-closed CI path classifier and result gate."""

from __future__ import annotations

import subprocess
import tempfile
import unittest

from pathlib import Path

from ci_changed_paths import (
    classify_paths,
    classify_revisions,
    contains_executable_example,
    parse_name_status_z,
)
from check_ci_gate import MATRIX_JOBS, validate_results
from check_ci_docs import validate as validate_docs


class ChangedPathTests(unittest.TestCase):
    def test_markdown_allowlist(self) -> None:
        result = classify_paths(("README.md", "docs/spec.md"))
        self.assertTrue(result.docs_only)

    def test_code_and_workflow_changes_require_full_matrix(self) -> None:
        for path in ("src/main.c", ".github/workflows/ci.yml", "unknown/file.zz"):
            with self.subTest(path=path):
                self.assertFalse(classify_paths((path,)).docs_only)

    def test_codex_support_paths_use_the_lightweight_validation_lane(self) -> None:
        paths = (
            ".codex/config.toml",
            ".codex/agents/explorer.toml",
            ".agents/skills/example/SKILL.md",
            "docs/codex/README.md",
            "CONTRIBUTING.md",
            ".gitignore",
        )
        self.assertTrue(classify_paths(paths).docs_only)
        self.assertFalse(classify_paths((".codex/config.toml", "src/main.c")).docs_only)

    def test_empty_paths_require_full_matrix(self) -> None:
        self.assertFalse(classify_paths(()).docs_only)

    def test_rename_and_copy_records_include_both_paths(self) -> None:
        data = (
            b"R100\0docs/old.md\0docs/new.md\0"
            b"C087\0README.md\0docs/copy.md\0D\0docs/removed.md\0"
        )
        self.assertEqual(
            parse_name_status_z(data),
            ("docs/old.md", "docs/new.md", "README.md", "docs/copy.md", "docs/removed.md"),
        )

    def test_deleted_path_is_still_classified(self) -> None:
        self.assertTrue(classify_paths(("docs/removed.md",)).docs_only)

    def test_executable_examples_and_unknown_markdown_formats_force_full_matrix(self) -> None:
        for text in (
            "```zov\nfn main() {}\n```",
            "Run `zovc pkg version` to check it.",
            "The expression is `value = 1`.",
            "    make test",
            "function example() {}",
        ):
            with self.subTest(text=text):
                self.assertTrue(contains_executable_example(text))
        self.assertFalse(contains_executable_example("Use `GPL-3.0-only.txt` for this component."))
        self.assertFalse(classify_paths(("docs/spec.rst",)).docs_only)

    def test_missing_data_and_diff_failure_require_full_matrix(self) -> None:
        self.assertFalse(classify_revisions(Path("."), "pull_request", "", "head").docs_only)
        self.assertFalse(
            classify_revisions(Path("."), "pull_request", "missing-base", "missing-head").docs_only
        )

    def test_push_and_other_events_always_require_full_matrix(self) -> None:
        self.assertFalse(classify_revisions(Path("."), "push", "base", "head").docs_only)
        self.assertFalse(classify_revisions(Path("."), "merge_group", "base", "head").docs_only)

    def test_revision_comparison_uses_supplied_base_and_head(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)

            def git(*args: str) -> str:
                result = subprocess.run(
                    ["git", *args], cwd=repo, check=True, capture_output=True, text=True
                )
                return result.stdout.strip()

            git("init", "-q")
            git("config", "user.name", "CI test")
            git("config", "user.email", "ci@example.invalid")
            (repo / "README.md").write_text("Run `make test` for validation.\n", encoding="utf-8")
            git("add", "README.md")
            git("commit", "-qm", "base")
            base = git("rev-parse", "HEAD")
            (repo / "docs").mkdir()
            (repo / "docs" / "spec.md").write_text("docs\n", encoding="utf-8")
            git("add", "docs/spec.md")
            git("commit", "-qm", "docs")
            head = git("rev-parse", "HEAD")
            self.assertTrue(classify_revisions(repo, "pull_request", base, head).docs_only)

            (repo / "README.md").write_text(
                "Run `make test` for validation.\nMore prose.\n", encoding="utf-8"
            )
            git("add", "README.md")
            git("commit", "-qm", "add prose beside existing command")
            prose_head = git("rev-parse", "HEAD")
            self.assertTrue(classify_revisions(repo, "pull_request", head, prose_head).docs_only)

            (repo / "src.c").write_text("int main(void) {}\n", encoding="utf-8")
            git("add", "src.c")
            git("commit", "-qm", "code")
            code_head = git("rev-parse", "HEAD")
            self.assertFalse(classify_revisions(repo, "pull_request", base, code_head).docs_only)

            (repo / "src.c").unlink()
            (repo / "docs" / "sample.md").write_text(
                "Example:\n\n```zov\nfn main() {}\n```\n", encoding="utf-8"
            )
            git("add", "-A")
            git("commit", "-qm", "add executable example")
            example_head = git("rev-parse", "HEAD")
            self.assertFalse(
                classify_revisions(repo, "pull_request", head, example_head).docs_only
            )

            git("mv", "docs/sample.md", "docs/renamed.md")
            git("commit", "-qm", "rename executable example")
            rename_head = git("rev-parse", "HEAD")
            self.assertFalse(
                classify_revisions(repo, example_head, "pull_request", rename_head).docs_only
            )

            git("rm", "docs/renamed.md")
            git("commit", "-qm", "delete executable example")
            delete_head = git("rev-parse", "HEAD")
            self.assertFalse(
                classify_revisions(repo, rename_head, "pull_request", delete_head).docs_only
            )

    def test_unknown_and_truncated_status_fail_closed(self) -> None:
        for data in (b"Q\0src/a.c\0", b"R100\0docs/old.md\0"):
            with self.subTest(data=data), self.assertRaises(ValueError):
                parse_name_status_z(data)


class GateTests(unittest.TestCase):
    def all_results(self, value: str) -> dict[str, str]:
        return {job: value for job in MATRIX_JOBS}

    def test_apple_silicon_is_required_and_intel_is_advisory(self) -> None:
        self.assertIn("test-macos-arm64", MATRIX_JOBS)
        self.assertNotIn("test-macos-x86_64", MATRIX_JOBS)
        results = self.all_results("success")
        results["test-freebsd"] = "skipped"
        results["test-macos-x86_64"] = "failure"
        self.assertEqual(
            validate_results("pull_request", False, "success", "skipped", results), []
        )
        results["test-macos-arm64"] = "queued"
        self.assertTrue(any(
            "test-macos-arm64" in error
            for error in validate_results("pull_request", False, "success", "skipped", results)
        ))

    def test_docs_only_accepts_only_justified_skips(self) -> None:
        results = self.all_results("skipped")
        errors = validate_results("pull_request", True, "success", "success", results)
        self.assertEqual(errors, [])

    def test_full_matrix_rejects_skip_failure_and_cancellation(self) -> None:
        for conclusion in ("skipped", "failure", "cancelled"):
            results = self.all_results("success")
            results["test-linux-matrix"] = conclusion
            with self.subTest(conclusion=conclusion):
                errors = validate_results("pull_request", False, "success", "skipped", results)
                self.assertTrue(any("test-linux-matrix" in error for error in errors))

    def test_full_matrix_allows_only_the_existing_pr_freebsd_skip(self) -> None:
        results = self.all_results("success")
        results["test-freebsd"] = "skipped"
        self.assertEqual(
            validate_results("pull_request", False, "success", "skipped", results), []
        )

    def test_docs_only_rejects_failure_or_unjustified_execution(self) -> None:
        results = self.all_results("skipped")
        results["quality-matrix"] = "success"
        errors = validate_results("pull_request", True, "success", "failure", results)
        self.assertTrue(any("quality-matrix" in error for error in errors))
        self.assertTrue(any("documentation validators" in error for error in errors))

    def test_docs_only_cannot_hide_classifier_failure(self) -> None:
        errors = validate_results("pull_request", True, "failure", "success", self.all_results("skipped"))
        self.assertTrue(any("classifier" in error for error in errors))


class CodexSupportValidationTests(unittest.TestCase):
    def test_validates_codex_toml_role_references_and_skill_frontmatter(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)
            (repo / ".codex/agents").mkdir(parents=True)
            (repo / ".codex/agents/explorer.toml").write_text('developer_instructions = "Read only"\n')
            (repo / ".codex/config.toml").write_text(
                '[agents.explorer]\nconfig_file = "agents/explorer.toml"\n'
            )
            skill = repo / ".agents/skills/example/SKILL.md"
            skill.parent.mkdir(parents=True)
            skill.write_text("---\nname: example\ndescription: Validate an example skill.\n---\nRun `tool check`.\n")
            errors = validate_docs(
                [".codex/config.toml", ".codex/agents/explorer.toml", ".agents/skills/example/SKILL.md"], repo
            )
            self.assertEqual(errors, [])

    def test_rejects_missing_role_reference_invalid_toml_and_skill_name(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)
            (repo / ".codex").mkdir()
            (repo / ".codex/config.toml").write_text(
                '[agents.explorer]\nconfig_file = "agents/missing.toml"\n'
            )
            bad_toml = repo / ".codex/bad.toml"
            bad_toml.write_text("not = [valid\n")
            skill = repo / ".agents/skills/example/SKILL.md"
            skill.parent.mkdir(parents=True)
            skill.write_text("---\nname: wrong\ndescription: Present.\n---\n")
            errors = validate_docs([".codex/config.toml", ".codex/bad.toml", ".agents/skills/example/SKILL.md"], repo)
            self.assertTrue(any("missing or unsafe role file" in error for error in errors))
            self.assertTrue(any("invalid TOML" in error for error in errors))
            self.assertTrue(any("must match its directory" in error for error in errors))


if __name__ == "__main__":
    unittest.main()
