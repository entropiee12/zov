#!/usr/bin/env python3
"""Regression tests for the narrow ShellCheck status autofixer."""

import importlib.util
import unittest
from pathlib import Path


SCRIPT = Path(__file__).with_name("shellcheck-autofix.py")
SPEC = importlib.util.spec_from_file_location("shellcheck_autofix", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class ShellcheckAutofixTests(unittest.TestCase):
    def test_captures_status_without_changing_command_or_test(self):
        source = '    run_limited "$out" "$err" zov check file.zov\n    if [ "$?" -eq 0 ]; then\n'
        updated, changed = MODULE.fix_text(source)
        self.assertTrue(changed)
        self.assertEqual(updated,
                         '    run_limited "$out" "$err" zov check file.zov\n'
                         '    shellcheck_status=$?\n'
                         '    if [ "$shellcheck_status" -eq 0 ]; then\n')

    def test_preserves_nonzero_status_and_compound_conditions(self):
        source = 'cmd\nif [ $? -ne 42 ] && grep -q ok result; then\n'
        updated, changed = MODULE.fix_text(source)
        self.assertTrue(changed)
        self.assertEqual(updated,
                         'cmd\nshellcheck_status=$?\n'
                         'if [ "$shellcheck_status" -ne 42 ] && grep -q ok result; then\n')

    def test_second_run_is_clean(self):
        source = 'cmd\nif [ "$?" -eq 0 ]; then\n'
        updated, changed = MODULE.fix_text(source)
        repeated, changed_again = MODULE.fix_text(updated)
        self.assertTrue(changed)
        self.assertFalse(changed_again)
        self.assertEqual(repeated, updated)

    def test_non_status_warning_stays_for_manual_review(self):
        source = "sh -c 'echo $value'\n"
        updated, changed = MODULE.fix_text(source)
        self.assertFalse(changed)
        self.assertEqual(updated, source)


if __name__ == "__main__":
    unittest.main()
