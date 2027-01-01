# SPDX-License-Identifier: GPL-3.0-only
import unittest

from release_notes import render


class ReleaseNotesTest(unittest.TestCase):
    def test_collapsed_history(self):
        rows = [(f"{i:08x}" + "0" * 32, "author", "change </details>\nprivate body")
                for i in range(540)]
        rows.append(("f" * 40, "ci[bot]", "automated change"))
        body = render("owner/repo", "1.2.3", rows)
        self.assertTrue(body.startswith("[Full changelog](https://zov-lang.pages.dev/releases/versions/1-2-3/)"))
        self.assertIn("<details>\n<summary>Commits (541)</summary>\n\n", body)
        self.assertEqual(body.count("</details>"), 1)
        self.assertEqual(body.count("/commit/"), len(rows))
        self.assertNotIn("private body", body)
        self.assertEqual(body.split("</details>")[1], "\n\n## Thanks To\n\n- [@author](https://github.com/author)\n")


if __name__ == "__main__":
    unittest.main()
