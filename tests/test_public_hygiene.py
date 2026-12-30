"""Ensure public clean-room repository hygiene and committed spec integrity."""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_release_readiness as checker  # noqa: E402


class TestPublicHygiene(unittest.TestCase):
    def test_source_tree_clean(self):
        findings = checker.audit_clean_room_tree(ROOT)
        self.assertEqual(findings, [], "Clean-room hygiene audit failed:\n" + "\n".join(findings))

    def test_specs_index_valid_and_not_ignored(self):
        index = ROOT / "specs/_readme.md"
        self.assertTrue(index.is_file())
        text = index.read_text(encoding="utf-8")
        links = re.findall(r"\]\(([^)]+\.md)\)", text)
        self.assertGreaterEqual(len(links), 3)
        for rel in links:
            self.assertTrue((index.parent / rel).is_file(), f"Broken spec link: {rel}")
        chk = subprocess.run(
            ["git", "-C", str(ROOT), "check-ignore", "specs/_readme.md"],
            capture_output=True,
            text=True,
        )
        self.assertNotEqual(chk.returncode, 0, "specs/_readme.md must not be git-ignored")

    def test_dist_audit_enforces_bundle_at_top(self):
        def make_dist(d: Path, names: list[str]) -> None:
            d.mkdir(parents=True, exist_ok=True)
            sums = []
            for name in sorted(names):
                zp = d / name
                with zipfile.ZipFile(zp, "w") as zf:
                    zf.writestr("README.md", f"clean {name}\n")
                sums.append(f"{'0' * 64}  {name}\n")
            (d / "SHA256SUMS").write_text("".join(sums), encoding="utf-8")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ok = root / "ok"
            make_dist(ok, [
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849-windows-x64.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849.zip",
                "dirt-town-asset-overlay-0.2.0-b27184849.zip",
            ])
            self.assertEqual(checker.audit_clean_room_dist(ok), [])

            missing = root / "missing"
            make_dist(missing, [
                "dirt-town-asset-overlay-0.2.0-b27184849.zip",
                "dirt-town-native-mod-loader-0.5.1-b27184849-windows-x64.zip",
            ])
            self.assertTrue(any("All-in-One Bundle" in f for f in checker.audit_clean_room_dist(missing)))
            self.assertEqual(checker.audit_clean_room_dist(missing, allow_partial_dev=True), [])

            bad_order = root / "bad_order"
            make_dist(bad_order, [
                "00-top-stealer.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849-windows-x64.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849.zip",
            ])
            self.assertTrue(any("top of GitHub Releases" in f for f in checker.audit_clean_room_dist(bad_order)))


if __name__ == "__main__":
    unittest.main(verbosity=2)
