"""Ensure repository hygiene, clean-room boundaries, and committed spec integrity."""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

import audit_public_tree  # noqa: E402


class TestPublicHygiene(unittest.TestCase):
    def test_source_tree_clean(self):
        findings = audit_public_tree.audit_tree(ROOT)
        self.assertEqual(findings, [], "Hygiene audit failed:\n" + "\n".join(findings))

    def test_specs_index_valid_and_not_ignored(self):
        index = ROOT / "specs/_readme.md"
        self.assertTrue(index.is_file())
        text = index.read_text(encoding="utf-8")
        links = re.findall(r"\]\(([^)]+\.md)\)", text)
        self.assertGreaterEqual(len(links), 3)
        for rel in links:
            self.assertTrue((index.parent / rel).is_file(), f"Broken spec link: {rel}")
        chk = subprocess.run(["git", "-C", str(ROOT), "check-ignore", "specs/_readme.md"], capture_output=True, text=True)
        self.assertNotEqual(chk.returncode, 0, "specs/_readme.md must not be git-ignored")


if __name__ == "__main__":
    unittest.main(verbosity=2)
