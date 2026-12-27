#!/usr/bin/env python3
"""Exercise the public repository's documentation boundary."""

from pathlib import Path
import sys
import unittest


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from check_public_files import public_path  # noqa: E402


class PublicFilePolicyTest(unittest.TestCase):
    def test_application_files_and_release_documents_are_public(self):
        for name in ("README.md", "CMakeLists.txt", "packaging/release-notes/v1.0.0.md",
                     "qml/Main.qml", "tests/test-assets/LICENSE.MIT"):
            self.assertTrue(public_path(name), name)

    def test_internal_documents_stay_private_whatever_their_case_or_format(self):
        for name in ("docs/ROADMAP.md", "Docs/notes.txt", ".Agents/plan.json", "NOTES.MD",
                     "audit.xlsx", "report.PDF", "design.docx", "handoff.odt",
                     "packaging/release-notes/draft.pdf"):
            self.assertFalse(public_path(name), name)


if __name__ == "__main__":
    unittest.main()
