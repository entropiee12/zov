#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Regression checks for canonical product version parsing and consumers."""

from pathlib import Path
import tempfile
import unittest
import re

from zov_version import (
    SEMVER,
    check_nightly_metadata,
    check_product_version_duplicates,
    check_tag,
    read_version,
)


class VersionTests(unittest.TestCase):
    def test_canonical_header_parses(self):
        self.assertRegex(read_version(), SEMVER)

    def test_prerelease_suffix_is_supported(self):
        header = Path(__file__).resolve().parents[1] / "include" / "zov_version.h"
        current = read_version()
        text = header.read_text(encoding="utf-8").replace(
            '#define ZOV_VERSION_PRERELEASE ""',
            '#define ZOV_VERSION_PRERELEASE "-rc.1"',
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "zov_version.h"
            path.write_text(text, encoding="utf-8")
            self.assertEqual(read_version(path), current + "-rc.1")

    def test_invalid_semver_is_rejected(self):
        header = Path(__file__).resolve().parents[1] / "include" / "zov_version.h"
        text = re.sub(
            r"^#define ZOV_VERSION_MINOR [0-9]+$", "#define ZOV_VERSION_MINOR 01",
            header.read_text(encoding="utf-8"), flags=re.MULTILINE,
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "zov_version.h"
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(ValueError):
                read_version(path)

    def test_missing_component_is_rejected(self):
        header = Path(__file__).resolve().parents[1] / "include" / "zov_version.h"
        text = re.sub(
            r"^#define ZOV_VERSION_PATCH [0-9]+$", "",
            header.read_text(encoding="utf-8"), flags=re.MULTILINE,
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "zov_version.h"
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(ValueError):
                read_version(path)

    def test_current_release_tag_matches(self):
        check_tag("v" + read_version())

    def test_mismatched_release_tag_is_rejected(self):
        with self.assertRaises(ValueError):
            check_tag(read_version() + "-mismatch")

    def test_no_duplicate_current_version_literals(self):
        check_product_version_duplicates(read_version())

    def test_nightly_metadata_is_independent(self):
        check_nightly_metadata()


if __name__ == "__main__":
    unittest.main()
